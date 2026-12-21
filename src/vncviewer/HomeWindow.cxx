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
#include <map>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Input.H>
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

#define CARD_HEIGHT 66
#define CARD_SPACING 6
#define CARD_PAD 12
#define CARD_BTN_W 84
#define CARD_MENU_W 36

static const Fl_Color CARD_BG_NORMAL = fl_rgb_color(250, 251, 253);
static const Fl_Color CARD_BG_HOVER  = fl_rgb_color(236, 243, 252);
static const Fl_Color TEXT_MUTED     = fl_rgb_color(96, 104, 118);
static const Fl_Color STATUS_OK      = fl_rgb_color(44, 118, 72);
static const Fl_Color STATUS_WARN    = fl_rgb_color(148, 102, 34);

static std::string caseFold(const std::string& s)
{
  std::string result = s;
  std::transform(result.begin(), result.end(), result.begin(),
                 [](unsigned char c) { return std::tolower(c); });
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

    input = new Fl_Secret_Input(15, y + 18, w() - 30, INPUT_HEIGHT,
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
  : Fl_Group(x, y, w, h), connPath(conn.path), connAddress(conn.address),
    home(home_), hovered(false)
{
  int textW = w - CARD_PAD * 2 - CARD_BTN_W - CARD_MENU_W - INNER_MARGIN * 2;
  if (textW < 80)
    textW = 80;
  int btnY = y + (h - BUTTON_HEIGHT) / 2;
  int bx = x + w - CARD_PAD - CARD_MENU_W - INNER_MARGIN - CARD_BTN_W;

  box(FL_ROUNDED_BOX);
  color(CARD_BG_NORMAL);

  nameBox = new Fl_Box(x + CARD_PAD, y + 9, textW, 24, conn.name.c_str());
  nameBox->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
  nameBox->labelfont(FL_HELVETICA_BOLD);
  nameBox->labelsize(FL_NORMAL_SIZE + 1);

  detailBox = new Fl_Box(x + CARD_PAD, y + 35, textW, 20);
  detailBox->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_CLIP);
  detailBox->labelsize(FL_NORMAL_SIZE - 1);
  detailBox->labelcolor(TEXT_MUTED);

  connectBtn = new Fl_Button(bx, btnY, CARD_BTN_W, BUTTON_HEIGHT, _("Connect"));
  connectBtn->callback(HomeWindow::handleCardConnect, this);

  menuBtn = new Fl_Menu_Button(bx + CARD_BTN_W + INNER_MARGIN, btnY,
                               CARD_MENU_W, BUTTON_HEIGHT, "...");
  menuBtn->type(0);

  update(conn);

  resizable(nullptr);
  end();
}

void ConnectionCard::rebuildMenu(bool hasPassword)
{
  menuBtn->clear();
  menuBtn->add(_("Copy address"), 0, HomeWindow::handleCardCopyAddress, this,
               connAddress.empty() ? FL_MENU_INACTIVE : 0);
  menuBtn->add(_("Edit parameters..."), 0, HomeWindow::handleCardEdit, this);
  menuBtn->add(_("Rename..."), 0, HomeWindow::handleCardRename, this);
  menuBtn->add(hasPassword ? _("Change password...") : _("Set password..."),
               0, HomeWindow::handleCardSetPassword, this);
  menuBtn->add(_("Clear password"), 0, HomeWindow::handleCardClearPassword,
               this, hasPassword ? 0 : FL_MENU_INACTIVE);
  menuBtn->add(_("Delete"), 0, HomeWindow::handleCardDelete, this);
}

void ConnectionCard::resize(int X, int Y, int W, int H)
{
  Fl_Group::resize(X, Y, W, H);

  int textW = W - CARD_PAD * 2 - CARD_BTN_W - CARD_MENU_W - INNER_MARGIN * 2;
  if (textW < 80)
    textW = 80;
  int btnY = Y + (H - BUTTON_HEIGHT) / 2;
  int bx = X + W - CARD_PAD - CARD_MENU_W - INNER_MARGIN - CARD_BTN_W;

  nameBox->resize(X + CARD_PAD, Y + 9, textW, 24);
  detailBox->resize(X + CARD_PAD, Y + 35, textW, 20);
  connectBtn->resize(bx, btnY, CARD_BTN_W, BUTTON_HEIGHT);
  menuBtn->resize(bx + CARD_BTN_W + INNER_MARGIN, btnY,
                  CARD_MENU_W, BUTTON_HEIGHT);
}

int ConnectionCard::handle(int event)
{
  switch (event) {
  case FL_ENTER:
    if (!hovered) {
      hovered = true;
      color(CARD_BG_HOVER);
      redraw();
    }
    Fl_Group::handle(event);
    return 1;

  case FL_LEAVE:
    if (hovered) {
      hovered = false;
      color(CARD_BG_NORMAL);
      redraw();
    }
    Fl_Group::handle(event);
    return 1;

  case FL_PUSH: {
    Fl_Widget* target = Fl::belowmouse();
    bool onButton = (target == connectBtn) || (target == menuBtn);

    // Right click anywhere on the card opens the context menu
    if (Fl::event_button() == FL_RIGHT_MOUSE) {
      menuBtn->popup();
      return 1;
    }

    int ret = Fl_Group::handle(event);

    // Double click on card body or labels connects
    if ((Fl::event_button() == FL_LEFT_MOUSE) && !onButton &&
        (Fl::event_clicks() != 0)) {
      home->connectTo(connPath);
      return 1;
    }

    return ret ? ret : 1;
  }

  default:
    return Fl_Group::handle(event);
  }
}

void ConnectionCard::update(const ConnectionInfo& conn)
{
  connPath = conn.path;
  connAddress = conn.address;

  nameBox->copy_label(conn.name.c_str());

  std::string details = conn.address;
  if (!conn.info.empty()) {
    if (!details.empty())
      details += " • ";
    details += conn.info;
  }
  if (conn.hasPassword) {
    if (!details.empty())
      details += " • ";
    details += _("Password saved");
  }
  detailBox->copy_label(details.c_str());

  rebuildMenu(conn.hasPassword);
}

HomeWindow::HomeWindow()
  : Fl_Double_Window(620, 520, _("TigerVNC Connector")),
    cancelled(true)
{
  const int winW = w();
  const int winH = h();
  const int connectW = 104;
  int y = OUTER_MARGIN;

  // Top bar: server address input + Connect button
  Fl_Group* topGroup = new Fl_Group(OUTER_MARGIN, y,
                                    winW - OUTER_MARGIN * 2, INPUT_HEIGHT + 2);
  {
    int inputAreaW = topGroup->w() - connectW - INNER_MARGIN;
    serverName = new Fl_Suggestion_Input(
      LBLLEFT(topGroup->x(), y + 1, inputAreaW, INPUT_HEIGHT,
              _("VNC server:")), {});
    serverName->call_on_remove(onServerHistoryRemove, this);
    serverName->call_to_normalize(serverHistoryNormalize);

    Fl_Return_Button* connectBtn =
      new Fl_Return_Button(topGroup->x() + topGroup->w() - connectW, y,
                           connectW, INPUT_HEIGHT + 2, _("Connect"));
    connectBtn->callback(this->handleConnect, this);

    topGroup->resizable(serverName);
  }
  topGroup->end();

  y += INPUT_HEIGHT + 2 + INNER_MARGIN + 2;

  // Section header + search filter
  const int searchAreaW = 210;
  Fl_Group* headerGroup = new Fl_Group(OUTER_MARGIN, y,
                                       winW - OUTER_MARGIN * 2, INPUT_HEIGHT);
  {
    sectionLabel = new Fl_Box(headerGroup->x(), y,
                              headerGroup->w() - searchAreaW - INNER_MARGIN,
                              INPUT_HEIGHT, _("Saved connections"));
    sectionLabel->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
    sectionLabel->labelfont(FL_HELVETICA_BOLD);

    int searchX = headerGroup->x() + headerGroup->w() - searchAreaW;
    searchInput = new Fl_Input(
      LBLLEFT(searchX, y, searchAreaW, INPUT_HEIGHT, _("Filter:")));
    searchInput->when(FL_WHEN_CHANGED);
    searchInput->callback(this->handleSearchChanged, this);

    headerGroup->resizable(sectionLabel);
  }
  headerGroup->end();

  y += INPUT_HEIGHT + TIGHT_MARGIN + 2;

  const int statusH = 18;
  const int bottomGroupH = BUTTON_HEIGHT + TIGHT_MARGIN + statusH;
  const int bottomY = winH - OUTER_MARGIN - bottomGroupH;
  const int scrollH = bottomY - INNER_MARGIN - y;

  scroll = new Fl_Scroll(OUTER_MARGIN, y, winW - OUTER_MARGIN * 2, scrollH);
  scroll->type(Fl_Scroll::VERTICAL);
  scroll->box(FL_FLAT_BOX);

  pack = new Fl_Pack(scroll->x(), scroll->y(), scroll->w(), 0);
  pack->type(FL_VERTICAL);
  pack->spacing(CARD_SPACING);
  pack->end();

  emptyLabel = new Fl_Box(scroll->x(), scroll->y(), scroll->w(), scroll->h(),
                          _("No saved connections yet.\n\n"
                            "Enter a server address above and press Connect, "
                            "or use \"Save as connection...\" to add one here."));
  emptyLabel->align(FL_ALIGN_CENTER | FL_ALIGN_INSIDE | FL_ALIGN_WRAP);
  emptyLabel->labelcolor(TEXT_MUTED);
  emptyLabel->hide();

  scroll->end();

  // Bottom action buttons + engine status line
  Fl_Group* bottomGroup = new Fl_Group(OUTER_MARGIN, bottomY,
                                       winW - OUTER_MARGIN * 2, bottomGroupH);
  {
    Fl_Group* btnRow = new Fl_Group(bottomGroup->x(), bottomY,
                                    bottomGroup->w(), BUTTON_HEIGHT);
    {
      int bx = btnRow->x();
      int saveW = gui_str_len(_("Save as connection...")) + 2 * TEXT_PADDING + 20;

      Fl_Button* saveBtn =
        new Fl_Button(bx, bottomY, saveW, BUTTON_HEIGHT,
                      _("Save as connection..."));
      saveBtn->callback(this->handleSaveAs, this);
      bx += saveW + INNER_MARGIN;

      int optW = std::max(BUTTON_WIDTH - 15,
                          gui_str_len(_("Options...")) + 2 * TEXT_PADDING + 20);
      Fl_Button* optBtn =
        new Fl_Button(bx, bottomY, optW, BUTTON_HEIGHT, _("Options..."));
      optBtn->callback(this->handleOptions, this);
      bx += optW + INNER_MARGIN;

      int aboutW = std::max(BUTTON_WIDTH - 15,
                            gui_str_len(_("About...")) + 2 * TEXT_PADDING + 20);
      Fl_Button* aboutBtn =
        new Fl_Button(bx, bottomY, aboutW, BUTTON_HEIGHT, _("About..."));
      aboutBtn->callback(this->handleAbout, this);
      bx += aboutW + INNER_MARGIN;

      int closeW = std::max(BUTTON_WIDTH - 20,
                            gui_str_len(_("Close")) + 2 * TEXT_PADDING + 20);
      int closeX = btnRow->x() + btnRow->w() - closeW;

      Fl_Box* spacer = new Fl_Box(bx, bottomY, std::max(1, closeX - bx),
                                  BUTTON_HEIGHT);

      Fl_Button* closeBtn =
        new Fl_Button(closeX, bottomY, closeW, BUTTON_HEIGHT, _("Close"));
      closeBtn->callback(this->handleClose, this);

      btnRow->resizable(spacer);
    }
    btnRow->end();

    statusLabel = new Fl_Box(bottomGroup->x(),
                             bottomY + BUTTON_HEIGHT + TIGHT_MARGIN,
                             bottomGroup->w(), statusH);
    statusLabel->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
    statusLabel->labelsize(FL_NORMAL_SIZE - 2);
    if (isOfficialViewerAvailable()) {
      statusLabel->label(_("Engine: Official TigerVNC.app"));
      statusLabel->labelcolor(STATUS_OK);
    } else {
      statusLabel->label(_("Engine: Built-in viewer"));
      statusLabel->labelcolor(STATUS_WARN);
    }

    bottomGroup->resizable(btnRow);
  }
  bottomGroup->end();

  size_range(520, 400);
  resizable(scroll);
  callback(this->handleClose, this);
}

HomeWindow::~HomeWindow()
{
}

void HomeWindow::resize(int X, int Y, int W, int H)
{
  Fl_Double_Window::resize(X, Y, W, H);
  layoutCards();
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

void HomeWindow::copyAddress(const std::string& address)
{
  if (address.empty())
    return;
  Fl::copy(address.c_str(), (int)address.size(), 1);
}

void HomeWindow::editConnection(const std::string& path)
{
  // Isolate card parameter editing from global viewer parameters
  std::map<std::string, std::string> savedGlobals = snapshotViewerParameters();
  resetViewerParametersToDefaults();

  std::string servername;
  try {
    const char* server = loadViewerParameters(path.c_str());
    if (server != nullptr)
      servername = server;
  } catch (std::exception& e) {
    restoreViewerParameters(savedGlobals);
    fl_alert(_("Unable to load the connection:\n\n%s"), e.what());
    return;
  }

  if (OptionsDialog::runDialog()) {
    try {
      saveViewerParameters(path.c_str(), servername.c_str());
    } catch (std::exception& e) {
      restoreViewerParameters(savedGlobals);
      fl_alert(_("Unable to save the connection:\n\n%s"), e.what());
      return;
    }
  }

  restoreViewerParameters(savedGlobals);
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

void HomeWindow::updateSectionHeader(size_t shownCount, size_t totalCount)
{
  std::string title;
  if (totalCount == 0) {
    title = _("Saved connections");
  } else if (shownCount == totalCount) {
    title = core::format("%s (%zu)", _("Saved connections"), totalCount);
  } else {
    title = core::format("%s (%zu/%zu)", _("Saved connections"),
                         shownCount, totalCount);
  }
  sectionLabel->copy_label(title.c_str());
}

void HomeWindow::layoutCards()
{
  if (scroll == nullptr || pack == nullptr || emptyLabel == nullptr)
    return;

  int count = pack->children();
  int totalH = (count > 0)
    ? (count * CARD_HEIGHT + (count - 1) * CARD_SPACING)
    : 0;
  bool needScroll = totalH > scroll->h();
  int sbW = scroll->scrollbar_size() > 0 ? scroll->scrollbar_size()
                                         : Fl::scrollbar_size();
  int cardW = scroll->w() - (needScroll ? (sbW + 4) : 2);
  if (cardW < 200)
    cardW = 200;

  int y = scroll->y() - scroll->yposition();
  pack->resize(scroll->x(), y, cardW, totalH);
  for (int i = 0; i < count; i++) {
    Fl_Widget* child = pack->child(i);
    child->resize(pack->x(), y + i * (CARD_HEIGHT + CARD_SPACING),
                  cardW, CARD_HEIGHT);
  }

  emptyLabel->resize(scroll->x(), scroll->y(), scroll->w(), scroll->h());
  scroll->init_sizes();
  scroll->redraw();
}

void HomeWindow::rebuildList()
{
  scroll->scroll_to(0, 0);
  while (pack->children() > 0)
    delete pack->child(0);

  std::string filter = (searchInput != nullptr && searchInput->value() != nullptr)
    ? caseFold(searchInput->value())
    : "";

  std::vector<const ConnectionInfo*> visible;
  for (const ConnectionInfo& conn : connections) {
    if (!filter.empty()) {
      if ((caseFold(conn.name).find(filter) == std::string::npos) &&
          (caseFold(conn.address).find(filter) == std::string::npos))
        continue;
    }
    visible.push_back(&conn);
  }

  updateSectionHeader(visible.size(), connections.size());

  int y = scroll->y();
  for (size_t i = 0; i < visible.size(); i++) {
    ConnectionCard* card =
      new ConnectionCard(this, *visible[i], scroll->x(), y,
                         scroll->w(), CARD_HEIGHT);
    pack->add(card);
    y += CARD_HEIGHT + CARD_SPACING;
  }

  if (visible.empty()) {
    if (connections.empty()) {
      emptyLabel->copy_label(
        _("No saved connections yet.\n\n"
          "Enter a server address above and press Connect, "
          "or use \"Save as connection...\" to add one here."));
    } else {
      emptyLabel->copy_label(_("No matching connections."));
    }
    emptyLabel->show();
    pack->hide();
  } else {
    emptyLabel->hide();
    pack->show();
  }

  layoutCards();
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

void HomeWindow::handleSearchChanged(Fl_Widget*, void* data)
{
  HomeWindow* self = (HomeWindow*)data;
  self->rebuildList();
}

void HomeWindow::handleCardConnect(Fl_Widget*, void* data)
{
  ConnectionCard* card = (ConnectionCard*)data;
  card->home->connectTo(card->connPath);
}

void HomeWindow::handleCardCopyAddress(Fl_Widget*, void* data)
{
  ConnectionCard* card = (ConnectionCard*)data;
  card->home->copyAddress(card->connAddress);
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
  OptionsDialog::runDialog();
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
