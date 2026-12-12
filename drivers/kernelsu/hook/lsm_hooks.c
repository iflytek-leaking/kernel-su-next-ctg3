#include <linux/lsm_hooks.h>
#include <linux/uidgid.h>
#include <linux/version.h>
#include <linux/binfmts.h>
#include <linux/err.h>
#include <linux/slab.h>
#include <linux/task_work.h>
#include <linux/sched.h>

#include "klog.h"
#include "runtime/ksud.h"
#include "runtime/ksud_boot.h"
#include "compat/kernel_compat.h"
#include "setuid_hook.h"
#include "manager/throne_tracker.h"

#ifndef KSU_KPROBES_HOOK

#if LINUX_VERSION_CODE < KERNEL_VERSION(4, 10, 0) || \
	defined(CONFIG_IS_HW_HISI) || defined(CONFIG_KSU_ALLOWLIST_WORKAROUND)
struct key *init_session_keyring;

static int ksu_key_permission(key_ref_t key_ref, const struct cred *cred,
			      unsigned perm)
{
	if (!init_session_keyring && current->pid == 1)
		init_session_keyring = cred->session_keyring;
	return 0;
}
#endif

static void ksu_rename_tw(struct callback_head *cb)
{
	kfree(cb);
	if (!smp_load_acquire(&ksu_runtime_ready) || !current->mm ||
	    (current->flags & PF_EXITING))
		return;
	track_throne(false);
}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 3, 0)
static int ksu_inode_rename(struct mnt_idmap *idmap, struct inode *old_dir,
	struct dentry *old_dentry, struct inode *new_dir, struct dentry *new_dentry)
#elif LINUX_VERSION_CODE >= KERNEL_VERSION(5, 12, 0)
static int ksu_inode_rename(struct user_namespace *mnt_userns, struct inode *old_dir,
	struct dentry *old_dentry, struct inode *new_dir, struct dentry *new_dentry)
#else
static int ksu_inode_rename(struct inode *old_dir, struct dentry *old_dentry,
	struct inode *new_dir, struct dentry *new_dentry)
#endif
{
	struct callback_head *cb;
	char path[128];
	char *name;

	if (!smp_load_acquire(&ksu_runtime_ready) || !current->mm ||
	    current_uid().val != 1000 || !old_dentry || !new_dentry)
		return 0;
	if (strcmp(new_dentry->d_name.name, "packages.list"))
		return 0;
	name = dentry_path_raw(new_dentry, path, sizeof(path));
	if (IS_ERR(name) || (strcmp(name, "/system/packages.list") &&
			    strcmp(name, "/data/system/packages.list")))
		return 0;

	/* Defer VFS lookups until after the rename locks are released. */
	cb = kzalloc(sizeof(*cb), GFP_KERNEL);
	if (!cb)
		return 0;
	cb->func = ksu_rename_tw;
	if (task_work_add(current, cb, TWA_RESUME))
		kfree(cb);
	return 0;
}

struct ksu_setuid_tw {
	struct callback_head cb;
	const struct cred *expected;
	uid_t old_uid;
};

static void ksu_setuid_tw_func(struct callback_head *cb)
{
	struct ksu_setuid_tw *tw = container_of(cb, struct ksu_setuid_tw, cb);

	/* A later LSM may reject the proposed cred; do nothing unless committed. */
	if (smp_load_acquire(&ksu_runtime_ready) && current->mm &&
	    !(current->flags & PF_EXITING) && current_cred() == tw->expected)
		ksu_handle_setresuid(tw->old_uid, tw->expected->uid.val);
	put_cred(tw->expected);
	kfree(tw);
}

static int ksu_task_fix_setuid(struct cred *new, const struct cred *old, int flags)
{
	struct ksu_setuid_tw *tw;

	if (!smp_load_acquire(&ksu_runtime_ready) || !current->mm ||
	    (flags & LSM_SETID_FS) || uid_eq(new->uid, old->uid))
		return 0;
	tw = kzalloc(sizeof(*tw), GFP_KERNEL);
	if (!tw)
		return 0;
	tw->expected = get_cred(new);
	tw->old_uid = old->uid.val;
	tw->cb.func = ksu_setuid_tw_func;
	if (task_work_add(current, &tw->cb, TWA_RESUME)) {
		put_cred(tw->expected);
		kfree(tw);
	}
	return 0;
}

static struct security_hook_list ksu_hooks[] __lsm_ro_after_init = {
#if LINUX_VERSION_CODE < KERNEL_VERSION(4, 10, 0) || \
	defined(CONFIG_IS_HW_HISI) || defined(CONFIG_KSU_ALLOWLIST_WORKAROUND)
	LSM_HOOK_INIT(key_permission, ksu_key_permission),
#endif
	LSM_HOOK_INIT(inode_rename, ksu_inode_rename),
	LSM_HOOK_INIT(task_fix_setuid, ksu_task_fix_setuid),
};

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 8, 0)
static const struct lsm_id ksu_lsmid = { .name = "ksu", .id = 912 };
#endif

static int __init ksu_lsm_init(void)
{
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 8, 0)
	security_add_hooks(ksu_hooks, ARRAY_SIZE(ksu_hooks), &ksu_lsmid);
#elif LINUX_VERSION_CODE >= KERNEL_VERSION(4, 11, 0)
	security_add_hooks(ksu_hooks, ARRAY_SIZE(ksu_hooks), "ksu");
#else
	security_add_hooks(ksu_hooks, ARRAY_SIZE(ksu_hooks));
#endif
	pr_info("LSM hooks initialized\n");
	return 0;
}

#if defined(CONFIG_KSU_MANUAL_HOOK) && !defined(MODULE)
/* Unconditional early list: CONFIG_LSM/lsm= cannot silently disable manual hooks. */
DEFINE_EARLY_LSM(ksu) = {
	.name = "ksu",
	.init = ksu_lsm_init,
};
#else
void __init ksu_lsm_hook_init(void)
{
	ksu_lsm_init();
}
#endif
#else
void __init ksu_lsm_hook_init(void)
{
}
#endif
