# 改了 libpng，Buildroot 会重编 pngquant 吗？

你在调试开发板上的 PNG 压缩工具 pngquant，改了它依赖的 libpng，跑一次 `make libpng-rebuild` 就够了吗？Buildroot 会再跑一遍 libpng 的编译和安装命令，已经编好的 pngquant 却可以原封不动地留着。你把 Make 给两个包生成的依赖规则放在一起看，就能从竖线两边读出其中的原因。

## 从 pngquant 找到 libpng 的编译命令

在 Buildroot 2026.11 的源码根目录，你可以只选 AArch64 和 pngquant。[pngquant 的配置项](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pngquant/Config.in#L1-7)会替你选上 libpng。下面的命令在同一个 Bash 里运行，`br` 把[顶层 Make 的输出目录](buildroot-make.md)固定在临时目录里。你只需生成配置就能查 Make 展开的规则，用不着下载软件包的源码。

```bash
out=$(mktemp -d)
br() {
    make -s O="$out" "$@"
}
printf '%s\n' BR2_aarch64=y BR2_PACKAGE_PNGQUANT=y > "$out/request"
br defconfig BR2_DEFCONFIG="$out/request" >/dev/null
br printvars VARS='LIBPNG_CONF_OPTS LIBPNG_INSTALL_STAGING LIBPNG_INSTALL_TARGET LIBPNG_RDEPENDENCIES LIBPNG_VERSION'
```

```text
LIBPNG_CONF_OPTS=--disable-tools --enable-arm-neon --disable-intel-sse
LIBPNG_INSTALL_STAGING=YES
LIBPNG_INSTALL_TARGET=YES
LIBPNG_RDEPENDENCIES=pngquant
LIBPNG_VERSION=1.6.59
```

你从 `LIBPNG_RDEPENDENCIES` 这一行往回查，会在 [pngquant 的构建规则](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pngquant/pngquant.mk#L13-35)里读到 `PNGQUANT_DEPENDENCIES = libpng`。这里的 `RDEPENDENCIES` 记录反向依赖，回答的是你选的包里谁直接用到了 libpng。再往下几行就是 pngquant 自己写的配置和编译命令。

可你翻到 [libpng 的构建规则](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/libpng/libpng.mk#L14-40)，能对上启用 ARM NEON 的选项，却找不到哪一行执行了 `./configure`。文件末尾的两次 `eval` 让 Make 把宏展开的文字当作新的构建规则来读。你要给板子编库，用的是 `autotools-package`。紧挨着的 `host-autotools-package` 定义了开发电脑上用的库。

把 `LIBPNG_CONF_OPTS` 代进 [Autotools 的配置命令](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-autotools.mk#L169-201)，你就能看见 `--enable-arm-neon` 加在了哪里。宏给 `./configure` 准备了交叉编译环境和 `--prefix=/usr` 等通用选项，末尾才接上包自己的选项。因为 libpng 没有另写自己的编译命令，所以宏会[在源码目录里调用 Make](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-autotools.mk#L268-282)。

那你敲的 `libpng-rebuild` 又是谁定义的？[Autotools 宏的末尾](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-autotools.mk#L314-325)调用了 `inner-generic-package`。pngquant 自己写好了编译命令，用的是 [`generic-package`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pngquant/pngquant.mk#L55-56)，[展开后也调用了 `inner-generic-package`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-generic.mk#L1332-1339)。两个包的编译命令来路不同，可你要查它们什么时候编，读同一份通用规则就够了。

即使你给 libpng 换用 [zlib-ng 这个压缩库](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/zlib-ng/zlib-ng.mk#L14-45)，也能沿用刚才的读法。zlib-ng 用的是 `cmake-package`，编译命令换成了 `cmake --build`，而 [CMake 宏的末尾](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-cmake.mk#L183-227)仍然调用 `inner-generic-package`。

## 配置前要等谁，谁又能让配置重跑

你给 GNU Make 加上 `-p`，它就会打印读完所有 Makefile 后记下的规则。下面的命令只保留两个包的配置规则和 libpng 的目标目录安装规则，去掉了路径里直到 `build/` 为止的公共部分。

```bash
br -p printvars VARS=LIBPNG_VERSION |
    awk '/\/build\/(libpng|pngquant)-[^/]+\/\.stamp_configured: \// ||
         /\/build\/libpng-[^/]+\/\.stamp_target_installed: \// {
        gsub(/[^ ]*\/build\//, "")
        print
    }' | LC_ALL=C sort -u
```

```text
libpng-1.6.59/.stamp_configured: libpng-1.6.59/.stamp_patched | host-pkgconf host-skeleton skeleton toolchain zlib
libpng-1.6.59/.stamp_target_installed: libpng-1.6.59/.stamp_built libpng-1.6.59/.stamp_staging_installed
pngquant-2.18.0/.stamp_configured: pngquant-2.18.0/.stamp_patched | host-skeleton libpng skeleton toolchain
```

你在这里读到的 `.stamp_configured` 是个文件名。Buildroot 把记录各阶段完成时间的文件叫作 stamp。你看[配置和编译的实际命令](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-generic.mk#L251-276)，每个阶段的末尾都有一句 `touch $@`。配置和后续处理全都成功了，Make 才更新 `.stamp_configured` 的时间。编译成功后更新的则是 `.stamp_built`。上面打印的是规则，所以你现在去临时目录里还找不到这些文件。

从第一行的 `.stamp_patched` 往前找，你会看到[使用发布源码包时的顺序](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-generic.mk#L948-969)。解压要等源码包下载完了才能开始，打补丁又得等源码解压好了才行。补丁阶段的标记是配置的普通依赖。只要 `.stamp_patched` 的时间比 `.stamp_configured` 新，下次你构建 libpng 时 Make 就得重新配置它。

libpng 的配置也要等竖线右边的 `zlib` 准备好。不过你单独重编 zlib，并不会让 libpng 的 `./configure` 再跑一次，因为 GNU Make 把 `|` 后面的包当作[只管执行顺序的依赖](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-generic.mk#L933-943)。`zlib` 是个不对应同名文件的伪目标。假如你把它写到竖线左边，每次构建 libpng 都得重跑已经做过的配置。

你再看同一行里的 `toolchain` 和 `skeleton`，它们是[通用宏另加的依赖](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-generic.mk#L758-782)，所以在 libpng 自己的依赖声明里找不到。

轮到最后一行的 `pngquant-2.18.0/.stamp_configured`，你能在竖线右边找到 `libpng`。Make 要等 libpng 的安装结束才开始配置 pngquant，所以你第一次配置 pngquant 时，构建它需要的 libpng 就已经装进交叉编译器的系统根目录了。可往后即使你换了 [zlib 的实现](buildroot-providers.md)，又手动重编了 libpng，Make 也不会沿着两层依赖替你重编 pngquant。

## 为什么同一份库要安装两次

你看第二行的 `.stamp_target_installed`，它除了等编译结束还得等 `.stamp_staging_installed`。这是因为 libpng 打开了 `LIBPNG_INSTALL_STAGING`，而[通用规则默认也打开目标目录安装](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-generic.mk#L885-921)。两个开关都是 `YES` 的时候，只有装完了 `STAGING_DIR` 里的文件才会轮到 `TARGET_DIR`。

你对照 [Autotools 传给安装命令的 `DESTDIR`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-autotools.mk#L160-162)，能看到两次安装用的都是给板子编的库。`STAGING_DIR` 指向[交叉编译器用的系统根目录](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/Makefile.in#L127-128)（sysroot）。你编 pngquant 时要从这里找到 libpng 的头文件和库。而 `TARGET_DIR` 里放的是准备装进根文件系统的文件，Buildroot [整理目标目录时](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L748-759)还会删掉里面的 `usr/include` 和静态库。

两个目录的区别在 `libpng-config` 身上尤其明显。编译程序时你可以用它查询头文件和库的路径。所以通用规则会[修正 sysroot 里这个脚本的路径参数](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-generic.mk#L308-325)，而在目标目录里干脆[把脚本删掉](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-generic.mk#L359-387)。等各处的安装都结束了，Buildroot 才写下包的 `.stamp_installed`。

## 改了什么，就从哪一步重来

你对照[重建目标各自删除的标记](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-generic.mk#L1054-1076)，就能判断下一次构建会从哪里接着干了。下面讲的是源码里的行为，前面的查询没有执行重建。

- 如果你只想再装一遍现有产物，`libpng-reinstall` 会清掉安装标记，留下编译标记。
- 如果你改的是构建目录里的 C 文件，`libpng-rebuild` 会多删一个 `.stamp_built`。它让 libpng 自己的 Make 再跑一次，哪些目标文件要重编，仍由 libpng 的 Makefile 判断。
- 如果你改的是传给 `./configure` 的选项，`libpng-reconfigure` 还会删掉 `.stamp_configured`，从配置开始重跑。
- 如果你改了补丁文件，重新配置时用的仍是打过旧补丁的源码。你得用 `libpng-dirclean` [删除包的构建目录](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/package/pkg-generic.mk#L389-392)，再构建 `libpng` 时才会应用新的补丁。保存在这个目录里的手工修改也会丢失，你得提前另存。

要是 pngquant 在运行时加载的 libpng 共享库只改了内部实现，你换上兼容的新库就能用到改动。可要是你把 libpng 静态链接进了 pngquant，程序里就已经有一份旧库的代码。只重装 libpng 改不了旧程序。装好了新库，你可以用 `pngquant-dirclean` 清掉 pngquant 的构建目录。再构建 `pngquant` 时程序就会重新链接了。

要是你还撤掉了某个包，清理它的构建目录并不会卸载它已经装进共享目录的文件。为了去掉残留文件，[上游手册建议你完整重建](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/docs/manual/rebuilding-packages.adoc#L46-60)。

即使你已经重新链接了 pngquant，烧录用的镜像也还没变。[单包目标到安装就结束了](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/docs/manual/rebuilding-packages.adoc#L111-125)。要让新编的程序进镜像，你还得在同一个输出目录里跑一次 `make` 或 `make all`，让 Buildroot [用目标目录里的文件重新生成根文件系统镜像](buildroot-rootfs.md)。
