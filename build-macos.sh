#!/bin/bash
# TigerVNC Connector 源码一键构建脚本（macOS）
# 用法：
#   ./build-macos.sh            构建 vncviewer + dmg（输出在 build/tigervnc/release/）
#   ./build-macos.sh --install  构建并安装到 /Applications（作为 TigerVNC Connector.app）
# 支持 Apple Silicon 与 Intel Mac（按本机架构自动编译）

set -e
cd "$(dirname "$0")"
SRC="$PWD/src"
BUILD="$PWD/build"
JOBS="$(sysctl -n hw.ncpu)"

# 确保常见 Homebrew 与 gettext 路径在 PATH 中
if [ -d /opt/homebrew/bin ]; then
  BREW_PREFIX="/opt/homebrew"
elif [ -d /usr/local/Homebrew ]; then
  BREW_PREFIX="/usr/local"
else
  BREW_PREFIX="$(brew --prefix 2>/dev/null || echo /opt/homebrew)"
fi
export PATH="$BREW_PREFIX/bin:$BREW_PREFIX/opt/gettext/bin:$PATH"

echo "==> 检查构建工具..."
for tool in cmake clang; do
  command -v "$tool" >/dev/null 2>&1 || { echo "缺少 $tool，请先安装 Xcode 命令行工具与 CMake"; exit 1; }
done

if command -v ninja >/dev/null 2>&1; then
  CMAKE_GEN="Ninja"
else
  CMAKE_GEN="Unix Makefiles"
  echo "ℹ️  未检测到 ninja，使用 Unix Makefiles 构建"
fi

if command -v brew >/dev/null 2>&1; then
  MISSING_DEPS=()
  for pkg in gnutls jpeg-turbo ffmpeg nettle pixman gettext; do
    if [ ! -d "$BREW_PREFIX/opt/$pkg" ]; then
      MISSING_DEPS+=("$pkg")
    fi
  done
  if [ ${#MISSING_DEPS[@]} -gt 0 ]; then
    echo "==> 安装缺失依赖库（${MISSING_DEPS[*]}）..."
    brew install "${MISSING_DEPS[@]}"
  else
    echo "==> 依赖库已齐全（gnutls jpeg-turbo ffmpeg nettle pixman gettext）"
  fi
else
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

if [ -f "$BUILD/tigervnc/CMakeCache.txt" ]; then
  PREV_GEN="$(sed -n 's/^CMAKE_GENERATOR:INTERNAL=//p' "$BUILD/tigervnc/CMakeCache.txt" | head -n 1)"
  if [ -n "$PREV_GEN" ] && [ "$PREV_GEN" != "$CMAKE_GEN" ]; then
    echo "ℹ️  检测到构建生成器变更（$PREV_GEN -> $CMAKE_GEN），自动清理旧 CMake 缓存..."
    rm -rf "$BUILD/tigervnc"
  fi
fi

echo "==> 配置 TigerVNC（生成器：$CMAKE_GEN）..."
cmake -G "$CMAKE_GEN" -S "$SRC" -B "$BUILD/tigervnc" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$BUILD/fltk13;$BREW_PREFIX;$BREW_PREFIX/opt/gettext"

echo "==> 编译 vncviewer 与多语言翻译..."
cmake --build "$BUILD/tigervnc" --target vncviewer translations -j"$JOBS"

echo "==> 打包独立应用 TigerVNC Connector.app..."
cmake --build "$BUILD/tigervnc" --target macapp
APP="$BUILD/tigervnc/release/TigerVNC Connector.app"
echo "✅ 应用包已生成：$APP"

echo "==> 尝试打包 dmg..."
if cmake --build "$BUILD/tigervnc" --target dmg; then
  DMG="$(ls "$BUILD/tigervnc"/release/TigerVNC-Connector-*.dmg | head -n 1)"
  echo "✅ DMG 已生成：$DMG"
else
  echo "⚠️  DMG 打包跳过（hdiutil 在当前受限环境中不可用，可直接在终端运行 ./build-macos.sh 生成 DMG）"
fi

if [ "${1:-}" = "--install" ]; then
  echo "==> 安装到 /Applications..."
  rm -rf "/Applications/TigerVNC Connector.app"
  cp -R "$APP" "/Applications/TigerVNC Connector.app"
  if [ ! -d /Applications/TigerVNC.app ]; then
    echo "⚠️  未找到官方 TigerVNC.app（连接引擎）。请安装官方版："
    echo "    https://github.com/TigerVNC/tigervnc/releases"
  fi
  echo "✅ 安装完成，正在打开..."
  open "/Applications/TigerVNC Connector.app"
fi
