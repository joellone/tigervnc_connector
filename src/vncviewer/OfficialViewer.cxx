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

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <limits.h>
#include <sys/wait.h>

#include <string>
#include <vector>

#include <FL/Fl.H>
#include <FL/fl_ask.H>

#include <core/i18n.h>
#include <core/LogWriter.h>

#include "OfficialViewer.h"

static core::LogWriter vlog("OfficialViewer");

#if defined(__APPLE__)
#include <mach-o/dyld.h>

static bool isOwnExecutable(const std::string& path)
{
  char selfPath[PATH_MAX];
  uint32_t size = sizeof(selfPath);
  if (_NSGetExecutablePath(selfPath, &size) != 0)
    return false;

  char selfResolved[PATH_MAX];
  char candidateResolved[PATH_MAX];
  if (realpath(selfPath, selfResolved) == nullptr)
    return false;
  if (realpath(path.c_str(), candidateResolved) == nullptr)
    return false;

  return strcmp(selfResolved, candidateResolved) == 0;
}

static std::string findOfficialViewerBinary()
{
  // Force the built-in engine (also useful for testing)
  if (getenv("TIGERVNC_BUILTIN_VIEWER") != nullptr)
    return "";

  std::vector<std::string> candidates;
  const char* home = getenv("HOME");
  if (home != nullptr) {
    candidates.push_back(std::string(home) +
                         "/Applications/TigerVNC.app/Contents/MacOS/vncviewer");
  }
  candidates.push_back("/Applications/TigerVNC.app/Contents/MacOS/vncviewer");

  for (const std::string& candidate : candidates) {
    if ((access(candidate.c_str(), X_OK) == 0) &&
        (!isOwnExecutable(candidate))) {
      return candidate;
    }
  }

  return "";
}

bool isOfficialViewerAvailable()
{
  return !findOfficialViewerBinary().empty();
}

pid_t launchOfficialViewer(const std::vector<std::string>& args)
{
  // Force the built-in engine (also useful for testing)
  if (getenv("TIGERVNC_BUILTIN_VIEWER") != nullptr)
    return -1;

  std::string binary = findOfficialViewerBinary();

  if (binary.empty()) {
    fl_alert("%s", _("Could not find the official TigerVNC viewer in "
                     "/Applications.\nFalling back to the built-in viewer."));
    return -1;
  }

  std::vector<char*> argv;
  argv.push_back((char*)binary.c_str());
  for (const std::string& arg : args)
    argv.push_back((char*)arg.c_str());
  argv.push_back(nullptr);

  pid_t pid = fork();
  if (pid == 0) {
    execv(binary.c_str(), argv.data());
    _exit(127);
  }

  if (pid < 0)
    vlog.error(_("Error starting the official VNC viewer: %s"),
               strerror(errno));

  return pid;
}

bool waitForViewerExit(pid_t pid)
{
  // Wait for the external viewer to exit, but keep pumping the event
  // loop: a blocking waitpid() would park the main thread for the whole
  // session (potentially hours), making the app "Not Responding".
  int status = 0;
  while (true) {
    pid_t ret = waitpid(pid, &status, WNOHANG);
    if (ret == pid)
      break;
    if (ret < 0) {
      if (errno == EINTR)
        continue;
      vlog.error(_("Error waiting for the official VNC viewer: %s"),
                 strerror(errno));
      return true;
    }
    Fl::wait(0.1);
  }

  // Did the exec fail?
  if (WIFEXITED(status) && (WEXITSTATUS(status) == 127)) {
    vlog.error(_("Failed to start the official VNC viewer: %s"),
               "execv() failed");
    return false;
  }

  return true;
}

#else

bool isOfficialViewerAvailable()
{
  return false;
}

pid_t launchOfficialViewer(const std::vector<std::string>&)
{
  return -1;
}

bool waitForViewerExit(pid_t)
{
  return true;
}

#endif
