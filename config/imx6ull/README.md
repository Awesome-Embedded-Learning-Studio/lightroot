# i.MX6ULL 原生 rootfs

[arm.toml](arm.toml) 面向 Cortex-A7、NEON VFPv4、ARM hard-float 和 glibc。输入以 imx-forge 的 `imx6ull_aes_defconfig` 为参考，不合并 Qt6 配置。构建过程不读取另一个仓库的源码或构建结果。内核、设备树、U-Boot 和整张 SD 卡镜像仍由 imx-forge 负责。

## 构建

使用普通用户，在 x86_64 Linux 上的本地文件系统中操作。源码包会运行各自的构建脚本，只构建可信的配方。构建路径不要有空格，部分上游 Makefile 和 Autotools 会把路径当成多个参数。Ubuntu 24.04 的依赖可用以下命令准备：

```bash
sudo apt-get install build-essential cmake libspdlog-dev libarchive-dev libelf-dev \
    libcurl4-openssl-dev libssl-dev pkg-config ca-certificates autoconf automake \
    libtool gettext gawk bison flex bc file patch texinfo python3
```

在 LightRoot 仓库根目录执行：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
python3 tools/validate --check-files --strict-order config/imx6ull/arm.toml
build/lightroot config/imx6ull/arm.toml
```

校验工具需要 Python 3.11 或更高版本。`native.jobs` 控制单个包的 Make 或 Ninja 并行度。第一次运行按配方下载源码和 [Arm GNU 15.2.rel1](../../toolchains/arm-gnu/armhf.toml)，按字节数和 SHA-256 校验，在 `out/.lightroot-cache` 缓存。离线时可以在 `native.toolchain` 或使用外部源码的 `[[native.packages]]` 内设置 `archive` 指向本地输入文件。路径从执行命令的目录解析，补丁和 `source.local` 路径相对于各自的配方。

构建成功后发布整个 `out/imx6ull`。程序拒绝覆盖现存输出目录。再次构建时可以用 `build/lightroot --output out/arm-next config/imx6ull/arm.toml` 选择新目录，原目录和配置里的缓存位置不变。

| 输出 | 用法 |
| --- | --- |
| `rootfs.tar` | 交付归档，保留目标 UID、GID 和权限。要恢复目标属主，应使用能读取归档元数据的镜像工具。 |
| `rootfs/` | 用于查看或 NFS 开发。普通用户导出的文件归当前用户所有，不在开发电脑创建设备节点或设置 setuid、setgid。 |
| `build.json` | 包版本、工具链、配置、补丁及产物摘要，含目录导出的元数据差异。 |
| `verify.json` | 归档元数据、必要文件、程序架构、加载器及直接共享库依赖的检查结果。 |

**制作 ext4 时优先使用归档。** imx-forge 的 `mke2fs -d 目录` 会继承开发电脑上的文件属主。如果以 UID 1000 构建，直接从目录制作的镜像里，连 `/etc/shadow` 和 `/bin/busybox` 也归 UID 1000 所有。系统虽然能启动，但不能把这样的镜像用于交付。启用了 libarchive 的 `mke2fs` 可直接读取归档，在全新的镜像路径上执行：

```bash
mke2fs -t ext4 -d out/imx6ull/rootfs.tar -L rootfs -m 0 out/imx6ull/rootfs.ext4 256M
```

这里生成的是单个 ext4 文件系统，不含引导分区。使用 NFS 时还要核对服务端的用户映射和写权限。

可以把目录交给已有的 imx-forge 校验脚本，再用 [QEMU 启动检查](../../tools/imx6ull/README.md)验证归档。以下命令假定两个仓库相邻，且 imx-forge 已有兼容的内核和 DTB：

```bash
bash ../imx-forge/scripts/varified_rootfs_ok.sh --rootfs-dir="$PWD/out/imx6ull/rootfs"
python3 tools/imx6ull/boot.py out/imx6ull/rootfs.tar
```

## Qt Base

[qt.toml](qt.toml) 是另一份完整配置，可以直接构建，不要求先生成非 Qt 系统。它保留上述串口、ALSA 和设备管理功能，在 `out/imx6ull-qt/` 下输出同样的归档、目录和校验报告。需要额外安装 `ninja-build`、`qemu-user-static`（提供 `qemu-arm-static`）和 `gzip`，无需在开发电脑上预装 Qt。模拟整块板时才需要 `qemu-system-arm`。

```bash
python3 tools/validate --check-files --strict-order config/imx6ull/qt.toml
build/lightroot config/imx6ull/qt.toml
python3 tools/imx6ull/boot.py out/imx6ull-qt/rootfs.tar --qt --screenshots out/boot/qt-demo
```

在开发板上，串口登录后执行 `qt-button` 即可全屏运行[示例](../../packages/qt-button/src/)。按钮按下后计数增加，背景在蓝色和橙色之间切换。`Ctrl+C` 退出。需要内核提供 `/dev/fb0` 和 evdev 输入设备。遇到插件加载问题可执行 `QT_DEBUG_PLUGINS=1 qt-button`。默认设置见 [qt.sh](qt/etc/profile.d/qt.sh)。[模拟器检查](../../tools/imx6ull/README.md#验证-qt-在模拟-lcd-上的显示)对比真实帧缓冲画面，但程序内部触发点击，不能代替触摸屏测试。

两份 Qt 配方共用同一份 Qt Base 6.9.1 源码。先用[开发电脑的编译器](../../packages/qt6base/host.toml)生成 `moc`、`uic` 和 `rcc`，再通过 `QT_HOST_PATH` 让 [ARM 构建](../../packages/qt6base/package.toml)使用这批工具。示例在构建过程中使用 Staging 里的 Qt CMake 配置，编译自己的信号槽、界面和资源。默认不导出 SDK。目标系统不安装 qmake 等交叉开发工具，imx-forge 的校验脚本可能提示缺少 qmake，不影响运行。

本配置采用 Qt Widgets 和 LinuxFB 软件绘制，不依赖 GPU、X11 或 Wayland。字体由 Qt 内置的 FreeType 和 HarfBuzz 处理，`QT_QPA_FONTDIR` 指向包含 Noto Sans CJK SC 的目录。`LANG=C.UTF-8` 还需要 glibc 数据，因此用 `qemu-arm-static` 运行 [ARM 工具链的 localedef](../../packages/glibc-locale/src/install.py) 生成目标语言环境。此配置不含 Qt Quick、QML、Multimedia、Network、SQL、XML、Fontconfig 和 tslib。

## 独立编译与更新应用

用一份配置生成相互匹配的根文件系统和 SDK。以下命令在仓库根目录运行，输出路径需要是新的：

```bash
build/lightroot --sdk --output out/qt-release config/imx6ull/qt.toml
```

`--sdk` 等价于在 `[native]` 下设置 `export_sdk = true` 和 `sdk_archive = true`。只设前者就只输出 SDK 目录。两者都需要 `[native.toolchain]`。输出目录内的 `sdk/` 可以直接用，`sdk.tar.gz` 可以复制到另一台兼容的 x86_64 Linux 开发电脑。开发工具依赖系统的 glibc 和 libstdc++，换机前要确认版本兼容。这里的可迁移指换安装路径，不保证跨操作系统、跨 CPU 或在较老发行版上运行。

归档顶层是 `sdk/`。只解压可信归档，保留目录结构。`toolchain/` 放 Arm GNU 编译器及其系统库，`host/` 放运行在开发电脑上的代码生成工具，`staging/` 提供 ARM 头文件、库和 CMake 包。`sdk.json` 记录目标架构、编译参数和软件包来源。优先使用 CMake，不使用 Qt 原来的 qmake 包装脚本。

以下以 `packages/qt-button/src` 为例，也可以换成独立工程。使用解压后的 SDK 只需要 CMake、Ninja 等开发工具，不需要 LightRoot 或开发电脑上安装的 Qt。新位置首次配置请使用新的构建目录，后续改源码时保留 `out/button-build`，只需重复构建和安装两行。

```bash
mkdir -p out/relocated
tar -xzf out/qt-release/sdk.tar.gz -C out/relocated
kit="$PWD/out/relocated/sdk"
cmake -S packages/qt-button/src -B out/button-build -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$kit/cmake/lightroot-toolchain.cmake" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build out/button-build --parallel 4
DESTDIR="$PWD/out/sdk-apps" cmake --install out/button-build --strip
```

在 Bash 中使用 `source "$kit/environment-setup"` 可设置 Make、编译器和 pkg-config 所需的环境。建议在独立终端使用，避免交叉编译变量影响开发电脑上的其他构建。Make 或 Autotools 使用的路径不要含空格。更新应用时应使用干净的安装层，避免把已从项目中移除的旧文件再次打入镜像。

回到 LightRoot 仓库，把应用安装目录覆盖在此前生成的归档上。示例配置见 [update-apps.toml](../../tools/imx6ull/update-apps.toml)。

```bash
build/lightroot tools/imx6ull/update-apps.toml
python3 tools/imx6ull/boot.py out/qt-app-update/rootfs.tar --qt
```

`[assemble].base_archive` 接受 LightRoot 生成的未压缩 `rootfs.tar`。程序保留原系统中未被替换的文件及已有目录的元数据，按 `layers` 顺序添加或替换文件，再应用显式权限规则并验证新归档。它不执行原生软件包构建，也不修改原归档。它不会根据新目录中缺少的文件推断删除操作。新程序依赖的库或 Qt 插件如有变化，需要提供这些文件或重建基础系统。普通文件的 ELF 校验不能替代插件和硬件的实际运行检查。

## 软件包缓存

两份板级配置均启用 `[native].package_cache = true`。默认值为关闭，关闭后仍能复用下载。缓存存放在 `native.cache` 下的 `packages-v1/`，分别保存 Host 工具、Staging 开发文件和目标运行文件。未导出 SDK 且各包与工具链运行库都命中时，不解包整套编译器。导出 SDK 时仍需原始工具链。缓存不会保留原 CMake 或 Make 工作目录。

`build.json` 中 `packages[].cache_hit` 和 `cache_key` 记录每次的复用情况，`toolchain.runtime_cache_hit` 记录工具链运行库的命中情况。缓存键包含配方、源码、本地文件权限与内容、补丁、配置、显式 `{recipe}/文件` 输入、工具链、架构、常用系统工具以及依赖的键。改动一个包会使依赖它的包重新构建。更改系统骨架或组装规则只需重新组装。缓存开启时，Host、Staging 和 `LIGHTROOT_DEPS` 只向每个包提供声明过的直接和传递依赖，请在 `depends` 中列出所需的包。

只使用本机可信用户控制的缓存。LightRoot 会核对缓存内的文件集合、类型、权限、摘要和链接，损坏时重建。这不能防范同时篡改文件和清单的攻击。配方不是沙箱，脚本中自行读取的外部路径、网络响应和未追踪的系统依赖无法自动推断。请把输入放进 `source.local` 或作为字面量 `{recipe}/相对路径` 参数传给命令，做不到时关闭安装缓存或使用新的缓存目录。

## 启动与使用

内核应启用 devtmpfs 并自动挂载，控制台为 `ttymxc0,115200`。BusyBox init 执行 `rcS` 后启动 getty。此开发配置允许在该串口上使用 root 空密码登录，**不要用于不受信任的环境**。不自动启动 Telnet 或其他远程登录服务。默认只配置回环接口。用本地存储启动时可执行 `ifup eth0` 获取 DHCP 地址。使用 NFS 根目录时保留内核配置的网络。

eudev 启动时加载规则，硬件数据库已在构建时生成。可以用 `udevadm info --query=path --name=/dev/ttymxc0` 检查串口。ALSA 提供 `aplay`、`arecord`、`amixer`、`alsamixer`、`alsactl`、`alsaucm` 和 `speaker-test`。在 i.MX6ULL AES 板上还需要核实 SDMA 驱动加载固件、WM8960 声卡枚举、实际录放和所用介质的读写权限。QEMU 使用 i.MX6UL EVK 设备树和 ALSA 的 `null` 设备，无法代替这些检查。

## 配方如何分工

- [BusyBox](../../packages/busybox/imx6ull.toml) 使用自定义命令和板级配置，安装时保留已有的独立程序。[系统骨架](skeleton/) 提供 init、串口、网络和用户配置。链接和特殊权限在板级 TOML 里声明。
- `host = true` 的包用开发电脑的编译器，安装到临时工具目录，不进 rootfs。比如 [host-ncurses](../../packages/ncurses/host.toml) 的 `tic` 生成终端数据库，[host-eudev](../../packages/eudev/host.toml) 的 `udevadm` 为目标系统生成硬件数据库。开发电脑和 ARM 两个版本复用同一份下载，分别解包和编译。
- `autotools = true` 提供默认的 configure、make 和安装命令。`configure_args` 追加参数，`prepare` 在补丁之后执行。`build` 和 `install` 可以分别覆盖默认命令。`post_install` 在该包安装完成后执行。各阶段接受单条 argv 或多条 argv，参数不会交给 Shell 重新解析。
- `cmake = true` 使用 Ninja，在独立的 `{builddir}` 里构建 `{srcdir}`，与 `autotools` 互斥。交叉编译时自动生成工具链文件，编译器使用 SDK 自带的 sysroot，查找目标库、头文件和 CMake 包时只查 Staging 和 sysroot。运行的构建工具仍来自开发电脑。`source.local` 指向配方目录下的本地源码子目录，构建前会复制源码并记录文件摘要，不允许包含符号链接或与下载字段混用。
- `staging = true` 的包可以用 `runtime_files` 指定哪些文件或链接进入 rootfs。路径相对于该包的安装根目录，`*` 不跨越 `/`。这些模式替代默认裁剪规则，不影响后续应用编译使用的开发文件。如果所有模式都没有匹配到文件，构建会报错。必需的库和插件仍应在板级 `required` 中逐一声明。
- `staging = true` 让后续包能在 `{staging}` 中找到 ARM 头文件、共享库和 pkg-config 信息。目标层会排除开发文件和文档。`{sysroot}` 指向工具链自身的系统目录，`{destdir}` 是单包的安装目录，`{host}` 是开发工具前缀。`strip = true` 只精简目标层的 ELF，保留开发环境和工具链原件。
- [libblkid](../../packages/util-linux/libs.toml) 和 [libkmod](../../packages/kmod/package.toml) 供 eudev 使用。当前配置没选独立的 util-linux 命令，因此只构建一次 libblkid。模块管理命令由 BusyBox 提供。[SDMA 固件](../../packages/imx-sdma/package.toml) 是经校验的单文件输入，无需解包或交叉编译。

BusyBox 的配置来自 imx-forge，来源见 [busybox.config](busybox.config)。BusyBox 和 ALSA 随配方应用的补丁保留了 [Buildroot 对应提交](https://github.com/buildroot/buildroot/tree/52ee2f5644da5389634b2465f1dc31deb5a4807c/package)中的原始说明。重新分发系统时，请按各软件包、工具链运行库和固件的许可分别处理。
