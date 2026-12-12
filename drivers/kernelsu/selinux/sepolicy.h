#ifndef __KSU_H_SEPOLICY
#define __KSU_H_SEPOLICY

#include <linux/types.h>
#include <linux/version.h>

#include "ss/policydb.h"

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0)
#define SELINUX_POLICY_INSTEAD_SELINUX_SS
/* These helpers operate only on an independently owned, unpublished policydb. */
int ksu_policydb_clone(struct policydb *source, struct policydb **copy);
void ksu_policydb_destroy(struct policydb *db);
int ksu_policydb_install(struct policydb *db);
#endif

/* Returned data belongs to the caller and must be released with kvfree(). */
int ksu_policydb_serialize(struct policydb *db, void **data, size_t *len);
int ksu_policydb_fixup_len(struct policydb *db, const char *tag);

// Mutations return 0 on success, -EINVAL for missing/invalid symbols, and
// another negative errno for fatal failures. Callers must discard a private
// policydb after any fatal failure rather than publishing partial changes.
// Operation on types
int ksu_type(struct policydb *db, const char *name, const char *attr);
int ksu_attribute(struct policydb *db, const char *name);
int ksu_permissive(struct policydb *db, const char *type);
int ksu_enforce(struct policydb *db, const char *type);
int ksu_typeattribute(struct policydb *db, const char *type, const char *attr);
bool ksu_exists(struct policydb *db, const char *type);

// Access vector rules
int ksu_allow(struct policydb *db, const char *src, const char *tgt,
           const char *cls, const char *perm);
int ksu_deny(struct policydb *db, const char *src, const char *tgt,
          const char *cls, const char *perm);
int ksu_auditallow(struct policydb *db, const char *src, const char *tgt,
            const char *cls, const char *perm);
int ksu_dontaudit(struct policydb *db, const char *src, const char *tgt,
           const char *cls, const char *perm);

// Extended permissions access vector rules
int ksu_allowxperm(struct policydb *db, const char *src, const char *tgt,
            const char *cls, const char *range);
int ksu_auditallowxperm(struct policydb *db, const char *src, const char *tgt,
             const char *cls, const char *range);
int ksu_dontauditxperm(struct policydb *db, const char *src, const char *tgt,
            const char *cls, const char *range);

// Type rules
int ksu_type_transition(struct policydb *db, const char *src, const char *tgt,
             const char *cls, const char *def, const char *obj);
int ksu_type_change(struct policydb *db, const char *src, const char *tgt,
             const char *cls, const char *def);
int ksu_type_member(struct policydb *db, const char *src, const char *tgt,
             const char *cls, const char *def);

// File system labeling
int ksu_genfscon(struct policydb *db, const char *fs_name, const char *path,
          const char *ctx);

#endif