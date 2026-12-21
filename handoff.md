# LightRoot 换机交接 · 2026-12-21 20:00（上海时间）

**当前停在 SDK 导出和软件包缓存的集成中间，源码还不能直接构建。** 换机后第一件事是确认工作区带齐了，再补 `src/builder/native/cache.cpp` 和 `buildNative()` 的实现。不要把已有的 `build/lightroot` 能运行当成当前源码已通过验证。

## 换机时要带什么

- 暂停时分支是 `feat/sdk_issue`，HEAD 为 `ed8f9422ca17`。本次工作没有提交。仅切换分支、拉取 HEAD 或传一份普通 `git diff` 都会漏掉新增文件。请带上整个未提交工作区，包含未跟踪文件。两台机器可用 `git status -sb -uall` 对照。
- 特别核对 `config/imx6ull/`、`packages/` 下的新配方、补丁、字体许可和示例源码、`toolchains/arm-gnu/`、`tools/imx6ull/`、`src/builder/native/{install,sdk}.{cpp,hpp}`、`src/rootfs/import.cpp`、`tests/cache.py` 和本文。已跟踪的 C++、Python、CMake、CI 与文档改动也都要带上。
- 不要跨机器复用 `build/`。`out/` 不属于源码，可以不带。想省下载时间可带 `out/.lightroot-cache/` 中以 SHA-256 命名的下载文件。它们不是已编译的软件包缓存。旧 `out/qt-examples/{host,staging}` 是在 Qt 构建中途保存的实验快照，缺后续 ALSA 等开发文件，不能当正式 SDK。
- 根文件系统构建不依赖另一个仓库。运行 QEMU 和外部示例验收时，默认假设 `lightroot` 与 `imx-forge` 相邻。若新机器没有编好的内核，需另带 `../imx-forge/out/linux/arch/arm/boot/zImage` 和同目录下的 `dts/nxp/imx/imx6ul-14x14-evk.dtb`，或给 `boot.py` 传 `--kernel`、`--dtb`。旧机器用的是 Linux 7.2.9、QEMU 11.1.4、启用 libarchive 的 e2fsprogs 1.47.4。

## 已经跑通的基础版本

以下结果来自开始本轮 SDK 改造**之前**。这些功能的代码也在当前未提交工作区中。

| 配置 | 上次实际结果 |
| --- | --- |
| `config/imx6ull/arm.toml` | 原生 ARM32 hard-float，BusyBox、ALSA、eudev、SDMA 固件，归档 26.99 MiB，739 项。SHA-256 `8dca2fa61c3bd275d0032814cd7f3b01adc8e598672890a219fcc68e647a1bc1` |
| `config/imx6ull/qt.toml` | 独立配置，Qt Base 6.9.1 Core、Gui、Widgets、LinuxFB、evdev、Noto Sans CJK SC 和 C.UTF-8，归档 65.13 MiB，819 项。SHA-256 `20fe3356bd338086121f363e17952ab5251515283061b7bafb94675ed3451a58` |

这两个摘要用于识别原产物，不要求换机重建后逐字节相同。上次 18 个 CTest 项通过，Qt 归档有 67 项静态检查，56 个 ARM ELF 的动态依赖均能解析。QEMU 基础检查 21 项通过，`qt-button --probe` 在 480×272 模拟 LCD 上显示中文，程序内触发按钮后计数和背景变化，QMP 截图验证通过。不是触屏实测。使用 NFS、WM8960 实际录放、SDMA 驱动加载和物理触摸仍需开发板验证。

非 Qt 配置不依赖 Qt。暂不扩展 Qt Quick、Multimedia、RK 或其他板卡。用户希望用真实包和应用决定抽象，避免为假想需求提前设计。

## 这轮已经写了什么

1. `src/builder/native/sdk.{hpp,cpp}` 提供 `exportSdk(profile, work, output, record)`，从 `work/sdk/<工具链解包目录>`、`work/host`、`work/staging` 导出 `sdk/` 和可选的 `sdk.tar.gz`。入口是 `sdk/cmake/lightroot-toolchain.cmake`，另有 `environment-setup`、`sdk.json`。以 CMake 为主，不承诺 qmake。`src/builder/assembly.cpp` 已接入导出调用。
2. `src/rootfs/import.cpp`、`src/rootfs/assembly.{hpp,cpp}` 和 `tests/assembly.py` 增加了以原 `rootfs.tar` 为底层、叠加应用安装目录的能力。只接受本项目格式的普通 tar，普通文件内容暂存在私有目录，设备和链接只记录元数据。`src/builder/assembly_profile.cpp` 和 `assembly.cpp` 已接入 `base_archive`。尚未跑本轮 C++ 集成测试。
3. `tools/validate/` 的共享字段和 Python 校验已更新，独立 30 个 unittest 通过。`[native]` 新增 `package_cache`、`export_sdk`、`sdk_archive`，`[assemble]` 新增 `base_archive`。两份 i.MX6ULL 配置已启用 `package_cache = true`。`src/cli/command_line.hpp` 刚加入 `--output DIR` 和 `--sdk`，默认仍拒绝覆盖已有输出目录。`src/base/checksum/sha256.*` 增加内存摘要函数 `sha256Bytes`。这些最新修改尚未编译。
4. `tools/imx6ull/test-sdk.py` 负责隔离原路径、搬迁解压、用外部 SDK 编译应用、检查 ARM 架构和增量构建，可额外导出应用层。`tests/cache.py` 已有 5 组离线测试并注册到 CTest。脚本最后一处调整没有复验。
5. SDK 导出代码用之前的快照做过独立试验：归档解压到含空格的新路径后，按钮示例交叉编译成功，`pkg-config` 查到 Qt 6.9.1，ARM QtCore 程序运行成功。另一轮临时 SDK 实验通过了四个应用的编译和 QSS 增量检查。**均不是用本轮 LightRoot 正式生成的完整 SDK 做的验收。**

## 接手后优先修复

### 1. 恢复可构建状态

- `src/builder/CMakeLists.txt` 已列入 `native/cache.cpp`，但这个文件还不存在。`src/builder/native/package_builder.hpp` 已把 `buildNative()` 改成返回 `BuildResults`，对应 `.cpp` 仍是 `void`。`BuildContext` 已增加 `dependencies`，但实现仍然让 `LIGHTROOT_DEPS` 指向全部包。`assembly.cpp` 已按包名读取 `cache_key` 和 `cache_hit`，要与实现一起核对。
- 先读 `tests/cache.py` 确认预期行为。缓存关闭时保持原有构建路径，返回空结果。开启时每个包返回 64 位十六进制键和是否命中。`work/packages/<包名>` 是现有运行层位置，`preserve_existing` 的组装逻辑依赖这个路径。不要缓存合并后的 rootfs，BusyBox 的同名命令保留策略应每轮重新执行。
- 已有 `src/builder/native/install.cpp` 中的 `copyInstallation` 会过滤 `.la` 并检查路径冲突，`selectRuntime` 按模式选取运行文件。Qt 的完整开发树必须在运行文件筛选和 strip 前保存。只缓存运行库会让重新编译应用时缺少头文件与 CMake 包信息。

### 2. 完成安装结果缓存和依赖隔离

- 计划使用 `<native.cache>/packages-v1/<key>/{host,staging,runtime}`，按包角色保存必要的独立目录。下载缓存与安装缓存分开。先在同一文件系统的私有临时目录生成完整条目，成功后原子发布，处理并发构建同一个键。命中时检查完整文件集合、类型、权限、文件摘要和链接目标。损坏或多出文件时重新构建并修复，不能沿被替换的链接读写外部文件。不要用可写硬链接把工作区和缓存绑在一起。
- 键至少包含配方内容、源码摘要或本地树的相对路径/文件内容/权限、补丁及顺序、板级配置、工具链配方和归档、目标架构与编译参数、构建规则版本、重要开发工具及 Host ABI、直接依赖的键。依赖键逐层传递。不要把随机工作目录、最终输出路径或所有无关包混入键。
- 额外输入不能漏掉：`packages/eudev/package.toml` 的 `{recipe}/S10udevd`、`packages/noto-cjk/package.toml` 的 `{recipe}/OFL.txt`。离线测试还要求修改直接引用的脚本或数据会重编，未引用的相邻文件变化不应使缓存失效。对无法可靠追踪的动态外部输入，应有明确限制或拒绝缓存。
- 计划在 `work/views/<包名>/` 下按已声明依赖的传递闭包准备私有 Host、Staging 和 `LIGHTROOT_DEPS`，命中和未命中行为要一致。保留合并后的 `work/host` 和 `work/staging` 供所有包结束后导出 SDK。这里只是隔离自动发现依赖，不是对不可信配方的沙箱。
- `packages/qt-button/package.toml` 已显式设置 `QT_HOST_PATH_CMAKE_DIR`。Qt 自动生成的 `Qt6Dependencies.cmake`、`qt.toolchain.cmake`、qmake 包装器等可能含旧前缀，恢复缓存后要验证。`libudev.so` 的相对链接还需要 Staging 下的 `lib/`，不能只保留 `usr/`。

### 3. 验证与交付

从仓库根目录使用普通用户，按 `config/imx6ull/README.md` 安装依赖。旧机器缺系统 spdlog，曾在 `out/deps/prefix` 单独构建，新机器建议安装 `libspdlog-dev`。本机旧 CMake 缓存里的绝对路径不可复用。需要 Ninja、GNU tar、gzip、`qemu-arm-static`，隔离验收还需要 `bwrap`。下列是**接下来要跑的命令**，不是本轮已通过的结果：

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure -j2
python3 -B tools/validate --strict-order --check-files config/imx6ull packages toolchains
build/lightroot --output out/arm-cold config/imx6ull/arm.toml
build/lightroot --output out/arm-warm config/imx6ull/arm.toml
build/lightroot --sdk --output out/qt-sdk config/imx6ull/qt.toml
build/lightroot --sdk --output out/qt-sdk-warm config/imx6ull/qt.toml
python3 tools/imx6ull/test-sdk.py out/qt-sdk-warm/sdk.tar.gz --examples ../imx-forge/examples --install-dir out/sdk-apps
python3 tools/imx6ull/boot.py out/qt-sdk-warm/rootfs.tar --qt --screenshots out/boot/sdk-warm
```

各次输出使用未占用的目录。比较两次 `build.json` 的命中记录，以及两套 rootfs 的实际内容。重点验证更改应用时复用缓存的 Host Qt 与 ARM 开发库，不能只测所有包都命中。SDK 迁移测试需隐藏旧工作区及系统 Qt，避免误用本机桌面库。真实 Qt 配置上一次从有源码缓存到完成约 17 分钟，仅供估计。

应用层更新可用以下配置做集成验证，路径按实际运行结果调整。先核实 `test-sdk.py` 生成了对应文件，再运行 `build/lightroot <配置路径>`。检查只替换预期文件，原归档未改变，原有目录属主、权限、链接和设备元数据保留。对新归档再执行 `boot.py --qt`。

```toml
[target]
architecture = "arm"

[assemble]
output = "out/qt-app-update"
export_directory = true
base_archive = "out/qt-sdk-warm/rootfs.tar"
layers = ["out/sdk-apps"]
programs = ["/usr/bin/qt-button"]
```

最后补 `README.md`、`config/imx6ull/README.md` 的 SDK、缓存失效、应用更新和新命令说明，检查 diff 与所有新增文件，运行格式和 Doxygen 检查。没有收到提交或推送要求。

## 前期实验可复用的判断

应用内部增量构建交给独立工程的 CMake/Ninja。临时迁移实验中，修改 Qt 按钮 QSS 的三次中位数为 0.334 秒，修改 imx-forge 光照计曲线为 4.61 秒，只重编对应对象并链接。只替换新按钮程序的临时系统也通过 QEMU。LightRoot 自己需要复用的是软件包安装结果，不要把 SDK 的可迁移性建立在保留旧的 CMake 构建目录上。

原 `button_click` 使用固定坐标，光照计、水平仪按 1024×600 设计，默认 480×272 模拟面板会裁切。此前在临时设备树副本上将 `/panel` 的 `compatible` 改成 `innolux,zj070na-01p` 才完整显示三个应用。光照计少量 Emoji 字形仍缺失。正式 `qt-button --probe` 应继续用默认 480×272。没有修改 imx-forge 仓库。
