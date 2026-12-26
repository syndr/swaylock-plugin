#define _GNU_SOURCE // for SOCK_CLOEXEC
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>
#include "comm.h"
#include "fingerprint.h"
#include "log.h"
#include "loop.h"
#include "swaylock.h"

/* Fingerprint unlock runs next to password entry, not as part of it: a second
 * subprocess runs its own PAM service, and whichever of the two succeeds first
 * unlocks the screen. Nothing which goes wrong here may affect passwords.
 *
 * Attempts are started by user input instead of running continuously, because
 * waiting for a touch makes security keys blink and most sensors give up on
 * their own after some time (typically 30 seconds). */

/* Keep retrying after failed touches while the last input is this recent */
#define ACTIVE_SECONDS 30
/* Sensors lock themselves after several bad touches, so do not use up all the
 * attempts without the user doing something else in between */
#define MAX_FAILED_TOUCHES 3
#define COOLDOWN_TOUCHED_MS 500
/* The attempt failed without prompting, e.g. since no sensor is connected */
#define COOLDOWN_UNAVAILABLE_MS 2000

bool fingerprint_send(int fd, enum fingerprint_msg msg) {
	char c = msg;
	ssize_t n;
	do {
		n = send(fd, &c, 1, MSG_NOSIGNAL);
	} while (n < 0 && errno == EINTR);
	return n == 1;
}

void fingerprint_init(struct swaylock_state *state) {
	struct swaylock_fingerprint *fp = &state->fingerprint;
	if (!state->args.fingerprint) {
		return;
	}
	if (!fingerprint_backend_available()) {
		swaylock_log(LOG_ERROR, "Fingerprint unlock requires PAM support; "
			"only passwords will be accepted");
		return;
	}

	int fds[2];
	if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds) != 0) {
		swaylock_log_errno(LOG_ERROR, "Failed to create fingerprint socket");
		return;
	}
	pid_t child = fork();
	if (child < 0) {
		swaylock_log_errno(LOG_ERROR, "Failed to fork fingerprint subprocess");
		close(fds[0]);
		close(fds[1]);
		return;
	} else if (child == 0) {
		close(fds[0]);
		/* Holding these open would keep the password subprocess alive */
		close_comm_fds();
		run_fingerprint_child(fds[1]);
		_exit(EXIT_FAILURE);
	}
	close(fds[1]);
	fp->fd = fds[0];
	fp->pid = child;
}

static void set_prompting(struct swaylock_state *state, bool prompting) {
	if (state->fingerprint.prompting != prompting) {
		state->fingerprint.prompting = prompting;
		damage_state(state);
	}
}

void fingerprint_finish(struct swaylock_state *state) {
	struct swaylock_fingerprint *fp = &state->fingerprint;
	if (fp->fd == -1) {
		return;
	}
	/* The subprocess may be blocked inside a PAM module for a long time. If it
	 * is already gone, its pid may have been reused, so leave that alone. */
	struct pollfd pfd = { .fd = fp->fd };
	if (poll(&pfd, 1, 0) == 0) {
		kill(fp->pid, SIGKILL);
	}
	loop_remove_fd(state->eventloop, fp->fd);
	if (fp->cooldown_timer) {
		loop_remove_timer(state->eventloop, fp->cooldown_timer);
		fp->cooldown_timer = NULL;
	}
	close(fp->fd);
	fp->fd = -1;
	fp->pid = -1;
	fp->busy = false;
	fp->pending = false;
}

static void disable(struct swaylock_state *state) {
	swaylock_log(LOG_ERROR, "Fingerprint subprocess failed; "
		"only passwords will be accepted");
	fingerprint_finish(state);
	set_prompting(state, false);
}

static void start_attempt(struct swaylock_state *state) {
	struct swaylock_fingerprint *fp = &state->fingerprint;
	fp->pending = false;
	/* The content of the request does not matter */
	if (!fingerprint_send(fp->fd, FINGERPRINT_MSG_PROMPT)) {
		disable(state);
		return;
	}
	fp->busy = true;
}

static bool recently_active(const struct swaylock_fingerprint *fp) {
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return now.tv_sec - fp->last_input.tv_sec < ACTIVE_SECONDS;
}

static void cooldown_done(void *data) {
	struct swaylock_state *state = data;
	state->fingerprint.cooldown_timer = NULL;
	if (state->fingerprint.pending) {
		start_attempt(state);
	}
}

static void handle_failure(struct swaylock_state *state) {
	struct swaylock_fingerprint *fp = &state->fingerprint;
	bool prompted = fp->prompting;
	fp->busy = false;
	set_prompting(state, false);

	/* This is deliberately not shown as a wrong password or counted as a
	 * failed attempt: it includes nobody having touched the sensor. */
	if (prompted) {
		++fp->failed_touches;
		fp->pending = fp->failed_touches < MAX_FAILED_TOUCHES &&
			recently_active(fp);
	}
	fp->cooldown_timer = loop_add_timer(state->eventloop,
		prompted ? COOLDOWN_TOUCHED_MS : COOLDOWN_UNAVAILABLE_MS,
		cooldown_done, state);
}

static void fingerprint_in(int fd, short mask, void *data) {
	struct swaylock_state *state = data;
	struct swaylock_fingerprint *fp = &state->fingerprint;

	char msg;
	ssize_t n = recv(fd, &msg, 1, MSG_DONTWAIT);
	if (n < 0 && (errno == EINTR || errno == EAGAIN)) {
		return;
	}
	/* Replies are only meaningful while an attempt is in progress */
	if (n != 1 || !fp->busy) {
		disable(state);
		return;
	}

	switch (msg) {
	case FINGERPRINT_MSG_PROMPT:
		set_prompting(state, true);
		break;
	case FINGERPRINT_MSG_SUCCESS:
		swaylock_log(LOG_DEBUG, "Fingerprint accepted, unlocking");
		state->run_display = false;
		break;
	case FINGERPRINT_MSG_FAILURE:
		handle_failure(state);
		break;
	default:
		disable(state);
		break;
	}
}

void fingerprint_listen(struct swaylock_state *state) {
	if (state->fingerprint.fd != -1) {
		loop_add_fd(state->eventloop, state->fingerprint.fd, POLLIN,
			fingerprint_in, state);
	}
}

void fingerprint_handle_input(struct swaylock_state *state) {
	struct swaylock_fingerprint *fp = &state->fingerprint;
	if (fp->fd == -1 || !state->locked) {
		return;
	}
	clock_gettime(CLOCK_MONOTONIC, &fp->last_input);
	fp->failed_touches = 0;
	if (fp->busy) {
		return;
	}
	if (fp->cooldown_timer) {
		fp->pending = true;
		return;
	}
	start_attempt(state);
}
