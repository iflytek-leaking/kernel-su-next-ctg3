#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Host fault-injection checks for the CTG3 root-profile precommit path.

Extracts the actual C helpers and uses small credential/allocator/SELinux test
doubles. Does not test kernel credential RCU, seccomp, namespaces or device boot.
Requires a native C compiler (CC, default cc).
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
    match = re.search(r"^(?:static )?(?:int|void) " + name + r"\([^;]+?\n\{",
                      text, re.M | re.S)
    if not match:
        raise AssertionError("missing function: " + name)
    brace = text.index("{", match.start())
    depth, end = 1, brace + 1
    while depth:
        depth += (text[end] == "{") - (text[end] == "}")
        end += 1
    return text[match.start():end]


PRELUDE = r'''
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#define KERNEL_VERSION(a,b,c) (((a)<<16) | ((b)<<8) | (c))
#define LINUX_VERSION_CODE KERNEL_VERSION(5,10,66)
#define KSU_MAX_GROUPS 32
#define KSU_SELINUX_DOMAIN 64
#define KERNEL_SU_CONTEXT "u:r:ksu:s0"
#define TIF_KSU_DISABLE_ESCAPE_WITH_ROOT 63
#define FLAG_KSU_NO_NEW_PRIVS 1
#define pr_warn(...) ((void)0)
#define pr_err(...) ((void)0)
#define pr_info(...) ((void)0)
#define BUILD_BUG_ON(e) _Static_assert(!(e), "BUILD_BUG_ON")
typedef uint32_t u32;
typedef int32_t __s32;
typedef uint32_t __u32;
typedef uint64_t __u64;
typedef uint64_t kernel_cap_t;
typedef struct { uint32_t val; } kuid_t;
typedef struct { uint32_t val; } kgid_t;
struct group_info { unsigned refs, ngroups; kgid_t gid[KSU_MAX_GROUPS]; };
struct user_struct { unsigned refs; kuid_t uid; };
struct task_security_struct { u32 sid, create_sid, keycreate_sid, sockcreate_sid, exec_sid; };
struct cred {
    kuid_t uid, suid, euid, fsuid;
    kgid_t gid, sgid, egid, fsgid;
    unsigned securebits;
    kernel_cap_t cap_effective, cap_permitted, cap_bset, cap_inheritable, cap_ambient;
    struct group_info *group_info;
    struct user_struct *user;
    struct task_security_struct tsec;
};
struct task_struct { struct cred *cred; };
static struct task_struct task;
#define current (&task)
static int live_creds, live_users, live_groups;
static int prepare_fail, user_fail, groups_fail, domain_error, missing_tsec;
static int commits, aborts, profile_gets, profile_puts, seccomp_calls, mount_calls;
static bool escape_disabled;
static struct group_info *get_group_info(struct group_info *g) { ++g->refs; return g; }
static void put_group_info(struct group_info *g) {
    assert(g && g->refs);
    if (!--g->refs) { --live_groups; free(g); }
}
static struct group_info *groups_alloc(unsigned n) {
    struct group_info *g;
    if (groups_fail) return NULL;
    assert(n <= KSU_MAX_GROUPS); g = calloc(1, sizeof(*g)); assert(g);
    ++live_groups; g->refs = 1; g->ngroups = n; return g;
}
static void groups_sort(struct group_info *g) {
    unsigned i, j;
    for (i = 0; i < g->ngroups; ++i)
        for (j = i + 1; j < g->ngroups; ++j)
            if (g->gid[j].val < g->gid[i].val) {
                kgid_t tmp = g->gid[i]; g->gid[i] = g->gid[j]; g->gid[j] = tmp;
            }
}
static void set_groups(struct cred *c, struct group_info *g) {
    put_group_info(c->group_info); c->group_info = get_group_info(g);
}
static void *current_user_ns(void) { return NULL; }
static kgid_t make_kgid(void *ns, gid_t gid) { (void)ns; return (kgid_t){gid}; }
static bool gid_valid(kgid_t gid) { return gid.val != UINT32_MAX; }
static struct user_struct *alloc_uid(kuid_t uid) {
    struct user_struct *u;
    if (user_fail) return NULL;
    u = calloc(1, sizeof(*u)); assert(u); ++live_users;
    u->refs = 1; u->uid = uid; return u;
}
static void free_uid(struct user_struct *u) {
    assert(u && u->refs); if (!--u->refs) { --live_users; free(u); }
}
static struct cred *prepare_creds(void) {
    struct cred *c;
    if (prepare_fail) return NULL;
    c = malloc(sizeof(*c)); assert(c); *c = *current->cred; ++live_creds;
    get_group_info(c->group_info); ++c->user->refs; return c;
}
static void free_cred(struct cred *c) {
    put_group_info(c->group_info); free_uid(c->user); --live_creds; free(c);
}
static void abort_creds(struct cred *c) { ++aborts; free_cred(c); }
static int commit_creds(struct cred *c) {
    ++commits; free_cred(current->cred); current->cred = c; return 0;
}
static bool test_thread_flag(int flag) { (void)flag; return escape_disabled; }
static void set_thread_flag(int flag) { (void)flag; escape_disabled = true; }
static void disable_seccomp(void) { ++seccomp_calls; }
static void setup_mount_ns(int ns) { (void)ns; ++mount_calls; }
static struct task_security_struct *selinux_cred(struct cred *c) {
    return missing_tsec ? NULL : &c->tsec;
}
static int security_secctx_to_secid(const char *domain, size_t len, u32 *sid) {
    assert(domain && len == strlen(domain));
    if (domain_error) return domain_error;
    *sid = 42; return 0;
}
'''

PROFILE_STUBS = r'''
static struct root_profile profile;
static struct root_profile *ksu_get_root_profile(uid_t uid) {
    assert(uid == current->cred->uid.val); ++profile_gets; return &profile;
}
static void ksu_put_root_profile(struct root_profile *p) {
    assert(p == &profile); ++profile_puts;
}
static void init_fixture(void) {
    assert(!live_creds && !live_groups && !live_users);
    prepare_fail = user_fail = groups_fail = domain_error = missing_tsec = 0;
    commits = aborts = profile_gets = profile_puts = seccomp_calls = mount_calls = 0;
    escape_disabled = false; memset(&profile, 0, sizeof(profile));
    profile.groups_count = 2; profile.groups[0] = 3003; profile.groups[1] = 2000;
    strcpy(profile.selinux_domain, KERNEL_SU_CONTEXT);
    profile.capabilities.effective = 0xffff;
    current->cred = calloc(1, sizeof(*current->cred)); assert(current->cred);
    ++live_creds;
    current->cred->uid.val = current->cred->suid.val = 10000;
    current->cred->euid.val = current->cred->fsuid.val = 10000;
    current->cred->gid.val = current->cred->sgid.val = 10000;
    current->cred->egid.val = current->cred->fsgid.val = 10000;
    current->cred->securebits = 7;
    current->cred->cap_effective = current->cred->cap_permitted = 3;
    current->cred->cap_bset = current->cred->cap_inheritable = 3;
    current->cred->cap_ambient = 3;
    current->cred->user = alloc_uid(current->cred->uid);
    current->cred->group_info = groups_alloc(1);
    current->cred->group_info->gid[0].val = 9999;
    current->cred->tsec = (struct task_security_struct){7, 8, 9, 10, 11};
}
static void finish_fixture(void) {
    free_cred(current->cred); current->cred = NULL;
    assert(!live_creds && !live_groups && !live_users);
}
static void assert_failure(int expected) {
    struct cred *original = current->cred;
    struct cred copy = *original;
    assert(escape_with_root_profile() == expected);
    assert(current->cred == original && !memcmp(original, &copy, sizeof(copy)));
    assert(commits == 0 && !seccomp_calls && !mount_calls);
    assert(profile_gets == profile_puts);
    assert(aborts == (prepare_fail ? 0 : 1));
    assert(original->group_info->refs == 1 && original->user->refs == 1);
    assert(live_creds == 1 && live_groups == 1 && live_users == 1);
}
'''

TESTS = r'''
static void test_failures(void) {
    init_fixture(); prepare_fail = 1; assert_failure(-ENOMEM); finish_fixture();
    init_fixture(); user_fail = 1; assert_failure(-ENOMEM); finish_fixture();
    init_fixture(); current->cred->euid.val = 0;
    assert_failure(-EALREADY); finish_fixture();
    init_fixture(); escape_disabled = true; assert_failure(-EPERM); finish_fixture();
    init_fixture(); profile.groups_count = KSU_MAX_GROUPS + 1;
    assert_failure(-EINVAL); finish_fixture();
    init_fixture(); groups_fail = 1; assert_failure(-ENOMEM); finish_fixture();
    init_fixture(); profile.groups_count = 1; profile.groups[0] = 0;
    groups_fail = 1; assert_failure(-ENOMEM); finish_fixture();
    init_fixture(); profile.groups[1] = -1; assert_failure(-EINVAL); finish_fixture();
    init_fixture(); domain_error = -ENOMEM; assert_failure(-ENOMEM); finish_fixture();
    init_fixture(); domain_error = -EINVAL; assert_failure(-EINVAL); finish_fixture();
    init_fixture(); missing_tsec = 1; assert_failure(-EINVAL); finish_fixture();
    puts("PASS profile precommit errors abort without credentials or side effects");
}
static void test_success(void) {
    unsigned variant;
    for (variant = 0; variant < 4; ++variant) {
        init_fixture();
        if (variant == 1) profile.groups_count = 0;
        if (variant == 2) {
            profile.gid = 2000; profile.capabilities.effective = 0;
            profile.groups_count = 1; profile.groups[0] = 0;
        }
        if (variant == 3) { profile.uid = 2000; profile.gid = 2000; profile.flags = FLAG_KSU_NO_NEW_PRIVS; }
        assert(!escape_with_root_profile());
        assert(commits == 1 && !aborts && seccomp_calls == 1 && mount_calls == 1);
        assert(profile_gets == 1 && profile_puts == 1);
        assert(current->cred->uid.val == (u32)profile.uid);
        assert(current->cred->euid.val == (u32)profile.uid);
        assert(current->cred->user->uid.val == (u32)profile.uid);
        assert(current->cred->gid.val == (u32)profile.gid);
        assert(current->cred->cap_effective == profile.capabilities.effective);
        assert(current->cred->tsec.sid == 42 && current->cred->tsec.exec_sid == 11);
        assert(!current->cred->tsec.create_sid && !current->cred->tsec.keycreate_sid);
        assert(!current->cred->tsec.sockcreate_sid);
        if (variant == 0 || variant == 3) {
            assert(current->cred->group_info->ngroups == 2);
            assert(current->cred->group_info->gid[0].val == 2000);
            assert(current->cred->group_info->gid[1].val == 3003);
        }
        if (variant == 1) assert(current->cred->group_info->ngroups == 0);
        if (variant == 2) {
            assert(current->cred->fsgid.val == 2000);
            assert(current->cred->group_info->ngroups == 1);
            assert(current->cred->group_info->gid[0].val == 0);
        }
        if (variant == 3) {
            assert(escape_disabled);
            assert(current->cred->cap_inheritable == profile.capabilities.effective);
        }
        finish_fixture();
    }
    puts("PASS profile success commits once and preserves configured groups/domain");
}
static void test_init_domain(void) {
    struct cred *original;
    init_fixture(); original = current->cred; domain_error = -EINVAL;
    escape_to_root_for_init();
    assert(current->cred == original && current->cred->tsec.sid == 7);
    assert(!commits && aborts == 1 && !profile_gets && !profile_puts);
    finish_fixture();
    init_fixture(); prepare_fail = 1; original = current->cred;
    escape_to_root_for_init(); assert(current->cred == original && !commits && !aborts);
    finish_fixture();
    init_fixture(); escape_to_root_for_init();
    assert(commits == 1 && !aborts && current->cred->tsec.sid == 42);
    assert(!seccomp_calls && !mount_calls); finish_fixture();
    puts("PASS init domain failure aborts and success commits exactly once");
}
int main(void) {
    test_failures(); test_success(); test_init_domain();
    puts("All extracted root-profile helper regressions passed."); return 0;
}
'''


def main():
    profile_path = "drivers/kernelsu/policy/app_profile.c"
    selinux_path = "drivers/kernelsu/selinux/selinux.c"
    header = (ROOT / "drivers/kernelsu/include/uapi/app_profile.h").read_text()
    profile = re.search(r"^struct root_profile \{.*?^\};", header, re.M | re.S)
    if not profile:
        raise AssertionError("missing root_profile layout")
    parts = [PRELUDE, profile.group(), PROFILE_STUBS,
             function(selinux_path, "transive_to_domain"),
             function(selinux_path, "setup_selinux"),
             function(profile_path, "setup_groups"),
             function(profile_path, "escape_with_root_profile"),
             function(profile_path, "escape_to_root_for_init"), TESTS]
    # Prototype needed by the fixture's failure-check helper.
    parts.insert(2, "int escape_with_root_profile(void);")
    with tempfile.TemporaryDirectory(prefix="ctg3-profile-test-") as tmp:
        src, binary = Path(tmp) / "test.c", Path(tmp) / "test"
        src.write_text("\n\n".join(parts))
        command = shlex.split(os.environ.get("CC", "cc"))
        subprocess.run(command + ["-std=gnu11", "-O1", "-Wall", "-Wextra",
                                  "-Werror", "-Wno-unused-variable", "-Wno-sign-compare",
                                  str(src), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    main()
