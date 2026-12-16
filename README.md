# CTG30 SSD / KernelSU-Next 内核适配

这是基于 [讯飞 RK3588S Android 12 内核][vendor-base]（Linux 5.10.66）的源码适配，不是讯飞或 KernelSU-Next 的官方发行版。内置 [KernelSU-Next legacy][ksu-base] `33327`，使用手工 Hook。

| 目标 | 验证范围 |
| --- | --- |
| 讯飞 T20 Pro，CTG30 SSD v10/v11，`iFLY_V2.09.2.2461` | 构建、原厂模块 ABI、Android boot v2 重打包均已做静态验证；未在任一板上启动测试。 |
| CTG3 v1 | 单独的[构建与移植记录](Documentation/admin-guide/ctg3-kernelsu.rst)，不是 CTG30 的刷入目标。 |
| 其他 iFLY 版本或机型 | 不支持直接复用 `2.09.2.2461` 的整张启动镜像。Android 的 `ctg3` 产品代号不能单独作为硬件判据。 |

在装有 Clang/LLD 17 的 ARM64 Linux 主机上，从仓库根目录执行：

```sh
export PATH="/usr/lib/llvm-17/bin:$PATH"
make O=out/ctg30 ARCH=arm64 LLVM=1 LLVM_IAS=1 ctg30_ssd_ksu_defconfig
make -j2 O=out/ctg30 ARCH=arm64 LLVM=1 LLVM_IAS=1 Image
```

`Image` 是裸内核，不能直接当 `boot` 分区镜像。原厂输入、构建依赖、ABI 复核、重打包及修改边界见[构建与修改指南](Documentation/admin-guide/ctg30-kernelsu.rst)。提交和发布前请读[贡献与发布清单](CONTRIBUTING.md)。**未验证独立回退路径之前，不建议在主力机上试刷。**

## GitHub Actions

[CTG30 kernel build](.github/workflows/ctg30-kernel.yml) 在推送或提 PR 到 `main` 时运行，也可以在 Actions 页面手动触发。它在 Ubuntu ARM64 上运行主机测试并用 Clang/LLD 17 构建，在运行页的 **Artifacts** 提供裸 `Image`、构建配置、`vmlinux.symvers`、构建信息和 SHA-256 校验文件，保留 7 天。

KernelSU 使用 **built-in** 模式。CI 只构建 `Image`，核对 `vmlinux` 中的内置符号，保留厂商网卡的模块配置，不编译、安装或上传 `.ko`。CI 用固定摘要校验原厂 13,111 个导出符号的名称、CRC、导出类别和命名空间，不读取原厂固件或设备模块。此检查不等于真机加载测试；CI 不生成刷机包。

Linux 内核的许可见 [COPYING](COPYING)，各组件保留上游的许可证、SPDX 和版权说明。来源与待核实的 UAPI 许可见[发布清单](CONTRIBUTING.md#来源和许可)。本适配不附目标设备的原厂 OTA、启动镜像、分区备份或管理器 APK。

[vendor-base]: https://github.com/iflytek/Kernel_OpenSource/tree/d8dd52af87099b76abaa302073c1ed6554294831
[ksu-base]: https://github.com/KernelSU-Next/KernelSU-Next/tree/e5f5ec998de88b9fc43c62cff8f7ae12d3f4800a

---

以下保留上游 Android Common Kernel 的补丁提交流程，不是本适配项目的发布规则。

# How do I submit patches to Android Common Kernels

1. BEST: Make all of your changes to upstream Linux. If appropriate, backport to the stable releases.
   These patches will be merged automatically in the corresponding common kernels. If the patch is already
   in upstream Linux, post a backport of the patch that conforms to the patch requirements below.
   - Do not send patches upstream that contain only symbol exports. To be considered for upstream Linux,
additions of `EXPORT_SYMBOL_GPL()` require an in-tree modular driver that uses the symbol -- so include
the new driver or changes to an existing driver in the same patchset as the export.
   - When sending patches upstream, the commit message must contain a clear case for why the patch
is needed and beneficial to the community. Enabling out-of-tree drivers or functionality is not
not a persuasive case.

2. LESS GOOD: Develop your patches out-of-tree (from an upstream Linux point-of-view). Unless these are
   fixing an Android-specific bug, these are very unlikely to be accepted unless they have been
   coordinated with kernel-team@android.com. If you want to proceed, post a patch that conforms to the
   patch requirements below.

# Common Kernel patch requirements

- All patches must conform to the Linux kernel coding standards and pass `script/checkpatch.pl`
- Patches shall not break gki_defconfig or allmodconfig builds for arm, arm64, x86, x86_64 architectures
(see  https://source.android.com/setup/build/building-kernels)
- If the patch is not merged from an upstream branch, the subject must be tagged with the type of patch:
`UPSTREAM:`, `BACKPORT:`, `FROMGIT:`, `FROMLIST:`, or `ANDROID:`.
- All patches must have a `Change-Id:` tag (see https://gerrit-review.googlesource.com/Documentation/user-changeid.html)
- If an Android bug has been assigned, there must be a `Bug:` tag.
- All patches must have a `Signed-off-by:` tag by the author and the submitter

Additional requirements are listed below based on patch type

## Requirements for backports from mainline Linux: `UPSTREAM:`, `BACKPORT:`

- If the patch is a cherry-pick from Linux mainline with no changes at all
    - tag the patch subject with `UPSTREAM:`.
    - add upstream commit information with a `(cherry picked from commit ...)` line
    - Example:
        - if the upstream commit message is
```
        important patch from upstream

        This is the detailed description of the important patch

        Signed-off-by: Fred Jones <fred.jones@foo.org>
```
>- then Joe Smith would upload the patch for the common kernel as
```
        UPSTREAM: important patch from upstream

        This is the detailed description of the important patch

        Signed-off-by: Fred Jones <fred.jones@foo.org>

        Bug: 135791357
        Change-Id: I4caaaa566ea080fa148c5e768bb1a0b6f7201c01
        (cherry picked from commit c31e73121f4c1ec41143423ac6ce3ce6dafdcec1)
        Signed-off-by: Joe Smith <joe.smith@foo.org>
```

- If the patch requires any changes from the upstream version, tag the patch with `BACKPORT:`
instead of `UPSTREAM:`.
    - use the same tags as `UPSTREAM:`
    - add comments about the changes under the `(cherry picked from commit ...)` line
    - Example:
```
        BACKPORT: important patch from upstream

        This is the detailed description of the important patch

        Signed-off-by: Fred Jones <fred.jones@foo.org>

        Bug: 135791357
        Change-Id: I4caaaa566ea080fa148c5e768bb1a0b6f7201c01
        (cherry picked from commit c31e73121f4c1ec41143423ac6ce3ce6dafdcec1)
        [joe: Resolved minor conflict in drivers/foo/bar.c ]
        Signed-off-by: Joe Smith <joe.smith@foo.org>
```

## Requirements for other backports: `FROMGIT:`, `FROMLIST:`,

- If the patch has been merged into an upstream maintainer tree, but has not yet
been merged into Linux mainline
    - tag the patch subject with `FROMGIT:`
    - add info on where the patch came from as `(cherry picked from commit <sha1> <repo> <branch>)`. This
must be a stable maintainer branch (not rebased, so don't use `linux-next` for example).
    - if changes were required, use `BACKPORT: FROMGIT:`
    - Example:
        - if the commit message in the maintainer tree is
```
        important patch from upstream

        This is the detailed description of the important patch

        Signed-off-by: Fred Jones <fred.jones@foo.org>
```
>- then Joe Smith would upload the patch for the common kernel as
```
        FROMGIT: important patch from upstream

        This is the detailed description of the important patch

        Signed-off-by: Fred Jones <fred.jones@foo.org>

        Bug: 135791357
        (cherry picked from commit 878a2fd9de10b03d11d2f622250285c7e63deace
         https://git.kernel.org/pub/scm/linux/kernel/git/foo/bar.git test-branch)
        Change-Id: I4caaaa566ea080fa148c5e768bb1a0b6f7201c01
        Signed-off-by: Joe Smith <joe.smith@foo.org>
```


- If the patch has been submitted to LKML, but not accepted into any maintainer tree
    - tag the patch subject with `FROMLIST:`
    - add a `Link:` tag with a link to the submittal on lore.kernel.org
    - add a `Bug:` tag with the Android bug (required for patches not accepted into
a maintainer tree)
    - if changes were required, use `BACKPORT: FROMLIST:`
    - Example:
```
        FROMLIST: important patch from upstream

        This is the detailed description of the important patch

        Signed-off-by: Fred Jones <fred.jones@foo.org>

        Bug: 135791357
        Link: https://lore.kernel.org/lkml/20190619171517.GA17557@someone.com/
        Change-Id: I4caaaa566ea080fa148c5e768bb1a0b6f7201c01
        Signed-off-by: Joe Smith <joe.smith@foo.org>
```

## Requirements for Android-specific patches: `ANDROID:`

- If the patch is fixing a bug to Android-specific code
    - tag the patch subject with `ANDROID:`
    - add a `Fixes:` tag that cites the patch with the bug
    - Example:
```
        ANDROID: fix android-specific bug in foobar.c

        This is the detailed description of the important fix

        Fixes: 1234abcd2468 ("foobar: add cool feature")
        Change-Id: I4caaaa566ea080fa148c5e768bb1a0b6f7201c01
        Signed-off-by: Joe Smith <joe.smith@foo.org>
```

- If the patch is a new feature
    - tag the patch subject with `ANDROID:`
    - add a `Bug:` tag with the Android bug (required for android-specific features)
