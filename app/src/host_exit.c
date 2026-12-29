/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

/*
 * The player as a process of a host: ends the process when the simulator
 * ends.
 *
 * The simulator ends with exit(), and that does not end the process with a
 * window and a sound device open: the threads their host libraries started
 * stay, the process with them, and it keeps the port of the player, which
 * the next start then cannot listen on. The last task of the simulator's end
 * therefore ends the process itself, after the tasks that write the flash
 * file and close the window.
 */

#include <stdio.h>
#include <unistd.h>

#include <soc.h>

/* After the tasks of the drivers, which have the lower numbers */
#define HOST_EXIT_PRIORITY 999

static void host_exit(void)
{
	fflush(NULL);
	_exit(0);
}

NATIVE_TASK(host_exit, ON_EXIT, HOST_EXIT_PRIORITY);
