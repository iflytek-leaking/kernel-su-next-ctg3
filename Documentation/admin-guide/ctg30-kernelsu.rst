CTG30 SSD：构建与修改指南
=============================

适用范围
--------

目标是讯飞 T20 Pro 的 RK3588S **CTG30 SSD v10/v11**，厂商系统
``iFLY_V2.09.2.2461``（设置显示 ``iFLY_V2.09.2``，内部构建
``eng.root.20261103.034726``）。以设备树的
``rockchip,rk3588s-tablet-ctg30-ssd-v10`` 或
``rockchip,rk3588s-tablet-ctg30-ssd-v11`` 为准；不能只看 Android 产品代号 ``ctg3``。已有静态验证，不代表 v10/v11 实机启动通过。

``iFLY_V2.09.1.2436``、``iFLY_V2.08.9.2387`` 和 ``iFLY_V2.08.6.2314``
的原厂内核导出符号 ABI 相同，但原厂 ramdisk 不同，``2.08.6.2314``
的设备树和资源区也不同。不要跨版本使用完整启动镜像。CTG3 v1 的
裸内核构建流程另见 :doc:`ctg3-kernelsu`。

构建裸内核
----------

在 ARM64 Linux 上准备 Clang/LLD/LLVM 17（静态验证使用 17.0.6）、主机 C
编译器、make、flex、bison、bc、Perl、Python 3.10+、gzip 和常规内核构建依赖
（如 OpenSSL 开发头文件）。生成内置内核头文件归档时另需 cpio、tar、xz；
此配置的 ``IKHEADERS=m`` 不把该归档放进裸内核。未验证其他主机架构及
工具链组合。选择无空格的源码／输出路径和新的 ``O=`` 目录，从仓库根目录运行::

    export PATH="/usr/lib/llvm-17/bin:$PATH"
    make O=out/ctg30 ARCH=arm64 LLVM=1 LLVM_IAS=1 ctg30_ssd_ksu_defconfig
    make -j2 O=out/ctg30 ARCH=arm64 LLVM=1 LLVM_IAS=1 Image
    make -s O=out/ctg30 ARCH=arm64 LLVM=1 LLVM_IAS=1 kernelrelease

内存不足时用 ``-j1``，并在上述 make 调用中加入 ``LD='ld.lld --threads=1'``。
不要运行 vendored 的上游安装脚本；构建直接使用仓库内固定的 KernelSU-Next
源码，不拉取 Git 历史、不替换源码。``ctg30_ssd_ksu_defconfig`` 在验证工具链
下能生成与原静态验证构建逐字节相同的配置。源码树、编译器、时间、用户和主机名
都会影响构建产物；不要将配置相同等同于内核二进制逐字节可复现。

产物是 ``out/ctg30/arch/arm64/boot/Image``、``out/ctg30/vmlinux`` 和
``out/ctg30/vmlinux.symvers``；裸 ``Image`` 不能直接刷入 ``boot``。
保留空的 ``.scmversion``、``CONFIG_LOCALVERSION=""``、关闭自动版本后缀，
目标内核 release 为 ``5.10.66``。同时保留 ``CONFIG_MODVERSIONS=y``。
若构建中断，某些对象可能缺少 ``__crc_*`` 后处理；从干净的输出目录重新构建，
不要用关闭模块校验、强制加载或手工填 CRC 解决。

重打包与回退
------------

以下操作仅在主机文件上运行，不刷机。自行准备有权使用的、对应版本的原厂
Android boot v2 文件，将下面的 ``stock`` 改成它的路径。重打包工具只接受
SHA-256 为 ``874ba63258a664c012938563aea9a87acbf9799c2f64f5df56155ed7bcc6f675``
的原厂文件。不要把设备上修改过的 ``boot`` 或其他版本的 OTA 当成输入。

在打包前对照原厂 ABI；在打包后重新读取并验证最终文件::

    stock=/path/to/verified-stock-boot.img
    out=out/ctg30
    image=$out/arch/arm64/boot/Image
    python3 scripts/ctg30_verify_abi.py --stock "$stock" \
        --symvers "$out/vmlinux.symvers" &&
    python3 scripts/ctg30_boot_image.py --stock "$stock" --kernel "$image" \
        --output "$out/boot-ctg30.img" --report "$out/boot-audit.json" &&
    python3 scripts/ctg30_boot_image.py --stock "$stock" --kernel "$image" \
        --verify "$out/boot-ctg30.img" &&
    sha256sum "$out/boot-ctg30.img"

ABI 工具比较原厂文件与同一构建的 ``vmlinux.symvers``；不检查设备上的模块文件，
也不替代验证候选 ELF、裸内核与符号表确实来自同一次构建。任何一步失败都不要
使用其输出。

默认打包仅替换裸内核、更新内核长度与 v2 头部 SHA-1。原厂 ramdisk、Rockchip
资源区（含两套板级 DTB）、拼接 DTB、启动参数与装载字段保留；输出补零到原厂
文件长度 45,494,272 字节，内核内存足迹不得超过原厂值。不要给 v10/v11 通用
候选使用实测 v11 扩容选项，不要借用 CTG3 v1 自编设备树，也不要将头部 SHA-1
当成厂商 AVB 签名。系统、引导程序、分区表和 recovery 都不是该镜像的写入目标。

已完成的静态基线：原厂 13,111 个导出符号、CRC、类型及命名空间相符；v11
实机三项模块的依赖曾作交叉核对。ABI、头部校验和分区大小不能验证 Android
PID 1、硬件驱动或开机时序。KernelSU 早期初始化或 ``init.rc`` 代理出错时，
当前实现可以把错误返回给 PID 1，不能排除卡开机或反复重启。
**没有验证救援路径前不要在主力机试刷。** 确认设备允许启动自定义镜像，备份当前设备的 ``boot``
并将备份存到另一台主机，同时单独保留正确版本的原厂镜像。当前设备的 ramdisk
可能已经修改，两份备份不能互相代替。有 recovery 分区不等于已验证可进入和回写；
不要假设设备有自动切换的 A/B 槽位。修改启动镜像也可能导致增量 OTA 拒绝安装。

修改边界
--------

* **手工 Hook。** ``drivers/kernelsu/core/``、``hook/`` 和 ``runtime/``
  负责早期 LSM 注册及 PID 1 初始化。调用点在 ``fs/exec.c``、``fs/open.c``、
  ``fs/stat.c``、``fs/read_write.c``、``drivers/input/input.c`` 与
  ``kernel/reboot.c``。保留 native/compat 参数类型、正常 VFS/LSM 检查和文件
  引用的所有权。不要把 setuid 副作用提前到凭据提交前，也不要在 rename 锁内
  做 KernelSU Manager APK 的文件查询。core-ready 与 runtime-ready 分阶段发布；共享的
  zygote fallback task work 只能入队一次。
* **启动脚本。** 手工模式不使用上游 preinit runner。``init.rc`` 代理以打开的
  ``struct file`` 为单位管理偏移和原始操作表；关闭时要在 VFS 的 ``fops_put``
  之前还原原始操作表，不让读失败或短读破坏文件偏移。
* **SELinux。** ``drivers/kernelsu/selinux/`` 在原生 ``policy_mutex`` 下操作
  独立策略副本，再通过原生 load/commit 发布；不要修改或浅拷贝已发布的策略。
  保留 ``security/selinux/ss/`` 的清理、长度边界及 Android 标志往返处理。
  ``CONFIG_SECURITY_SELINUX=y`` 不等于运行时 Enforcing；此流程不改变原厂
  头部命令行，也不借关闭验证或 SELinux 排查启动问题。
* **凭据与 ABI。** ``feature/sucompat.c``、``policy/app_profile.c`` 应在凭据
  提交前完成文件名分配、组和域的准备，保留 manager 签名和 UID 权限检查。
  不要开启调试或关掉 manager／策略检查来消除错误。Clang 17 启用 per-task
  canary 的同时，保留原厂模块依赖的 ``__stack_chk_guard`` 全局导出。
* **配置与设备树。** 从独立的 ``O=`` 目录开始；用相同的 ``ARCH``、``LLVM`` 和
  ``LLVM_IAS`` 参数运行 ``menuconfig``（需要 ncurses 开发库），或用
  ``scripts/config --file <O目录>/.config`` 修改单项，再运行 ``olddefconfig``。
  用 ``scripts/diffconfig`` 对照之前的配置，确认内置手工 Hook、NVMe/PCIe、
  initrd、文件系统等没有意外变化。要更新仓库预设，先用 ``savedefconfig`` 生成
  供审阅的预设，再在另一个空输出目录加载它并核对最终配置。原厂设备树和资源是
  构建外输入，不在这个流程里编译或修改。Kconfig 中的 ``# CONFIG_* is not set``
  是有效的配置文本，不属于注释清理范围。

改注释时逐处检查差异，保留许可证、版权、工具标记和锁／所有权／时序说明。
改配置或代码后重新构建，运行以下主机测试，并重新做 ABI、拆包、资源和哈希复核::

    python3 tools/testing/selftests/kernelsu/ctg3_policy_test.py
    python3 tools/testing/selftests/kernelsu/ctg3_manual_rc_test.py
    python3 tools/testing/selftests/kernelsu/ctg3_profile_test.py
    CTG30_STOCK_BOOT="$stock" python3 tools/testing/selftests/kernelsu/ctg30_boot_image_test.py

不提供 ``CTG30_STOCK_BOOT`` 时，仅跳过原厂文件往返测项。主机测试使用 C 函数提取
及测试替身，不能替代上板启动测试。实机反馈应标清板型、厂商完整版本、镜像
SHA-256、是否有备份及起不来的阶段；不要上报序列号、账号信息或完整分区内容。
