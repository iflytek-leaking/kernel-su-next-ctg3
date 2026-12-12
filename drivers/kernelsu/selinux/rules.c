#include "linux/rcupdate.h"
#include "security.h"
#include <linux/uaccess.h>
#include <linux/types.h>
#include <linux/version.h>
#include <linux/lockdep.h>
#include <linux/slab.h>
#include <linux/string.h>
#if LINUX_VERSION_CODE >= KERNEL_VERSION(4, 13, 0)
#include <uapi/linux/sched/types.h>
#elif LINUX_VERSION_CODE >= KERNEL_VERSION(4, 12, 0)
#include <linux/sched/types.h>
#else
#include <linux/sched.h>
#endif
#include <linux/stop_machine.h>

#include "uapi/selinux.h"
#include "klog.h" // IWYU pragma: keep
#include "selinux.h"
#include "sepolicy.h"
#include "ss/services.h"
#include "linux/lsm_audit.h" // IWYU pragma: keep
#include "xfrm.h"
#include "compat/kernel_compat.h"

#define ALL NULL

static DEFINE_MUTEX(ksu_rules);

static struct policydb *get_policydb(void)
{
    struct policydb *db;
#ifdef KSU_COMPAT_USE_SELINUX_STATE
#ifdef SELINUX_POLICY_INSTEAD_SELINUX_SS
    struct selinux_policy *policy = selinux_state.policy;
    db = &policy->policydb;
#else
    struct selinux_ss *ss = selinux_state.ss;
    db = &ss->policydb;
#endif
#else
    db = &policydb;
#endif
    return db;
}

#if ((!defined(KSU_COMPAT_USE_SELINUX_STATE)) || \
	LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0))
extern int avc_ss_reset(u32 seqno);
#else
extern int avc_ss_reset(struct selinux_avc *avc, u32 seqno);
#endif
// reset avc cache table, otherwise the new rules will not take effect if already denied
static void reset_avc_cache()
{
#if defined(KSU_COMPAT_USE_SELINUX_STATE) && \
	defined(SELINUX_POLICY_INSTEAD_SELINUX_SS)
	/* The published policy is immutable; its seqno was set before publish. */
	struct selinux_policy *policy = rcu_dereference_protected(
		selinux_state.policy,
		lockdep_is_held(&selinux_state.policy_mutex));
	u32 seqno = policy ? policy->latest_granting : 1;
#elif defined(KSU_COMPAT_USE_SELINUX_STATE)
	u32 seqno = selinux_state.ss ? ++selinux_state.ss->latest_granting : 1;
#else
	/* 4.9: no selinux_state; use a monotonic local sequence number. */
	static u32 ksu_avc_seqno = 1;
	u32 seqno = ++ksu_avc_seqno;
#endif

#if ((!defined(KSU_COMPAT_USE_SELINUX_STATE)) || \
	LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0))
    avc_ss_reset(seqno);
    selnl_notify_policyload(seqno);
    selinux_status_update_policyload(seqno);
#else
    struct selinux_avc *avc = selinux_state.avc;
    avc_ss_reset(avc, seqno);
    selnl_notify_policyload(seqno);
    selinux_status_update_policyload(&selinux_state, seqno);
#endif
    selinux_xfrm_notify_policyload();
}

#ifndef SELINUX_POLICY_INSTEAD_SELINUX_SS

// rwlock
#if defined(KSU_COMPAT_USE_SELINUX_STATE)
static inline rwlock_t *ksu_get_policy_rwlock(void) { return &selinux_state.ss->policy_rwlock; }
#elif defined(KSU_COMPAT_HAS_EXPORTED_POLICY_RWLOCK)
static inline rwlock_t *ksu_get_policy_rwlock(void) { extern rwlock_t policy_rwlock; return &policy_rwlock; }
#else
static inline rwlock_t *ksu_get_policy_rwlock(void) { return NULL; }
#endif

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 2, 0) || defined(KSU_COMPAT_HAS_BACKPORTED_CPUS_PTR)
static inline const cpumask_t *ksu_get_current_cpumask_t() { return current->cpus_ptr; }
#else
static inline cpumask_t *ksu_get_current_cpumask_t() { return &current->cpus_allowed; }
#endif

#endif // #ifndef SELINUX_POLICY_INSTEAD_SELINUX_SS

/* Optional vendor symbols may be absent; partial OOM mutations may not commit. */
#define KSU_APPLY_OPTIONAL(expr) do { \
	ret = (expr); \
	if (ret && ret != -EINVAL) \
		return ret; \
} while (0)

static int apply_kernelsu_rules_fn(void *ptr)
{
	struct policydb *db = ptr;
	int ret;

	ret = ksu_type(db, KERNEL_SU_DOMAIN, "domain");
	if (ret) {
		pr_err("failed to create KernelSU SELinux domain\n");
		return ret;
	}
	ret = ksu_permissive(db, KERNEL_SU_DOMAIN);
	if (ret) {
		pr_err("failed to mark KernelSU SELinux domain permissive\n");
		return ret;
	}
	ret = ksu_type(db, KERNEL_SU_FILE, "file_type");
	if (ret) {
		pr_err("failed to create KernelSU SELinux file type\n");
		return ret;
	}
	ret = ksu_typeattribute(db, KERNEL_SU_FILE, "mlstrustedobject");
	if (ret) {
		pr_err("failed to mark KernelSU SELinux file type\n");
		return ret;
	}
	ret = ksu_allow(db, "domain", KERNEL_SU_FILE, ALL, ALL);
	if (ret) {
		pr_err("failed to install required KernelSU file grants\n");
		return ret;
	}
	ret = ksu_allow(db, KERNEL_SU_DOMAIN, ALL, ALL, ALL);
	if (ret) {
		pr_err("failed to install required KernelSU SELinux grants\n");
		return ret;
	}

	KSU_APPLY_OPTIONAL(ksu_typeattribute(db, KERNEL_SU_DOMAIN, "mlstrustedsubject"));
	KSU_APPLY_OPTIONAL(ksu_typeattribute(db, KERNEL_SU_DOMAIN, "netdomain"));
	KSU_APPLY_OPTIONAL(ksu_typeattribute(db, KERNEL_SU_DOMAIN, "bluetoothdomain"));

	if (db->policyvers >= POLICYDB_VERSION_XPERMS_IOCTL) {
		KSU_APPLY_OPTIONAL(ksu_allowxperm(db, KERNEL_SU_DOMAIN, ALL, "blk_file", ALL));
		KSU_APPLY_OPTIONAL(ksu_allowxperm(db, KERNEL_SU_DOMAIN, ALL, "fifo_file", ALL));
		KSU_APPLY_OPTIONAL(ksu_allowxperm(db, KERNEL_SU_DOMAIN, ALL, "chr_file", ALL));
		KSU_APPLY_OPTIONAL(ksu_allowxperm(db, KERNEL_SU_DOMAIN, ALL, "file", ALL));
	}

    // we need to save allowlist in /data/adb/ksu
    KSU_APPLY_OPTIONAL(ksu_allow(db, "kernel", "adb_data_file", "dir", ALL));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "kernel", "adb_data_file", "file", ALL));
    // we need to search /data/app
    KSU_APPLY_OPTIONAL(ksu_allow(db, "kernel", "apk_data_file", "file", "open"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "kernel", "apk_data_file", "dir", "open"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "kernel", "apk_data_file", "dir", "read"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "kernel", "apk_data_file", "dir", "search"));
    // we may need to do mount on shell
    KSU_APPLY_OPTIONAL(ksu_allow(db, "kernel", "shell_data_file", "file", ALL));
    // we need to read /data/system/packages.list
    KSU_APPLY_OPTIONAL(ksu_allow(db, "kernel", "kernel", "capability", "dac_override"));
    // Android 10+:
    // http://aospxref.com/android-12.0.0_r3/xref/system/sepolicy/private/file_contexts#512
    KSU_APPLY_OPTIONAL(ksu_allow(db, "kernel", "packages_list_file", "file", ALL));
    // Kernel 4.4
    KSU_APPLY_OPTIONAL(ksu_allow(db, "kernel", "packages_list_file", "dir", ALL));
    // Android 9-:
    // http://aospxref.com/android-9.0.0_r61/xref/system/sepolicy/private/file_contexts#360
    KSU_APPLY_OPTIONAL(ksu_allow(db, "kernel", "system_data_file", "file", ALL));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "kernel", "system_data_file", "dir", ALL));
    // our ksud triggered by init
    KSU_APPLY_OPTIONAL(ksu_allow(db, "init", "adb_data_file", "file", ALL));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "init", "adb_data_file", "dir", ALL)); // #1289
    KSU_APPLY_OPTIONAL(ksu_allow(db, "init", KERNEL_SU_DOMAIN, ALL, ALL));
    // we need to umount modules in zygote
    KSU_APPLY_OPTIONAL(ksu_allow(db, "zygote", "adb_data_file", "dir", "search"));

    // copied from Magisk rules
    // suRights
    KSU_APPLY_OPTIONAL(ksu_allow(db, "servicemanager", KERNEL_SU_DOMAIN, "dir", "search"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "servicemanager", KERNEL_SU_DOMAIN, "dir", "read"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "servicemanager", KERNEL_SU_DOMAIN, "file", "open"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "servicemanager", KERNEL_SU_DOMAIN, "file", "read"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "servicemanager", KERNEL_SU_DOMAIN, "process", "getattr"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "process", "sigchld"));

    // allowLog
    KSU_APPLY_OPTIONAL(ksu_allow(db, "logd", KERNEL_SU_DOMAIN, "dir", "search"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "logd", KERNEL_SU_DOMAIN, "file", "read"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "logd", KERNEL_SU_DOMAIN, "file", "open"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "logd", KERNEL_SU_DOMAIN, "file", "getattr"));

    // dumpsys, send fd
    KSU_APPLY_OPTIONAL(ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "fd", "use"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "fifo_file", "write"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "fifo_file", "read"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "fifo_file", "open"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "fifo_file", "getattr"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "unix_stream_socket", "read"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "unix_stream_socket", "write"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "unix_stream_socket", "connectto"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "unix_stream_socket", "getopt"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "unix_stream_socket", "getattr"));

    // use memfd created by su domain
    KSU_APPLY_OPTIONAL(ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "memfd_file", "execute"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "memfd_file", "getattr"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "memfd_file", "map"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "memfd_file", "read"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "memfd_file", "write"));

    // bootctl
    KSU_APPLY_OPTIONAL(ksu_allow(db, "hwservicemanager", KERNEL_SU_DOMAIN, "dir", "search"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "hwservicemanager", KERNEL_SU_DOMAIN, "file", "read"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "hwservicemanager", KERNEL_SU_DOMAIN, "file", "open"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "hwservicemanager", KERNEL_SU_DOMAIN, "process", "getattr"));

    // For mounting loop devices, mirrors, tmpfs
    KSU_APPLY_OPTIONAL(ksu_allow(db, "kernel", ALL, "file", "read"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "kernel", ALL, "file", "write"));

    // Allow all binder transactions
    KSU_APPLY_OPTIONAL(ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "binder", ALL));

    // Allow system server kill su process
    KSU_APPLY_OPTIONAL(ksu_allow(db, "system_server", KERNEL_SU_DOMAIN, "process", "getpgid"));
    KSU_APPLY_OPTIONAL(ksu_allow(db, "system_server", KERNEL_SU_DOMAIN, "process", "sigkill"));

    return 0;
}

#undef KSU_APPLY_OPTIONAL

int apply_kernelsu_rules(void)
{
	int ret;
	struct policydb *db;

	if (!getenforce())
		pr_info("SELinux permissive or disabled, apply rules!\n");

#ifdef SELINUX_POLICY_INSTEAD_SELINUX_SS
	struct selinux_policy *old_pol;

	mutex_lock(&ksu_rules);
	mutex_lock(&selinux_state.policy_mutex);
	if (!selinux_initialized(&selinux_state)) {
		ret = -EAGAIN;
		goto out_unlock_policy;
	}
	old_pol = rcu_dereference_protected(selinux_state.policy,
		lockdep_is_held(&selinux_state.policy_mutex));
	if (!old_pol) {
		ret = -EAGAIN;
		goto out_unlock_policy;
	}

	ret = ksu_policydb_clone(&old_pol->policydb, &db);
	if (ret)
		goto out_unlock_policy;

	ret = apply_kernelsu_rules_fn(db);
	if (!ret)
		ret = ksu_policydb_install(db);
	ksu_policydb_destroy(db);

out_unlock_policy:
	mutex_unlock(&selinux_state.policy_mutex);
	mutex_unlock(&ksu_rules);
	return ret;
#else
	db = get_policydb();
	if (!db)
		return -EAGAIN;

	mutex_lock(&ksu_rules);
	rwlock_t *lock = ksu_get_policy_rwlock();
	if (!lock) {
		ret = stop_machine(apply_kernelsu_rules_fn, (void *)db, NULL);
		if (!ret)
			ret = ksu_policydb_fixup_len(db, "apply_kernelsu_rules");
		smp_mb();
		reset_avc_cache();
		mutex_unlock(&ksu_rules);
		return ret;
	}

	/* No sleeping allocations while policy_rwlock is held. */
	write_lock(lock);
	ret = apply_kernelsu_rules_fn(db);
	write_unlock(lock);

	/* This may sleep, so serialize with other KernelSU policy writers only. */
	if (!ret)
		ret = ksu_policydb_fixup_len(db, "apply_kernelsu_rules");
	smp_mb();
	reset_avc_cache();
	mutex_unlock(&ksu_rules);
	return ret;
#endif
}

#define KSU_SEPOLICY_MAX_BATCH_SIZE (8U * 1024U * 1024U)
#define KSU_SEPOLICY_MAX_ARGS 5

struct sepol_data {
    u32 cmd;
    u32 subcmd;
};

struct sepol_batch_cursor {
    const u8 *cur;
    const u8 *end;
};

static size_t sepol_remaining(const struct sepol_batch_cursor *cursor)
{
    return (size_t)(cursor->end - cursor->cur);
}

static int sepol_read_cmd_header(struct sepol_batch_cursor *cursor,
                                 struct sepol_data *header)
{
    if (sepol_remaining(cursor) < sizeof(*header)) {
        return -EINVAL;
    }

    memcpy(header, cursor->cur, sizeof(*header));
    cursor->cur += sizeof(*header);

    return 0;
}

static int sepol_read_string(struct sepol_batch_cursor *cursor,
                             const char **out)
{
    u32 len;
    const char *str;

    if (sepol_remaining(cursor) < sizeof(len)) {
        return -EINVAL;
    }

    memcpy(&len, cursor->cur, sizeof(len));
    cursor->cur += sizeof(len);

    if (len >= sepol_remaining(cursor)) {
        return -EINVAL;
    }

    str = (const char *)cursor->cur;
    if (memchr(str, '\0', len) != NULL || str[len] != '\0') {
        return -EINVAL;
    }

    cursor->cur += len + 1;
    if (len == 0) {
        *out = ALL;
        return 0;
    }

    *out = str;
    return 0;
}

static int sepol_require_not_all(const char *value, const char *name)
{
    if (value != ALL) {
        return 0;
    }

    pr_err("sepol: %s cannot be ALL.\n", name);
    return -EINVAL;
}

int sepol_expected_argc(u32 cmd)
{
    switch (cmd) {
    case KSU_SEPOLICY_CMD_NORMAL_PERM:
        return 4;
    case KSU_SEPOLICY_CMD_XPERM:
        return 5;
    case KSU_SEPOLICY_CMD_TYPE_STATE:
        return 1;
    case KSU_SEPOLICY_CMD_TYPE:
    case KSU_SEPOLICY_CMD_TYPE_ATTR:
        return 2;
    case KSU_SEPOLICY_CMD_ATTR:
        return 1;
    case KSU_SEPOLICY_CMD_TYPE_TRANSITION:
        return 5;
    case KSU_SEPOLICY_CMD_TYPE_CHANGE:
        return 4;
    case KSU_SEPOLICY_CMD_GENFSCON:
        return 3;
    default:
        return -EINVAL;
    }
}

static int apply_one_sepolicy_cmd(struct policydb *db,
                                  const struct sepol_data *header,
                                  const char **args)
{
    int result = -EINVAL;
    int ret;

    switch (header->cmd) {
    case KSU_SEPOLICY_CMD_NORMAL_PERM:
        if (header->subcmd == KSU_SEPOLICY_SUBCMD_NORMAL_PERM_ALLOW) {
            result = ksu_allow(db, args[0], args[1], args[2], args[3]);
        } else if (header->subcmd == KSU_SEPOLICY_SUBCMD_NORMAL_PERM_DENY) {
            result = ksu_deny(db, args[0], args[1], args[2], args[3]);
        } else if (header->subcmd == KSU_SEPOLICY_SUBCMD_NORMAL_PERM_AUDITALLOW) {
            result = ksu_auditallow(db, args[0], args[1], args[2], args[3]);
        } else if (header->subcmd == KSU_SEPOLICY_SUBCMD_NORMAL_PERM_DONTAUDIT) {
            result = ksu_dontaudit(db, args[0], args[1], args[2], args[3]);
        } else {
            pr_err("sepol: unknown subcmd: %d\n", header->subcmd);
        }
        return result;

    case KSU_SEPOLICY_CMD_XPERM:
        ret = sepol_require_not_all(args[3], "operation");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[4], "perm_set");
        if (ret < 0) {
            return ret;
        }

        if (header->subcmd == KSU_SEPOLICY_SUBCMD_XPERM_ALLOW) {
            result = ksu_allowxperm(db, args[0], args[1], args[2], args[4]);
        } else if (header->subcmd == KSU_SEPOLICY_SUBCMD_XPERM_AUDITALLOW) {
            result =
                ksu_auditallowxperm(db, args[0], args[1], args[2], args[4]);
        } else if (header->subcmd == KSU_SEPOLICY_SUBCMD_XPERM_DONTAUDIT) {
            result =
                ksu_dontauditxperm(db, args[0], args[1], args[2], args[4]);
        } else {
            pr_err("sepol: unknown subcmd: %d\n", header->subcmd);
        }
        return result;

    case KSU_SEPOLICY_CMD_TYPE_STATE:
        ret = sepol_require_not_all(args[0], "type");
        if (ret < 0) {
            return ret;
        }

        if (header->subcmd == KSU_SEPOLICY_SUBCMD_TYPE_STATE_PERMISSIVE) {
            result = ksu_permissive(db, args[0]);
        } else if (header->subcmd == KSU_SEPOLICY_SUBCMD_TYPE_STATE_ENFORCE) {
            result = ksu_enforce(db, args[0]);
        } else {
            pr_err("sepol: unknown subcmd: %d\n", header->subcmd);
        }
        return result;

    case KSU_SEPOLICY_CMD_TYPE:
    case KSU_SEPOLICY_CMD_TYPE_ATTR:
        ret = sepol_require_not_all(args[0], "type");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[1], "attribute");
        if (ret < 0) {
            return ret;
        }

        if (header->cmd == KSU_SEPOLICY_CMD_TYPE) {
            result = ksu_type(db, args[0], args[1]);
        } else {
            result = ksu_typeattribute(db, args[0], args[1]);
        }
        return result;

    case KSU_SEPOLICY_CMD_ATTR:
        ret = sepol_require_not_all(args[0], "attribute");
        if (ret < 0) {
            return ret;
        }

        return ksu_attribute(db, args[0]);

    case KSU_SEPOLICY_CMD_TYPE_TRANSITION: {
        const char *object = ALL;

        ret = sepol_require_not_all(args[0], "src");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[1], "tgt");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[2], "cls");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[3], "default_type");
        if (ret < 0) {
            return ret;
        }

        object = args[4];

        result =
            ksu_type_transition(db, args[0], args[1], args[2], args[3], object);
        return result;
    }

    case KSU_SEPOLICY_CMD_TYPE_CHANGE:
        ret = sepol_require_not_all(args[0], "src");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[1], "tgt");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[2], "cls");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[3], "default_type");
        if (ret < 0) {
            return ret;
        }

        if (header->subcmd == KSU_SEPOLICY_SUBCMD_TYPE_CHANGE_CHANGE) {
            result = ksu_type_change(db, args[0], args[1], args[2], args[3]);
        } else if (header->subcmd == KSU_SEPOLICY_SUBCMD_TYPE_CHANGE_MEMBER) {
            result = ksu_type_member(db, args[0], args[1], args[2], args[3]);
        } else {
            pr_err("sepol: unknown subcmd: %d\n", header->subcmd);
        }
        return result;

    case KSU_SEPOLICY_CMD_GENFSCON:
        ret = sepol_require_not_all(args[0], "name");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[1], "path");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[2], "context");
        if (ret < 0) {
            return ret;
        }

        return ksu_genfscon(db, args[0], args[1], args[2]);

    default:
        pr_err("sepol: unknown cmd: %d\n", header->cmd);
        return -EINVAL;
    }
}

#ifdef SELINUX_POLICY_INSTEAD_SELINUX_SS
int handle_sepolicy(void __user *user_data, u64 data_len)
{
	struct policydb *db = NULL;
	struct selinux_policy *old_pol;
	struct sepol_batch_cursor cursor;
	u8 *payload;
	int ret;
	int success_cmd_count = 0;
	u32 cmd_index = 0;

	if (!user_data || !data_len)
		return -EINVAL;
	if (data_len > KSU_SEPOLICY_MAX_BATCH_SIZE)
		return -E2BIG;

	payload = kvmalloc((size_t)data_len, GFP_KERNEL);
	if (!payload)
		return -ENOMEM;
	if (copy_from_user(payload, user_data, (size_t)data_len)) {
		ret = -EFAULT;
		goto out_free;
	}

	if (!getenforce())
		pr_info("SELinux permissive or disabled when handle policy!\n");

	mutex_lock(&selinux_state.policy_mutex);
	if (!selinux_initialized(&selinux_state)) {
		ret = -EAGAIN;
		goto out_unlock;
	}
	old_pol = rcu_dereference_protected(selinux_state.policy,
		lockdep_is_held(&selinux_state.policy_mutex));
	if (!old_pol) {
		ret = -EAGAIN;
		goto out_unlock;
	}

	ret = ksu_policydb_clone(&old_pol->policydb, &db);
	if (ret)
		goto out_unlock;

	cursor.cur = payload;
	cursor.end = payload + (size_t)data_len;
	while (cursor.cur < cursor.end) {
		struct sepol_data header;
		const char *args[KSU_SEPOLICY_MAX_ARGS] = { 0 };
		int expected_argc;
		u32 arg_index;

		ret = sepol_read_cmd_header(&cursor, &header);
		if (ret < 0)
			goto out_destroy_db;

		expected_argc = sepol_expected_argc(header.cmd);
		if (expected_argc < 0 || expected_argc > KSU_SEPOLICY_MAX_ARGS) {
			ret = -EINVAL;
			goto out_destroy_db;
		}
		for (arg_index = 0; arg_index < (u32)expected_argc; arg_index++) {
			ret = sepol_read_string(&cursor, &args[arg_index]);
			if (ret < 0)
				goto out_destroy_db;
		}

		ret = apply_one_sepolicy_cmd(db, &header, args);
		if (ret < 0) {
			pr_err("sepol: cmd #%u failed, cmd=%u subcmd=%u: %d\n",
			       cmd_index, header.cmd, header.subcmd, ret);
			/* Only missing/invalid symbols are safe to skip. */
			if (ret != -EINVAL)
				goto out_destroy_db;
		} else {
			success_cmd_count++;
		}
		cmd_index++;
	}

	ret = ksu_policydb_install(db);
	if (!ret)
		ret = success_cmd_count;
out_destroy_db:
	ksu_policydb_destroy(db);
out_unlock:
	mutex_unlock(&selinux_state.policy_mutex);
out_free:
	kvfree(payload);
	return ret;
}
#else

struct handle_sepolicy_args {
	void *ctx_success_cmd_count;
	void *ctx_payload;
	u64 ctx_data_len;
};

static int handle_sepolicy_fn(void *data)
{
	struct sepol_batch_cursor cursor;
	int ret = 0;
	u32 cmd_index = 0;
	int success_cmd_count = 0;

	struct policydb *db = get_policydb();
	struct handle_sepolicy_args *ctx = (struct handle_sepolicy_args *)data;
	u8 *payload = (u8 *)ctx->ctx_payload;
	u64 data_len = ctx->ctx_data_len;

	cursor.cur = payload;
	cursor.end = payload + (size_t)data_len;

	while (cursor.cur < cursor.end) {
		struct sepol_data header;
		const char *args[KSU_SEPOLICY_MAX_ARGS] = { 0 };
		int expected_argc;
		u32 arg_index;

		ret = sepol_read_cmd_header(&cursor, &header);
		if (ret < 0) {
			pr_err("sepol: failed to read cmd header #%u.\n", cmd_index);
			goto out;
		}

		expected_argc = sepol_expected_argc(header.cmd);
		if (expected_argc < 0 || expected_argc > KSU_SEPOLICY_MAX_ARGS) {
			ret = -EINVAL;
			pr_err("sepol: invalid cmd header #%u.\n", cmd_index);
			goto out;
		}

		for (arg_index = 0; arg_index < (u32)expected_argc; arg_index++) {
			ret = sepol_read_string(&cursor, &args[arg_index]);
			if (ret < 0) {
				pr_err("sepol: failed to read cmd #%u arg #%u.\n", cmd_index, arg_index);
				goto out;
			}
		}

		ret = apply_one_sepolicy_cmd(db, &header, args);
		if (ret < 0)
			pr_err("sepol: cmd #%u failed, cmd=%u subcmd=%u.\n", cmd_index, header.cmd, header.subcmd);
		else {
			success_cmd_count++;
		}

		ret = 0;

		cmd_index++;
	}

out:
	*(int *)(ctx->ctx_success_cmd_count) = success_cmd_count;
	return ret;
}

int handle_sepolicy(void __user *user_data, u64 data_len)
{
	u8 *payload;
	int ret = 0;
	int success_cmd_count = 0;

	if (!user_data || !data_len)
		return -EINVAL;

	if (data_len > KSU_SEPOLICY_MAX_BATCH_SIZE)
		return -E2BIG;

	payload = kvmalloc((size_t)data_len, GFP_KERNEL);
	if (!payload)
		return -ENOMEM;

	if (copy_from_user(payload, user_data, (size_t)data_len)) {
		ret = -EFAULT;
		goto out_free;
	}

	if (!getenforce()) {
		pr_info("SELinux permissive or disabled when handle policy!\n");
	}

	struct handle_sepolicy_args ctx = { 0 };
	ctx.ctx_success_cmd_count = (void *)&success_cmd_count;
	ctx.ctx_payload = (void *)payload;
	ctx.ctx_data_len = (u64)data_len;

	rwlock_t *lock = ksu_get_policy_rwlock();
	if (!lock)
		goto do_stop_machine;

	/*
	 * write_lock() already disables preemption; keep it disabled for the
	 * whole batch. Readers take policy_rwlock with preemption off, so a
	 * single preemption or sleep while the write side is held deadlocks
	 * every CPU that reaches security_compute_av() (6-way soft lockup +
	 * RCU stall). Nothing below may sleep - allocations are GFP_ATOMIC.
	 */
	write_lock(lock);

	ret = handle_sepolicy_fn((void *)&ctx);

	write_unlock(lock);
	/* See apply_kernelsu_rules(): fixup_len may sleep, keep it unlocked. */
	ksu_policydb_fixup_len(get_policydb(), "handle_sepolicy");
	goto out_done;

do_stop_machine:
	ret = stop_machine(handle_sepolicy_fn, (void *)&ctx, NULL);
	ksu_policydb_fixup_len(get_policydb(), "handle_sepolicy");

out_done:
	smp_mb();
	/*
	 * Always flush. The legacy path applies rules in place with no
	 * rollback, so a partially failed batch still mutated the policydb and
	 * a stale AVC cache would keep serving the pre-batch decisions.
	 */
	reset_avc_cache();

	if (ret)
		goto out_free;

	ret = success_cmd_count;

out_free:
	kvfree(payload);

	return ret;
}
#endif // SELINUX_POLICY_INSTEAD_SELINUX_SS
