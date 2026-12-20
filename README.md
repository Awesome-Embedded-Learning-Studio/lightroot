# lightroot: lightweight rootfs and disk image utilities

## 这啥？/ What's this

lightroot 是一套可独立使用的轻量级通用工具集。我们正在设计新版 lightroot。除了构建和检查根文件系统（rootfs），我们还计划支持磁盘镜像的制作、检查和编辑。

下面介绍的是计划中的用法，你可以在[开发清单](TODO.md)里查看各项功能的进度。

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
