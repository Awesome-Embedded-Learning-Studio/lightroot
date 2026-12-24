# lightroot: lightweight rootfs and disk image utilities

## 这啥？/ What's this

lightroot 是一套可独立使用的轻量级通用工具集。我们正在设计新版 lightroot。除了构建和检查根文件系统（rootfs），我们还计划支持磁盘镜像的制作、检查和编辑。

## 原生构建 i.MX6ULL 根文件系统

在 x86_64 Linux 上，从仓库根目录运行下面的命令。请先按[构建说明](config/imx6ull/README.md)安装开发依赖。第一次构建会下载并校验 Arm GNU 工具链、软件包源码和 SDMA 固件，不调用 Buildroot。

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
build/lightroot config/imx6ull/arm.toml
```

默认配置不含 Qt。`out/imx6ull/rootfs/` 供 NFS 开发使用，制作镜像优先用保留目标属主和权限的 `out/imx6ull/rootfs.tar`。开发系统允许在 `ttymxc0` 串口上使用 root 免密登录，不适合直接部署到生产环境。

需要图形界面时，按 [Qt Base 构建说明](config/imx6ull/README.md#qt-base)准备 Ninja 和 QEMU 用户态工具，改用 `build/lightroot config/imx6ull/qt.toml`。它独立构建 Qt 6.9.1 的 Core、Gui、Widgets 和 LinuxFB，输出到 `out/imx6ull-qt/`。已有内核和设备树时，可以[在 QEMU 中检查启动并截取按钮点击前后的画面](tools/imx6ull/README.md)。

开发应用时，可以一次导出 SDK 和对应的根文件系统：

```bash
build/lightroot --sdk --output out/qt-release config/imx6ull/qt.toml
```

解压 `out/qt-release/sdk.tar.gz` 后，应用工程可以直接使用里面的 CMake 工具链文件，不需要安装 LightRoot。两份 i.MX6ULL 配置都开启了软件包缓存。只改应用时还可以直接在原归档上叠加新程序，见[独立编译与更新应用](config/imx6ull/README.md#独立编译与更新应用)。

下面介绍的独立检查和委托构建仍属于[开发计划](TODO.md)。

## 离线编译 LightRoot

如果开发电脑不能访问 GitHub，可以把三个库的头文件复制过来，再配置 LightRoot。以下路径均指向包含命名空间子目录的目录，例如 `vendor/spdlog/include/spdlog/spdlog.h`。spdlog 需要保留自带的 fmt。

```bash
cmake -S . -B build-offline -DLIGHTROOT_FETCH_DEPS=OFF \
    -DJSON_INCLUDE_DIR="$PWD/vendor/json/include" \
    -DTOML_INCLUDE_DIR="$PWD/vendor/tomlplusplus/include" \
    -DSPDLOG_INCLUDE_DIR="$PWD/vendor/spdlog/include"
cmake --build build-offline -j4
```

JSON 和 TOML 也可以分别提供单文件 `json.hpp` 和 `toml.hpp` 所在的目录。在线时这两个文件下载失败最多尝试三次，校验失败会立即中止。spdlog 通过 CPM 下载并解压，不运行上游的 CMake 项目。这个开关只管编译 LightRoot 的依赖，构建目标系统还要另行准备工具链和软件包源码。

## 检查现成的 rootfs

你可以单独使用 lightroot 的分析工具或校验工具。即使是其他工具生成的 rootfs，你也不必重新构建就能直接检查。

比如你在 rootfs 里看到了 `/bin/sh`，但它是一个指向 `/bin/busybox` 的符号链接。我们要从目标 rootfs 的根目录查找 `/bin/busybox`。如果那里缺了这个文件，`/bin/sh` 就是个失效的链接。

这类静态检查能帮你找出失效的链接。不过即使检查通过了，你也不能据此断定系统一定能启动。

## 组装或构建 rootfs

如果程序和库已经编译好了，你可以单独用 lightroot 把它们和配置文件组装成 rootfs。

如果你还需要编译软件包，可以用 lightroot 自己的 TOML 配置文件描述要构建的系统。你在配置里列出软件包及其依赖关系，指定要用的工具链和镜像布局。接着你可以选择由谁来构建 rootfs：

- **原生构建**：lightroot 解析依赖，按构建计划编译并安装软件包，再组装 rootfs。
- **委托 Buildroot 构建**：lightroot 按你指定的 Buildroot 版本将 TOML 转成兼容的 Buildroot 配置文件（`defconfig`），再调用该版本的 Buildroot 构建。lightroot 不支持从已有的 Buildroot 工程反向导入配置。

无论你选哪种方式，lightroot 都负责校验最终的 rootfs。

如果你想知道 Buildroot 拿到 `defconfig` 后会构建哪些软件包，又在什么时候生成根文件系统镜像，可以从 [Buildroot 默认的 `make` 要做什么](document/research/buildroot-make.md)读起。
