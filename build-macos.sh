#!/bin/bash
# TigerVNC Connector 源码一键构建脚本（macOS）
# 用法：
#   ./build-macos.sh            构建 vncviewer + dmg（输出在 build/tigervnc/release/）
#   ./build-macos.sh --install  构建并安装到 /Applications（作为 TigerVNC Connector）
# 支持 Apple Silicon 与 Intel Mac（按本机架构自动编译）

set -e
cd "$(dirname "$0")"
SRC="$PWD/src"
BUILD="$PWD/build"
JOBS="$(sysctl -n hw.ncpu)"

echo "==> 检查构建工具..."
for tool in cmake ninja clang curl; do
  command -v "$tool" >/dev/null 2>&1 || { echo "缺少 $tool，请先安装 Xcode 命令行工具与 CMake"; exit 1; }
done

if command -v brew >/dev/null 2>&1; then
  BREW_PREFIX="$(brew --prefix)"
  echo "==> 安装/确认依赖库（gnutls jpeg-turbo ffmpeg nettle pixman gettext）..."
  brew install cmake ninja gnutls jpeg-turbo ffmpeg nettle pixman gettext
else
  BREW_PREFIX="/opt/homebrew"
  echo "⚠️  未检测到 Homebrew，假定依赖库已装在 $BREW_PREFIX"
fi

# FLTK 1.3.x —— 上游强制要求 1.3（不能用 Homebrew 的 1.4）
if [ ! -f "$BUILD/fltk13/include/FL/Fl.H" ]; then
  echo "==> 编译 FLTK 1.3.11（静态库，约 1-2 分钟）..."
  mkdir -p "$BUILD"
  tar -C "$BUILD" -xf deps/fltk-1.3.11-source.tar.bz2
  (cd "$BUILD/fltk-1.3.11" && \
   ./configure --prefix="$BUILD/fltk13" --enable-static --disable-shared \
               --disable-gl --disable-forms && \
   make -j"$JOBS" && make install)
else
  echo "==> FLTK 1.3.11 已编译，跳过"
fi

echo "==> 配置 TigerVNC..."
cmake -G Ninja -S "$SRC" -B "$BUILD/tigervnc" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$BUILD/fltk13;$BREW_PREFIX"

echo "==> 编译 vncviewer..."
cmake --build "$BUILD/tigervnc" --target vncviewer -j"$JOBS"

echo "==> 打包 dmg..."
cmake --build "$BUILD/tigervnc" --target dmg
DMG="$(ls "$BUILD/tigervnc"/release/TigerVNC-*.dmg)"
echo "✅ 完成：$DMG"

if [ "${1:-}" = "--install" ]; then
  echo "==> 安装到 /Applications..."
  hdiutil attach -nobrowse -quiet "$DMG"
  VOL="$(ls -d /Volumes/TigerVNC-*)"
  rm -rf "/Applications/TigerVNC Connector.app"
  cp -R "$VOL/TigerVNC.app" "/Applications/TigerVNC Connector.app"
  hdiutil detach -quiet "$VOL"
  if [ ! -d /Applications/TigerVNC.app ]; then
    echo "⚠️  未找到官方 TigerVNC.app（连接引擎）。请安装官方版："
    echo "    https://github.com/TigerVNC/tigervnc/releases"
  fi
  echo "✅ 安装完成，正在打开..."
  open "/Applications/TigerVNC Connector.app"
fi
