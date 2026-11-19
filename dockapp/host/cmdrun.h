/*
 * cmdrun.h -- programs of the system run without a shell
 *
 * The settings of waynetwork (nmcli) and waybluetooth (bluetoothctl) ask
 * the system's own tools rather than link a library: the program is run
 * with its arguments as they are (no shell, nothing to quote), in the C
 * locale's English so that its output can be read, and its output comes
 * back as a string. Plain POSIX: the tests use it without libwings.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef WAYMAKER_APPS_CMDRUN_H
#define WAYMAKER_APPS_CMDRUN_H

/*
 * Runs program with args (NULL ended, without argv[0]); its output (stdout,
 * and stderr with want_err) in a new string, NULL when it could not run.
 * *status gets its exit status (127: not found).
 */
char *cmd_run(const char *program, const char *const *args, int want_err, int *status);
/* in the child before exec: English messages, UTF-8 kept */
void cmd_child_env(void);
/* the program is found in PATH */
int cmd_have(const char *program);
/* started on its own (its own session, not waited for): an editor, a settings window */
void cmd_launch(const char *program, const char *arg);
/* the text without terminal escapes (bluetoothctl colors its events), in place */
void cmd_strip_escapes(char *text);

#endif
