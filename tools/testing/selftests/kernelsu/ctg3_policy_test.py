#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Host regressions for the CTG3 port's real C helpers, with mocked allocators.

This does not load a kernel or test native SELinux/RCU execution. It extracts
bounded helpers from this source tree, compiles them against small test doubles,
and injects allocation failures. Requires a native C compiler (CC, default cc).
"""
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[4]


def function(path, name):
    text = (ROOT / path).read_text()
    match = re.search(
        r"^(?:static\s+)?(?:inline\s+)?(?:int|bool|size_t)\s+" + name
        + r"\([^;]+?\n\{", text, re.M | re.S)
    if not match:
        raise AssertionError("missing function: " + name)
    start = match.start()
    brace = text.index("{", match.start())
    depth, end = 1, brace + 1
    while depth:
        depth += (text[end] == "{") - (text[end] == "}")
        end += 1
    return text[start:end]


PRELUDE = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#define KERNEL_VERSION(a,b,c) (((a) << 16) | ((b) << 8) | (c))
#define LINUX_VERSION_CODE KERNEL_VERSION(5,10,66)
#define KSU_SEPOL_GFP 0
#define GFP_KERNEL 0
#define U16_MAX UINT16_MAX
#define U32_MAX UINT32_MAX
#define SYM_TYPES 0
#define CEXPR_NAMES 5
#define pr_err(...) ((void)0)
#define pr_warn(...) ((void)0)
#define pr_info(...) ((void)0)
#define check_mul_overflow(a,b,c) __builtin_mul_overflow(a,b,c)
typedef uint32_t u32;
static long fail_at = -1, allocations, live_blocks;
static bool should_fail(void) { return allocations++ == fail_at; }
static void *test_alloc(size_t size) {
    void *p;
    if (should_fail()) return NULL;
    p = calloc(1, size ? size : 1);
    assert(p); live_blocks++; return p;
}
static void test_free(void *p) { if (p) { live_blocks--; free(p); } }
static void *kzalloc(size_t n, int flags) { (void)flags; return test_alloc(n); }
static void *kmemdup(const void *p, size_t n, int flags) {
    void *copy = kzalloc(n, flags); if (copy) memcpy(copy, p, n); return copy;
}
static char *kstrdup(const char *p, int flags) {
    return kmemdup(p, strlen(p) + 1, flags);
}
#define kfree test_free
static void *test_kvrealloc(void *p, size_t size, size_t oldsize) {
    void *copy = test_alloc(size);
    if (copy) { if (oldsize) memcpy(copy, p, oldsize); test_free(p); }
    return copy;
}
#define ksu_kvrealloc(p,n,o) test_kvrealloc(p,n,o)
struct ebitmap_node { unsigned int unused; };
struct ebitmap { uint64_t *bits; };
static void ebitmap_init(struct ebitmap *e) { e->bits = NULL; }
static void ebitmap_destroy(struct ebitmap *e) {
    test_free(e->bits); e->bits = NULL;
}
static int ebitmap_get_bit(struct ebitmap *e, unsigned long bit) {
    assert(bit < 64); return e->bits && ((*e->bits >> bit) & 1);
}
static int ebitmap_set_bit(struct ebitmap *e, unsigned long bit, int value) {
    assert(bit < 64);
    if (!value) { if (e->bits) *e->bits &= ~(UINT64_C(1) << bit); return 0; }
    if (!e->bits) { e->bits = test_alloc(sizeof(*e->bits)); if (!e->bits) return -ENOMEM; }
    *e->bits |= UINT64_C(1) << bit; return 0;
}
#define ebitmap_for_each_positive_bit(e,n,b) \
    for ((b)=0, (n)=NULL; (b)<64; ++(b)) if (ebitmap_get_bit((e),(b)))
struct type_datum { u32 value; unsigned int primary, attribute; };
struct role_datum { struct ebitmap types; };
struct type_set { struct ebitmap types; };
struct constraint_expr {
    u32 expr_type; struct type_set *type_names;
    struct ebitmap names; struct constraint_expr *next;
};
struct constraint_node { struct constraint_expr *expr; struct constraint_node *next; };
struct class_datum { u32 value; struct constraint_node *constraints; };
struct hashtab_node { void *datum; };
struct hashtab { u32 size; };
struct symtab { u32 nprim; struct hashtab table; };
struct filename_trans_key { u32 ttype, tclass; char *name; };
struct filename_trans_datum {
    struct ebitmap stypes; u32 otype; struct filename_trans_datum *next;
};
struct policydb {
    struct symtab p_types, p_classes;
    struct ebitmap *type_attr_map_array;
    struct type_datum **type_val_to_struct;
    char **sym_val_to_name[1];
    struct role_datum **role_val_to_struct;
    struct symtab p_roles;
    struct hashtab filename_trans;
    u32 compat_filename_trans_count;
    struct ebitmap filename_trans_ttypes;
    /* Test fixture storage only: not a replacement for native policydb. */
    struct type_datum fixture_types[5];
    struct class_datum fixture_class;
    struct hashtab_node fixture_class_node;
    struct type_datum *added_type;
    char *added_name;
    void *type_hash_node;
    struct filename_trans_datum *head;
    struct filename_trans_key *filename_key;
    void *filename_hash_node;
};
static struct policydb *fixture;
static void *symtab_search(struct symtab *s, const char *name) {
    if (s == &fixture->p_classes) return !strcmp(name,"file") ? &fixture->fixture_class : NULL;
    if (!strcmp(name,"src")) return &fixture->fixture_types[0];
    if (!strcmp(name,"other")) return &fixture->fixture_types[1];
    if (!strcmp(name,"tgt")) return &fixture->fixture_types[2];
    if (!strcmp(name,"old")) return &fixture->fixture_types[3];
    if (!strcmp(name,"new")) return &fixture->fixture_types[4];
    if (fixture->added_name && !strcmp(name,fixture->added_name)) return fixture->added_type;
    return NULL;
}
static int symtab_insert(struct symtab *s, char *key, struct type_datum *type) {
    (void)s;
    fixture->type_hash_node = test_alloc(1);
    if (!fixture->type_hash_node) return -ENOMEM;
    fixture->added_type = type; fixture->added_name = key; return 0;
}
#define ksu_hashtab_for_each(h,n) \
    for ((n)=&fixture->fixture_class_node; (n); (n)=NULL)
static struct filename_trans_datum *policydb_filenametr_search(
    struct policydb *db, struct filename_trans_key *key) {
    (void)key; return db->head;
}
static int hashtab_init(struct hashtab *h, u32 size) { h->size = size; return 0; }
static const int filenametr_key_params;
static int hashtab_insert(struct hashtab *h, struct filename_trans_key *key,
                          struct filename_trans_datum *trans, int params) {
    (void)h; (void)params;
    fixture->filename_hash_node = test_alloc(1);
    if (!fixture->filename_hash_node) return -ENOMEM;
    fixture->head = trans; fixture->filename_key = key; return 0;
}
struct policy_file { char *data; size_t len; };
#define ALL NULL
typedef uint8_t u8;
struct sepol_data { u32 cmd, subcmd; };
struct sepol_batch_cursor { const u8 *cur, *end; };
'''

TESTS = r'''
static void init_fixture(struct policydb *db) {
    unsigned i;
    fail_at = -1; allocations = 0;
    memset(db, 0, sizeof(*db)); fixture = db;
    db->p_types.nprim = 5; db->fixture_class.value = 1;
    db->fixture_class_node.datum = &db->fixture_class;
    for (i=0; i<5; ++i) db->fixture_types[i].value = i+1;
}
static void destroy_fixture(struct policydb *db) {
    struct filename_trans_datum *p, *next;
    unsigned i;
    for (p=db->head; p; p=next) {
        next=p->next; ebitmap_destroy(&p->stypes); test_free(p);
    }
    if (db->filename_key) { test_free(db->filename_key->name); test_free(db->filename_key); }
    test_free(db->filename_hash_node);
    ebitmap_destroy(&db->filename_trans_ttypes);
    if (db->type_attr_map_array) for (i=0; i<db->p_types.nprim; ++i)
        ebitmap_destroy(&db->type_attr_map_array[i]);
    test_free(db->type_attr_map_array); test_free(db->type_val_to_struct);
    test_free(db->sym_val_to_name[0]);
    if (db->role_val_to_struct) for (i=0; i<db->p_roles.nprim; ++i) {
        ebitmap_destroy(&db->role_val_to_struct[i]->types);
        test_free(db->role_val_to_struct[i]);
    }
    test_free(db->role_val_to_struct);
    test_free(db->added_type); test_free(db->added_name); test_free(db->type_hash_node);
    assert(live_blocks == 0);
}
static void init_type_arrays(struct policydb *db) {
    unsigned i;
    db->type_attr_map_array = test_alloc(5*sizeof(*db->type_attr_map_array));
    db->type_val_to_struct = test_alloc(5*sizeof(*db->type_val_to_struct));
    db->sym_val_to_name[0] = test_alloc(5*sizeof(char *));
    db->p_roles.nprim = 2;
    db->role_val_to_struct = test_alloc(2*sizeof(*db->role_val_to_struct));
    for (i=0;i<2;++i) db->role_val_to_struct[i] = test_alloc(sizeof(struct role_datum));
}
static struct filename_trans_datum *transition(struct policydb *db, unsigned src, unsigned otype) {
    struct filename_trans_datum *p = test_alloc(sizeof(*p));
    assert(!ebitmap_set_bit(&p->stypes, src-1, 1)); p->otype = otype;
    if (!db->head) db->head=p; else db->head->next=p;
    return p;
}
static void test_put_entry(void) {
    char dst[10], src[]="abcd";
    struct policy_file fp;
    memset(dst, 0x5a, sizeof(dst)); fp.data=dst+1; fp.len=4;
    assert(!put_entry(src, 1, 4, &fp));
    assert(fp.data==dst+5 && fp.len==0 && !memcmp(dst+1,src,4));
    assert(dst[0]==0x5a && dst[5]==0x5a);
    assert(put_entry(src,1,1,&fp)==-EINVAL && fp.data==dst+5 && fp.len==0);
    fp.data=dst+1; fp.len=3;
    assert(put_entry(src,1,4,&fp)==-EINVAL && fp.len==3 && fp.data==dst+1);
    fp.data=NULL; fp.len=SIZE_MAX;
    assert(!put_entry(src,2,2,&fp) && fp.data==NULL && fp.len==SIZE_MAX-4);
    assert(put_entry(src,SIZE_MAX,2,&fp)==-EINVAL && fp.len==SIZE_MAX-4);
    assert(put_entry(src,1,-1,&fp)==-EINVAL && fp.len==SIZE_MAX-4);
    fp.len=0; assert(!put_entry(src,0,1,&fp));
    puts("PASS put_entry bounds, overflow, negative count and counting pass");
}
static void test_type_oom(void) {
    struct policydb db; long n; int ret; bool succeeded=false;
    for(n=0;n<32;++n) {
        init_fixture(&db); init_type_arrays(&db);
        allocations=0; fail_at=n;
        ret=add_type(&db,"added",false);
        assert(ret==0 || ret==-ENOMEM);
        if (!ret) {
            assert(db.p_types.nprim==6 && db.added_type);
            assert(ebitmap_get_bit(&db.type_attr_map_array[5],5));
            assert(ebitmap_get_bit(&db.role_val_to_struct[0]->types,5));
            assert(ebitmap_get_bit(&db.role_val_to_struct[1]->types,5));
            succeeded=true;
        }
        fail_at=-1; destroy_fixture(&db); if(succeeded) break;
    }
    assert(succeeded && n>=8);
    puts("PASS add_type allocation/bitmap failures and destroyable partial state");
}
static void test_attribute_oom(void) {
    struct policydb db; struct type_datum type={.value=1}, attr={.value=2,.attribute=1};
    struct type_set names; struct constraint_expr expr; struct constraint_node cons;
    long n; int ret;
    for(n=0;n<3;++n) {
        init_fixture(&db); init_type_arrays(&db); memset(&names,0,sizeof(names));
        memset(&expr,0,sizeof(expr)); memset(&cons,0,sizeof(cons));
        assert(!ebitmap_set_bit(&names.types,1,1));
        expr.expr_type=CEXPR_NAMES; expr.type_names=&names;
        cons.expr=&expr; db.fixture_class.constraints=&cons;
        allocations=0; fail_at=n;
        ret=add_typeattribute_raw(&db,&type,&attr);
        assert(ret==(n<2 ? -ENOMEM : 0));
        fail_at=-1; ebitmap_destroy(&expr.names); ebitmap_destroy(&names.types);
        destroy_fixture(&db);
    }
    puts("PASS typeattribute and constraint bitmap failure propagation");
}
static void test_filename_transitions(void) {
    struct policydb db; struct filename_trans_datum *old, *new;
    long n; int ret; bool succeeded=false;
    init_fixture(&db); old=transition(&db,1,4);
    assert(!ebitmap_set_bit(&old->stypes,1,1)); db.compat_filename_trans_count=2;
    assert(!add_filename_trans(&db,"src","tgt","file","new","name"));
    new=old->next;
    assert(new && old->otype==4 && new->otype==5);
    assert(!ebitmap_get_bit(&old->stypes,0) && ebitmap_get_bit(&old->stypes,1));
    assert(ebitmap_get_bit(&new->stypes,0) && db.compat_filename_trans_count==2);
    assert(!add_filename_trans(&db,"src","tgt","file","new","name"));
    assert(db.compat_filename_trans_count==2); destroy_fixture(&db);
    init_fixture(&db); old=transition(&db,1,4); new=transition(&db,3,5);
    assert(!ebitmap_set_bit(&old->stypes,1,1)); db.compat_filename_trans_count=3;
    assert(!add_filename_trans(&db,"src","tgt","file","new","name"));
    assert(old->next==new && !new->next && ebitmap_get_bit(&new->stypes,0));
    assert(ebitmap_get_bit(&old->stypes,1) && db.compat_filename_trans_count==3);
    destroy_fixture(&db);
    /* A new key exercises datum/bitmap/key/name/hash insertion cleanup. */
    for(n=0;n<16;++n) {
        init_fixture(&db); allocations=0; fail_at=n;
        ret=add_filename_trans(&db,"src","tgt","file","new","name");
        assert(ret==0 || ret==-ENOMEM);
        if (!ret) { assert(db.head && db.head->otype==5); succeeded=true; }
        fail_at=-1; destroy_fixture(&db); if(succeeded) break;
    }
    assert(succeeded && n>=6);
    /* Shared-source OOM must not change either original source's target. */
    for(n=0;n<3;++n) {
        init_fixture(&db); old=transition(&db,1,4);
        assert(!ebitmap_set_bit(&old->stypes,1,1)); db.compat_filename_trans_count=2;
        allocations=0; fail_at=n;
        assert(add_filename_trans(&db,"src","tgt","file","new","name")==-ENOMEM);
        assert(old->otype==4 && ebitmap_get_bit(&old->stypes,0));
        assert(ebitmap_get_bit(&old->stypes,1) && db.compat_filename_trans_count==2);
        fail_at=-1; destroy_fixture(&db);
    }
    puts("PASS filename shared-source split, merge, idempotence and OOM cleanup");
}
static void test_batch_parser(void) {
    uint8_t buf[24] = {0}; uint32_t len;
    const char *str = NULL;
    struct sepol_data header = {.cmd=4, .subcmd=0}, got;
    struct sepol_batch_cursor c;
    size_t n;
    memcpy(buf,&header,sizeof(header));
    for(n=0;n<sizeof(header);++n) {
        c.cur=buf; c.end=buf+n;
        assert(sepol_read_cmd_header(&c,&got)==-EINVAL && c.cur==buf);
    }
    c.cur=buf; c.end=buf+sizeof(header);
    assert(!sepol_read_cmd_header(&c,&got) && got.cmd==4 && c.cur==c.end);
    len=3; memcpy(buf,&len,4); memcpy(buf+4,"abc",4);
    c.cur=buf; c.end=buf+8;
    assert(!sepol_read_string(&c,&str) && !strcmp(str,"abc") && c.cur==c.end);
    c.cur=buf; c.end=buf+7; assert(sepol_read_string(&c,&str)==-EINVAL);
    buf[7]='x'; c.cur=buf; c.end=buf+8; assert(sepol_read_string(&c,&str)==-EINVAL);
    buf[5]=0; buf[7]=0; c.cur=buf; c.end=buf+8;
    assert(sepol_read_string(&c,&str)==-EINVAL);
    len=UINT32_MAX; memcpy(buf,&len,4); c.cur=buf; c.end=buf+8;
    assert(sepol_read_string(&c,&str)==-EINVAL);
    len=0; memcpy(buf,&len,4); buf[4]=0; c.cur=buf; c.end=buf+5;
    assert(!sepol_read_string(&c,&str) && str==NULL && c.cur==c.end);
    for(n=0;n<4;++n) {
        c.cur=buf; c.end=buf+n; assert(sepol_read_string(&c,&str)==-EINVAL);
    }
    puts("PASS batch parser truncated header/string, overflow, NUL and wildcard");
}
int main(void) {
    test_put_entry(); test_type_oom(); test_attribute_oom(); test_filename_transitions();
    test_batch_parser();
    assert(live_blocks==0); puts("All extracted-helper host regressions passed."); return 0;
}
'''


def main():
    sepol = "drivers/kernelsu/selinux/sepolicy.c"
    parts = [PRELUDE,
             function("security/selinux/ss/policydb.h", "put_entry"),
             function(sepol, "add_type"),
             function(sepol, "add_typeattribute_raw"),
             function(sepol, "add_filename_trans"),
             function("drivers/kernelsu/selinux/rules.c", "sepol_remaining"),
             function("drivers/kernelsu/selinux/rules.c", "sepol_read_cmd_header"),
             function("drivers/kernelsu/selinux/rules.c", "sepol_read_string"), TESTS]
    # Extraction includes all preprocessor branches; this fixture compiles 5.10.
    with tempfile.TemporaryDirectory(prefix="ctg3-policy-test-") as tmp:
        src, binary = Path(tmp) / "test.c", Path(tmp) / "test"
        src.write_text("\n\n".join(parts))
        command = shlex.split(os.environ.get("CC", "cc"))
        subprocess.run(command + ["-std=gnu11", "-O1", "-Wall", "-Wextra",
                                  "-Werror", "-Wno-unused-variable",
                                  "-Wno-sign-compare", "-Wno-unused-but-set-variable",
                                  str(src), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    main()
