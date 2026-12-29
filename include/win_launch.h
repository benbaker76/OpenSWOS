/*
 * win_launch.h -- another program started from the Windows (Cygwin) build with no console window
 * (src/win_launch.c). That build only.
 */
#ifndef WIN_LAUNCH_H
#define WIN_LAUNCH_H

#include <stdint.h>

#if defined(__CYGWIN__)
/* argv[0] (a Cygwin or Windows path, with its ".exe") started with argv and this program's
 * environment and folder; not waited for. Its Windows process id, or 0. */
uint32_t WinLaunch(char *const *argv);
/* name taken out of the environment Windows gives the programs started (unsetenv is Cygwin's own). */
void     WinLaunch_ForgetEnv(const char *name);
#endif

#endif /* WIN_LAUNCH_H */
