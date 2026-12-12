#include "ss/avtab.h"
#include "ss/constraint.h"
#include "ss/ebitmap.h"
#include "ss/hashtab.h"
#include "ss/policydb.h"
#include "ss/services.h"
#include <linux/gfp.h>
#include <linux/limits.h>
#include <linux/mm.h>
#include <linux/printk.h>
#include <linux/rcupdate.h>
#include <linux/slab.h>
#include <linux/sizes.h>
#include <linux/version.h>
#include "security.h"
#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 1, 0)
#include <linux/flex_array.h>
#endif

#include "sepolicy.h"
#include "klog.h" // IWYU pragma: keep
#include "ss/symtab.h"
#include "compat/kernel_compat.h" // Add check Huawei Device

#define KSU_SUPPORT_ADD_TYPE

/*
 * Allocation flags for policydb mutation. Below 5.10 the live policydb is
 * edited in place under write_lock(policy_rwlock) or stop_machine(), where
 * sleeping is forbidden, so GFP_ATOMIC is mandatory. From 5.10 a private copy
 * is edited under policy_mutex in process context: GFP_KERNEL is correct, and
 * the large type arrays are far likelier to succeed with it.
 */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0)
#define KSU_SEPOL_GFP GFP_KERNEL
#else
#define KSU_SEPOL_GFP GFP_ATOMIC
#endif

//////////////////////////////////////////////////////
// Declaration
//////////////////////////////////////////////////////

static struct avtab_node *get_avtab_node(struct policydb *db,
                                         struct avtab_key *key,
                                         struct avtab_extended_perms *xperms);

static int add_rule(struct policydb *db, const char *s, const char *t,
                    const char *c, const char *p, int effect, bool invert);

static int add_rule_raw(struct policydb *db, struct type_datum *src,
                       struct type_datum *tgt, struct class_datum *cls,
                       struct perm_datum *perm, int effect, bool invert);

static int add_xperm_rule_raw(struct policydb *db, struct type_datum *src,
                             struct type_datum *tgt, struct class_datum *cls,
                             uint16_t low, uint16_t high, int effect,
                             bool invert);
static int add_xperm_rule(struct policydb *db, const char *s, const char *t,
                         const char *c, const char *range, int effect,
                         bool invert);

static int add_type_rule(struct policydb *db, const char *s, const char *t,
                        const char *c, const char *d, int effect);

static int add_filename_trans(struct policydb *db, const char *s,
                             const char *t, const char *c, const char *d,
                             const char *o);

static int add_genfscon(struct policydb *db, const char *fs_name,
                       const char *path, const char *context);

static int add_type(struct policydb *db, const char *type_name, bool attr);

static int set_type_state(struct policydb *db, const char *type_name,
                          bool permissive);

static int add_typeattribute_raw(struct policydb *db, struct type_datum *type,
                                struct type_datum *attr);

static int add_typeattribute(struct policydb *db, const char *type,
                            const char *attr);

//////////////////////////////////////////////////////
// Implementation
//////////////////////////////////////////////////////

// Invert is adding rules for auditdeny; in other cases, invert is removing
// rules
#define strip_av(effect, invert) ((effect == AVTAB_AUDITDENY) == !invert)

#define ksu_hash_for_each(node_ptr, n_slot, cur)                               \
    int i;                                                                     \
    for (i = 0; i < n_slot; ++i)                                               \
        for (cur = node_ptr[i]; cur; cur = cur->next)

// htable is a struct instead of pointer above 5.8.0:
// https://elixir.bootlin.com/linux/v5.8-rc1/source/security/selinux/ss/symtab.h
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 8, 0)
#define ksu_hashtab_for_each(htab, cur)                                        \
    ksu_hash_for_each(htab.htable, htab.size, cur)
#else
#define ksu_hashtab_for_each(htab, cur)                                        \
    ksu_hash_for_each(htab->htable, htab->size, cur)
#endif

// symtab_search is introduced on 5.9.0:
// https://elixir.bootlin.com/linux/v5.9-rc1/source/security/selinux/ss/symtab.h
#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 9, 0)
#define symtab_search(s, name) hashtab_search((s)->table, name)
#define symtab_insert(s, name, datum) hashtab_insert((s)->table, name, datum)
#endif

#define avtab_for_each(avtab, cur)                                             \
    ksu_hash_for_each(avtab.htable, avtab.nslot, cur);

static struct avtab_node *get_avtab_node(struct policydb *db,
                                         struct avtab_key *key,
                                         struct avtab_extended_perms *xperms)
{
    struct avtab_node *node;

    /* AVTAB_XPERMS entries are not necessarily unique */
    if (key->specified & AVTAB_XPERMS) {
        bool match = false;
        node = avtab_search_node(&db->te_avtab, key);
        while (node) {
            if ((node->datum.u.xperms->specified == xperms->specified) &&
                (node->datum.u.xperms->driver == xperms->driver)) {
                match = true;
                break;
            }
            node = avtab_search_node_next(node, key->specified);
        }
        if (!match)
            node = NULL;
    } else {
        node = avtab_search_node(&db->te_avtab, key);
    }

    if (!node) {
        struct avtab_datum avdatum = {};
        /*
     * AUDITDENY, aka DONTAUDIT, are &= assigned, versus |= for
     * others. Initialize the data accordingly.
     */
        if (key->specified & AVTAB_XPERMS) {
            avdatum.u.xperms = xperms;
        } else {
            avdatum.u.data = key->specified == AVTAB_AUDITDENY ? ~0U : 0U;
        }
        /* this is used to get the node - insertion is actually unique */
        node = avtab_insert_nonunique(&db->te_avtab, key, &avdatum);
        if (!node)
            return NULL;

        // extra size: add_type() can grow policy without updating db->len
        int grow_size = sizeof(struct avtab_key);
        grow_size += sizeof(struct avtab_datum);
        if (key->specified & AVTAB_XPERMS) {
            grow_size += sizeof(avdatum.u.xperms->specified) +
                         sizeof(avdatum.u.xperms->driver) +
                         sizeof(avdatum.u.xperms->perms.p);
        }
        db->len += grow_size;
    }

    return node;
}

static bool is_redundant_avtab_node(struct avtab_node *node)
{
    if (node->key.specified & AVTAB_XPERMS)
        return node->datum.u.xperms == NULL;
    if (!(node->key.specified & AVTAB_AV))
        return false;
    if (node->key.specified & AVTAB_AUDITDENY)
        return node->datum.u.data == ~0U;
    return node->datum.u.data == 0U;
}

static int remove_avtab_node(struct policydb *db, struct avtab_node *node)
{
    int i;
    int ret;
    // https://github.com/torvalds/linux/blob/v6.1/security/selinux/ss/avtab.c#L619
    int shrink_size = sizeof(node->key.source_type) +
                      sizeof(node->key.target_type) +
                      sizeof(node->key.target_class) +
                      sizeof(node->key.specified);
    struct avtab removed = {};
    struct avtab_node *n;
    struct avtab_node *prev;

    ret = avtab_alloc(&removed, 1);
    if (ret < 0)
        return ret;

    for (i = 0; i < db->te_avtab.nslot; i++) {
        prev = NULL;
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 1, 0)
        for (n = db->te_avtab.htable[i]; n; prev = n, n = n->next) {
#else
        for (n = flex_array_get_ptr(db->te_avtab.htable, i); n;
             prev = n, n = n->next) {
#endif
            if (n != node)
                continue;

            if (prev)
                prev->next = n->next;
            else {
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 1, 0)
                db->te_avtab.htable[i] = n->next;
#else
                flex_array_put_ptr(db->te_avtab.htable, i, n->next,
                                   GFP_ATOMIC);
#endif
            }

            if (db->te_avtab.nel > 0)
                db->te_avtab.nel--;

            if (n->key.specified & AVTAB_XPERMS)
                // specified and driver are u8, perms.p holds 8 u32s
                shrink_size += sizeof(n->datum.u.xperms->specified) +
                               sizeof(n->datum.u.xperms->driver) +
                               sizeof(n->datum.u.xperms->perms.p);
            else
                // data is u32
                shrink_size += sizeof(n->datum.u.data);
            n->next = NULL;
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 1, 0)
            removed.htable[0] = n;
#else
            flex_array_put_ptr(removed.htable, 0, n, GFP_ATOMIC | __GFP_ZERO);
#endif
            removed.nel = 1;
            avtab_destroy(&removed);
            if (db->len >= shrink_size)
                db->len -= shrink_size;
            return 0;
        }
    }

    avtab_destroy(&removed);
    return -EUCLEAN;
}

static int add_rule(struct policydb *db, const char *s, const char *t,
                    const char *c, const char *p, int effect, bool invert)
{
    struct type_datum *src = NULL, *tgt = NULL;
    struct class_datum *cls = NULL;
    struct perm_datum *perm = NULL;

    if (s) {
        src = symtab_search(&db->p_types, s);
        if (!src)
            return -EINVAL;
    }
    if (t) {
        tgt = symtab_search(&db->p_types, t);
        if (!tgt)
            return -EINVAL;
    }
    if (c) {
        cls = symtab_search(&db->p_classes, c);
        if (!cls)
            return -EINVAL;
    }
    if (p) {
        if (!cls)
            return -EINVAL;
        perm = symtab_search(&cls->permissions, p);
        if (!perm && cls->comdatum)
            perm = symtab_search(&cls->comdatum->permissions, p);
        if (!perm || !perm->value || perm->value > 32)
            return -EINVAL;
    }
    return add_rule_raw(db, src, tgt, cls, perm, effect, invert);
}

static int add_rule_raw(struct policydb *db, struct type_datum *src,
                       struct type_datum *tgt, struct class_datum *cls,
                       struct perm_datum *perm, int effect, bool invert)
{
    int ret;

    if (!src) {
        struct hashtab_node *node;
        ksu_hashtab_for_each(db->p_types.table, node) {
            struct type_datum *type = node->datum;
            if (strip_av(effect, invert) || type->attribute) {
                ret = add_rule_raw(db, type, tgt, cls, perm, effect, invert);
                if (ret)
                    return ret;
            }
        }
    } else if (!tgt) {
        struct hashtab_node *node;
        ksu_hashtab_for_each(db->p_types.table, node) {
            struct type_datum *type = node->datum;
            if (strip_av(effect, invert) || type->attribute) {
                ret = add_rule_raw(db, src, type, cls, perm, effect, invert);
                if (ret)
                    return ret;
            }
        }
    } else if (!cls) {
        struct hashtab_node *node;
        ksu_hashtab_for_each(db->p_classes.table, node) {
            ret = add_rule_raw(db, src, tgt, node->datum, perm, effect, invert);
            if (ret)
                return ret;
        }
    } else {
        struct avtab_key key = {
            .source_type = src->value,
            .target_type = tgt->value,
            .target_class = cls->value,
            .specified = effect,
        };
        struct avtab_node *node;

        if (invert && effect != AVTAB_AUDITDENY) {
            node = avtab_search_node(&db->te_avtab, &key);
            if (!node)
                return 0;
        } else {
            node = get_avtab_node(db, &key, NULL);
            if (!node)
                return -ENOMEM;
        }
        if (invert) {
            if (perm)
                node->datum.u.data &= ~(1U << (perm->value - 1));
            else
                node->datum.u.data = 0U;
        } else {
            if (perm)
                node->datum.u.data |= 1U << (perm->value - 1);
            else
                node->datum.u.data = ~0U;
        }
        if (is_redundant_avtab_node(node))
            return remove_avtab_node(db, node);
    }
    return 0;
}

#define ioctl_driver(x) (x >> 8 & 0xFF)
#define ioctl_func(x) (x & 0xFF)

#define xperm_test(x, p) (1 & (p[x >> 5] >> (x & 0x1f)))
#define xperm_set(x, p) (p[x >> 5] |= (1 << (x & 0x1f)))
#define xperm_clear(x, p) (p[x >> 5] &= ~(1 << (x & 0x1f)))

static int add_xperm_rule_raw(struct policydb *db, struct type_datum *src,
                               struct type_datum *tgt, struct class_datum *cls,
                               uint16_t low, uint16_t high, int effect,
                               bool invert)
{
    int ret;

    if (src == NULL) {
        struct hashtab_node *node;
        ksu_hashtab_for_each(db->p_types.table, node)
        {
            struct type_datum *type = (struct type_datum *)(node->datum);
            if (type->attribute) {
                ret = add_xperm_rule_raw(db, type, tgt, cls, low, high, effect,
                                   invert);
                if (ret)
                    return ret;
            }
        };
    } else if (tgt == NULL) {
        struct hashtab_node *node;
        ksu_hashtab_for_each(db->p_types.table, node)
        {
            struct type_datum *type = (struct type_datum *)(node->datum);
            if (type->attribute) {
                ret = add_xperm_rule_raw(db, src, type, cls, low, high, effect,
                                   invert);
                if (ret)
                    return ret;
            }
        };
    } else if (cls == NULL) {
        struct hashtab_node *node;
        ksu_hashtab_for_each(db->p_classes.table, node)
        {
            ret = add_xperm_rule_raw(db, src, tgt, node->datum, low, high,
                                     effect, invert);
            if (ret)
                return ret;
        };
    } else {
        struct avtab_key key;
        key.source_type = src->value;
        key.target_type = tgt->value;
        key.target_class = cls->value;
        key.specified = effect;

        struct avtab_datum *datum;
        struct avtab_node *node;
        struct avtab_extended_perms xperms;

        memset(&xperms, 0, sizeof(xperms));
        if (ioctl_driver(low) != ioctl_driver(high)) {
            xperms.specified = AVTAB_XPERMS_IOCTLDRIVER;
            xperms.driver = 0;
        } else {
            xperms.specified = AVTAB_XPERMS_IOCTLFUNCTION;
            xperms.driver = ioctl_driver(low);
        }
        int i;
        if (xperms.specified == AVTAB_XPERMS_IOCTLDRIVER) {
            for (i = ioctl_driver(low); i <= ioctl_driver(high); ++i) {
                if (invert)
                    xperm_clear(i, xperms.perms.p);
                else
                    xperm_set(i, xperms.perms.p);
            }
        } else {
            for (i = ioctl_func(low); i <= ioctl_func(high); ++i) {
                if (invert)
                    xperm_clear(i, xperms.perms.p);
                else
                    xperm_set(i, xperms.perms.p);
            }
        }

        node = get_avtab_node(db, &key, &xperms);
        if (!node) {
            pr_warn("add_xperm_rule_raw cannot found node!\n");
            return -ENOMEM;
        }
        datum = &node->datum;

        // Allow updating permission bits of existing xperms
        for (i = 0; i < ARRAY_SIZE(xperms.perms.p); i++)
            datum->u.xperms->perms.p[i] |= xperms.perms.p[i];
    }
    return 0;
}

static int add_xperm_rule(struct policydb *db, const char *s, const char *t,
                           const char *c, const char *range, int effect,
                           bool invert)
{
    struct type_datum *src = NULL, *tgt = NULL;
    struct class_datum *cls = NULL;

    if (s) {
        src = symtab_search(&db->p_types, s);
        if (src == NULL) {
            pr_info("source type %s does not exist\n", s);
            return -EINVAL;
        }
    }

    if (t) {
        tgt = symtab_search(&db->p_types, t);
        if (tgt == NULL) {
            pr_info("target type %s does not exist\n", t);
            return -EINVAL;
        }
    }

    if (c) {
        cls = symtab_search(&db->p_classes, c);
        if (cls == NULL) {
            pr_info("class %s does not exist\n", c);
            return -EINVAL;
        }
    }

    u16 low = 0, high = 0xFFFF;
    int n;

    if (range) {
        if (strchr(range, '-')) {
            n = sscanf(range, "%hx-%hx", &low, &high);
            if (n != 2 || high < low) {
                pr_err("sepol: bad xperm range '%s'\n", range);
                return -EINVAL;
            }
        } else {
            n = sscanf(range, "%hx", &low);
            if (n != 1) {
                pr_err("sepol: bad xperm value '%s'\n", range);
                return -EINVAL;
            }
            high = low;
        }
    }

    return add_xperm_rule_raw(db, src, tgt, cls, low, high, effect, invert);
}

static int add_type_rule(struct policydb *db, const char *s, const char *t,
                          const char *c, const char *d, int effect)
{
    struct type_datum *src, *tgt, *def;
    struct class_datum *cls;

    src = symtab_search(&db->p_types, s);
    if (src == NULL) {
        pr_info("source type %s does not exist\n", s);
        return -EINVAL;
    }
    tgt = symtab_search(&db->p_types, t);
    if (tgt == NULL) {
        pr_info("target type %s does not exist\n", t);
        return -EINVAL;
    }
    cls = symtab_search(&db->p_classes, c);
    if (cls == NULL) {
        pr_info("class %s does not exist\n", c);
        return -EINVAL;
    }
    def = symtab_search(&db->p_types, d);
    if (def == NULL) {
        pr_info("default type %s does not exist\n", d);
        return -EINVAL;
    }

    struct avtab_key key;
    key.source_type = src->value;
    key.target_type = tgt->value;
    key.target_class = cls->value;
    key.specified = effect;

    struct avtab_node *node = get_avtab_node(db, &key, NULL);
    if (!node)
        return -ENOMEM;
    node->datum.u.data = def->value;

    return 0;
}

// 5.9.0 : static inline int hashtab_insert(struct hashtab *h, void *key, void
// *datum, struct hashtab_key_params key_params) 5.8.0: int
// hashtab_insert(struct hashtab *h, void *k, void *d);
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 9, 0)
static u32 filenametr_hash(const void *k)
{
    const struct filename_trans_key *ft = k;
    unsigned long hash;
    unsigned int byte_num;
    unsigned char focus;

    hash = ft->ttype ^ ft->tclass;

    byte_num = 0;
    while ((focus = ft->name[byte_num++]))
        hash = partial_name_hash(focus, hash);
    return hash;
}

static int filenametr_cmp(const void *k1, const void *k2)
{
    const struct filename_trans_key *ft1 = k1;
    const struct filename_trans_key *ft2 = k2;
    int v;

    v = ft1->ttype - ft2->ttype;
    if (v)
        return v;

    v = ft1->tclass - ft2->tclass;
    if (v)
        return v;

    return strcmp(ft1->name, ft2->name);
}

static const struct hashtab_key_params filenametr_key_params = {
    .hash = filenametr_hash,
    .cmp = filenametr_cmp,
};
#endif

static int add_filename_trans(struct policydb *db, const char *s,
                               const char *t, const char *c, const char *d,
                               const char *o)
{
    struct type_datum *src, *tgt, *def;
    struct class_datum *cls;

    src = symtab_search(&db->p_types, s);
    if (src == NULL) {
        pr_warn("source type %s does not exist\n", s);
        return -EINVAL;
    }
    tgt = symtab_search(&db->p_types, t);
    if (tgt == NULL) {
        pr_warn("target type %s does not exist\n", t);
        return -EINVAL;
    }
    cls = symtab_search(&db->p_classes, c);
    if (cls == NULL) {
        pr_warn("class %s does not exist\n", c);
        return -EINVAL;
    }
    def = symtab_search(&db->p_types, d);
    if (def == NULL) {
        pr_warn("default type %s does not exist\n", d);
        return -EINVAL;
    }

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 7, 0)
    struct filename_trans_key key = {
        .ttype = tgt->value,
        .tclass = cls->value,
        .name = (char *)o,
    };
    struct filename_trans_key *new_key;
    struct filename_trans_datum *head, *trans, *tail = NULL, *match = NULL;
    struct filename_trans_datum *previous = NULL;
    int ret;

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 9, 0)
    head = policydb_filenametr_search(db, &key);
#else
    head = hashtab_search(&db->filename_trans, &key);
#endif
    for (trans = head; trans; trans = trans->next) {
        if (ebitmap_get_bit(&trans->stypes, src->value - 1)) {
            struct ebitmap_node *node;
            unsigned int bit;
            bool shared = false;

            if (trans->otype == def->value)
                return 0;
            ebitmap_for_each_positive_bit(&trans->stypes, node, bit) {
                if (bit != src->value - 1) {
                    shared = true;
                    break;
                }
            }
            if (!shared) {
                trans->otype = def->value;
                return 0;
            }
            /* Only this source moves; the other source transitions stay put. */
            previous = trans;
        }
        if (trans->otype == def->value)
            match = trans;
        tail = trans;
    }
    if (!previous && db->compat_filename_trans_count == U32_MAX)
        return -EOVERFLOW;
    ret = ebitmap_set_bit(&db->filename_trans_ttypes, tgt->value, 1);
    if (ret)
        return ret;
    if (match) {
        ret = ebitmap_set_bit(&match->stypes, src->value - 1, 1);
        if (ret)
            return ret;
    } else {
        trans = kzalloc(sizeof(*trans), KSU_SEPOL_GFP);
        if (!trans)
            return -ENOMEM;
        ret = ebitmap_set_bit(&trans->stypes, src->value - 1, 1);
        if (ret)
            goto free_trans;
        trans->otype = def->value;
        if (head) {
            /* An existing key owns this entire datum chain. */
            tail->next = trans;
        } else {
            new_key = kmemdup(&key, sizeof(key), KSU_SEPOL_GFP);
            if (!new_key) {
                ret = -ENOMEM;
                goto free_trans;
            }
            new_key->name = kstrdup(o, KSU_SEPOL_GFP);
            if (!new_key->name) {
                ret = -ENOMEM;
                goto free_key;
            }
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 8, 0)
            if (!db->filename_trans.size) {
                ret = hashtab_init(&db->filename_trans, 1);
                if (ret)
                    goto free_name;
            }
#endif
            ret = hashtab_insert(&db->filename_trans, new_key, trans,
                                 filenametr_key_params);
            if (ret) {
                /* Symbols were validated above; insertion errors are fatal. */
                if (ret != -ENOMEM)
                    ret = -EUCLEAN;
                goto free_name;
            }
        }
    }
    if (previous) {
        /* Clearing an existing bit never allocates; preserve the rule count. */
        ret = ebitmap_set_bit(&previous->stypes, src->value - 1, 0);
        if (ret)
            return ret;
    } else {
        db->compat_filename_trans_count++;
    }
    return 0;

free_name:
    kfree(new_key->name);
free_key:
    kfree(new_key);
free_trans:
    ebitmap_destroy(&trans->stypes);
    kfree(trans);
    return ret;
#else // < 5.7.0, has no filename_trans_key, but struct filename_trans

    struct filename_trans key;
    struct filename_trans *new_key = NULL;
    key.stype = src->value;
    key.ttype = tgt->value;
    key.tclass = cls->value;
    key.name = (char *)o;

    struct filename_trans_datum *trans = hashtab_search(db->filename_trans, &key);

    if (trans == NULL) {
        trans = (struct filename_trans_datum *)kcalloc(1, sizeof(*trans),
                                                       GFP_ATOMIC);
        if (!trans) {
            pr_err("add_filename_trans: Failed to alloc datum\n");
            return -ENOMEM;
        }
        new_key = (struct filename_trans *)kzalloc(sizeof(*new_key), GFP_ATOMIC);
        if (!new_key) {
            pr_err("add_filename_trans: Failed to alloc new_key\n");
            goto free_trans_pre57;
        }
        *new_key = key;
        new_key->name = kstrdup(key.name, GFP_ATOMIC);
        if (!new_key->name) {
            pr_err("add_filename_trans: Failed to alloc name\n");
            goto free_key_pre57;
        }
        trans->otype = def->value;
        if (hashtab_insert(db->filename_trans, new_key, trans)) {
            pr_err("add_filename_trans: hashtab_insert failed\n");
            goto free_name_pre57;
        }
    }

    return ebitmap_set_bit(&db->filename_trans_ttypes, src->value - 1, 1);

free_name_pre57:
    kfree(new_key->name);
free_key_pre57:
    kfree(new_key);
free_trans_pre57:
    kfree(trans);
    return -ENOMEM;
#endif
}

static int add_genfscon(struct policydb *db, const char *fs_name,
                         const char *path, const char *context)
{
    return -EINVAL;
}

// https://github.com/torvalds/linux/commit/590b9d576caec6b4c46bba49ed36223a399c3fc5#diff-cc9aa90e094e6e0f47bd7300db4f33cf4366b98b55d8753744f31eb69c691016R844-R845
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 12, 0)
#define ksu_kvrealloc(p, new_size, _old_size) kvrealloc(p, new_size, KSU_SEPOL_GFP)
#else
#define ksu_kvrealloc(p, new_size, old_size)                                   \
	ksu_compat_kvrealloc(p, old_size, new_size, KSU_SEPOL_GFP)
#endif

static int add_type(struct policydb *db, const char *type_name, bool attr)
{
    struct type_datum *type = symtab_search(&db->p_types, type_name);
    if (type) {
        return type->attribute == attr ? 0 : -EINVAL;
    }

    u32 value = db->p_types.nprim + 1;
    int ret;

    /* AVTAB source/target types are u16, so never silently truncate them. */
    if (!value || value > U16_MAX)
        return -EOVERFLOW;

    type = (struct type_datum *)kzalloc(sizeof(struct type_datum), KSU_SEPOL_GFP);
    if (!type) {
        pr_err("add_type: alloc type_datum failed.\n");
        return -ENOMEM;
    }

    type->primary = 1;
    type->value = value;
    type->attribute = attr;

    char *key = kstrdup(type_name, KSU_SEPOL_GFP);
    if (!key) {
        pr_err("add_type: alloc key failed.\n");
        kfree(type);
        return -ENOMEM;
    }
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 1, 0)
    /*
     * Grow the arrays before touching the symtab or nprim. kvrealloc() frees
     * the old block on success, so store each pointer in db right away: a
     * later failure then never leaves db pointing at freed memory, and the
     * (harmlessly larger) arrays still match an unchanged nprim.
     */
    struct ebitmap *new_type_attr_map_array =
        ksu_kvrealloc(db->type_attr_map_array, value * sizeof(struct ebitmap),
                    (value - 1) * sizeof(struct ebitmap));
    if (!new_type_attr_map_array) {
        pr_err("add_type: alloc type_attr_map_array failed\n");
        kfree(key);
        kfree(type);
        return -ENOMEM;
    }
    db->type_attr_map_array = new_type_attr_map_array;

    struct type_datum **new_type_val_to_struct =
        ksu_kvrealloc(db->type_val_to_struct,
                    sizeof(*db->type_val_to_struct) * value,
                    sizeof(*db->type_val_to_struct) * (value - 1));
    if (!new_type_val_to_struct) {
        pr_err("add_type: alloc type_val_to_struct failed\n");
        kfree(key);
        kfree(type);
        return -ENOMEM;
    }
    db->type_val_to_struct = new_type_val_to_struct;

    char **new_val_to_name_types =
        ksu_kvrealloc(db->sym_val_to_name[SYM_TYPES], sizeof(char *) * value,
                    sizeof(char *) * (value - 1));
    if (!new_val_to_name_types) {
        pr_err("add_type: alloc val_to_name failed\n");
        kfree(key);
        kfree(type);
        return -ENOMEM;
    }
    db->sym_val_to_name[SYM_TYPES] = new_val_to_name_types;
#endif

    ret = symtab_insert(&db->p_types, key, type);
    if (ret) {
        pr_err("add_type: insert symtab failed: %d\n", ret);
        kfree(key);
        kfree(type);
        return ret == -ENOMEM ? ret : -EUCLEAN;
    }

    db->p_types.nprim = value;

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 1, 0)
    ebitmap_init(&db->type_attr_map_array[value - 1]);
    ret = ebitmap_set_bit(&db->type_attr_map_array[value - 1], value - 1, 1);
    if (ret)
        return ret;

    db->type_val_to_struct[value - 1] = type;

    db->sym_val_to_name[SYM_TYPES][value - 1] = key;

    int i;
    for (i = 0; i < db->p_roles.nprim; ++i) {
        ret = ebitmap_set_bit(&db->role_val_to_struct[i]->types, value - 1, 1);
        if (ret)
            return ret;
    }

    return 0;
#elif defined(CONFIG_IS_HW_HISI)
	/*
   * Huawei use type_attr_map and type_val_to_struct.
   * And use ebitmap not flex_array.
   */
	size_t new_size = sizeof(struct ebitmap) * db->p_types.nprim;
	struct ebitmap *new_type_attr_map =
		(krealloc(db->type_attr_map, new_size, GFP_ATOMIC));

	struct type_datum **new_type_val_to_struct =
		krealloc(db->type_val_to_struct,
			 sizeof(*db->type_val_to_struct) * db->p_types.nprim,
			 GFP_ATOMIC);

	if (!new_type_attr_map) {
		pr_err("add_type: alloc type_attr_map failed\n");
		return -ENOMEM;
	}

	if (!new_type_val_to_struct) {
		pr_err("add_type: alloc type_val_to_struct failed\n");
		return -ENOMEM;
	}

	char **new_val_to_name_types =
		krealloc(db->sym_val_to_name[SYM_TYPES],
			 sizeof(char *) * db->symtab[SYM_TYPES].nprim,
			 GFP_ATOMIC);
	if (!new_val_to_name_types) {
		pr_err("add_type: alloc val_to_name failed\n");
		return -ENOMEM;
	}

	db->type_attr_map = new_type_attr_map;
	ebitmap_init(&db->type_attr_map[value - 1], HISI_SELINUX_EBITMAP_RO);
	ebitmap_set_bit(&db->type_attr_map[value - 1], value - 1, 1);

	db->type_val_to_struct = new_type_val_to_struct;
	db->type_val_to_struct[value - 1] = type;

	db->sym_val_to_name[SYM_TYPES] = new_val_to_name_types;
	db->sym_val_to_name[SYM_TYPES][value - 1] = key;

	int i;
	for (i = 0; i < db->p_roles.nprim; ++i) {
		ebitmap_set_bit(&db->role_val_to_struct[i]->types, value - 1,
				1);
	}

	return 0;
#else
	// flex_array is not extensible, we need to create a new bigger one instead
	struct flex_array *new_type_attr_map_array =
		flex_array_alloc(sizeof(struct ebitmap), db->p_types.nprim,
				 GFP_ATOMIC | __GFP_ZERO);

	struct flex_array *new_type_val_to_struct =
		flex_array_alloc(sizeof(struct type_datum *), db->p_types.nprim,
				 GFP_ATOMIC | __GFP_ZERO);

	struct flex_array *new_val_to_name_types =
		flex_array_alloc(sizeof(char *), db->symtab[SYM_TYPES].nprim,
				 GFP_ATOMIC | __GFP_ZERO);

	if (!new_type_attr_map_array) {
		pr_err("add_type: alloc type_attr_map_array failed\n");
		return -ENOMEM;
	}

	if (!new_type_val_to_struct) {
		pr_err("add_type: alloc type_val_to_struct failed\n");
		return -ENOMEM;
	}

	if (!new_val_to_name_types) {
		pr_err("add_type: alloc val_to_name failed\n");
		return -ENOMEM;
	}

	// preallocate so we don't have to worry about the put ever failing
	if (flex_array_prealloc(new_type_attr_map_array, 0, db->p_types.nprim,
				GFP_ATOMIC | __GFP_ZERO)) {
		pr_err("add_type: prealloc type_attr_map_array failed\n");
		return -ENOMEM;
	}

	if (flex_array_prealloc(new_type_val_to_struct, 0, db->p_types.nprim,
				GFP_ATOMIC | __GFP_ZERO)) {
		pr_err("add_type: prealloc type_val_to_struct_array failed\n");
		return -ENOMEM;
	}

	if (flex_array_prealloc(new_val_to_name_types, 0,
				db->symtab[SYM_TYPES].nprim,
				GFP_ATOMIC | __GFP_ZERO)) {
		pr_err("add_type: prealloc val_to_name_types failed\n");
		return -ENOMEM;
	}

	int j;
	void *old_elem;
	// copy the old data or pointers to new flex arrays
	for (j = 0; j < db->type_attr_map_array->total_nr_elements; j++) {
		old_elem = flex_array_get(db->type_attr_map_array, j);
		if (old_elem)
			flex_array_put(new_type_attr_map_array, j, old_elem,
				       GFP_ATOMIC | __GFP_ZERO);
	}

	for (j = 0; j < db->type_val_to_struct_array->total_nr_elements; j++) {
		old_elem = flex_array_get_ptr(db->type_val_to_struct_array, j);
		if (old_elem)
			flex_array_put_ptr(new_type_val_to_struct, j, old_elem,
					   GFP_ATOMIC | __GFP_ZERO);
	}

	for (j = 0; j < db->symtab[SYM_TYPES].nprim; j++) {
		old_elem =
			flex_array_get_ptr(db->sym_val_to_name[SYM_TYPES], j);
		if (old_elem)
			flex_array_put_ptr(new_val_to_name_types, j, old_elem,
					   GFP_ATOMIC | __GFP_ZERO);
	}

	// store the pointer of old flex arrays first, when assigning new ones we
	// should free it
	struct flex_array *old_fa;

	old_fa = db->type_attr_map_array;
	db->type_attr_map_array = new_type_attr_map_array;
	if (old_fa) {
		flex_array_free(old_fa);
	}

	ebitmap_init(flex_array_get(db->type_attr_map_array, value - 1));
	ebitmap_set_bit(flex_array_get(db->type_attr_map_array, value - 1),
			value - 1, 1);

	old_fa = db->type_val_to_struct_array;
	db->type_val_to_struct_array = new_type_val_to_struct;
	if (old_fa) {
		flex_array_free(old_fa);
	}
	flex_array_put_ptr(db->type_val_to_struct_array, value - 1, type,
			   GFP_ATOMIC | __GFP_ZERO);

	old_fa = db->sym_val_to_name[SYM_TYPES];
	db->sym_val_to_name[SYM_TYPES] = new_val_to_name_types;
	if (old_fa) {
		flex_array_free(old_fa);
	}
	flex_array_put_ptr(db->sym_val_to_name[SYM_TYPES], value - 1, key,
			   GFP_ATOMIC | __GFP_ZERO);

	int i;
	for (i = 0; i < db->p_roles.nprim; ++i) {
		ebitmap_set_bit(&db->role_val_to_struct[i]->types, value - 1, 1);
	}
	return 0;
#endif
}

static int set_type_state(struct policydb *db, const char *type_name,
                          bool permissive)
{
    struct type_datum *type;
    int ret;

    if (!type_name) {
        struct hashtab_node *node;
        ksu_hashtab_for_each(db->p_types.table, node) {
            type = node->datum;
            ret = ebitmap_set_bit(&db->permissive_map, type->value, permissive);
            if (ret)
                return ret;
        }
        return 0;
    }
    type = symtab_search(&db->p_types, type_name);
    if (!type)
        return -EINVAL;
    return ebitmap_set_bit(&db->permissive_map, type->value, permissive);
}

static int add_typeattribute_raw(struct policydb *db, struct type_datum *type,
                                  struct type_datum *attr)
{
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 1, 0)
    struct ebitmap *sattr = &db->type_attr_map_array[type->value - 1];

#elif defined(CONFIG_IS_HW_HISI)
	/*
   *   HISI_SELINUX_EBITMAP_RO is Huawei's unique features.
   */
	struct ebitmap *sattr = &db->type_attr_map[type->value - 1],
		       HISI_SELINUX_EBITMAP_RO;
#else
	struct ebitmap *sattr =
		flex_array_get(db->type_attr_map_array, type->value - 1);
#endif
    int ret = ebitmap_set_bit(sattr, attr->value - 1, 1);
    if (ret)
        return ret;

    struct hashtab_node *node;
    struct constraint_node *n;
    struct constraint_expr *e;
    ksu_hashtab_for_each(db->p_classes.table, node)
    {
        struct class_datum *cls = (struct class_datum *)(node->datum);
        for (n = cls->constraints; n; n = n->next) {
            for (e = n->expr; e; e = e->next) {
                if (e->expr_type == CEXPR_NAMES && e->type_names &&
                    ebitmap_get_bit(&e->type_names->types, attr->value - 1)) {
                    ret = ebitmap_set_bit(&e->names, type->value - 1, 1);
                    if (ret)
                        return ret;
                }
            }
        }
    };
    return 0;
}

static int add_typeattribute(struct policydb *db, const char *type,
                              const char *attr)
{
    struct type_datum *type_d = symtab_search(&db->p_types, type);
    if (type_d == NULL) {
        pr_info("type %s does not exist\n", type);
        return -EINVAL;
    } else if (type_d->attribute) {
        pr_info("type %s is an attribute\n", attr);
        return -EINVAL;
    }

    struct type_datum *attr_d = symtab_search(&db->p_types, attr);
    if (attr_d == NULL) {
        pr_info("attribute %s does not exist\n", type);
        return -EINVAL;
    } else if (!attr_d->attribute) {
        pr_info("type %s is not an attribute \n", attr);
        return -EINVAL;
    }

    return add_typeattribute_raw(db, type_d, attr_d);
}

//////////////////////////////////////////////////////////////////////////

// Operation on types
int ksu_type(struct policydb *db, const char *name, const char *attr)
{
    struct type_datum *attribute = symtab_search(&db->p_types, attr);
    int ret;

    /* A missing attribute must not leave a half-created type in the batch. */
    if (!attribute || !attribute->attribute)
        return -EINVAL;
    ret = add_type(db, name, false);
    if (ret)
        return ret;
    return add_typeattribute(db, name, attr);
}

int ksu_attribute(struct policydb *db, const char *name)
{
    return add_type(db, name, true);
}

int ksu_permissive(struct policydb *db, const char *type)
{
    return set_type_state(db, type, true);
}

int ksu_enforce(struct policydb *db, const char *type)
{
    return set_type_state(db, type, false);
}

int ksu_typeattribute(struct policydb *db, const char *type, const char *attr)
{
    return add_typeattribute(db, type, attr);
}

bool ksu_exists(struct policydb *db, const char *type)
{
    return symtab_search(&db->p_types, type) != NULL;
}

// Access vector rules
int ksu_allow(struct policydb *db, const char *src, const char *tgt,
               const char *cls, const char *perm)
{
    return add_rule(db, src, tgt, cls, perm, AVTAB_ALLOWED, false);
}

int ksu_deny(struct policydb *db, const char *src, const char *tgt,
              const char *cls, const char *perm)
{
    return add_rule(db, src, tgt, cls, perm, AVTAB_ALLOWED, true);
}

int ksu_auditallow(struct policydb *db, const char *src, const char *tgt,
                    const char *cls, const char *perm)
{
    return add_rule(db, src, tgt, cls, perm, AVTAB_AUDITALLOW, false);
}
int ksu_dontaudit(struct policydb *db, const char *src, const char *tgt,
                   const char *cls, const char *perm)
{
    return add_rule(db, src, tgt, cls, perm, AVTAB_AUDITDENY, true);
}

// Extended permissions access vector rules
int ksu_allowxperm(struct policydb *db, const char *src, const char *tgt,
                    const char *cls, const char *range)
{
    return add_xperm_rule(db, src, tgt, cls, range, AVTAB_XPERMS_ALLOWED,
                          false);
}

int ksu_auditallowxperm(struct policydb *db, const char *src, const char *tgt,
                         const char *cls, const char *range)
{
    return add_xperm_rule(db, src, tgt, cls, range, AVTAB_XPERMS_AUDITALLOW,
                          false);
}

int ksu_dontauditxperm(struct policydb *db, const char *src, const char *tgt,
                        const char *cls, const char *range)
{
    return add_xperm_rule(db, src, tgt, cls, range, AVTAB_XPERMS_DONTAUDIT,
                          false);
}

// Type rules
int ksu_type_transition(struct policydb *db, const char *src, const char *tgt,
                         const char *cls, const char *def, const char *obj)
{
    if (obj) {
        return add_filename_trans(db, src, tgt, cls, def, obj);
    } else {
        return add_type_rule(db, src, tgt, cls, def, AVTAB_TRANSITION);
    }
}

int ksu_type_change(struct policydb *db, const char *src, const char *tgt,
                     const char *cls, const char *def)
{
    return add_type_rule(db, src, tgt, cls, def, AVTAB_CHANGE);
}

int ksu_type_member(struct policydb *db, const char *src, const char *tgt,
                     const char *cls, const char *def)
{
    return add_type_rule(db, src, tgt, cls, def, AVTAB_MEMBER);
}

// File system labeling
int ksu_genfscon(struct policydb *db, const char *fs_name, const char *path,
                  const char *ctx)
{
    return add_genfscon(db, fs_name, path, ctx);
}

#define KSU_SEPOL_MAX_POLICY_SIZE SZ_64M

#ifdef SELINUX_POLICY_INSTEAD_SELINUX_SS
/*
 * policydb_write() uses put_entry() for all serialized data. In this vendor
 * tree put_entry() supports a NULL data pointer as a checked counting pass.
 */
int ksu_policydb_serialize(struct policydb *db, void **data, size_t *len)
{
	struct policy_file fp = {
		.data = NULL,
		.len = SIZE_MAX,
	};
	void *buffer;
	size_t serialized_len;
	int ret;

	if (!db || !data || !len)
		return -EINVAL;

	*data = NULL;
	*len = 0;

	ret = policydb_write(db, &fp);
	if (ret)
		return ret;

	serialized_len = SIZE_MAX - fp.len;
	if (!serialized_len || serialized_len > KSU_SEPOL_MAX_POLICY_SIZE)
		return -E2BIG;

	buffer = kvmalloc(serialized_len, GFP_KERNEL);
	if (!buffer)
		return -ENOMEM;

	fp.data = buffer;
	fp.len = serialized_len;
	ret = policydb_write(db, &fp);
	if (ret || fp.len) {
		kvfree(buffer);
		return ret ? ret : -EIO;
	}

	*data = buffer;
	*len = serialized_len;
	return 0;
}

int ksu_policydb_clone(struct policydb *source, struct policydb **copy)
{
	struct policydb *new_db;
	struct policy_file fp;
	void *serialized;
	size_t serialized_len;
	int ret;

	if (!source || !copy)
		return -EINVAL;

	*copy = NULL;
	ret = ksu_policydb_serialize(source, &serialized, &serialized_len);
	if (ret)
		return ret;

	new_db = kzalloc(sizeof(*new_db), GFP_KERNEL);
	if (!new_db) {
		kvfree(serialized);
		return -ENOMEM;
	}

	fp.data = serialized;
	fp.len = serialized_len;
	ret = policydb_read(new_db, &fp);
	kvfree(serialized);
	if (ret) {
		/* policydb_read() destroys its partially initialized policydb. */
		kfree(new_db);
		return ret;
	}

	*copy = new_db;
	return 0;
}

void ksu_policydb_destroy(struct policydb *db)
{
	if (!db)
		return;

	policydb_destroy(db);
	kfree(db);
}

/* Caller holds selinux_state.policy_mutex; commit is the final operation. */
int ksu_policydb_install(struct policydb *db)
{
	struct selinux_load_state load_state = {};
	struct selinux_policy *old_policy;
	void *serialized;
	size_t serialized_len;
	int ret;

	if (!db)
		return -EINVAL;
	if (!selinux_state.initialized)
		return -EAGAIN;

	old_policy = rcu_dereference_protected(
		selinux_state.policy,
		lockdep_is_held(&selinux_state.policy_mutex));
	if (!old_policy)
		return -EAGAIN;

	ret = ksu_policydb_serialize(db, &serialized, &serialized_len);
	if (ret)
		return ret;

	ret = security_load_policy(&selinux_state, serialized, serialized_len,
				  &load_state);
	kvfree(serialized);
	if (ret)
		return ret;

	/* No fallible operation is permitted after native load preparation. */
	selinux_policy_commit(&selinux_state, &load_state);
	return 0;
}

#else
/* Legacy kernels mutate the live policy and maintain policydb.len in place. */
#define KSU_SEPOL_SYNC_SLACK SZ_256K
#define KSU_SEPOL_SYNC_MAX_TRIES 4

static int ksu_policydb_sync_len(struct policydb *db, const char *tag)
{
	unsigned int attempt = 0;
	size_t cap;
	int ret = -EINVAL;

	if (db->len > KSU_SEPOL_MAX_POLICY_SIZE - KSU_SEPOL_SYNC_SLACK)
		return -E2BIG;
	cap = db->len + KSU_SEPOL_SYNC_SLACK;

	while (attempt++ < KSU_SEPOL_SYNC_MAX_TRIES &&
	       cap <= KSU_SEPOL_MAX_POLICY_SIZE) {
		struct policy_file fp;
		size_t remaining;
		void *buf = kvmalloc(cap, GFP_KERNEL);

		if (!buf)
			return -ENOMEM;
		fp.data = buf;
		fp.len = cap;
		ret = policydb_write(db, &fp);
		remaining = fp.len;
		kvfree(buf);
		if (!ret) {
			db->len = cap - remaining;
			return 0;
		}
		if (ret != -EINVAL)
			return ret;
		if (cap > KSU_SEPOL_MAX_POLICY_SIZE / 2)
			break;
		cap *= 2;
	}
	pr_err("sepolicy: [%s] cannot measure policydb (%d)\n", tag, ret);
	return ret;
}

int ksu_policydb_fixup_len(struct policydb *db, const char *tag)
{
	return ksu_policydb_sync_len(db, tag);
}
#endif
