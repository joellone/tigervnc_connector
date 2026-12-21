# TigerVNC macOS 定制版 — Handoff 文档

> 整理时间：2026-09-13。基线：TigerVNC master（VERSION 1.16.80，commit `886800c7`）。
> 本文档面向后续维护/修改，涵盖：构建方法、全部定制点、架构数据流、测试工具、已知坑。

---

## 1. 这个定制版是什么

在 TigerVNC 官方源码（master 分支）上做了三类定制，**仅影响 vncviewer（查看器）**：

1. **仿 RealVNC 主窗口（`HomeWindow`）**：替换了原有的 `ServerDialog` 启动对话框。新窗口 = 顶部地址栏（带历史记录下拉）+ 连接卡片列表（双击即连）+ 卡片管理（编辑参数/重命名/设密码/删除）。
2. **套壳官方引擎**：连接列表是我们的界面，真正连接时 `fork+exec` 调用 `/Applications/TigerVNC.app` 里的官方 vncviewer（用户机器上已有 1.16.2）。断开后自动回到连接列表。官方 app 不存在时回退到内置引擎。
3. **连接级密码保存**：每张连接卡片可保存一个密码（`rfb::obfuscate` 混淆，vncpasswd 同款格式），连接时通过 TigerVNC 原生 `-PasswordFile` 机制传给引擎，免弹密码框。

已安装产物：`/Applications/TigerVNC Connector.app`（套壳版启动器）。

---

## 2. 构建指南

### 2.1 环境依赖（已通过 Homebrew 安装）

```
cmake fltk(装但不用于构建) gnutls nettle pixman jpeg-turbo gettext
```

注意：**Homebrew 的 fltk 是 1.4.x，上游 CMake 强制检查 FLTK == 1.3（`FL_MINOR_VERSION != 3` 直接 FATAL_ERROR），不能用**。必须从源码编译 FLTK 1.3.x（我们用的 1.3.11）。

### 2.2 从零构建（FLTK 源码 → 静态库）

```bash
cd build
curl -fsSL -o fltk-1.3.11-source.tar.bz2 \
  https://github.com/fltk/fltk/releases/download/release-1.3.11/fltk-1.3.11-source.tar.bz2
tar xf fltk-1.3.11-source.tar.bz2
cd fltk-1.3.11
./configure --prefix="$OLDPWD/fltk13" --enable-static --disable-shared \
            --disable-gl --disable-forms
make -j$(sysctl -n hw.ncpu) && make install
```

产物：`build/fltk13/`（含 `include/FL`、`lib/libfltk*.a`、`bin/fltk-config`）。

### 2.3 配置与编译 TigerVNC

```bash
cmake -G Ninja -S <源码目录> -B build \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="<源码目录>/build/fltk13;/opt/homebrew"
cmake --build build --target vncviewer -j$(sysctl -n hw.ncpu)
# 打包 dmg（内含 vncviewer.app）：
cmake --build build --target dmg
```

启用的可选特性（自动探测）：GnuTLS（VeNCrypt/TLS）、Nettle（RSA-AES）、libjpeg-turbo、H.264（homebrew ffmpeg）。macOS 无音频支持（上游限制）。

### 2.4 安装/更新到 /Applications

**必须改名安装，不能覆盖官方 TigerVNC.app**（壳要靠官方 app 当引擎，且代码有自保护：发现"官方路径"是自己时会跳过）：

```bash
hdiutil attach -nobrowse -quiet build/release/TigerVNC-1.16.80.dmg
rm -rf "/Applications/TigerVNC Connector.app"
cp -R "/Volumes/TigerVNC-1.16.80/TigerVNC.app" "/Applications/TigerVNC Connector.app"
hdiutil detach -quiet "/Volumes/TigerVNC-1.16.80"
```

---

## 3. 变更文件清单

```
 M vncviewer/CConn.cxx          +3    连接日志 "Remote desktop size: WxH"（诊断分辨率用，在 initDone）
 M vncviewer/CMakeLists.txt     ±1    ServerDialog.cxx → HomeWindow.cxx
 D vncviewer/ServerDialog.cxx   -471  被 HomeWindow 完全取代（git 历史可恢复）
 D vncviewer/ServerDialog.h     -61
 M vncviewer/vncviewer.cxx      +166  官方引擎套壳（launchOfficialViewer）、main 连接循环、userArgs 转发
?? vncviewer/HomeWindow.cxx     新    主窗口 + 连接卡片 + 密码管理（约 960 行）
?? vncviewer/HomeWindow.h       新
?? handoff/                     新    本文档 + 测试工具（见第 6 节）
?? build/                       未跟踪  构建目录（含 fltk13/、fltk-1.3.11/、windowbounds 工具）
```

`vncviewer.cxx` 主要新增（都在 `#if defined(__APPLE__)` 保护内或纯逻辑）：

- `launchOfficialViewer(dialogServerName, passwdFile)`：查找 `~/Applications`、`/Applications` 下的官方 vncviewer（`access X_OK` + `isOwnExecutable` 自保护）；`fork` 后子进程 `execv` 官方二进制，参数 = 用户原始参数 + `-PasswordFile=` + 目标；父进程 `waitpid` 等其退出；exit 127 = exec 失败 → 回退内置引擎。
- `TIGERVNC_BUILTIN_VIEWER` 环境变量：设置后强制使用内置引擎（测试用）。
- main 连接循环：`while(true) { HomeWindow::run() → 官方引擎? → (fromDialog 则 continue 回到列表) → 内置 mainloop }`。
- 命令行参数收集到 `userArgs`（排除 server token，按指针比较）转发给官方引擎。
- `cmdlinePasswdFile`：**必须在 `potentiallyLoadConfigurationFile()` 之前捕获**——该函数会把 `vncServerName` 从卡片路径替换成文件里的 ServerName 地址，之后再也找不到 sidecar 密码（踩过的坑）。

`HomeWindow.cxx` 要点：

- 卡片 = `~/.config/tigervnc/connections/<名称>.tigervnc`（标准 TigerVNC 配置文件，`saveViewerParameters` 写、内容官方引擎直接可读）。
- 卡片显示信息用轻量解析 `peekConnectionInfo()`（只读 ServerName/ViewOnly/FullScreen/Shared，**不**应用参数到全局）。
- 编辑参数 = `loadViewerParameters(卡)` → `OptionsDialog::showDialog()` → `saveViewerParameters(卡)`。
- 历史记录逻辑整体从 ServerDialog 搬来（`tigervnc.history` / Windows 注册表）。
- 密码：`passwordPathFor()` 把 `.tigervnc` 换成 `.passwd`；`writePasswordFile`（`rfb::obfuscate`，fchmod 0600）；`PasswordDialog`（Fl_Secret_Input）；重命名/删除卡片同步处理 sidecar。

---

## 4. 架构与数据流

```
启动: vncviewer [参数] [地址]
  │
  ├─ 命令行带地址 ──→ 直接连接（不回主窗口）
  │
  └─ 无地址 ──→ HomeWindow 主窗口（连接列表）
        │ 双击卡片 / 地址栏回车
        ▼
  main(): 解析 sidecar 密码 → launchOfficialViewer()
        │         ├─ 找到官方 app → fork/exec 官方 vncviewer
        │         │     （转发用户参数 + -PasswordFile=<sidecar> + 目标）
        │         │     官方退出后 fromDialog → 回到主窗口循环
        │         └─ 找不到/被禁用 → 内置引擎：
        │               passwordFile.setParam(sidecar) → mainloop()
        ▼
  密码优先级（CConn::getUserPasswd）：VNC_USERNAME+VNC_PASSWORD env > 会话内已存
  > PasswordFile（!user 时，即 VNCAuth）> AuthDialog 弹窗
```

用户配置目录（官方/内置引擎共用）：

```
~/.config/tigervnc/
├── default.tigervnc        # 默认参数（内置引擎地址栏连接时写）
├── tigervnc.history        # 地址栏历史（ServerDialog 时代的格式）
└── connections/            # 我们的连接卡片
    ├── <名称>.tigervnc      # 标准配置文件（ServerName + 参数）
    └── <名称>.passwd        # 可选：vncpasswd 格式混淆密码（0600）
```

---

## 5. 关键外部状态

- **引擎依赖**：`/Applications/TigerVNC.app`（官方 1.16.2）必须保留，套壳靠它；误删时连接器会提示并回退内置引擎。
- **测试服务器**：`100.108.24.77:7902`（Tailscale 网段）。RFB 3.8，安全类型 VeNCrypt→TLSVnc（匿名 TLS + VNC 密码）。会话分辨率由服务端持久保存，且随客户端窗口尺寸变化（RemoteResize 默认开，窗口受 macOS 屏幕可用区域限制）。**曾判定的"分辨率问题"实为：TigerVNC 无缩放功能 + 屏幕限制，与官方版行为完全一致**。
- 用户配置里留有 3 个示例卡片（办公电脑/home-server/test-minimal），可删。

---

## 6. 测试与调试工具（`handoff/`）

| 文件 | 用途 |
|---|---|
| `pwtest_server.py` | 极简 RFB 3.8 服务器（固定密码 `testpass`，127.0.0.1:15900，全黑 raw 帧）。**需 `pip install pycryptodome`** |
| `windowbounds.c` | 打印指定 pid 的最大前台窗口 bounds（≥640x500，排除 560x512 主窗口） |
| `wbdump.c` | 列出指定 pid 全部窗口（layer/onscreen/bounds）——排查对话框用 |
| `obftest.cpp` | 用 `rfb::obfuscate/deobfuscate` 打印/回环验证密码文件字节 |
| `mktest.cpp` | 验证 `core::mkdir_p` 对已存在目录返回 -1/EEXIST 的行为 |

编译：

```bash
clang -O2 -framework CoreGraphics -framework CoreFoundation handoff/windowbounds.c -o /tmp/wb
clang -O2 -framework CoreGraphics -framework CoreFoundation handoff/wbdump.c -o /tmp/wbdump
clang++ -std=gnu++11 -I common handoff/obftest.cpp common/rfb/obfuscate.cxx common/rfb/d3des.c -o /tmp/obftest
clang++ -std=gnu++11 -I common -I build handoff/mktest.cpp common/core/xdgdirs.cxx -o /tmp/mktest
```

端到端密码测试流程（已跑通）：

```bash
# 1. 起测试服务器（日志看 AUTH OK / AUTH FAILED）
python3 handoff/pwtest_server.py > /tmp/pw.log 2>&1 &

# 2. 造卡片 + sidecar（用 pwtest_server 里的 obfuscate）
python3 - <<'EOF'
import sys; sys.path.insert(0, "handoff")
from pwtest_server import obfuscate
open("/Users/<user>/.config/tigervnc/connections/pwtest.tigervnc","w").write(
  "TigerVNC Configuration file Version 1.0\n\nServerName=127.0.0.1::15900\n")
open("/Users/<user>/.config/tigervnc/connections/pwtest.passwd","wb").write(obfuscate(b"testpass"))
EOF

# 3a. 内置引擎测试
TIGERVNC_BUILTIN_VIEWER=1 ./build/vncviewer/vncviewer \
  ~/.config/tigervnc/connections/pwtest.tigervnc -AlertOnFatalError=0

# 3b. 官方引擎测试（去掉环境变量，确认子进程被拉起且连上）
./build/vncviewer/vncviewer ~/.config/tigervnc/connections/pwtest.tigervnc
```

---

## 7. 已知坑（按踩坑成本排序）

1. **d3des 的位序惯例**（查 DES 问题时极易踩）：`d3des(key, data)` 等价于**标准 DES 把 key 的每个字节做 bit-reversal**（数据字节不动）。
   - 密码文件：`obfuscate(data) == stdDES(rev([23,82,107,6,35,78,88,7]), data)`
   - VNCAuth 响应（CSecurityVncAuth **不**反转密码，直接 deskey）：`stdDES(rev(raw_password_padded_to_8), challenge)`
   - 参考实现：`handoff/pwtest_server.py`（pycryptodome 版，已通过全套端到端验证）
2. **`core::mkdir_p` 对"已存在的目标目录"返回 -1/EEXIST**（中间目录容忍 EEXIST，最后一级不容忍）。项目惯例是调用方检查 `errno != EEXIST`（见 `create_base_dirs`）。`HomeWindow::saveConnection` 曾因此无法保存连接，已修。
3. **`potentiallyLoadConfigurationFile()` 会把 `vncServerName` 从卡片路径改写为文件内 ServerName**。任何依赖"命令行参数是卡片路径"的逻辑（如密码 sidecar 查找、userArgs 里的 server token 排除）都要在这一步**之前**完成。
4. **FLTK 版本锁死 1.3**：上游 CMakeLists（含 master）`FL_MINOR_VERSION != 3` → FATAL。升级 FLTK 1.4 需要先改上游检查并验证 vncviewer 代码兼容性。
5. **macOS GUI 程序 pid 漂移**：偶发 WindowServer 把新启动的 GUI 进程重开（pid+2），bash `$!` 拿到的不是窗口所属进程。用 `ps aux | grep <binary path>` 或 `pgrep -x vncviewer` 找真实 pid，再喂给 wbdump。
6. **官方引擎偶发小对话框**（约 410x196，层 25）：首次 spawn 时偶现，疑似断线重连选择框，稍后自动恢复，未查明，良性。
7. **会话尺寸弹回**：`-DesktopSize=WxH` 请求会成功，但若窗口所在屏幕放不下，窗口被 macOS 压回 → 客户端随即把窗口尺寸发回服务器 → 弹回。这不是 bug，是 RemoteResize 设计使然。
8. 内置引擎的 `loadViewerParameters()` 遇到**未知参数会整体报错**——所以密码绝不能写进 `.tigervnc` 文件（sidecar 方案的原因），用户手工编辑卡片文件时也要注意只写 viewer 认识的键。

---

## 8. 未做事项 / 后续方向

- **窗口缩放（scale-to-fit，价值最高）**：TigerVNC（任何版本）都没有 RealVNC 式"远程桌面缩放适配窗口"。用户多次反馈的"分辨率问题"根源在此。实现位置：`Surface_OSX::draw()`（CGImage blit 加缩放系数）、`Viewport`（鼠标坐标换算）、`DesktopWindow`（缩放状态 + 关闭 RemoteResize 联动）。工作量中等。
- **翻译**：新增 UI 字符串均用 `_()` 包裹，但 `.po` 文件未更新（未翻译时回退英文）。
- **跨平台**：套壳与密码代码用 `#if defined(__APPLE__)` / Windows 注册表分支隔离，理论上 Win/Linux 可编译，但**未验证**（只在 macOS 实测）。
- **上游同步**：我们改了 `vncviewer.cxx` 的 main() 流程，同步上游 master 时重点看 `mainloop()`/`ServerDialog::run` 相关冲突；`CConn::initDone` 里加了一行日志。
- 卡片"编辑参数"用的是全局参数加载→Options→写回，若未来支持一次开多个连接需改为按连接隔离参数。
