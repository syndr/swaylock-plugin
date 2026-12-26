#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <pwd.h>
#include <security/pam_appl.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "comm.h"
#include "fingerprint.h"
#include "log.h"
#include "password-buffer.h"
#include "swaylock.h"

void initialize_pw_backend(int argc, char **argv) {
	if (getuid() != geteuid() || getgid() != getegid()) {
		swaylock_log(LOG_ERROR,
			"swaylock-plugin is setuid, but was compiled with the PAM"
			" backend. Run 'chmod a-s %s' to fix. Aborting.", argv[0]);
		exit(EXIT_FAILURE);
	}
	if (!spawn_comm_child()) {
		exit(EXIT_FAILURE);
	}
}

struct conv_state {
	char *password;
};

static int handle_conversation(int num_msg, const struct pam_message **msg,
		struct pam_response **resp, void *data) {
	struct conv_state *state = data;

	/* PAM expects an array of responses, one for each message */
	struct pam_response *pam_reply =
		calloc(num_msg, sizeof(struct pam_response));
	if (pam_reply == NULL) {
		swaylock_log(LOG_ERROR, "Allocation failed");
		return PAM_ABORT;
	}
	*resp = pam_reply;
	for (int i = 0; i < num_msg; ++i) {
		switch (msg[i]->msg_style) {
		case PAM_PROMPT_ECHO_OFF:
		case PAM_PROMPT_ECHO_ON:
			/* workaround pam_systemd_home internal retries:
			 * https://github.com/systemd/systemd/blob/main/src/home/pam_systemd_home.c#L594-L599
			 * if the password has already been rejected once, abort the conversation */
			if (state->password == NULL) {
				return PAM_ABORT;
			}
			pam_reply[i].resp = strdup(state->password); // PAM clears and frees this
			if (pam_reply[i].resp == NULL) {
				swaylock_log(LOG_ERROR, "Allocation failed");
				return PAM_ABORT;
			}
			state->password = NULL;
			break;
		case PAM_ERROR_MSG:
		case PAM_TEXT_INFO:
			break;
		}
	}
	return PAM_SUCCESS;
}

static const char *get_pam_auth_error(int pam_status) {
	switch (pam_status) {
	case PAM_AUTH_ERR:
		return "invalid credentials";
	case PAM_CRED_INSUFFICIENT:
		return "swaylock-plugin cannot authenticate users; check /etc/pam.d/swaylock-plugin "
			"has been installed properly";
	case PAM_AUTHINFO_UNAVAIL:
		return "authentication information unavailable";
	case PAM_MAXTRIES:
		return "maximum number of authentication tries exceeded";
	default:;
		static char msg[64];
		snprintf(msg, sizeof(msg), "unknown error (%d)", pam_status);
		return msg;
	}
}

void run_pw_backend_child(void) {
	char *pw_buf = NULL;
	struct passwd *passwd = getpwuid(getuid());
	if (!passwd) {
		swaylock_log_errno(LOG_ERROR, "getpwuid failed");
		exit(EXIT_FAILURE);
	}

	char *username = passwd->pw_name;

	struct conv_state state = {0};
	const struct pam_conv conv = {
		.conv = handle_conversation,
		.appdata_ptr = &state,
	};
	pam_handle_t *auth_handle = NULL;
	if (pam_start("swaylock-plugin", username, &conv, &auth_handle) != PAM_SUCCESS) {
		swaylock_log(LOG_ERROR, "pam_start failed");
		exit(EXIT_FAILURE);
	}

	/* This code does not run as root */
	swaylock_log(LOG_DEBUG, "Prepared to authorize user %s", username);

	int pam_status = PAM_SUCCESS;
	while (1) {
		ssize_t size = read_comm_request(&pw_buf);
		if (size < 0) {
			exit(EXIT_FAILURE);
		} else if (size == 0) {
			break;
		}

		state.password = pw_buf;
		int pam_status = pam_authenticate(auth_handle, 0);
		password_buffer_destroy(pw_buf, size);
		pw_buf = NULL;
		state.password = NULL;

		bool success = pam_status == PAM_SUCCESS;
		if (!success) {
			swaylock_log(LOG_ERROR, "pam_authenticate failed: %s",
				get_pam_auth_error(pam_status));
		}

		if (!write_comm_reply(success)) {
			exit(EXIT_FAILURE);
		}

		if (success) {
			/* Unsuccessful requests may be queued after a successful one;
			 * do not process them. */
			break;
		}
	}

	pam_setcred(auth_handle, PAM_REFRESH_CRED);

	if (pam_end(auth_handle, pam_status) != PAM_SUCCESS) {
		swaylock_log(LOG_ERROR, "pam_end failed");
		exit(EXIT_FAILURE);
	}

	exit((pam_status == PAM_SUCCESS) ? EXIT_SUCCESS : EXIT_FAILURE);
}

bool fingerprint_backend_available(void) {
	return true;
}

static int handle_fingerprint_conversation(int num_msg,
		const struct pam_message **msg, struct pam_response **resp, void *data) {
	int fd = *(int *)data;

	for (int i = 0; i < num_msg; ++i) {
		switch (msg[i]->msg_style) {
		case PAM_TEXT_INFO:
			/* Modules use this to ask the user to touch the sensor */
			swaylock_log(LOG_DEBUG, "Fingerprint prompt: %s", msg[i]->msg);
			if (!fingerprint_send(fd, FINGERPRINT_MSG_PROMPT)) {
				return PAM_CONV_ERR;
			}
			break;
		case PAM_ERROR_MSG:
			swaylock_log(LOG_DEBUG, "Fingerprint error: %s", msg[i]->msg);
			break;
		default:
			/* There is no one to answer questions; passwords and PINs
			 * must not be part of this service */
			swaylock_log(LOG_ERROR, "The fingerprint PAM service asked for "
				"input; check /etc/pam.d/swaylock-plugin-fingerprint");
			return PAM_CONV_ERR;
		}
	}

	*resp = calloc(num_msg, sizeof(struct pam_response));
	return *resp ? PAM_SUCCESS : PAM_BUF_ERR;
}

static bool authenticate_fingerprint(const char *username, int fd) {
	const struct pam_conv conv = {
		.conv = handle_fingerprint_conversation,
		.appdata_ptr = &fd,
	};
	pam_handle_t *handle = NULL;
	if (pam_start("swaylock-plugin-fingerprint", username, &conv, &handle)
			!= PAM_SUCCESS) {
		swaylock_log(LOG_ERROR, "pam_start failed for fingerprint service");
		return false;
	}
	int status = pam_authenticate(handle, PAM_DISALLOW_NULL_AUTHTOK);
	if (status != PAM_SUCCESS) {
		swaylock_log(LOG_DEBUG, "Fingerprint authentication failed: %s",
			pam_strerror(handle, status));
	}
	pam_end(handle, status);
	return status == PAM_SUCCESS;
}

/* If the service file is missing, PAM uses the 'other' service instead, which
 * was not written with attempts started by mere mouse motion in mind. */
static bool have_fingerprint_service(void) {
	return access("/etc/pam.d/swaylock-plugin-fingerprint", R_OK) == 0 ||
		access("/usr/lib/pam.d/swaylock-plugin-fingerprint", R_OK) == 0;
}

void run_fingerprint_child(int fd) {
	struct passwd *passwd = getpwuid(getuid());
	if (!passwd) {
		swaylock_log_errno(LOG_ERROR, "getpwuid failed");
		exit(EXIT_FAILURE);
	}
	char *username = strdup(passwd->pw_name);
	if (!username) {
		swaylock_log(LOG_ERROR, "Allocation failed");
		exit(EXIT_FAILURE);
	}
	if (!have_fingerprint_service()) {
		swaylock_log(LOG_ERROR,
			"/etc/pam.d/swaylock-plugin-fingerprint is not installed");
		exit(EXIT_FAILURE);
	}

	while (1) {
		char request;
		ssize_t n = read(fd, &request, 1);
		if (n < 0 && errno == EINTR) {
			continue;
		} else if (n != 1) {
			/* The main process has exited */
			exit(n == 0 ? EXIT_SUCCESS : EXIT_FAILURE);
		}

		bool success = authenticate_fingerprint(username, fd);
		if (!fingerprint_send(fd, success ? FINGERPRINT_MSG_SUCCESS :
				FINGERPRINT_MSG_FAILURE)) {
			exit(EXIT_FAILURE);
		}
	}
}
