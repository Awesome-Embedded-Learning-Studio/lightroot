# 在 Buildroot 里换掉 zlib，和换掉 BusyBox 的 grep 有什么不同？

你给 AArch64 板子配软件包时，同样是加了一行配置，为什么 libpng 能换用 zlib-ng，独立的 GNU grep 却没选上？你得分别看配置工具选中了什么包，Make 又给这些包安排了怎样的安装顺序。

## 换了压缩库，libpng 为什么还依赖 zlib

你在 Buildroot 2026.11 的源码根目录打开 Bash，下面的命令都在同一个终端里跑。`config` 每次都重写一份简短的配置请求，再让 [Buildroot 的 `defconfig` 目标](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L1036-1041)调用配置工具 Kconfig，生成完整的 `.config`。这样你不用在上一次的结果上接着改。实验查的是配置和 Make 规则，你不用构建镜像。

```bash
out=$(mktemp -d)
br() {
    make -s O="$out" "$@"
}
config() {
    printf '%s\n' BR2_aarch64=y "$@" > "$out/request"
    br defconfig BR2_DEFCONFIG="$out/request" >/dev/null
}
```

第一次你只选 libpng，第二次在原有的请求里加上 zlib-ng。两次都用 [`printvars`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L1085-1105) 打印各个包配置前要等的依赖。名字带 `host-` 的包在开发电脑上运行，不带这个前缀的 libpng 和 zlib 是给板子用的。

```bash
zlibs() {
    config BR2_PACKAGE_LIBPNG=y "$@"
    br printvars VARS='LIBPNG_FINAL_DEPENDENCIES ZLIB_FINAL_DEPENDENCIES HOST_ZLIB_FINAL_DEPENDENCIES'
}
zlibs
zlibs BR2_PACKAGE_ZLIB_NG=y
```

```text
HOST_ZLIB_FINAL_DEPENDENCIES=host-libzlib host-skeleton
LIBPNG_FINAL_DEPENDENCIES=host-pkgconf host-skeleton skeleton toolchain zlib
ZLIB_FINAL_DEPENDENCIES=host-skeleton libzlib skeleton toolchain
HOST_ZLIB_FINAL_DEPENDENCIES=host-libzlib host-skeleton
LIBPNG_FINAL_DEPENDENCIES=host-pkgconf host-skeleton skeleton toolchain zlib
ZLIB_FINAL_DEPENDENCIES=host-skeleton skeleton toolchain zlib-ng
```

你对照前后三行，只有 `ZLIB_FINAL_DEPENDENCIES` 变了。第一次列出的 `libzlib` 换成了 `zlib-ng`，偏偏 libpng 那行两次都写着 `zlib`。这里的 `zlib` 是个虚拟包，别的包用这个名字声明需要哪种功能，具体编哪份库由你在配置里选。

从 [libpng 的配置项](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/libpng/Config.in#L1-6)看，你选中 libpng 时，`select BR2_PACKAGE_ZLIB` 就打开了 zlib 支持。接着看 [zlib 的 `choice` 选项](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/zlib/Config.in#L4-47)，它默认选的是 `BR2_PACKAGE_LIBZLIB`。因为 AArch64 在 zlib-ng 支持的架构之列，实验里也没有别的包强制使用 libzlib，所以第二次你能选中 `BR2_PACKAGE_ZLIB_NG`。

不管你选哪一个实现，`BR2_PACKAGE_HAS_ZLIB` 的值都是 `y`，它只表示已经有包提供了 zlib。要分清你选中的是 `libzlib` 还是 `zlib-ng`，得看 [`BR2_PACKAGE_PROVIDES_ZLIB` 里填的包名](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/zlib/Config.in#L49-62)。你在 [zlib-ng 的编译选项](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/zlib-ng/zlib-ng.mk#L11-20)里还能找到 `-DZLIB_COMPAT=1`，它让 zlib-ng 提供兼容 zlib 的接口。

顺着 `zlib` 的名字去找源码下载地址，你在 [zlib 的构建文件](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/zlib/zlib.mk#L7-8)里只会看到两行宏调用。展开[虚拟包的通用规则](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-virtual.mk#L44-68)，Make 把虚拟包自己的源码名留空，再把配置选出的包名加到它的依赖里。所以你从 `LIBPNG_FINAL_DEPENDENCIES` 查到 `zlib` 后，还得往下查一层才知道用的是哪份库。

那你改了板子上的库，为什么 `host-zlib` 没跟着变？同一个宏里还有给主机端用的分支。只有配置没指定主机端实现的时候，宏才会给目标端的包名加上 `host-`。这里 `BR2_PACKAGE_PROVIDES_HOST_ZLIB` 已经指定了 `host-libzlib`。你能打印 `host-zlib` 的依赖，并不表示选了 libpng 就会编译 `host-libpng`，[两份 libpng 各自声明了依赖](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/libpng/libpng.mk#L14-16)。

## 写进配置请求的 GNU grep 去了哪里

这次你保留 AArch64，改成每次都请求独立的 GNU grep。第二次只多开了一个选项，允许菜单显示 BusyBox 也能提供的命令。下面接着用前面的 `config` 和 `br`。

```bash
check_grep() {
    config BR2_PACKAGE_GREP=y "$@"
    br printvars VARS='BR2_USE_WCHAR BR2_PACKAGE_BUSYBOX BR2_PACKAGE_BUSYBOX_SHOW_OTHERS BR2_PACKAGE_GREP BUSYBOX_FINAL_DEPENDENCIES'
}
check_grep
check_grep BR2_PACKAGE_BUSYBOX_SHOW_OTHERS=y
```

```text
BR2_PACKAGE_BUSYBOX=y
BR2_USE_WCHAR=y
BUSYBOX_FINAL_DEPENDENCIES=host-skeleton skeleton toolchain
BR2_PACKAGE_BUSYBOX=y
BR2_PACKAGE_BUSYBOX_SHOW_OTHERS=y
BR2_PACKAGE_GREP=y
BR2_USE_WCHAR=y
BUSYBOX_FINAL_DEPENDENCIES=grep host-skeleton skeleton toolchain
```

前面三行是第一次的输出。你能看到 BusyBox 已经启用了，独立的 GNU grep 却没选上。[GNU grep 的配置项](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/grep/Config.in#L1-14)有两条 `depends on`，都满足了你才能选它。`BR2_USE_WCHAR=y` 表明工具链有了宽字符支持。这里用的是[默认的 glibc 工具链](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/toolchain-buildroot/Config.in#L23-40)，它[自动选中了宽字符支持](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/toolchain/Config.in#L9-19)。如果你换用[外部工具链](buildroot-toolchain.md)，还得核对自己的工具链是否支持宽字符。

缺的是 `BR2_PACKAGE_BUSYBOX_SHOW_OTHERS`。你在 [BusyBox 的菜单定义](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/busybox/Config.in#L32-38)里能读到它的提示文字。打开它只是让你能选同类软件包。第二次 GNU grep 也选上了，是因为你还保留了 `BR2_PACKAGE_GREP=y`。如果你本来就没启用 BusyBox，[显示同类软件包的选项默认会打开](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/busybox/Config.in#L99-110)。

## BusyBox 为什么要等 GNU grep 装完

你再读第二次输出的最后一行，`grep` 出现在了 BusyBox 的依赖里。明明 [Buildroot 给 BusyBox 准备的默认配置](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/busybox/busybox.config#L484-490)已经启用了 `CONFIG_GREP`，为什么编 BusyBox 还要等另一个 grep？

把两边的安装命令放在一起，你就能看出这个顺序的用处。[GNU grep 的配置选项](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/grep/grep.mk#L13-15)里有 `--exec-prefix=/`，所以它要装到 `/bin/grep`，和 BusyBox 提供的命令同名同路径。只有你选中了 GNU grep，[BusyBox 的构建规则](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/busybox/busybox.mk#L37-54)才会把 `grep` 加入依赖。按[通用包配置前的等待规则](buildroot-packages.md)，轮到 BusyBox 时 GNU grep 已经装好了。

再看 [BusyBox 的安装命令](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/busybox/busybox.mk#L470-479)，你能读到 `install-noclobber`。它让 BusyBox 保留其他包已经装好的同名命令，所以 `/bin/grep` 仍然是 GNU grep。这里讲的是源码规定的安装行为，实验没有检查镜像里的 `/bin/grep`。

如果你在菜单里找不到 GNU grep，去看 `Config.in` 里的 `depends on`，它决定你能不能选。要查两个包都选了以后的安装顺序，就看 `.mk` 里的依赖和安装命令。假如你只给 BusyBox 的 `.mk` 无条件加上 `grep`，却没在配置里选中独立的 GNU grep，[默认构建的依赖检查](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L559-588)反而会报错，Make 不会替你把菜单选项打开。
