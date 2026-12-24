# 在 QEMU 里验证 i.MX6ULL 用户空间

从 LightRoot 仓库根目录运行，把第一个参数换成原生构建输出的 `rootfs.tar`。只使用可信的归档、内核和设备树。脚本不需要 sudo。

```bash
python3 tools/imx6ull/boot.py out/imx6ull/rootfs.tar
```

默认从相邻的 `../imx-forge/out/linux/arch/arm/boot/` 读取 `zImage` 和 `dts/nxp/imx/imx6ul-14x14-evk.dtb`。可以用 `--kernel`、`--dtb` 和 `--qemu` 指定其他文件。需要 Linux、Python 3.10+、支持 `mcimx6ul-evk` 的 `qemu-system-arm`，以及能用 `-d` 直接读取 tar 归档的 `mke2fs`（启用 libarchive）。本地验证环境为 QEMU 11.1.4、e2fsprogs 1.47.4 和 Linux 7.2.9。内核需要内置 i.MX 串口控制台、USDHC、MMC 块设备、ext4 和 devtmpfs 自动挂载支持。

脚本在 `out/boot/` 的独立临时目录中创建一份 256 MiB 的 ext4 镜像，不修改输入归档。QEMU 从内核直接启动，以第二个 SD 控制器上的整张卡 `/dev/mmcblk1` 为根设备，禁用外部网络。脚本等到 `ttymxc0`（115200）出现登录提示，只输入 `root`，不提供密码，也不替换 `/sbin/init`。默认等待整个串口会话 300 秒，可用 `--timeout 600` 延长。

串口输出中 `LR_检查名=0` 表示对应命令成功。全部检查通过后打印 `PASS` 并返回 0。缺少登录提示、要求密码、启动服务报错、内核崩溃或任何检查失败时返回非零。脚本退出时终止 QEMU，清理临时镜像。

- 检查 UID、串口设备和 PID 1 的可执行文件，在 `/bin/sh` 中打印内核版本和根目录内容。检查 `/etc/shadow` 和 `/bin/busybox` 的属主、属组和权限，确认制作 ext4 时保留了归档元数据。
- 检查系统挂载、回环接口、日志服务和定时任务，确认没有启动 Telnet。检查 SDMA 固件文件非空，且目标目录没有开发头文件、pkg-config 目录和 gperf。
- 让 eudev 重新加载规则并等待事件处理完成，查询串口的设备路径，再用 USB 标识 `1D6B:0002` 查询硬件数据库，核对厂商为 Linux Foundation。
- 通过 ALSA 的 `null` 虚拟音频设备录制一秒单声道、8 kHz、16 位原始音频，核对长度为 16000 字节后播放。另启动 `amixer`、`alsamixer`、`alsactl`、`alsaucm` 和 `speaker-test` 检查帮助命令。

QEMU 这款机器模拟 i.MX6UL EVK，设备树也必须匹配该机器。这里验证 ARM 用户空间、启动脚本和库能否配合工作，不验证 U-Boot、i.MX6ULL AES 板级设备树、SDMA 固件加载或 WM8960 的实际录放音。

## 验证 Qt 在模拟 LCD 上的显示

给包含 `/usr/bin/qt-button` 和 Qt linuxfb 插件的归档加上 `--qt`。可选的 `--screenshots DIR` 会将两次屏幕输出保存为 `qt-ready.png` 和 `qt-clicked.png`。脚本只使用 Python 标准库，不覆盖已有截图。再次运行时请换一个输出目录。如果省去 `--screenshots`，脚本仍检查两张画面，但不保留文件。

```bash
python3 tools/imx6ull/boot.py out/imx6ull-qt/rootfs.tar --qt --screenshots out/boot/qt-demo
```

QEMU 需要支持 i.MX6UL LCDIF 显示控制器和 QMP（QEMU 的管理协议）的 `screendump` 命令。内核应启用 `CONFIG_DRM_MXSFB`、`CONFIG_DRM_FBDEV_EMULATION` 以及对应的面板驱动，让 `/dev/fb0` 提供 480×272 的画面。不需要在开发电脑上打开图形窗口。

完成常规检查后，脚本在串口 Shell 中设置 `LC_ALL=C.UTF-8`、`QT_QPA_PLATFORM=linuxfb`、`QT_QPA_FB_DISABLE_INPUT=1`，执行 `/usr/bin/qt-button --probe`。它等到程序单独打印 `LR_QT_READY`，通过 QMP 读取初始画面，再发送 `click`，等到 `LR_QT_CLICKED` 后读取第二张画面。两张截图必须不同，初始画面的 `#173b7d` 和点击后画面的 `#e64419` 各自至少占整屏像素的 15%。脚本最后发送 `quit` 并核对程序退出码为 0。

`click` 由程序在内部触发按钮动作，验证的是界面响应和屏幕重绘，不覆盖触摸屏或鼠标输入驱动。截图来自 QEMU 显示控制器，程序单独报告绘制完成不足以通过检查。

## 验证 SDK 搬迁和应用增量更新

先按[构建说明](../../config/imx6ull/README.md#独立编译与更新应用)生成 `out/qt-release`。安装 Bubblewrap、CMake、Ninja、pkg-config、GNU tar 和 binutils。运行以下命令时 `out/sdk-apps` 必须尚不存在。如果已经手工安装到该目录，请另选新路径并同步修改组装配置。

```bash
python3 tools/imx6ull/test-sdk.py out/qt-release/sdk.tar.gz \
    --examples ../imx-forge/examples --install-dir out/sdk-apps
build/lightroot tools/imx6ull/update-apps.toml
python3 tools/imx6ull/boot.py out/qt-app-update/rootfs.tar --qt --screenshots out/boot/sdk-update
```

省略 `--examples` 时只编译仓库里的 Qt 按钮。脚本在隔离环境中解压 SDK，隐藏原构建目录和系统 Qt，检查目标库路径及 ARM ELF，验证不改源码时 Ninja 无需执行命令，改动样式后只重新生成资源、编译资源对象和链接。`--install-dir` 导出的是改过按钮文字颜色的版本。`--examples` 还会交叉编译和安装 imx-forge 的按钮、光照计、水平仪。`boot.py --qt` 自动操作的是 LightRoot 按钮，不测试其他三个应用的传感器或界面。
