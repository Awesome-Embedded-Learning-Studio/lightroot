# 为什么 Buildroot 构建 `rootfs.ext2`，QEMU 却用 `rootfs.ext4`

你在读 Buildroot 2026.11 的 QEMU AArch64 virt 配置时，可能会纳闷：[板级配置里写的是 `BR2_TARGET_ROOTFS_EXT2=y`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/configs/qemu_aarch64_virt_defconfig#L5-17)，怎么[启动命令用的却是 `rootfs.ext4`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/board/qemu/aarch64-virt/readme.txt#L1-5)？你再往下读一行，配置里还写了 `BR2_TARGET_ROOTFS_EXT2_4=y`。前一项选的是一套共用的镜像规则，后一项才指定了 ext4 格式。

## 镜像文件名和格式各从哪里来

你可以在 Buildroot 2026.11 源码根目录打开 Bash，把配置写进 `mktemp` 新建的临时目录。这里用 `printvars` 查规则展开后的值，不运行制作镜像的命令。

```bash
out=$(mktemp -d)
make -s O="$out" qemu_aarch64_virt_defconfig
make -s O="$out" printvars \
  VARS='BR2_ROOTFS_OVERLAY BR2_ROOTFS_POST_BUILD_SCRIPT BR2_TARGET_ROOTFS_EXT2_GEN BR2_TARGET_ROOTFS_EXT2_NONE ROOTFS_EXT2_FINAL_IMAGE_NAME ROOTFS_EXT2_POST_GEN_HOOKS'
```

你会在 `printvars` 的输出里同时看到代表 ext4 的 `4` 和文件名 `rootfs.ext2`：

```text
BR2_ROOTFS_OVERLAY=""
BR2_ROOTFS_POST_BUILD_SCRIPT=""
BR2_TARGET_ROOTFS_EXT2_GEN=4
BR2_TARGET_ROOTFS_EXT2_NONE=y
ROOTFS_EXT2_FINAL_IMAGE_NAME=rootfs.ext2
ROOTFS_EXT2_POST_GEN_HOOKS=ROOTFS_EXT2_SYMLINK
```

你从 [ext2、ext3 和 ext4 共用的配置选项](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/fs/ext2/Config.in#L1-32)可以查到，选了 ext4 后 `BR2_TARGET_ROOTFS_EXT2_GEN` 就取值 `4`。但[通用镜像规则](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/fs/common.mk#L103-112)给文件起名时用的是 `rootfs.$(1)`。这里的 `$(1)` 来自[调用规则的目录名](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/fs/common.mk#L235-238)，也就是 `fs/ext2` 里的 `ext2`。

## `target` 里的文件怎样进镜像

你刚才只生成了配置、打印了变量，临时目录里还没有安装软件包用的 `target/`。等你实际构建软件包时，包的安装命令会把目标系统要用的文件放进输出目录下的 `target/`。不过包安装的文件未必都能进镜像。比如一个包往 `target/usr/include/` 放了头文件，[`target-finalize` 裁剪目录时就会删掉整个 `usr/include/` 和里面的头文件](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L748-779)。`usr/lib/` 下的静态库 `*.a` 也会删掉。

你还可以用 `BR2_ROOTFS_OVERLAY` 指定额外的目录，Buildroot 把用来补充或覆盖文件的目录叫作 overlay。[`target-finalize` 裁剪完软件包安装的文件后](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L795-827)，Buildroot 按你列出的顺序[把各目录的内容复制到 `target/`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/system/system.mk#L62-68)。假如你在两个目录里都放了 `etc/motd`，后一个目录里的文件就会覆盖前一个。接下来才轮到 `BR2_ROOTFS_POST_BUILD_SCRIPT` 指定的脚本，所以脚本能读到覆盖后的文件。你刚才打印的两项配置都是空的，默认配置没有指定 overlay 和构建后的脚本。

你在镜像规则里又会看到 `$(TARGET_DIR)`。它还指向软件包安装文件时用的 `target/` 吗？[顶层对 `TARGET_DIR` 的定义](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L461-467)要看 `ROOTFS` 的值。[`target-finalize` 清空了 `ROOTFS`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L724-727)，而[生成镜像文件的规则把 `ROOTFS` 设为 `EXT2`](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/fs/common.mk#L163-173)。这时 `rsync` 复制的是原目录 `$(BASE_TARGET_DIR)` 里的文件，目的地 `$(TARGET_DIR)` 已经指向输出目录下的 `build/buildroot-fs/ext2/target/`。

副本里文件的属主由谁来设？你可以沿着 [`rootfs-common` 汇总的用户表和权限表](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/fs/common.mk#L74-91)，找到[生成和执行 `fakeroot` 脚本的地方](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/fs/common.mk#L175-200)。脚本用 `chown` 把副本里的文件归给用户和组 `0:0`，再执行 `mkusers` 写出的命令，随后由 `makedevs` 按表设置文件的权限。`fakeroot` [在内存里模拟文件的属主和权限](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/docs/manual/customize-rootfs.adoc#L160-166)，所以你用普通用户就能制作镜像。你在原目录里用 `ls -l` 看到的属主，不能代表镜像里的属主。

## `mkfs.ext4` 写哪个文件

你顺着脚本往后读，会看到它清空副本里的 `run/` 和 `tmp/`，然后执行 `ROOTFS_EXT2_CMD` 展开的命令。把刚才查到的 `4` 代入[制作镜像的规则](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/fs/ext2/ext2.mk#L19-37)，执行的就是 `mkfs.ext4`。它从 `-d $(TARGET_DIR)` 指定的副本读取文件，写入 `$@` 指定的镜像。你把 `$@` 换成 Make 当前要生成的文件名，得到的就是 `images/rootfs.ext2`。

镜像写好了，Buildroot 就删掉用来制作镜像的临时副本。你看到的 `BR2_TARGET_ROOTFS_EXT2_NONE=y` 表示[不压缩镜像](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/fs/ext2/Config.in#L95-105)，所以[生成后的链接命令](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/fs/ext2/ext2.mk#L39-46)不用追加压缩后缀。它在 `images/` 里创建了符号链接 `rootfs.ext4`，指向同目录的 `rootfs.ext2`。你从任意一个名字打开的都是同一份 ext4 镜像。

## 不生成镜像，也能核对 QEMU 的启动参数

你在板级配置里还能找到 `board/qemu/post-image.sh`。正常构建时的[脚本调用规则](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/Makefile#L837-846)写在 `target-post-image` 里。脚本的 `$1` 是镜像目录，而 `$2` 来自板级配置的 `BR2_ROOTFS_POST_SCRIPT_ARGS`，也就是板级配置文件的路径。

你可以拿 `$2` 的文件名去看[脚本怎样找启动命令](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/board/qemu/post-image.sh#L3-25)。它在各块板子的 `readme.txt` 里找行尾带 `# qemu_aarch64_virt_defconfig` 的命令，删去命令中的 `output/images/`，再把改好的命令[填入启动脚本模板](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/board/qemu/post-image.sh#L45-51)。因为[启动脚本会切换到自己所在的目录](https://gitlab.com/buildroot.org/buildroot/-/blob/2026.11/board/qemu/start-qemu.sh.in#L1-5)，文件名前面就不需要再带镜像目录了。

你可以在刚才的 Bash 里单独运行 `post-image.sh`。它要把 `start-qemu.sh` 写进 `BINARIES_DIR` 指定的目录，所以你得用 `mkdir` 建好 `$out/images`。而 `HOST_DIR` 只用来填写模板里的工具路径。因为你只读生成的脚本，所以 `$out/host` 里不需要装任何工具。

```bash
mkdir -p "$out/images"
BINARIES_DIR="$out/images" HOST_DIR="$out/host" \
  bash board/qemu/post-image.sh "$out/images" configs/qemu_aarch64_virt_defconfig
grep -oE 'root=/dev/[^ ]+|file=[^,]+' "$out/images/start-qemu.sh"
```

```text
root=/dev/vda
file=rootfs.ext4
```

你在这里看到的 `/dev/vda` 是内核要挂载的根设备，`rootfs.ext4` 是 QEMU 在开发机上要打开的文件。这次只生成了启动脚本，没有执行制作镜像的命令，也没有运行脚本里的 QEMU。即使你给的是空的镜像目录，照样能得到上面的输出。
