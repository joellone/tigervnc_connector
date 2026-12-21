/* Copyright 2026 TigerVNC contributors
 *
 * This is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This software is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this software; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307,
 * USA.
 */

#ifndef __OFFICIALVIEWER_H__
#define __OFFICIALVIEWER_H__

#include <string>
#include <vector>
#include <sys/types.h>

/* Check whether the official TigerVNC viewer is installed and usable
 * (respecting TIGERVNC_BUILTIN_VIEWER). Does not show any alerts. */
bool isOfficialViewerAvailable();

/* Launch the official TigerVNC viewer as a separate process.
 *
 * Returns the pid of the new process, or -1 if the official viewer is
 * not available (the caller should then fall back to the built-in
 * engine). This function does not block; use waitForViewerExit() to
 * supervise the process from a command line connection.
 */
pid_t launchOfficialViewer(const std::vector<std::string>& args);

/* Wait for a viewer process to exit, keeping the event loop running.
 * Returns false if the process failed to start properly (i.e. exec
 * failed), true otherwise. */
bool waitForViewerExit(pid_t pid);

#endif
