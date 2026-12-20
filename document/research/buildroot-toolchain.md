# 选了外部工具链，Buildroot 会直接用 `PATH` 里的 GCC 吗？

你在 x86_64 Linux 上给 AArch64 板子编程序，怎么让 Buildroot 2026.11 用上 `PATH` 里的交叉编译器？

你只配 `BR2_aarch64=y` 和 `BR2_TOOLCHAIN_EXTERNAL=y` 还不够。外部工具链指的是已经编好的工具链，Buildroot 默认会下载 Arm 的预编译包。就算你装的 GCC 和包里的 GCC 同名，Buildroot 也不会去 `PATH` 里找本地的交叉编译器。

## 什么时候才会查 `PATH`？

你可以在 Buildroot 2026.11 源码根目录里试一下。这里用 `mktemp -d` 新建一个空的输出目录，让 `defconfig` 补齐你没写的选项。下面只摘录 `printvars` 的标准输出，后面的命令沿用同一个终端里的 `out`。

```bash
out=$(mktemp -d)
printf '%s\n' BR2_aarch64=y BR2_TOOLCHAIN_EXTERNAL=y > "$out/defconfig"
make -s O="$out" BR2_DEFCONFIG="$out/defconfig" defconfig
make -s O="$out" printvars \
  VARS="BR2_TOOLCHAIN_EXTERNAL_DOWNLOAD BR2_TOOLCHAIN_EXTERNAL_PREFIX \
        BR2_PACKAGE_PROVIDES_TOOLCHAIN_EXTERNAL TOOLCHAIN_DEPENDENCIES \
        TOOLCHAIN_EXTERNAL_DEPENDENCIES"
```

```text
BR2_PACKAGE_PROVIDES_TOOLCHAIN_EXTERNAL="toolchain-external-arm-aarch64"
BR2_TOOLCHAIN_EXTERNAL_DOWNLOAD=y
BR2_TOOLCHAIN_EXTERNAL_PREFIX="aarch64-none-linux-gnu"
TOOLCHAIN_DEPENDENCIES=toolchain-external  skeleton host-skeleton
TOOLCHAIN_EXTERNAL_DEPENDENCIES=toolchain-external-arm-aarch64 skeleton host-skeleton
```

你没写 `BR2_TOOLCHAIN_EXTERNAL_DOWNLOAD=y`，它从哪儿来的？看外部工具链的[两组选项](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain-external/Config.in#L5-65)，你在 `Toolchain` 里选用哪套工具链，而 `Toolchain origin` 才决定去哪儿拿。这里满足了 [Arm AArch64 15.2.rel1 的条件](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain-external/toolchain-external-arm-aarch64/Config.in#L1-12)，它又是排在最前面的选项，所以默认选中了它。来源也取了排在前面的下载选项。

要用本地装好的 Arm 工具链，你得在 `Toolchain origin` 里选 `Pre-installed toolchain`，对应的配置是 `BR2_TOOLCHAIN_EXTERNAL_PREINSTALLED=y`。如果你填了 `Toolchain path`，Buildroot 默认到指定目录的 `bin` 子目录里找。你把 `BR2_TOOLCHAIN_EXTERNAL_PATH` 留空，[查找编译器的规则](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain-external/pkg-toolchain-external.mk#L65-98)才会执行 `which aarch64-none-linux-gnu-gcc`。如果你装的是 `aarch64-linux-gnu-gcc`，名字里少了 `none`，就和配置里的前缀对不上了。

## 从 `toolchain` 到 Arm 的压缩包

你看输出的倒数两行，`toolchain` 和 `toolchain-external` 为什么要分成两个包？普通的目标软件包默认[依赖 `toolchain`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-generic.mk#L758-782)。`toolchain` [借用了虚拟包的写法](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain/toolchain.mk#L50-53)，不过它[自己判断你选的工具链类型](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain/toolchain.mk#L7-14)。你选了外部工具链，它就把 `toolchain-external` 加进了依赖。

那 [`toolchain-external`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain-external/toolchain-external.mk#L7-26) 又怎么选中 Arm 的包呢？你看输出的第一行。这个虚拟包没有自己的工具链压缩包，[虚拟包规则](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-virtual.mk#L44-55)会把 `BR2_PACKAGE_PROVIDES_TOOLCHAIN_EXTERNAL` 指定的包加进依赖。这里的包名和编译器前缀都出自 [Arm 这套工具链的配置](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain-external/toolchain-external-arm-aarch64/Config.in.options#L1-9)。

你再让 `make` 打印这个包要下载的文件名，顺便看看配置里对 GCC 和 Linux 头文件的版本要求。

```bash
make -s O="$out" printvars \
  VARS="TOOLCHAIN_EXTERNAL_ARM_AARCH64_SOURCE BR2_SHARED_LIBS \
        BR2_TOOLCHAIN_GCC_AT_LEAST BR2_TOOLCHAIN_HEADERS_AT_LEAST"
```

```text
BR2_SHARED_LIBS=y
BR2_TOOLCHAIN_GCC_AT_LEAST="15"
BR2_TOOLCHAIN_HEADERS_AT_LEAST="6.6"
TOOLCHAIN_EXTERNAL_ARM_AARCH64_SOURCE=arm-gnu-toolchain-15.2.rel1-x86_64-aarch64-none-linux-gnu.tar.xz
```

你在文件名里能看到两种架构。`x86_64` 是运行编译器的电脑架构，`aarch64` 是编出来的程序要跑的架构。[Arm 的包定义](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain-external/toolchain-external-arm-aarch64/toolchain-external-arm-aarch64.mk#L7-12)用 `HOSTARCH` 拼出前者。文件末尾调用了 `toolchain-external-package`，把怎么检查和安装工具链交给通用规则。

## 配置写好了，为什么还要查 `libc.a`？

到这里你只生成了配置。你还没下载工具链，连 GCC 的版本号都是配置里写的。等你实际构建这个包时，Buildroot 才会[把解压出来的工具链移到 `host/opt/ext-toolchain`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain-external/pkg-toolchain-external.mk#L100-110)，然后执行[包的配置检查](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain-external/pkg-toolchain-external.mk#L569-608)。

假如你改用预装的工具链，`aarch64-none-linux-gnu-gcc -v` 能跑也只过了[可执行检查](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/helpers.mk#L424-430)。上面打印的 `BR2_TOOLCHAIN_GCC_AT_LEAST` 是 `15`，那你装 GCC 16 行不行？[版本检查](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/helpers.mk#L188-198)会读交叉编译器的 `-dumpversion` 输出，只接受 `15` 或以 `15.` 开头的版本号。所以你换成 GCC 16 也过不了检查。

那 Linux 头文件去哪儿查呢？你交叉编译时，GCC 会把一个目录当作目标系统的根目录，在里面找目标系统的头文件和库。这个根目录的名字叫 `sysroot`。Buildroot [向外部 GCC 查询 `libc.a` 的位置](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain-external/pkg-toolchain-external.mk#L346-371)，从完整路径里去掉 `usr/lib/libc.a` 之类的尾部，剩下的就是 `sysroot`。要是 `-print-file-name=libc.a` 只返回了 `libc.a`，说明 GCC 没找到要查的文件，[Buildroot 就没法继续了](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/helpers.mk#L456-475)。

你看[安装时查询 `sysroot` 的两行命令](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain-external/pkg-toolchain-external.mk#L449-452)，不带目标编译选项时找的是默认目录 `SYSROOT_DIR`。第二次带上了 `TOOLCHAIN_EXTERNAL_CFLAGS`，找的是当前架构选用的 `ARCH_SYSROOT_DIR`。有的工具链带了好几套库，头文件却可能只放了一份，所以两次查到的目录不一定相同。

你要核对头文件版本就看默认目录里的 `usr/include/linux/version.h`。这里用的是严格模式，[检查脚本](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/support/scripts/check-kernel-headers.sh#L39-65)忽略了补丁号，核对的是 `6.6`。你在开发电脑上跑 `uname -r` 查到的是正在运行的内核版本，拿它来比就查错对象了。

## 为什么有两个同名的 GCC？

你再看一眼 `make` 算出的路径。这里用 `sed` 去掉等号后面的临时目录前缀，剩下的路径都相对于 `$out`。这些是将来的安装位置，你现在还找不到两个同名的可执行文件。

```bash
make -s O="$out" printvars \
  VARS='STAGING_DIR TARGET_CC TARGET_DIR TOOLCHAIN_EXTERNAL_CC' | sed "s|=$out/|=|"
```

```text
STAGING_DIR=host/aarch64-buildroot-linux-gnu/sysroot
TARGET_CC=host/bin/aarch64-none-linux-gnu-gcc
TARGET_DIR=target
TOOLCHAIN_EXTERNAL_CC=host/opt/ext-toolchain/bin/aarch64-none-linux-gnu-gcc
```

上面查 `libc.a` 用的是 `TOOLCHAIN_EXTERNAL_CC`，也就是 Arm 提供的 GCC。等你编译[像 libpng 这样的目标软件包](buildroot-packages.md)时，Buildroot 给包的 [`CC` 却是 `TARGET_CC`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/Makefile.in#L271-280)。两处的文件名相同，目录差了一个 `opt/ext-toolchain`。

你可以对照[工具链包的构建和安装命令](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain-external/pkg-toolchain-external.mk#L610-633)看看两个入口怎么连起来。Buildroot 用开发电脑上的编译器[编出 `toolchain-wrapper`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain-wrapper.mk#L95-105)，这是个在调用 GCC 前补参数的小程序。到了 `install-staging`，Buildroot 把它装进输出目录的 `host/bin`，再让这个目录下的[交叉编译器名指向它](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain-external/pkg-toolchain-external.mk#L278-298)。

这个程序要补的参数里有 [`--sysroot`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain-wrapper.c#L43-49)。如果你直接用 Arm 包里的 GCC，它默认去自己的目录找头文件和库。可是你后来编的库也得让 GCC 找得到。Buildroot 在 `install-staging` 时把[工具链里的库和头文件复制到 `STAGING_DIR`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/helpers.mk#L110-162)，其他软件包的开发文件也装到这里。以后你通过 `TARGET_CC` 调用 GCC，包装程序就会[算出 `STAGING_DIR` 的路径](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain-wrapper.c#L342-359)，把它作为 `--sysroot` 的值连同编译参数一起交给外部 GCC。

你可能还注意到了，GCC 的名字里是 `none`，而 `STAGING_DIR` 里却是 `buildroot`。外部工具链的[命令名沿用厂商的前缀](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/Makefile.in#L210-226)，[目录名用的是 `GNU_TARGET_NAME`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/Makefile.in#L127-128)。你选用外部工具链时，Buildroot [把这个名字里的厂商字段设为 `buildroot`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/Makefile.in#L26-48)。所以你拿编译器前缀去拼目录名，反而会找错地方。

## 板子上的 `libc.so.6` 从哪儿来？

你在板子上启动动态链接的程序时，系统还得找到程序依赖的共享库。`STAGING_DIR` 是开发电脑上的目录，怎么把库装到板子上去？工具链包的 [`install-target` 依赖 `install-staging`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-generic.mk#L914-918)。你前面查到的是 `BR2_SHARED_LIBS=y`，所以 `install-target` 会[按文件名挑出要复制的运行库](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain-external/pkg-toolchain-external.mk#L417-424)。

你拿 `libc.so.6` 和刚才用来找目录的 `libc.a` 比一下。[glibc 工具链的复制清单](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain-external/pkg-toolchain-external.mk#L116-130)里有 `libc.so.*`，所以能匹配 `libc.so.6` 而匹配不到 `libc.a`。[`copy_toolchain_lib_root`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/helpers.mk#L11-35) 在 `STAGING_DIR` 里查找匹配的文件，按原来的相对路径装进 `TARGET_DIR`。如果找到的是符号链接，它会把链接和最终指向的库文件都复制过去。

如果你在板子上运行程序时报缺少 `libc.so.6`，可以比对构建后的 `STAGING_DIR` 和 `TARGET_DIR`。你在 `STAGING_DIR` 里就找不到它的话，回头查外部工具链选中了哪套库。要是你只在 `TARGET_DIR` 里找不到，就查运行库的复制步骤。等你确认 `target` 里连符号链接指向的文件都在，再去看 [Buildroot 怎么把 `target` 打包成根文件系统镜像](buildroot-rootfs.md)。
