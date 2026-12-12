CTG3 KernelSU-Next legacy port
=============================

Scope and safety
----------------

This port targets the Android 12 vendor Linux 5.10.66 tree at base commit
``d8dd52af8`` and the CTG3 v1 device tree (``rockchip/ctg3-v1.dtb``).
The KernelSU source is vendored from the KernelSU-Next legacy branch at
``e5f5ec998de88b9fc43c62cff8f7ae12d3f4800a``.  Its fixed version is
33327 and its tag is ``legacy-e5f5ec998de8``; Kbuild does not fetch upstream
or rewrite kernel sources.

The supported integration is built-in manual hooks, not a loadable module,
kprobe/tracepoint mode, or syscall-table patching.  Those inherited upstream
paths have not been validated by this port.  This guide does not cover CTG30 SSD
variants; see :doc:`ctg30-kernelsu` for their separate build and packaging flow.

The port does not disable global SELinux enforcement and keeps manager APK
signature checking, UID authorization, root profiles, and normal LSM permission
checks.  The inherited vendor configuration has SELinux development support;
initial enforcement depends on the boot command line and Android init/policy.
Check the actual device with ``getenforce``; the generated configuration alone
does not prove Enforcing.  Like upstream KernelSU, this port creates a dedicated
permissive ``ksu`` domain for authorized root tasks; this is not global SELinux
permissive mode.
Do not enable KSU_DEBUG, KSU_DISABLE_MANAGER, or KSU_DISABLE_POLICY as a way of
working around a boot or authorization failure.

The produced ``Image`` is a raw ARM64 kernel.  It is NOT a boot.img, an
AnyKernel package, an AVB-signed image, or a directly flashable installer.
This work does not flash partitions or change the running device.

Reproduce the build
-------------------

The build helper uses an out-of-tree output directory and never flashes::

    LLVM_BIN=/usr/lib/llvm-17/bin JOBS=2 \
        bash scripts/build-ctg3-ksu.sh config
    LLVM_BIN=/usr/lib/llvm-17/bin JOBS=2 \
        bash scripts/build-ctg3-ksu.sh driver
    LLVM_BIN=/usr/lib/llvm-17/bin JOBS=2 \
        bash scripts/build-ctg3-ksu.sh dtbs
    LLVM_BIN=/usr/lib/llvm-17/bin JOBS=2 \
        bash scripts/build-ctg3-ksu.sh image

The tested toolchain is Ubuntu Clang/LLD 17.0.6 on an ARM64 build host.
Install the corresponding LLVM tools plus make, flex, bison, bc and the
usual kernel host-build dependencies.  The helper checks the main tools.
``LLVM_BIN`` can name another compatible toolchain's bin directory;
``OUT_DIR`` and ``BASE_DEFCONFIG`` override the output path and stock config.
The default config is ``rockchip_defconfig`` followed by
``arch/arm64/configs/ctg3_ksu.config`` and ``olddefconfig``.  Each invocation
recreates this configuration, so use an appropriate stock device defconfig
rather than depending on unsaved edits in the output .config.

On a memory-constrained build host, ``JOBS=1`` limits make concurrency but
not the linker's own worker threads.  Set ``LLD_THREADS=1`` to pass
``LD='ld.lld --threads=1'`` to every Kbuild invocation without disabling
kernel features or debug information::

    LLVM_BIN=/usr/lib/llvm-17/bin JOBS=1 LLD_THREADS=1 \
        bash scripts/build-ctg3-ksu.sh image

Required configuration::

    CONFIG_KSU=y
    CONFIG_KSU_MANUAL_HOOK=y
    CONFIG_SECURITY_SELINUX=y
    # CONFIG_KSU_DEBUG is not set
    # CONFIG_KSU_DISABLE_MANAGER is not set
    # CONFIG_KSU_DISABLE_POLICY is not set
    # CONFIG_KSU_KPROBES_HOOK is not set
    # CONFIG_KSU_SYSCALL_TABLE_HOOK is not set

The ``driver`` target also compiles SELinux and all manual hook call sites.
The ``dtbs`` target intentionally builds only ``rockchip/ctg3-v1.dtb``.
The separate CTG30 SSD device tree has an existing include-path problem;
its status is not a failure of the CTG3 v1 target and is not repaired here.

Interrupted incremental builds
------------------------------

The vendor Kbuild writes an object's dependency/command record before its
module-version postprocessing has completed.  An interrupted or failed build
can therefore leave a compiled object that an incremental build accepts even
though its exported symbols still have undefined ``__crc_*`` references.
A leftover ``.tmp_<object>.ver`` file is a useful diagnostic clue, not proof
of a genksyms parser or source-declaration defect.  Check the actual object
with ``llvm-nm`` and preserve the failed build's log before taking action.

This happened to ``block/blk-mq-sched.o`` and ``net/xfrm/xfrm_user.o`` in the
existing output tree.  Backing up and invalidating only those generated
objects and their matching ``.<object>.o.cmd`` records, then rebuilding them
through ordinary Kbuild, generated all five missing CRCs.  Neither subsystem's
source declarations were changed.  The historical reason that the old
postprocessing stopped is not known.  Merely deleting a temporary ``.ver``
file, rerunning an up-to-date object target, or suppressing the linker error
does not repair the object.

For an output tree with unknown build history, use a fresh ``OUT_DIR`` instead
of reusing suspect objects, for example::

    LLVM_BIN=/usr/lib/llvm-17/bin JOBS=1 OUT_DIR=out/ctg3-clean \
        bash scripts/build-ctg3-ksu.sh image

Keep ``CONFIG_MODVERSIONS=y`` and match vendor modules to the rebuilt kernel.
Do not use ``-fPIC``, remove exports, or disable version checking to mask
undefined CRCs.  The validation reported for this port used the existing
out-of-tree build with the two affected objects rebuilt; it was not a second
clean-from-empty full build.

Integration details
-------------------

* execve/execveat use the normal C process-context path.  The bridge carries
  the real native/compat ``user_arg_ptr`` layout.  Authorized ``su`` requests
  allocate a replacement ``struct filename`` and release the old reference
  only after success.  Missing ksud falls back to sh for initial installation;
  allocation, path, or root-profile errors are returned instead of ignored.
* Access/stat hooks keep UID authorization and runtime-ready gates.
  The init.rc size adjustment is made to ``struct kstat`` in ``vfs_fstat``
  after successful native getattr checks.  Native and compat syscall layouts,
  overflow checks and user-copy errors remain the kernel's responsibility.
* The input hook preserves the volume-down safe-mode trigger; reboot keeps
  its original capability checks, with KernelSU's own authorization at the
  additional control entry point.
* The built-in LSM hooks register in the early LSM list, before hook storage
  becomes read-only.  They are inactive until runtime-ready.  setuid side
  effects run as task work only if the proposed credential was committed;
  rename schedules manager tracking after rename locks are released.
  Manual mode does not modify a shared seccomp filter cache.
* Core initialization and runtime readiness are separate release/acquire
  publications.  Only the real global PID 1, after the second-stage init
  trigger, can apply the base policy and initialize the KernelSU credential.
  Policy or allocation failure does not publish ready.  Later PID 1 exec,
  init.rc read and fstat paths can retry.  The zygote fallback atomically
  claims the shared post-fs-data task-work item before enqueueing it.
* The manual init.rc proxy is owned by each opened file, supports short
  reads and partial user-copy retries through its offsets, and restores the
  original file operations before final release.  Closing and reopening the
  file can attach a fresh proxy.  The optional custom rc buffer is bounded
  to 1 MiB and retained for the boot; it must be a root-owned regular file
  without group/other write permission.
* Manual mode uses traditional init.rc integration, never the inherited
  preinit runner.  The unconnected ADB-root and AVC-spoof feature handlers
  are not advertised/initialized in this mode.

SELinux policy ownership
------------------------

The vendor 5.10 tree uses RCU-published ``struct selinux_policy`` objects.
A shallow policy copy would share policydb storage and sidtab/map lifetimes;
this port does not use partial copies or manually publish/free policies.

Under the native ``policy_mutex``, the active policydb is serialized and
read into a completely independent temporary policydb.  Mutation happens
only on that unpublished copy.  Exact checked serialization has a 64 MiB
limit.  A successful mutation is serialized and passed through the kernel's
``security_load_policy`` and ``selinux_policy_commit``.  Native SID conversion,
boolean preservation, mapping, sequence numbers, RCU grace periods, old-policy
freeing, and AVC/userspace notifications stay in the native lifecycle.
There is no fallible step between successful native load preparation and
commit.  An uninitialized/null policy is rejected.

Mutation helpers return 0/-errno.  Optional missing/invalid symbols (-EINVAL)
retain batch compatibility.  Memory allocation and internal failures abort
and destroy the entire temporary policy, without installing partial changes.
Type/role/attribute/constraint/permissive bitmap failures are checked, as are
AV and extended-permission mutations.  Filename-transition updates split a
source out of a shared bitmap rather than changing other sources' rules.
The upstream default xperm grants retain their four original file classes.

Small native SELinux fixes make read-failure cleanup safe and serialization
bounded, preserve Android netlink policy flags on round trip, and fix the
hashtab duplication error path's allocator mismatch.  No global enforcement
or authorization check is removed.

The host regression fixture can be run without a device or root::

    python3 tools/testing/selftests/kernelsu/ctg3_policy_test.py

It extracts the actual C helpers from this working tree, compiles them against
small test doubles, and injects allocation failures.  It checks serializer
bounds/counting, new-type and role bitmap failure cleanup, constraint bitmap
failure propagation, shared-source filename-transition split/merge/OOM
behavior, and truncated/overflow/NUL/wildcard batch parser cases.  These are
host helper regressions, not kernel fault injection or proof that native
policy load/RCU/concurrency is correct on the device.

The manual init.rc proxy has a separate host fixture::

    python3 tools/testing/selftests/kernelsu/ctg3_manual_rc_test.py

It extracts the actual read/read_iter/install/release helpers and proxy layout.
Small VFS/uaccess/allocator doubles exercise short reads, independent file
positions, close/reopen, partial copies and fault retries, empty append data,
non-init delegation, installation failures, and restoring the original fops
before release.  It does not test real PID 1 startup, VFS concurrency, or kernel
module-owner references.

Root-profile precommit failures have a third host fixture::

    python3 tools/testing/selftests/kernelsu/ctg3_profile_test.py

It extracts the actual supplementary-group, SELinux-domain and credential
commit helpers.  Allocation failures, invalid groups and failed domain
resolution must release the temporary credentials/profile reference without
committing credentials or invoking post-commit side effects.  Success and the
init-domain failure path are also checked.  A one-entry supplementary root
group list ``[0]`` is allocated and installed like any other group list; it
must not be replaced by an empty static list.  The regression checks both its
actual group content with a nonzero primary GID and its allocation-failure
rollback.  These test doubles do not model
kernel credential RCU, real seccomp filters, namespaces, or device startup.
The error rollback covers group/domain preparation before commit; it does not
make later namespace operations or a failed exec transactional.

All three fixtures accept ``CC`` (including compiler flags), for example::

    CC='cc -fsanitize=undefined -fno-sanitize-recover=all' \
        python3 tools/testing/selftests/kernelsu/ctg3_manual_rc_test.py

Vendor build compatibility fixes
--------------------------------

The original vendor source requires small Clang/out-of-tree fixes unrelated
to the root model: parse distro LLD's version banner correctly, use a proper
``(void)`` function prototype in Mali400, and make three vendor driver include
paths relative to ``srctree`` (VL53L0X, VI5300, Marvell WLAN).  No driver is
disabled to make the build succeed.

Runtime validation still required
---------------------------------

A successful object build and Image link are not a successful device boot.
This port has not been flashed or runtime-tested on the target board.  Before
any flashing, obtain the exact stock boot/vendor_boot/dtbo, boot header,
partition and AVB requirements, matching vendor modules, and a known working
recovery/restore method.  Do not substitute a CTG30 DTB or overwrite the stock
boot image without these prerequisites.

On a controlled test boot, verify at least:

* the board boots normally and SELinux reports Enforcing;
* the early KernelSU LSM registered and the real PID 1 policy/credentials
  initialization succeeded exactly as intended;
* an official matching legacy Next Manager APK passes the unchanged signature
  check, is detected, and can install a compatible ksud on first installation;
* an unapproved app cannot gain root, while an approved app follows its profile;
* native and 32-bit compat su/access/stat/exec behavior, ksud-missing fallback,
  and failed-exec behavior remain correct;
* post-fs-data, services, boot-completed and the volume-down safe mode work;
* init.rc short reads, failed copies, close/reopen, policy mutation OOM,
  malformed batches and concurrent policy reloads do not publish partial
  policies or corrupt file/SID lifetimes.

The code permits retries after allocation failure, but cannot guarantee that
Android init itself will retry a failed read/fstat.  The manager FD installed
at UID transition is close-on-exec; an unusual exec-based app launcher may
need the normal reboot-control path permitted by its seccomp policy or a
manager restart.  This port intentionally does not weaken shared seccomp
filters to mask that limitation.  ``statx(AT_EMPTY_PATH)``/readv-only init
parsers and custom boot flows outside the documented read/fstat path have not
been validated.  Module/dynamic hook modes and late-load failure unwinding
remain outside this built-in manual target.
