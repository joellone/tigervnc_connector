TigerVNC Connector 源码包（macOS）
==================================

内容：
  src/                             定制版 TigerVNC 源码（完整工作树快照）
                                   变更说明见 src/HANDOFF.md
  deps/fltk-1.3.11-source.tar.bz2  FLTK 1.3.11 源码（上游强制要求 FLTK 1.3.x，
                                   与 Homebrew 的 1.4 不兼容）
  build-macos.sh                   一键构建脚本

快速开始：
  ./build-macos.sh            构建，产物为 build/tigervnc/release/TigerVNC-*.dmg
  ./build-macos.sh --install  构建并安装到 /Applications（应用名 TigerVNC Connector）

需求：
  · macOS 13+，Xcode 命令行工具（xcode-select --install）
  · Homebrew（脚本自动安装 gnutls、jpeg-turbo、ffmpeg、nettle、pixman、gettext）
  · Apple Silicon 和 Intel Mac 均可（按本机架构自动编译）

注意：
  · 连接器需要官方 TigerVNC.app 作为连接引擎（--install 会提示；
    官方版下载 https://github.com/TigerVNC/tigervnc/releases，装到 /Applications）
  · 源码是 git 工作树快照（不含 .git）。上游仓库：
    https://github.com/TigerVNC/tigervnc
  · 首次构建约 3-5 分钟（FLTK + TigerVNC），增量构建只需几秒
