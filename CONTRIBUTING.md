# 贡献与发布清单

本仓库是讯飞 T20 Pro（CTG30 SSD v10/v11）内核的社区适配。改动或发布前先看[构建与修改指南](Documentation/admin-guide/ctg30-kernelsu.rst)。提交源码改动不等同于发布可在真机启动的镜像。

## 来源和许可

| 范围 | 来源与说明 |
| --- | --- |
| 内核基线 | [讯飞 `Kernel_OpenSource`][vendor]，分支 `android_12_kernel_RK3588S`，提交 `d8dd52af87099b76abaa302073c1ed6554294831`。Linux 内核许可及 syscall 例外见 [COPYING](COPYING) 和 [LICENSES/](LICENSES/)。 |
| KernelSU-Next 内核子树 | [上游 legacy 提交 `e5f5ec998de88b9fc43c62cff8f7ae12d3f4800a`][next] 的 `kernel/`，本地 [drivers/kernelsu/LICENSE](drivers/kernelsu/LICENSE) 与该提交的 `kernel/LICENSE` 逐字节一致（GPL v2）。版本号 `33327`。 |
| KernelSU-Next UAPI | 上游 `kernel/include/uapi` 链接指向根目录 `uapi/`。本地 [UAPI 头](drivers/kernelsu/include/uapi/) 是同一提交的逐字节副本，未标注单独 SPDX。[上游根许可证][next-license] 为 GPL v3，不同于内核子树的许可证。再分发前应核实这些头适用的授权，不能擅自更改许可或假定整个上游仓库使用同一许可。 |
| nolibc | KernelSU-Next 内含 Linux v6.18 nolibc 头文件，保留逐文件 SPDX 和[上游来源说明](drivers/kernelsu/preinit/runner/nolibc/README.md)。本适配的手工 Hook 配置不构建 preinit runner。 |

保留全部原有版权、许可证、SPDX、作者署名及上下游历史。不要复制 APK、签名私钥、原厂 OTA、固件或设备分区备份到公开源码。源码树内有上游安装脚本，但这个移植直接构建内置源码；不要在当前树执行该安装脚本替换移植内容。

[vendor]: https://github.com/iflytek/Kernel_OpenSource/tree/d8dd52af87099b76abaa302073c1ed6554294831
[next]: https://github.com/KernelSU-Next/KernelSU-Next/tree/e5f5ec998de88b9fc43c62cff8f7ae12d3f4800a
[next-license]: https://github.com/KernelSU-Next/KernelSU-Next/blob/e5f5ec998de88b9fc43c62cff8f7ae12d3f4800a/LICENSE

## 提交改动

1. 注释、构建工具、功能改动分开提交。注释只手工精简，保留所有权、锁、错误及启动顺序等约束；不要批量移除注释、禁用配置行或上游许可文字。
2. 说明变更影响的板型和完整厂商版本。内核改动附主机测试、构建结果和模块 ABI 复核；启动阶段和授权路径修改需另外验证真机。上游 Android Common Kernel 的规则与本仓库发布规则分开。
3. 检查 `git diff --check`。提交前逐项查看暂存列表，不要整目录打包工作区，也不要强制添加忽略的生成文件。

## 对外发布前

- [ ] 核实 KernelSU-Next UAPI 的许可边界；记录依据，不用改写版权或 SPDX 规避。
- [ ] 从正确的上游基线整理独立提交。记录实际的下游源码提交 ID；如使用浅克隆，检查是否需要补齐上游历史。当前仅准备工作树，没有创建提交、标签、公开仓库或推送。
- [ ] 检查暂存树只包含源码、构建／验证脚本、配置、文档及许可。排除 `out/`、`.config`、缓存、模块和镜像二进制、证书私钥、OTA URL 参数、设备序列号、分区备份与原始诊断日志。
- [ ] 在干净 `O=` 目录构建并跑主机回归；核对所有导出 CRC、目标模块依赖、启动头、每项原厂资源和输入／输出哈希。清洁构建和真机启动结论分别记录。
- [ ] 如需发布二进制，提供与该二进制对应的完整源码、构建配置和脚本，记录编译器、源码提交、目标 OTA、镜像 SHA-256 及限制。不要将先前文件宣称为此次整理后的重新构建。
- [ ] 原厂 ramdisk、DTB、Rockchip 资源并不会因内核开源自动获得再分发授权。未经核实，不发布含这些内容的整张镜像，仅发布源码和本地打包工具。
- [ ] 不把静态结果标为“真机已验证”。没有在不依赖正常 Android 启动的情况下验证回退，就不要推荐直接在主力机上试刷。
