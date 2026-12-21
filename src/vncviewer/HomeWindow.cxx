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
#include <ctype.h>
#include <limits.h>
#include <algorithm>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Return_Button.H>
#include <FL/Fl_Menu_Button.H>
#include <FL/Fl_Secret_Input.H>
#include <FL/fl_ask.H>

#include <rfb/obfuscate.h>

#include <core/Exception.h>
#include <core/LogWriter.h>
#include <core/i18n.h>
#include <core/string.h>
#include <core/xdgdirs.h>

#include <network/TcpSocket.h>

#include "fltk/layout.h"
#include "OptionsDialog.h"
#include "HomeWindow.h"
#include "OfficialViewer.h"
#include "parameters.h"

static core::LogWriter vlog("HomeWindow");

const char* SERVER_HISTORY="tigervnc.history";

#define CARD_HEIGHT 64

static std::string caseFold(const std::string& s)
{
  std::string result = s;
  std::transform(result.begin(), result.end(), result.begin(), ::tolower);
  return result;
}

static std::string decodeConfigValue(const char* value)
{
  std::string out;

  for (const char* p = value; *p != '\0'; p++) {
    if ((*p == '\\') && (p[1] != '\0'))
      p++;
    out += *p;
  }

  return out;
}

static void peekConnectionInfo(const std::string& path,
                               std::string* address, std::string* info)
{
  FILE* f = fopen(path.c_str(), "r");
  if (f == nullptr)
    return;

  char line[1024];
  while (fgets(line, sizeof(line), f) != nullptr) {
    char* eq = strchr(line, '=');
    if (eq == nullptr)
      continue;
    *eq = '\0';

    char* value = eq + 1;
    size_t len = strlen(value);
    while ((len > 0) && ((value[len-1] == '\n') || (value[len-1] == '\r')))
      value[--len] = '\0';

    std::string flag;
    if (strcmp(line, "ServerName") == 0) {
      *address = decodeConfigValue(value);
      continue;
    } else if (strcmp(line, "ViewOnly") == 0) {
      if (strcmp(value, "1") == 0)
        flag = _("View only");
    } else if (strcmp(line, "FullScreen") == 0) {
      if (strcmp(value, "1") == 0)
        flag = _("Full screen");
    } else if (strcmp(line, "Shared") == 0) {
      if (strcmp(value, "0") == 0)
        flag = _("Exclusive session");
    } else {
      continue;
    }

    if (!flag.empty()) {
      if (!info->empty())
        *info += " • ";
      *info += flag;
    }
  }

  fclose(f);
}

static std::string sanitizeConnectionName(const char* input)
{
  std::string name = input;

  // Trim whitespace
  size_t first = name.find_first_not_of(" \t");
  if (first == std::string::npos)
    return "";
  size_t last = name.find_last_not_of(" \t");
  name = name.substr(first, last - first + 1);

  // Make sure the name cannot escape the connections directory
  const char* illegal = "/\\:*?\"<>|";
  for (size_t i = 0; i < name.size(); i++) {
    if ((name[i] < 0x20) || (strchr(illegal, name[i]) != nullptr))
      name[i] = '_';
  }

  // No leading dots or trailing dots/spaces (portability)
  while (!name.empty() && (name[0] == '.'))
    name.erase(name.begin());
  while (!name.empty() && ((name.back() == '.') || (name.back() == ' ')))
    name.pop_back();

  return name;
}

static std::string passwordPathFor(const std::string& cardPath)
{
  const std::string suffix = ".tigervnc";

  if ((cardPath.size() > suffix.size()) &&
      (cardPath.compare(cardPath.size() - suffix.size(), suffix.size(),
                        suffix) == 0))
    return cardPath.substr(0, cardPath.size() - suffix.size()) + ".passwd";

  return cardPath + ".passwd";
}

static bool writePasswordFile(const std::string& path,
                              const std::string& password)
{
  std::vector<uint8_t> obfuscated = rfb::obfuscate(password.c_str());

  FILE* f = fopen(path.c_str(), "wb");
  if (f == nullptr)
    return false;

  bool ok = fwrite(obfuscated.data(), 1, obfuscated.size(), f) ==
            obfuscated.size();
  if (ok)
    fchmod(fileno(f), 0600);
  fclose(f);

  return ok;
}

std::string HomeWindow::passwordFileForConnection(const std::string& cardPath)
{
  std::string path = passwordPathFor(cardPath);

  if (access(path.c_str(), R_OK) == 0)
    return path;

  return "";
}

/* Simple modal dialog asking for a password */
class PasswordDialog : public Fl_Double_Window {
public:
  PasswordDialog(const char* title)
    : Fl_Double_Window(360, 130, title), accepted(false)
  {
    int y = 10;

    input = new Fl_Secret_Input(15, y + 15, w() - 30, INPUT_HEIGHT,
                                _("Password:"));
    input->align(FL_ALIGN_TOP | FL_ALIGN_LEFT);

    y = h() - BUTTON_HEIGHT - 12;

    Fl_Return_Button* okButton =
      new Fl_Return_Button(w() - 15 - 90 - INNER_MARGIN - 90, y, 90,
                           BUTTON_HEIGHT, _("OK"));
    okButton->callback(handleOkay, this);

    Fl_Button* cancelButton =
      new Fl_Button(w() - 15 - 90, y, 90, BUTTON_HEIGHT, _("Cancel"));
    cancelButton->callback(handleCancel, this);

    resizable(nullptr);
    set_modal();
  }

  bool accepted;
  Fl_Secret_Input* input;

private:
  static void handleOkay(Fl_Widget*, void* data)
  {
    PasswordDialog* self = (PasswordDialog*)data;
    self->accepted = true;
    self->hide();
  }

  static void handleCancel(Fl_Widget*, void* data)
  {
    PasswordDialog* self = (PasswordDialog*)data;
    self->hide();
  }
};

ConnectionCard::ConnectionCard(HomeWindow* home_, const ConnectionInfo& conn,
                               int x, int y, int w, int h)
  : Fl_Group(x, y, w, h), connPath(conn.path), home(home_)
{
  int btnW = 80;
  int menuW = 40;
  int pad = 12;
  int btnY = y + (h - BUTTON_HEIGHT) / 2;

  box(FL_THIN_UP_BOX);

  nameBox = new Fl_Box(x + pad, y + 8,
                       w - pad*2 - btnW - menuW - INNER_MARGIN*2, 22,
                       conn.name.c_str());
  nameBox->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  nameBox->labelfont(FL_HELVETICA_BOLD);

  detailBox = new Fl_Box(x + pad, y + 32,
                         w - pad*2 - btnW - menuW - INNER_MARGIN*2, 20);
  detailBox->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  update(conn);

  int bx = x + w - pad - menuW - INNER_MARGIN - btnW;

  Fl_Button* connectBtn =
    new Fl_Button(bx, btnY, btnW, BUTTON_HEIGHT, _("Connect"));
  connectBtn->callback(HomeWindow::handleCardConnect, this);

  Fl_Menu_Button* menuBtn =
    new Fl_Menu_Button(bx + btnW + INNER_MARGIN, btnY, menuW, BUTTON_HEIGHT,
                       "...");
  menuBtn->type(0);
  menuBtn->add(_("Edit parameters..."), 0, HomeWindow::handleCardEdit, this);
  menuBtn->add(_("Rename..."), 0, HomeWindow::handleCardRename, this);
  menuBtn->add(_("Set password..."), 0, HomeWindow::handleCardSetPassword, this);
  menuBtn->add(_("Clear password"), 0, HomeWindow::handleCardClearPassword, this);
  menuBtn->add(_("Delete"), 0, HomeWindow::handleCardDelete, this);

  resizable(nullptr);
  end();
}

int ConnectionCard::handle(int event)
{
  int ret = Fl_Group::handle(event);

  // Double click on the card itself (not on a child button) connects
  if ((event == FL_PUSH) && ret && (Fl::belowmouse() == this) &&
      (Fl::event_clicks() != 0)) {
    home->connectTo(connPath);
    return 1;
  }

  return ret;
}

void ConnectionCard::update(const ConnectionInfo& conn)
{
  connPath = conn.path;

  nameBox->copy_label(conn.name.c_str());

  std::string details = conn.address;
  if (!conn.info.empty())
    details += " • " + conn.info;
  if (conn.hasPassword) {
    if (!details.empty())
      details += " • ";
    details += _("Password saved");
  }
  detailBox->copy_label(details.c_str());
}

HomeWindow::HomeWindow()
  : Fl_Double_Window(560, 480, _("TigerVNC")),
    cancelled(true)
{
  int x, y;

  x = OUTER_MARGIN;
  y = OUTER_MARGIN;

  serverName = new Fl_Suggestion_Input(
    LBLLEFT(x, y, w() - OUTER_MARGIN*2 - 110 - INNER_MARGIN, INPUT_HEIGHT,
            _("VNC server:")), {});
  serverName->call_on_remove(onServerHistoryRemove, this);
  serverName->call_to_normalize(serverHistoryNormalize);

  Fl_Return_Button* connectBtn =
    new Fl_Return_Button(x + w() - OUTER_MARGIN - 110, y - 1, 110,
                         INPUT_HEIGHT + 2, _("Connect"));
  connectBtn->callback(this->handleConnect, this);

  y += INPUT_HEIGHT + INNER_MARGIN;

  Fl_Box* section = new Fl_Box(x, y, w() - OUTER_MARGIN*2, 20,
                               _("Saved connections"));
  section->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  section->labelfont(FL_HELVETICA_BOLD);

  y += 20 + TIGHT_MARGIN;

  int bottomY = h() - OUTER_MARGIN - BUTTON_HEIGHT;

  scroll = new Fl_Scroll(x, y, w() - OUTER_MARGIN*2, bottomY - INNER_MARGIN - y);

  pack = new Fl_Pack(scroll->x(), scroll->y(), scroll->w(), scroll->h());
  pack->type(FL_VERTICAL);
  pack->spacing(TIGHT_MARGIN);
  pack->end();

  emptyLabel = new Fl_Box(scroll->x(), scroll->y(), scroll->w(), scroll->h(),
                          _("No saved connections yet.\n\n"
                            "Enter a server address above and press Connect, "
                            "or use \"Save as connection...\" to add one here."));
  emptyLabel->align(FL_ALIGN_CENTER | FL_ALIGN_INSIDE | FL_ALIGN_WRAP);
  emptyLabel->hide();

  scroll->end();

  y = bottomY;

  int btnW = gui_str_len(_("Save as connection...")) + 2*TEXT_PADDING + 16;
  Fl_Button* button;

  button = new Fl_Button(x, y, btnW, BUTTON_HEIGHT, _("Save as connection..."));
  button->callback(this->handleSaveAs, this);
  x += btnW + INNER_MARGIN;

  button = new Fl_Button(x, y, BUTTON_WIDTH, BUTTON_HEIGHT, _("Options..."));
  button->callback(this->handleOptions, this);
  x += BUTTON_WIDTH + INNER_MARGIN;

  button = new Fl_Button(x, y, BUTTON_WIDTH, BUTTON_HEIGHT, _("About..."));
  button->callback(this->handleAbout, this);

  button = new Fl_Button(w() - OUTER_MARGIN - BUTTON_WIDTH, y, BUTTON_WIDTH,
                         BUTTON_HEIGHT, _("Close"));
  button->callback(this->handleClose, this);

  /* Needed for resize to work sanely */
  resizable(nullptr);

  callback(this->handleClose, this);
}

HomeWindow::~HomeWindow()
{
}

void HomeWindow::run(const char* servername, char *newservername,
                     std::string* passwdFileOut)
{
  HomeWindow window;

  window.serverName->value(servername);

  window.show();

  try {
    window.loadServerHistory();
    window.serverName->set_suggestions(window.serverHistory);
  } catch (std::exception& e) {
    vlog.error(_("Unable to load the server history: %s"), e.what());
  }

  try {
    window.loadConnections();
  } catch (std::exception& e) {
    vlog.error(_("Unable to load the saved connections: %s"), e.what());
  }

  // Optional auto-connect, e.g. for testing the full connect path
  const char* autoConnect = getenv("TIGERVNC_CONNECT");
  if ((autoConnect != nullptr) && (autoConnect[0] != '\0')) {
    window.serverName->value(autoConnect);
    handleConnect(nullptr, &window);
  }

  while (window.shown())
    Fl::wait();

  if (window.cancelled) {
    newservername[0] = '\0';
    return;
  }

  strncpy(newservername, window.result, VNCSERVERNAMELEN);
  newservername[VNCSERVERNAMELEN - 1] = '\0';

  if (passwdFileOut != nullptr)
    *passwdFileOut = window.resultPasswordFile;
}

bool HomeWindow::spawnOfficial(const std::string& target,
                               const std::string& passwdFile)
{
  std::vector<std::string> args;
  if (!passwdFile.empty())
    args.push_back("-PasswordFile=" + passwdFile);
  args.push_back(target);

  return launchOfficialViewer(args) > 0;
}

void HomeWindow::connectTo(const std::string& path)
{
  std::string passwdFile = passwordFileForConnection(path);

  // Hand the connection to the official engine, keeping this window
  // open (RealVNC-style launcher behaviour)
  if (spawnOfficial(path, passwdFile))
    return;

  // Fall back to the built-in engine: load the parameters here and let
  // the main loop do the connection
  std::string servername;
  try {
    const char* server = loadViewerParameters(path.c_str());
    if (server != nullptr)
      servername = server;
  } catch (std::exception& e) {
    fl_alert(_("Unable to load the connection:\n\n%s"), e.what());
    return;
  }

  cancelled = false;
  strncpy(result, servername.c_str(), VNCSERVERNAMELEN);
  result[VNCSERVERNAMELEN - 1] = '\0';
  resultPasswordFile = passwdFile;
  hide();
}

void HomeWindow::editConnection(const std::string& path)
{
  std::string servername;

  try {
    const char* server = loadViewerParameters(path.c_str());
    if (server != nullptr)
      servername = server;
  } catch (std::exception& e) {
    fl_alert(_("Unable to load the connection:\n\n%s"), e.what());
    return;
  }

  OptionsDialog::showDialog();

  try {
    saveViewerParameters(path.c_str(), servername.c_str());
  } catch (std::exception& e) {
    fl_alert(_("Unable to save the connection:\n\n%s"), e.what());
    return;
  }

  loadConnections();
}

void HomeWindow::renameConnection(const std::string& path)
{
  std::string oldname;

  for (const ConnectionInfo& conn : connections) {
    if (conn.path == path)
      oldname = conn.name;
  }
  if (oldname.empty())
    return;

  std::string prompt =
    core::format(_("Rename connection '%s':"), oldname.c_str());
  const char* input = fl_input("%s", oldname.c_str(), prompt.c_str());
  if (input == nullptr)
    return;

  std::string newname = sanitizeConnectionName(input);
  if (newname.empty()) {
    fl_alert(_("The connection name is invalid."));
    return;
  }

  if (caseFold(newname) == caseFold(oldname))
    return;

  for (const ConnectionInfo& conn : connections) {
    if ((conn.path != path) && (caseFold(conn.name) == caseFold(newname))) {
      fl_alert(_("A connection named '%s' already exists."), newname.c_str());
      return;
    }
  }

  std::string newpath = connectionsDir() + "/" + newname + ".tigervnc";
  if (rename(path.c_str(), newpath.c_str()) != 0) {
    fl_alert(_("Failed to rename the connection: %s"), strerror(errno));
    return;
  }

  std::string oldpasswd = passwordPathFor(path);
  if (access(oldpasswd.c_str(), F_OK) == 0) {
    if (rename(oldpasswd.c_str(), passwordPathFor(newpath).c_str()) != 0) {
      fl_alert(_("Failed to rename the saved password: %s"),
               strerror(errno));
      return;
    }
  }

  loadConnections();
}

void HomeWindow::deleteConnection(const std::string& path)
{
  std::string name;

  for (const ConnectionInfo& conn : connections) {
    if (conn.path == path)
      name = conn.name;
  }

  int choice = fl_choice(_("Really delete the connection '%s'?"),
                         _("Cancel"), _("Delete"), nullptr, name.c_str());
  if (choice != 1)
    return;

  if (::remove(path.c_str()) != 0) {
    fl_alert(_("Failed to delete the connection: %s"), strerror(errno));
    return;
  }

  ::remove(passwordPathFor(path).c_str());

  loadConnections();
}

void HomeWindow::setPassword(const std::string& path)
{
  PasswordDialog dialog(_("Set password"));

  dialog.show();
  while (dialog.shown())
    Fl::wait();

  if (!dialog.accepted)
    return;

  const char* password = dialog.input->value();
  if ((password == nullptr) || (password[0] == '\0')) {
    clearPassword(path);
    return;
  }

  if (!writePasswordFile(passwordPathFor(path), password)) {
    fl_alert(_("Unable to save the password: %s"), strerror(errno));
    return;
  }

  loadConnections();
}

void HomeWindow::clearPassword(const std::string& path)
{
  std::string passwdPath = passwordPathFor(path);

  if (access(passwdPath.c_str(), F_OK) != 0) {
    fl_alert(_("This connection has no saved password."));
    return;
  }

  if (::remove(passwdPath.c_str()) != 0) {
    fl_alert(_("Unable to delete the saved password: %s"), strerror(errno));
    return;
  }

  loadConnections();
}

std::string HomeWindow::connectionsDir()
{
  const char* configDir = core::getvncconfigdir();
  if (configDir == nullptr)
    return "";

  return std::string(configDir) + "/connections";
}

void HomeWindow::loadConnections()
{
  connections.clear();

  std::string dir = connectionsDir();
  if (!dir.empty()) {
    DIR* d = opendir(dir.c_str());
    if (d != nullptr) {
      struct dirent* ent;
      while ((ent = readdir(d)) != nullptr) {
        std::string filename = ent->d_name;

        const std::string suffix = ".tigervnc";
        if (filename.size() <= suffix.size())
          continue;
        if (filename.compare(filename.size() - suffix.size(), suffix.size(),
                             suffix) != 0)
          continue;

        ConnectionInfo conn;
        conn.name = filename.substr(0, filename.size() - suffix.size());
        conn.path = dir + "/" + filename;
        conn.hasPassword =
          (access(passwordPathFor(conn.path).c_str(), F_OK) == 0);
        peekConnectionInfo(conn.path, &conn.address, &conn.info);
        connections.push_back(conn);
      }
      closedir(d);
    }
  }

  std::sort(connections.begin(), connections.end(),
            [](const ConnectionInfo& a, const ConnectionInfo& b) {
              return caseFold(a.name) < caseFold(b.name);
            });

  rebuildList();
}

void HomeWindow::rebuildList()
{
  while (pack->children() > 0)
    delete pack->child(0);

  int y = pack->y();
  for (size_t i = 0; i < connections.size(); i++) {
    ConnectionCard* card =
      new ConnectionCard(this, connections[i], pack->x(), y, pack->w(),
                         CARD_HEIGHT);
    pack->add(card);
    y += CARD_HEIGHT + pack->spacing();
  }

  pack->size(pack->w(), y - pack->y());
  pack->redraw();

  if (connections.empty()) {
    emptyLabel->show();
    pack->hide();
  } else {
    emptyLabel->hide();
    pack->show();
  }

  scroll->redraw();
}

void HomeWindow::saveConnection(const std::string& name,
                                const std::string& address)
{
  std::string dir = connectionsDir();
  if (dir.empty()) {
    fl_alert(_("Could not determine VNC config directory path"));
    return;
  }

  if ((core::mkdir_p(dir.c_str(), 0755) == -1) && (errno != EEXIST)) {
    fl_alert(_("Failed to create the connections directory: %s"),
             strerror(errno));
    return;
  }

  for (const ConnectionInfo& conn : connections) {
    if (caseFold(conn.name) == caseFold(name)) {
      int choice = fl_choice(_("A connection named '%s' already exists. "
                               "Do you want to overwrite it?"),
                             _("Overwrite"), _("Cancel"), nullptr, name.c_str());
      if (choice != 0)
        return;
      break;
    }
  }

  std::string path = dir + "/" + name + ".tigervnc";
  try {
    saveViewerParameters(path.c_str(), address.c_str());
  } catch (std::exception& e) {
    fl_alert(_("Unable to save the connection:\n\n%s"), e.what());
    return;
  }

  loadConnections();
}

void HomeWindow::handleConnect(Fl_Widget*, void* data)
{
  HomeWindow* self = (HomeWindow*)data;
  const char* servername = self->serverName->value();

  if ((servername == nullptr) || (servername[0] == '\0'))
    return;

  try {
    saveViewerParameters(nullptr, servername);
  } catch (std::exception& e) {
    vlog.error(_("Unable to save the default configuration: %s"), e.what());
  }

  // avoid duplicates in the history
  self->serverHistory.remove(servername);
  self->serverHistory.insert(self->serverHistory.begin(), servername);

  try {
    self->saveServerHistory();
  } catch (std::exception& e) {
    vlog.error(_("Unable to save the server history: %s"), e.what());
  }

  // Hand the connection to the official engine, keeping this window
  // open so more connections can be started
  if (self->spawnOfficial(servername, ""))
    return;

  // Fall back to the built-in engine
  self->cancelled = false;
  self->resultPasswordFile.clear();
  strncpy(self->result, servername, VNCSERVERNAMELEN);
  self->result[VNCSERVERNAMELEN - 1] = '\0';
  self->hide();
}

void HomeWindow::handleCardConnect(Fl_Widget*, void* data)
{
  ConnectionCard* card = (ConnectionCard*)data;
  card->home->connectTo(card->connPath);
}

void HomeWindow::handleCardEdit(Fl_Widget*, void* data)
{
  ConnectionCard* card = (ConnectionCard*)data;
  card->home->editConnection(card->connPath);
}

void HomeWindow::handleCardRename(Fl_Widget*, void* data)
{
  ConnectionCard* card = (ConnectionCard*)data;
  card->home->renameConnection(card->connPath);
}

void HomeWindow::handleCardDelete(Fl_Widget*, void* data)
{
  ConnectionCard* card = (ConnectionCard*)data;
  card->home->deleteConnection(card->connPath);
}

void HomeWindow::handleCardSetPassword(Fl_Widget*, void* data)
{
  ConnectionCard* card = (ConnectionCard*)data;
  card->home->setPassword(card->connPath);
}

void HomeWindow::handleCardClearPassword(Fl_Widget*, void* data)
{
  ConnectionCard* card = (ConnectionCard*)data;
  card->home->clearPassword(card->connPath);
}

void HomeWindow::handleSaveAs(Fl_Widget*, void* data)
{
  HomeWindow* self = (HomeWindow*)data;
  const char* address = self->serverName->value();

  if ((address == nullptr) || (address[0] == '\0')) {
    fl_alert(_("Enter a server address above first."));
    return;
  }

  const char* input = fl_input(_("Name for this connection:"), address);
  if (input == nullptr)
    return;

  std::string name = sanitizeConnectionName(input);
  if (name.empty()) {
    fl_alert(_("The connection name is invalid."));
    return;
  }

  self->saveConnection(name, address);
}

void HomeWindow::handleOptions(Fl_Widget*, void*)
{
  OptionsDialog::showDialog();
}

void HomeWindow::handleAbout(Fl_Widget*, void*)
{
  about_vncviewer();
}

void HomeWindow::handleClose(Fl_Widget*, void* data)
{
  HomeWindow* self = (HomeWindow*)data;

  self->cancelled = true;
  self->hide();
}

static bool same_server(const std::string& a, const std::string& b)
{
  std::string hostA, hostB;
  int portA, portB;

#ifndef WIN32
  if ((a.find("/") != std::string::npos) ||
      (b.find("/") != std::string::npos))
    return a == b;
#endif

  try {
    network::getHostAndPort(a.c_str(), &hostA, &portA);
    network::getHostAndPort(b.c_str(), &hostB, &portB);
  } catch (std::exception& e) {
    return false;
  }

  if (hostA != hostB)
    return false;

  if (portA != portB)
    return false;

  return true;
}

void HomeWindow::loadServerHistory()
{
  std::list<std::string> rawHistory;

  serverHistory.clear();

#ifdef _WIN32
  rawHistory = loadHistoryFromRegKey();
#else

  const char* stateDir = core::getvncstatedir();
  if (stateDir == nullptr)
    throw std::runtime_error(_("Could not determine VNC state directory path"));

  char filepath[PATH_MAX];
  snprintf(filepath, sizeof(filepath), "%s/%s", stateDir, SERVER_HISTORY);

  /* Read server history from file */
  FILE* f = fopen(filepath, "r");
  if (!f) {
    if (errno == ENOENT) {
      // no history file
      return;
    }
    throw core::posix_error(
      core::format(_("Failed to open \"%s\""), filepath), errno);
  }

  int lineNr = 0;
  while (!feof(f)) {
    char line[256];

    // Read the next line
    lineNr++;
    if (!fgets(line, sizeof(line), f)) {
      if (feof(f))
        break;

      fclose(f);
      throw core::posix_error(
        core::format(_("Failed to read line %d in file \"%s\""),
                     lineNr, filepath),
        errno);
    }

    int len = strlen(line);

    if (len == (sizeof(line) - 1)) {
      fclose(f);
      std::string msg = core::format(_("Failed to read line %d in "
                                       "file \"%s\""),
                                     lineNr, filepath);
      throw std::runtime_error(
        core::format("%s: %s", msg.c_str(), _("Line too long")));
    }

    if ((len > 0) && (line[len-1] == '\n')) {
      line[len-1] = '\0';
      len--;
    }
    if ((len > 0) && (line[len-1] == '\r')) {
      line[len-1] = '\0';
      len--;
    }

    if (len == 0)
      continue;

    rawHistory.push_back(line);
  }

  fclose(f);
#endif

  // Filter out duplicates, even if they have different formats
  for (const std::string& entry : rawHistory) {
    if (std::find_if(serverHistory.begin(), serverHistory.end(),
                     [&entry](const std::string& s) {
                       return same_server(s, entry);
                     }) != serverHistory.end())
      continue;
    serverHistory.push_back(entry);
  }
}

void HomeWindow::saveServerHistory()
{
#ifdef _WIN32
  saveHistoryToRegKey(serverHistory);
  return;
#endif

  const char* stateDir = core::getvncstatedir();
  if (stateDir == nullptr)
    throw std::runtime_error(_("Could not determine VNC state directory path"));

  char filepath[PATH_MAX];
  snprintf(filepath, sizeof(filepath), "%s/%s", stateDir, SERVER_HISTORY);

  /* Write server history to file */
  FILE* f = fopen(filepath, "w+");
  if (!f) {
    std::string msg = core::format(_("Failed to open \"%s\""), filepath);
    throw core::posix_error(msg.c_str(), errno);
  }

  // Save the last X elements to the config file.
  size_t count = 0;
  for (const std::string& entry : serverHistory) {
    if (++count > SERVER_HISTORY_SIZE)
      break;
    fprintf(f, "%s\n", entry.c_str());
  }

  fclose(f);
}

void HomeWindow::onServerHistoryRemove(Fl_Widget*, std::string s, void* data)
{
  HomeWindow* self = (HomeWindow*)data;
  self->serverHistory.remove(s);
  try {
    self->saveServerHistory();
  } catch (std::exception& e) {
    vlog.error(_("Unable to save the server history: %s"), e.what());
  }
}

std::string HomeWindow::serverHistoryNormalize(const std::string s)
{
  // Convert to lowercase for case-insensitity
  return caseFold(s);
}
