# Buildroot 默认的 `make` 要做什么

如果你已经用 `defconfig` 配置过 Buildroot，想从源码看懂一次 `make` 会构建什么，可以从顶层 `Makefile` 里空着的那行 `all:` 看起。你往下翻几百行，才会读到同一个目标的另一条规则，`all: world`。

## 不指定目标时，`make` 等什么做完

你不写目标名时，GNU Make 默认选用排在前面的普通目标。Buildroot 就把 [`all:` 放在了这里](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L75-95)。如果你给的输出路径还需要规范化，或者新建文件的权限掩码不合要求，排在前面的会是 `_all`。它会用调整好的环境重新调用 `make`，你没给目标名时，里面的 `make` 仍然选 `all`。

你再看顶层怎么[读入 `.config`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L233-238)。配置里的 [`BR2_HAVE_DOT_CONFIG=y`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Config.in#L5-7) 让 `make` 进入[已配置的分支](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L408-413)，这才有了 [`all: world`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L512-525)。如果你还没配置，`all` 走的是[提示你生成配置的另一条规则](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L966-977)。

你可以把冒号右边的 `world` 理解成 `all` 要等的目标。那 `world` 等谁？它的规则只有一行 [`world: target-post-image`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L604-605)。你再往下找[调用镜像生成后脚本的规则](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L837-846)，就能看出 `target-post-image` 要等 `$(TARGETS_ROOTFS)` 里的镜像目标做完。它还要等 `target-finalize` 整理好目标系统的文件，以及 `staging-finalize` 准备好指向交叉编译用目录的链接。

你要找的软件包名单就藏在 `target-finalize` 的依赖里。[每个选中的根文件系统目标都依赖 `target-finalize`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L724-752)，而 `target-finalize` 的冒号右边写的是 `$(PACKAGES) $(TARGET_DIR) host-finalize`。除了准备好目标目录、整理好开发机上的工具，`make` 还得把 `PACKAGES` 里的包都构建好，才能动手裁剪目标系统的目录。

## 从一份板级配置里查出包名

你可以从 [Buildroot 的发布目录](https://buildroot.org/downloads/) 下载并解压 `buildroot-2026.11.tar.xz`。在 Linux 上按[上游列出的工具清单](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/docs/manual/prerequisite.adoc#L7-44)准备好 GNU Make、GCC 等工具，进入解压出来的源码根目录。下面的命令都在同一个 Bash 里执行。你只需要生成配置并用 [`printvars` 打印 Make 变量的值](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L1085-1106)，不必构建整套系统就能看到包的名单。

```bash
out=$(mktemp -d)
make -s O="$out" qemu_aarch64_virt_defconfig
make -s O="$out" printvars \
  VARS='BR2_ARCH BR2_HAVE_DOT_CONFIG BR2_LINUX_KERNEL BR2_TOOLCHAIN_BUILDROOT BR2_VERSION TARGETS_ROOTFS'
```

你用 `O` 指向临时目录后，[Buildroot 把配置文件也写进了临时目录](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L162-170)。后面的 `make` 要带上同一个 `O`，否则就读不到刚生成的 `.config`。这次 `printvars` 的输出是：

```text
BR2_ARCH="aarch64"
BR2_HAVE_DOT_CONFIG=y
BR2_LINUX_KERNEL=y
BR2_TOOLCHAIN_BUILDROOT=y
BR2_VERSION=2026.11
TARGETS_ROOTFS=rootfs-ext2
```

你在 [QEMU 的 AArch64 virt 板级配置](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/configs/qemu_aarch64_virt_defconfig#L1-17)里找不到 `BR2_ARCH="aarch64"`。板级配置只写了板子要指定的选项。[`%_defconfig` 规则把板级配置交给了配置工具 Kconfig](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L1042-1053)，由它按 `Config.in` 的定义补齐默认值。你在这个版本的[架构选项](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/arch/Config.in#L18-22)里就能找到 `default BR2_aarch64`。

你再用同一个输出目录查 `PACKAGES` 和 `PACKAGES_ALL`。两个变量的值都很长，下面只保留变量名和几个便于比较的包名：

```bash
make -s O="$out" printvars VARS='PACKAGES PACKAGES_ALL' |
  tr '= ' '\n' |
  grep -Ex 'PACKAGES(_ALL)?|toolchain-buildroot|busybox|host-qemu|linux|libpng'
```

```text
PACKAGES
toolchain-buildroot
busybox
host-qemu
linux
PACKAGES_ALL
toolchain-buildroot
busybox
libpng
host-qemu
linux
```

你在 `PACKAGES` 里能同时找到给目标系统用的 `busybox` 和在开发机上运行的 `host-qemu`。所以不能拿包名当镜像里的文件清单。这里的 `toolchain-buildroot` 对应刚才打印的 `BR2_TOOLCHAIN_BUILDROOT=y`，表示你选了让 Buildroot 自己构建交叉编译工具链。如果你要用已有的编译器，可以对照[外部工具链的选择和检查](buildroot-toolchain.md)。

## 既然没选 `libpng`，为什么还有这个目标

你只能在 `PACKAGES_ALL` 里找到 `libpng`。顶层 `Makefile` 会[读入各个包的构建规则](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L536-547)。通用包规则把[已声明的包名记入 `PACKAGES_ALL`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-generic.mk#L458-470)，也会[定义包名到安装步骤的依赖](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-generic.mk#L885-905)。所以即使没选这个包，你也能找到 `libpng: libpng-install` 这样的规则。

你可以对照[包名对应的配置项](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-generic.mk#L1097-1109)和[追加包名的条件](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-generic.mk#L1190-1224)。只有配置项的值为 `y`，通用包规则才把对应的包名加入 `PACKAGES`。`linux` 对应的是 `BR2_LINUX_KERNEL`，而 `libpng` 对应的是 `BR2_PACKAGE_LIBPNG`。镜像规则还会[把制作镜像需要的包加入 `PACKAGES`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/fs/common.mk#L209-216)，所以你只挑出 `.config` 里 `BR2_PACKAGE_` 开头的行就会漏掉一些包。

如果你显式指定 `libpng`，`make` 就从这个包的安装目标往前找依赖，不会为了它去跑 `world`。至于源码改了以后哪些步骤会重做，你可以沿着 [`libpng` 的构建步骤和增量判断](buildroot-packages.md)往下查。

还有个容易忽略的差别。你不写目标名时，记录命令行目标的 `MAKECMDGOALS` 为空，Buildroot 会[检查各包依赖的目标系统软件包是否也在配置中启用](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L559-590)。如果你写了目标名，哪怕写的是 `all`，自动开启检查的条件也不再成立。你仍可显式设置 `BR_FORCE_CHECK_DEPENDENCIES=YES`。检查的范围是 `PACKAGES`，不会替你把命令行指定的包选进配置。

比如你在菜单里选中 `libpng`，它的[配置规则会选中 `zlib`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/libpng/Config.in#L1-4)。如果你只在命令行指定 `libpng` 目标，Make 不会替你修改 `.config` 来选中 `zlib`，但 [`libpng` 的构建规则仍然依赖 `zlib`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/libpng/libpng.mk#L14-16)。如果你想知道 `zlib` 到底由哪个包提供，或者 BusyBox 在什么条件下才会依赖 GNU grep，可以对照 [`zlib` 和 `grep` 的依赖规则](buildroot-providers.md)。

回到刚才打印的 `TARGETS_ROOTFS`，你只看到了 `rootfs-ext2`。可 QEMU 启动时用的文件却叫 `rootfs.ext4`。你可以从 [`target-finalize` 整理过的目录追到 QEMU 启动脚本](buildroot-rootfs.md)，看看镜像的文件名和格式各由谁决定。
