#ifndef _SWAYLOCK_FINGERPRINT_H
#define _SWAYLOCK_FINGERPRINT_H

#include <stdbool.h>
#include <sys/types.h>
#include <time.h>

struct loop_timer;
struct swaylock_state;

// Messages sent by the fingerprint subprocess; each is a single byte.
enum fingerprint_msg {
	FINGERPRINT_MSG_PROMPT = 'P', // the sensor is waiting for a touch
	FINGERPRINT_MSG_SUCCESS = 'S', // the user was authenticated
	FINGERPRINT_MSG_FAILURE = 'F', // the attempt ended without success
};

struct swaylock_fingerprint {
	int fd; // socket to the subprocess; -1 if fingerprint unlock is off
	pid_t pid;
	bool busy; // an attempt is in progress
	bool prompting; // the sensor is waiting for a touch
	bool pending; // start another attempt when the cooldown ends
	int failed_touches; // prompted attempts that failed since the last input
	struct timespec last_input;
	struct loop_timer *cooldown_timer;
};

// Start the fingerprint subprocess. Must be called before connecting to the
// compositor, so that the subprocess does not inherit that connection. On
// failure, fingerprint unlock is off and passwords are unaffected.
void fingerprint_init(struct swaylock_state *state);
// Start handling replies; call once the event loop exists.
void fingerprint_listen(struct swaylock_state *state);
// The user did something; make sure the sensor is waiting for a touch.
void fingerprint_handle_input(struct swaylock_state *state);
// Stop the subprocess, abandoning any attempt in progress.
void fingerprint_finish(struct swaylock_state *state);

// Implemented by the password backend. The child function never returns.
bool fingerprint_backend_available(void);
void run_fingerprint_child(int fd);

// For use by the child
bool fingerprint_send(int fd, enum fingerprint_msg msg);

#endif
