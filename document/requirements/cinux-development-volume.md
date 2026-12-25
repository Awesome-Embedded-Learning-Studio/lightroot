# Cinux 开发卷 — 需求单

- 文档版本：v0.1
- 日期：2026-12-24
- 状态：需求草案，由 Cinux 侧提出，供 lightroot 侧评估与实现
- 需求方：Awesome-Embedded-Learning-Studio/Cinux（issue #103「切换使用lightroot来剥离Rootfs打包流程」，issue #97「逐步剥离一下rootfs到一个专门的仓库」）
- 对照基线：lightroot `8eaf5d7`，Buildroot 2026.08.1，Cinux `cf2f091`
- 产品类型：命令行工具的能力需求

> 本文每条现状都给出处，行号以对照基线为准。验收一律使用 Cinux 仓库已有的脚本和命令，没有新写测试。标「未验证」的地方是写文档时没有查实的，不要当成事实使用。

## 背景与目标

Cinux 现在用 Buildroot 2026.08.1 为 x86_64 和 armv7 两种架构制作开发卷。两份 defconfig 只让 Buildroot 做四件事：下载 Bootlin 的外部 glibc 工具链，交叉编译并安装 BusyBox，铺最小骨架并创建 `cinux` 用户，把 target 打成 tar。之后 Cinux 自己的 `build.py` 用 `mkfs.ext2 -d` 把 tar 封成 ext2，`prepare.py` 再把宿主的工具链、Python、CMake 和仓库源码叠成开发层。

Cinux 准备淘汰 `user/rootfs/buildroot`，把烤卷这件事交给 lightroot。2026-12-24 的只读评估结果是：x86_64 上 lightroot 的能力足够平替，armv7 还缺配方和钩子。差距全部在配方、配置和钩子脚本的层面，不需要改 lightroot 的 C++。

**目标：lightroot 为 Cinux 的 x86_64 和 armv7 产出开发卷，内容与加固不低于 Buildroot 现在的产出，并且 Cinux 的钩子不再依赖 Cinux 的目录布局。**

## 范围与优先级

「必须」是 Cinux 删除 Buildroot 目录的前置条件。「建议」不阻塞替换，影响的是可复现性和可维护性。「不做」列出来是为了防止范围扩大。

| 需求 | 级别 | 一句话说明 |
|---|---|---|
| BusyBox 1.38.0 补齐 Buildroot 的 12 个补丁 | 必须 | 现在 Cinux 的卷一个补丁都不打 |
| BusyBox 加上 `_FORTIFY_SOURCE` | 必须 | 这是两边唯一剩下的加固差异 |
| Bootlin armv7-eabihf 工具链配方 | 必须 | armv7 卷唯一缺的工具链 |
| BusyBox 在 armv7 上的链接地址与 CPU 参数 | 必须 | Cinux 的加载器拒绝默认链接地址 |
| Cinux 的 armv7 配置与 overlay 钩子 | 必须 | 现在的钩子只认 x86_64 |
| overlay 钩子把生成器的位置当作输入 | 必须 | 现在写死了 Cinux 的旧路径 |
| spdlog 只下载，不执行上游的 CMakeLists | 建议 | 提交说明与实际行为不一致 |
| 头文件下载失败时重试，并支持离线 | 建议 | `raw.githubusercontent.com` 回过 503 |

Cinux 不需要的能力：Image Inspector、运行验证、MBR 整卡镜像（Cinux 的 `scripts/create/assemble_image.py` 自己组装）、委托 Buildroot 生成 defconfig、面向 Debian 和 Ubuntu 的 apt 后端。

## 已核实、不需要改动的部分

写在这里是为了避免重复调查。

| 部分 | 依据 |
|---|---|
| ext2 镜像 | `src/image/ext2.cpp:96-118` 调 `mkfs.ext2 -q -F -N … -b … -O … -d …`，再跑 `e2fsck -fn`，与 Cinux `build.py:139-140` 是同一个命令。实测 lightroot 卷的超级块逐项等于 `mkfs.ext2 -b 1024 -O none -N 65536` 的参考镜像，fsck 五遍零错误 |
| 设备节点 | `config/cinux/x86_64.toml:54-105` 展开后 203 个，与 Buildroot `system/device_table_dev.txt` 展开后的 203 个名称、类型、主次号、权限逐项相同。Cinux 内核启动时把自己的 devfs 挂到 `/dev`（`kernel/fs/file_world.cpp:42-45`），卷里的节点不参与运行 |
| 用户与权限 | `config/cinux/skeleton` 的 passwd、shadow 与 Buildroot `mkusers` 的输出逐字相同。`/bin/busybox` 的 4755 由 `permissions` 给出，卷里实测 04755 |
| BusyBox 配置 | Buildroot 强制的三项（NOMMU 关、PAM 关、INIT 开）都不改 Cinux `busybox.config` 的取值，lightroot 原样使用同一份文件 |
| LFS 宏 | 两边都由 BusyBox 按 `CONFIG_LFS=y` 自己加 |
| 栈保护与 RELRO | Bootlin x86-64 SDK 的 gcc 14.3.0 默认开启 `-fstack-protector-strong`，默认链接带 GNU_RELRO 和 BIND_NOW（2026-12-24 实测）。armv7 的 SDK 没有单独验 |
| 工具链运行库 | 两个 Bootlin SDK 的 sysroot 里，libc、libgcc_s、libm、libnss_files、ld-linux 在 `lib/`，libstdc++ 在 `usr/lib/`，`runtime.files` 的单层通配都能匹配到 |
| 骨架里多出来的文件 | rcS、rcK、fstab、udhcpc 与 zcip 脚本、以 S 开头的 init 脚本、os-release、完整的 services 和 protocols，在 Cinux 的测试、脚本、内核里都是零引用 |
| 校验 | lightroot 有 ELF、必需文件和断链检查，输出 `verify.json` 与 `build.json`，Buildroot 这边没有对应物 |

## 需求：BusyBox 1.38.0 补齐 Buildroot 的补丁

级别：必须。

**现状。** Buildroot 2026.08.1 给 BusyBox 1.38.0 自动应用 12 个补丁（`package/busybox/*.patch`，由 `support/scripts/apply-patches.sh` 扫目录）。lightroot 的 `packages/busybox/package.toml` 没有 `patches` 字段，而 lightroot 只按配方里列出的补丁逐个应用（`src/builder/native/recipe.cpp:178-185`、`package_builder.cpp:219-223`），不扫目录，所以 Cinux 的卷里 BusyBox 一个补丁都没有。`packages/busybox/1.37.0/` 下的 14 个补丁只被 `imx6ull.toml` 引用。

**需要。** Cinux 使用的 BusyBox 1.38.0 配方带上 Buildroot 2026.08.1 的全部 12 个补丁。其中 11 个在 `packages/busybox/1.37.0/` 已有内容相同的副本（sha256 相同，编号不同），缺 netstat 那一个。

| Buildroot 2026.08.1 的补丁 | `packages/busybox/1.37.0/` 里内容相同的文件 |
|---|---|
| `0001-networking-libiproute-use-linux-if_packet.h-instead-.patch` | `0001-…`（同名） |
| `0002-Makefile.flags-strip-non-l-arguments-returned-by-pkg.patch` | `0002-…`（同名） |
| `0003-libbb-sockaddr2str-ensure-only-printable-characters-.patch` | `0003-…`（同名） |
| `0004-nslookup-sanitize-all-printed-strings-with-printable.patch` | `0004-…`（同名） |
| `0005-seedrng-fix-getrandom-detection-for-non-glibc-libc.patch` | `0005-…`（同名） |
| `0006-tc-Fix-compilation-with-Linux-v6.8-rc1.patch` | `0007-…` |
| `0007-awk.c-fix-CVE-2023-42366-bug-15874.patch` | `0008-…` |
| `0008-hwclock-Check-for-SYS_settimeofday-before-calling-sy.patch` | `0009-…` |
| `0009-syslogd-fix-wrong-OPT_locallog-flag-detection.patch` | `0011-…` |
| `0010-testsuite-tar-tests-fix-test-after-cve-2025-46394.patch` | `0013-…` |
| `0011-wget-dont-allow-control-characters-or-spaces-in-the-URL.patch` | `0014-…` |
| `0012-netstat-sanitize-argv0-for-p-CVE-2024-58251.patch` | 没有 |

**产物。** 一份带 `patches` 列表的 BusyBox 1.38.0 配方，补丁文件在仓库里有一份固定的来源。补丁放进通用的 `package.toml`，还是像 `imx6ull.toml` 那样为 Cinux 单独放一份，由 lightroot 侧决定，见「待确认」。

**验收。**
- 正向：12 个补丁都能干净地打到 busybox-1.38.0 上，构建日志里能看到逐个应用。lightroot 的 `ctest` 全部通过。Cinux 侧用 `config/cinux/x86_64.toml` 烤出卷，`/bin/busybox` 存在且是静态的。
- 反向：从列表里去掉一个补丁，或者换成一个上下文对不上的补丁，构建必须失败，不能静默跳过。

**不能宣称的范围。** 补丁齐全不等于安全性与 Buildroot 等同。Buildroot 会随版本更新补丁集，本需求只对齐 2026.08.1 这一份。

**未验证。** `1.37.0/` 下那 11 个副本能否直接套到 1.38.0 上没有试过。Buildroot 的 12 个本来就是给 1.38.0 的。

## 需求：BusyBox 加上 `_FORTIFY_SOURCE`

级别：必须。

**现状。** Buildroot 默认给目标包加 `-D_FORTIFY_SOURCE=1`（`Config.in:958`，glibc 工具链下默认选中）。lightroot 的配方只有 `CONFIG_EXTRA_CFLAGS=-fno-pie`、`CONFIG_EXTRA_LDFLAGS=-no-pie`，环境里的 `CFLAGS` 和 `CXXFLAGS` 是 `-O2` 加工具链自带的参数（`package_builder.cpp:145`），Bootlin 的 gcc 没有预定义 `_FORTIFY_SOURCE`（实测）。栈保护、RELRO 和 BIND_NOW 由 SDK 的默认值提供，与 Buildroot 一致，不用再补。`CONFIG_STATIC=y` 下 `-fno-pie -no-pie` 是多余的，但无害。

**需要。** Cinux 卷里的 BusyBox 以 `-D_FORTIFY_SOURCE=1` 编译。armv7 的卷同样需要。

**验收。**
- 正向：构建命令行里出现 `-D_FORTIFY_SOURCE=1`。静态链接下没有运行时符号可查，以命令行为准。
- 反向：去掉这个宏以后，同一条命令行里不再出现它。

**不能宣称的范围。** 这一个宏到位不代表加固与 Buildroot 完全等同，Buildroot 的加固还随工具链 wrapper 和版本变化。

## 需求：Bootlin armv7-eabihf 工具链配方

级别：必须。

**现状。** lightroot 只有 `toolchains/bootlin/x86_64.toml` 和 `toolchains/arm-gnu/armhf.toml`。Cinux 的 armv7 卷用 Bootlin 的 armv7-eabihf glibc stable 2025.08-1（`configs/cinux_armv7_defconfig:4-6`），和 x86_64 是同一批发布。换成 ARM GNU 工具链会改变 gcc 和 glibc 的版本，Cinux 没有在它们上面验过内核的 syscall 覆盖。

**需要。** 一份与 `toolchains/bootlin/x86_64.toml` 同格式的配方。数据已核实：

| 字段 | 取值 |
|---|---|
| URL | `https://toolchains.bootlin.com/downloads/releases/toolchains/armv7-eabihf/tarballs/armv7-eabihf--glibc--stable-2025.08-1.tar.xz`（2026-12-24 返回 200） |
| 大小 | 83490352 字节 |
| SHA-256 | `97d6fbaf19832002f3d6aa8fd31b2d29c1dc7b0752f4ae8ed35860fd33c1f9b4` |
| 解包目录 | `armv7-eabihf--glibc--stable-2025.08-1` |
| `architecture` | 与校验器认的架构名一致（`validate.cpp:208` 用 `arm`） |
| `cross_prefix` | `bin/arm-buildroot-linux-gnueabihf-` |
| `sysroot` | `arm-buildroot-linux-gnueabihf/sysroot` |
| `runtime.files` | 与 x86_64 配方相同的单层通配即可覆盖 `lib/ld-linux-armhf.so.3`、`libc.so.6`、`libgcc_s.so.1`、`libm.so.6`、`libnss_files.so.2` 和 `usr/lib/libstdc++.so.6` |

**验收。**
- 正向：配方能解析，校验值与大小对得上。lightroot 用它交叉编译 BusyBox 产出 arm 卷，`verify.json` 的 `all_pass` 为真。
- 反向：改动 SHA-256 或大小后，构建必须失败。

**不能宣称的范围。** 配方可用不代表 armv7 卷能启动，启动由下一条需求的验收覆盖。

## 需求：BusyBox 在 armv7 上的链接地址与 CPU 参数

级别：必须。

**现状。** Cinux 的 armv7 加载器只把用户映像映射到 `0x40000000` 到 `0x80000000` 之间（`kernel/arch/armv7/space_layout.hpp:31,46,50`），链接器拒绝越过用户区顶部的段（`loader/loader.cpp:51-60`）。Buildroot 那边靠 `BR2_TARGET_LDFLAGS="-Wl,-Ttext-segment=0x40010000"`（`cinux_armv7_defconfig:10`）把 BusyBox 链到窗口底部，CPU 参数由外部工具链的规则注入（`pkg-toolchain-external.mk:195,213,217`），对 cortex-a7 的默认取值是 `-mcpu=cortex-a7 -mfpu=vfpv4-d16 -mfloat-abi=hard`（`arch/Config.in.arm:190-196,642`）。lightroot 的 BusyBox 配方是通用的，没有带这组参数。

**需要。** Cinux armv7 卷里的 BusyBox 以 `-Wl,-Ttext-segment=0x40010000` 链接，CPU 参数与上面列出的 Buildroot 取值相同，`make` 时传 `ARCH=arm`。

**验收。**
- 正向：卷里 `/bin/busybox` 的 ELF 头类型是 EXEC，`readelf -lW` 显示第一个 LOAD 段的虚地址是 `0x40010000`。Cinux 侧 `cmake/qemu/armv7/run.cmake` 的 `arm_selftest` 和 `test_arm` 通过，串口出现 `Cinux up`。
- 反向：去掉链接参数后，BusyBox 落回默认地址，Cinux 的 armv7 启动自检必须失败。

**不能宣称的范围。** 这条只管 BusyBox。Cinux 的 armv7 桌面 `/bin/vesper` 由 Cinux 自己用 ARM GNU Toolchain 交叉编译成静态的，工具链和参数都不变。

## 需求：Cinux 的 armv7 配置与 overlay 钩子

级别：必须。

**现状。** lightroot 只有 `config/cinux/x86_64.toml`。它的 overlay 钩子 `config/cinux/hooks/overlay.py:40` 遇到非 x86_64 直接报错。armv7 的开发层和 x86_64 不同：不带宿主的编译器、Python 和 CMake（那些 x86_64 二进制在 arm 客体里跑不了），只有交叉编译的 `/bin/vesper`、仓库源码、Cinux 的 `overlay/`，以及 `/etc/motd`（99 字节）、`/etc/zh.txt`、`/etc/zh_ascii.txt` 三个种子文件（Cinux `prepare.py:83-120`）。

**需要。** 一份 Cinux armv7 的配置，和一个接受 armv7 的 overlay 钩子。卷的规格沿用 Cinux `build.py:114-145`：

| 项目 | 取值 | 依据 |
|---|---|---|
| 卷大小 | 2047 MiB，即 2 GiB 卡减去 2048 个扇区的分区起点 | `scripts/create/meta/cinux-sdcard-armv7.json`、`build.py:121-134` |
| ext2 | 块 1024，inode 65536，特性 none | `build.py:139-140` |
| 标记扇区 | 偏移 512 写 512 字节 `ff` 到 `00` 递减两遍 | `build.py:141-145`，与现有 `hooks/sector.py` 相同 |
| 必需文件 | `/etc/inittab`、`/etc/init.d/desktop`、`/etc/motd`、`/home/cinux/Cinux/CMakeLists.txt` | `prepare.py:110-119` |
| 静态程序 | `/bin/busybox`、`/sbin/init`、`/bin/sh`、`/bin/su`、`/bin/vesper` | 同上 |
| 架构 | `arm` | `validate.cpp:208` |

MBR 卡的组装仍由 Cinux 的 `scripts/create/assemble_image.py` 完成，lightroot 只需要产出 ext2。

**验收。** 在 Cinux 侧，用 lightroot 产出的卷装卡之后：
- `scripts/checks/check-armv7-init.sh` 通过：串口出现 `usdhc card 4194304 sectors mbr 55AA`、`mmcblk0 p1 at 2048`、`ext2 mounted, motd is 99 bytes` 和 `Cinux up`，`/bin/su` 能以 `cinux` 起 shell。
- `scripts/checks/check-armv7-desk.sh` 通过：gui-trace 会话下 `/bin/vesper` 起桌面。
- `test/test_armv7_gui_keyboard.py` 通过。
- 反向：卷里缺少 `/etc/motd` 或它不是 99 字节时，`arm_selftest` 必须失败。

**不能宣称的范围。** 这些验收基于 QEMU，不能代替开发板上的验证。

## 需求：overlay 钩子把生成器的位置当作输入

级别：必须。

**现状。** `config/cinux/hooks/overlay.py:52` 写死了 `source / "user/rootfs/buildroot/prepare.py"`，第 73 行假定输出在 `<私有构建目录>/buildroot/overlay`。Cinux 准备把 `prepare.py` 和 `overlay/` 搬出 `user/rootfs/buildroot`，新路径还没有定。路径一变，这个钩子就找不到生成器。

**需要。** 生成器的路径和它输出开发层的目录，都成为钩子的输入（例如通过 `hooks.overlay.inputs` 传入），钩子里不再出现 Cinux 的目录名。钩子对生成器的调用方式保持不变：`python3 -IB <生成器> --overlay-only --arch <架构> --build-dir <私有构建目录>`，工作目录是该私有目录。

**验收。**
- 正向：只改 TOML、不改钩子，让钩子指向一个位于新路径的 Cinux 检出，卷照常生成并通过校验。
- 反向：输入的生成器路径不存在时，钩子给出指明该路径的报错，并停止构建。

**不能宣称的范围。** 钩子由谁持有不影响本需求。Cinux 自己持有一份钩子也能满足，那样 lightroot 侧只需保证钩子机制本身的 `inputs` 行为不变。

## 建议：spdlog 只下载，不执行上游的 CMakeLists

级别：建议。

**现状。** 提交 `8eaf5d7`（PR #4）的说明写「The upstream CMakeLists is never executed」。实际 CPM 的 `DOWNLOAD_ONLY` 默认为 `NO`（`cmake/config/cpm/CPM.cmake:701-704`），于是走了 `add_subdirectory`（`CPM.cmake:1178-1195`）。spdlog 的库没有被编译，也没有被链接，但它的 CMakeLists 在配置阶段确实执行了。

**建议。** 在 `cmake/config/third_party/spdlog.cmake` 的 `CPMAddPackage` 里加上 `DOWNLOAD_ONLY YES`。

**验收。** 配置后 `build.ninja` 里没有 `_deps/spdlog-build` 的规则，`ctest` 全部通过。2026-12-24 在仓库外的副本上试过：规则数变成 0，20 项测试通过。

## 建议：头文件下载失败时重试，并支持离线

级别：建议。

**现状。** nlohmann json 和 toml++ 的单头文件从 `raw.githubusercontent.com` 下载（`cmake/base/header_dependency.cmake`），只有一次尝试。2026-12-24 配置时遇到一次 503，重试后成功。Cinux 的 CI 和开发机上，一次失败的下载会让整条车道中断。关闭 `LIGHTROOT_FETCH_DEPS` 并指定头文件目录的离线路径在代码里存在，但没有测试覆盖。

**建议。** 下载失败时重试若干次，或者把来源换成 github.com 的发布归档地址。给离线路径补一条 ctest。

**验收。** 断网且指定了本地头文件目录时配置成功。不指定目录且断网时，报错里说明是哪一个依赖、怎么指定本地目录。

## Cinux 侧怎么验收

x86_64 的卷在 Cinux 仓库里用现有的原生验收检查，下面这些脚本都支持 `--volume` 指定卷：

| 脚本 | 检查什么 |
|---|---|
| `test/test_native_build.py` | 以 `cinux` 登录、宿主工具链可用、机内从空目录配置并构建、增量重编、产物启动、GCC hello |
| `test/test_native_gui.py` | GUI 会话自动起桌面，GUI 里配置并构建 |
| `test/test_persistence.py`（两轮） | 卷副本每一步 `e2fsck -fn` 干净，`sync`、`poweroff` 后内容保留 |
| `test/test_gui_tab.py` | 终端的 Tab 补全 |
| `test/test_abilities_clock_library.py`、`test/test_abilities_signal.py` | 时钟库、信号 |

`test/test_abilities_*.py` 里另外八个脚本不接卷参数，各自使用别的夹具，换卷之后要逐个看它们的夹具从哪来。

armv7 的卷用「Cinux 的 armv7 配置与 overlay 钩子」一节列出的三个脚本。

到 2026-12-24 为止，lightroot 的卷在这份清单上只验过冒烟启动（登录、gcc、cmake、ninja、python、`poweroff`）和一次手动 `run`。上面这些脚本一次都没有在 lightroot 的卷上跑过。

汇报时按三层分开写：代码已实现、构建通过、客体运行已验证。

## 依赖顺序

1. **overlay 钩子把生成器的位置当作输入。** 先做这条，Cinux 才能把 `prepare.py` 和 `overlay/` 搬出旧目录。
2. **BusyBox 的补丁与 `_FORTIFY_SOURCE`。** 与上一条互不依赖。做完之后 x86_64 的原生验收才有意义，否则验的不是最终形态的卷。
3. **armv7 工具链配方，然后是 BusyBox 的 armv7 参数，最后是 armv7 配置与钩子。** 三条依次依赖。
4. Cinux 在两种架构上跑各自的验收，通过之后才删除 `user/rootfs/buildroot`。Cinux 侧还有一批引用要跟着改：`cmake/arch/` 下的两个架构文件、`cmake/qemu/`、`scripts/checks/`、CI 的缓存键，以及读 `build/buildroot/output/target/usr/lib` 的 `test/test_abilities_mount_pty.py`。

## 待确认

- 加固参数和 armv7 链接参数怎么进入配方。写进各自的 BusyBox 配方最直接。另一种做法是让配置给所有目标包附加 CFLAGS 和 LDFLAGS，这与 Buildroot 的 `BR2_TARGET_LDFLAGS` 同类，x86_64 的 fortify 和 armv7 的链接地址可以用同一个入口。
- Cinux 的 BusyBox 配方放在哪里：通用的 `package.toml`，还是像 `imx6ull.toml` 那样单独一份。
- overlay 钩子由谁持有：留在 lightroot 的 `config/cinux/` 并改成读输入，或者由 Cinux 自己持有。Cinux 侧倾向后者，因为生成器懂的是 Cinux 的目录结构。
- armv7 的 Bootlin SDK 是否也有与 x86_64 相同的默认栈保护和 RELRO，没有单独验。
