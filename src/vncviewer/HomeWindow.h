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

#ifndef __HOMEWINDOW_H__
#define __HOMEWINDOW_H__

#include <string>
#include <list>
#include <vector>

#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Menu_Button.H>
#include <FL/Fl_Scroll.H>
#include <FL/Fl_Pack.H>

#include "fltk/Fl_Suggestion_Input.h"
#include "vncviewer.h"

struct ConnectionInfo {
  std::string name;
  std::string path;
  std::string address;
  std::string info;
  bool hasPassword;
};

class HomeWindow;

class ConnectionCard : public Fl_Group {
public:
  ConnectionCard(HomeWindow* home, const ConnectionInfo& conn,
                 int x, int y, int w, int h);

  int handle(int event) override;
  void resize(int x, int y, int w, int h) override;

  void update(const ConnectionInfo& conn);

  std::string connPath;
  std::string connAddress;
  HomeWindow* home;

private:
  void rebuildMenu(bool hasPassword);

  Fl_Box* nameBox;
  Fl_Box* detailBox;
  Fl_Button* connectBtn;
  Fl_Menu_Button* menuBtn;
  bool hovered;
};

class HomeWindow : public Fl_Double_Window {
public:
  HomeWindow();
  ~HomeWindow() override;

  void resize(int x, int y, int w, int h) override;

  static void run(const char* servername, char *newservername,
                  std::string* password);

  // Password stored next to a connection card (obfuscated, like vncpasswd)
  static std::string passwordFileForConnection(const std::string& cardPath);

  void connectTo(const std::string& path);
  void copyAddress(const std::string& address);
  void editConnection(const std::string& path);
  void renameConnection(const std::string& path);
  void deleteConnection(const std::string& path);
  void setPassword(const std::string& path);
  void clearPassword(const std::string& path);

private:
  bool spawnOfficial(const std::string& target,
                     const std::string& passwdFile);

public:
  static void handleConnect(Fl_Widget* widget, void* data);
  static void handleSearchChanged(Fl_Widget* widget, void* data);
  static void handleCardConnect(Fl_Widget* widget, void* data);
  static void handleCardCopyAddress(Fl_Widget* widget, void* data);
  static void handleCardEdit(Fl_Widget* widget, void* data);
  static void handleCardRename(Fl_Widget* widget, void* data);
  static void handleCardDelete(Fl_Widget* widget, void* data);
  static void handleCardSetPassword(Fl_Widget* widget, void* data);
  static void handleCardClearPassword(Fl_Widget* widget, void* data);
  static void handleSaveAs(Fl_Widget* widget, void* data);
  static void handleOptions(Fl_Widget* widget, void* data);
  static void handleAbout(Fl_Widget* widget, void* data);
  static void handleClose(Fl_Widget* widget, void* data);

private:
  std::string connectionsDir();

  void loadConnections();
  void rebuildList();
  void layoutCards();
  void updateSectionHeader(size_t shownCount, size_t totalCount);
  void saveConnection(const std::string& name, const std::string& address);

  void loadServerHistory();
  void saveServerHistory();
  static void onServerHistoryRemove(Fl_Widget*, std::string s, void* data);
  static std::string serverHistoryNormalize(const std::string s);

  Fl_Suggestion_Input* serverName;
  Fl_Box* sectionLabel;
  Fl_Input* searchInput;
  Fl_Scroll* scroll;
  Fl_Pack* pack;
  Fl_Box* emptyLabel;
  Fl_Box* statusLabel;

  std::list<std::string> serverHistory;
  std::vector<ConnectionInfo> connections;

  bool cancelled;
  char result[VNCSERVERNAMELEN];
  std::string resultPasswordFile;
};

#endif
