# lightroot TODO

## 终点

我们按 AELS 的阶段目标验收：

> lightroot 交付可在 QEMU 独立启动并进入命令行的 Linux 镜像，没板子的读者也能复验。

## 验收证据

- 你能按构建记录中的源码版本、工具链和软件包版本，单独重建 Linux 镜像。
- 你能在 QEMU 中启动这份镜像，进入命令行，列出根目录并与验收记录中的输出核对。

## 现在的位置

我们对 lightroot 的重写还处在设计阶段（2026-12）。

## 分区

| 分区 | 文件 | 状态 |
|---|---|---|
| 构建和工具链 | [build/README.md](document/todo/build/README.md) | 未开始 |
| 根文件系统 | [rootfs/README.md](document/todo/rootfs/README.md) | 未开始 |
| 磁盘镜像制作（Image Builder） | [image/README.md](document/todo/image/README.md) | 未开始 |
| 磁盘镜像检查与编辑（Image Inspector） | [image-inspector/README.md](document/todo/image-inspector/README.md) | 未开始 |
| 运行验证 | [runner/README.md](document/todo/runner/README.md) | 未开始 |

## 不做什么

- lightroot 只从自身配置生成 Buildroot 的 `defconfig`，不反向导入 Buildroot 工程。
- 镜像工具只处理镜像文件，不读写物理磁盘。
- lightroot 不自行实现工具链、内核或虚拟机。
- imx-forge 和 rk-forge 各自负责板级支持和开发板验证，QEMU 结果不能代替板级验证。
- 为 Cinux 组装根文件系统是另一种用途。Cinux 单独验收，不影响 Linux 镜像的交付。

## 维护约定

- 改了“终点”要同步总站的 `todo-data.ts` 和《各仓定位》。
- 条目状态只用未开始、进行中、完成、挂起，完成后保留条目，“验证到哪一层”只填实际验证结果。
- 条目状态变了只改分区文件，索引表的“状态”列跟着改一句。阶段级变动才改总站的“现在的位置”并更新月份。
- 日期只精确到月，不承诺更新节奏。
