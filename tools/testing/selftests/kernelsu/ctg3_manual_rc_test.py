#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Exercise the CTG3 manual init.rc proxy's actual C helpers on the host.

Uses small VFS/uaccess/allocator test doubles, not a running kernel. These tests
cannot establish PID 1 startup, VFS concurrency or real file_operations lifetime
correctness. Requires a native C compiler (CC, default cc).
"""
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[4]
SOURCE = ROOT / "drivers/kernelsu/runtime/ksud_integration.c"


def function(text, name):
    match = re.search(r"^static (?:ssize_t|int) " + name + r"\([^;]+?\n\{",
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
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#define __user
#define GFP_KERNEL 0
#define container_of(p,t,m) ((t *)((char *)(p) - offsetof(t,m)))
#define min_t(t,a,b) ((t)(a) < (t)(b) ? (t)(a) : (t)(b))
#define WRITE_ONCE(x,v) ((x) = (v))
#define DEFINE_MUTEX(n) int n
static void mutex_lock(int *m) { assert(*m == 0); ++*m; }
static void mutex_unlock(int *m) { assert(*m == 1); --*m; }
struct file;
struct kiocb { struct file *ki_filp; loff_t ki_pos; };
struct iov_iter { char *buf; size_t count, used; };
struct inode { loff_t size; };
struct file_operations {
    void *owner;
    ssize_t (*read)(struct file *, char *, size_t, loff_t *);
    ssize_t (*read_iter)(struct kiocb *, struct iov_iter *);
    int (*release)(struct inode *, struct file *);
};
struct file { const struct file_operations *f_op; struct inode inode; };
static struct inode *file_inode(struct file *f) { return &f->inode; }
static loff_t i_size_read(struct inode *i) { return i->size; }
static struct { int pid; } test_task = { 1 };
#define current (&test_task)
static const char STOCK[] = "stock\n";
static const char KERNEL_SU_RC[] = "ksu\n";
static const size_t ksu_rc_len = sizeof(KERNEL_SU_RC) - 1;
static char MODULE_RC[] = "module\n";
static char *module_rc_buf = MODULE_RC;
static size_t module_rc_len = sizeof(MODULE_RC) - 1;
static size_t copy_budget = SIZE_MAX;
static size_t copy_to_user(char *dst, const char *src, size_t count) {
    size_t n = count < copy_budget ? count : copy_budget;
    memcpy(dst, src, n);
    return count - n;
}
static size_t iov_iter_count(struct iov_iter *i) { return i->count - i->used; }
static size_t copy_to_iter(const char *src, size_t count, struct iov_iter *i) {
    size_t n = min_t(size_t, count, iov_iter_count(i));
    n = min_t(size_t, n, copy_budget);
    memcpy(i->buf + i->used, src, n); i->used += n;
    return n;
}
static int live_blocks, fail_alloc, load_error, load_calls;
static void *kzalloc(size_t n, int flags) {
    void *p;
    (void)flags;
    if (fail_alloc) return NULL;
    p = calloc(1, n); assert(p); ++live_blocks; return p;
}
static void kfree(void *p) { if (p) { --live_blocks; free(p); } }
static int load_module_rc_once(void) { ++load_calls; return load_error; }
static int owner_cookie, release_calls;
static const struct file_operations original_ops;
static ssize_t stock_read(struct file *f, char *buf, size_t count, loff_t *pos) {
    size_t n;
    if (!pos || *pos < 0) return -EINVAL;
    if (*pos >= f->inode.size) return 0;
    n = min_t(size_t, count, f->inode.size - *pos);
    memcpy(buf, STOCK + *pos, n); *pos += n; return n;
}
static ssize_t stock_read_iter(struct kiocb *io, struct iov_iter *to) {
    size_t n;
    if (io->ki_pos < 0) return -EINVAL;
    if (io->ki_pos >= io->ki_filp->inode.size) return 0;
    n = min_t(size_t, iov_iter_count(to), io->ki_filp->inode.size - io->ki_pos);
    memcpy(to->buf + to->used, STOCK + io->ki_pos, n);
    io->ki_pos += n; to->used += n; return n;
}
static int stock_release(struct inode *inode, struct file *f) {
    assert(inode == &f->inode && f->f_op == &original_ops);
    ++release_calls; return 37;
}
static const struct file_operations original_ops = {
    .owner = &owner_cookie, .read = stock_read,
    .read_iter = stock_read_iter, .release = stock_release,
};
'''

TESTS = r'''
static void init_file(struct file *f, const struct file_operations *ops) {
    f->f_op = ops; f->inode.size = sizeof(STOCK) - 1;
    test_task.pid = 1; copy_budget = SIZE_MAX;
    fail_alloc = load_error = 0;
    module_rc_len = sizeof(MODULE_RC) - 1;
}
static void close_file(struct file *f, const struct file_operations *ops) {
    int before = live_blocks;
    int ret = f->f_op->release(&f->inode, f);
    assert(ret == (ops->release ? 37 : 0));
    assert(f->f_op == ops && live_blocks == before - 1);
    /* __fput() can now use the original fops and its retained owner. */
    assert(f->f_op->owner == &owner_cookie);
}
static ssize_t proxy_read(struct file *f, char *buf, size_t count, loff_t *pos,
                          bool iter) {
    if (iter) {
        struct kiocb io = { .ki_filp = f, .ki_pos = *pos };
        struct iov_iter to = { .buf = buf, .count = count };
        ssize_t ret = f->f_op->read_iter(&io, &to);
        assert(ret < 0 ? to.used == 0 : to.used == (size_t)ret);
        *pos = io.ki_pos; return ret;
    }
    return f->f_op->read(f, buf, count, pos);
}
static void read_all(struct file *f, size_t chunk, bool iter) {
    char buf[64] = {0}, expected[64] = {0};
    loff_t pos = 0;
    size_t total = 0, expected_len = f->inode.size + ksu_rc_len + module_rc_len;
    ssize_t ret;
    memcpy(expected, STOCK, f->inode.size);
    memcpy(expected + f->inode.size, KERNEL_SU_RC, ksu_rc_len);
    memcpy(expected + f->inode.size + ksu_rc_len, MODULE_RC, module_rc_len);
    do {
        assert(total + chunk <= sizeof(buf));
        ret = proxy_read(f, buf + total, chunk, &pos, iter);
        assert(ret >= 0 && (size_t)ret <= chunk);
        total += ret; assert((size_t)pos == total);
    } while (ret);
    assert(total == expected_len && !memcmp(buf, expected, total));
}
static void test_reads(void) {
    unsigned mode;
    size_t chunk;
    for (mode = 0; mode < 2; ++mode) {
        for (chunk = 1; chunk <= 24; ++chunk) {
            struct file f, other;
            const struct file_operations *installed;
            int loads;
            init_file(&f, &original_ops);
            assert(!ksu_manual_rc_install(&f));
            installed = f.f_op; loads = load_calls;
            assert(installed != &original_ops && installed->owner == &owner_cookie);
            assert(!ksu_manual_rc_install(&f) && installed == f.f_op);
            assert(load_calls == loads);
            read_all(&f, chunk, mode);
            /* Independent offsets must not consume a shared append counter. */
            read_all(&f, chunk, mode);
            init_file(&other, &original_ops);
            assert(!ksu_manual_rc_install(&other) && other.f_op != f.f_op);
            read_all(&other, chunk, mode);
            close_file(&other, &original_ops); close_file(&f, &original_ops);
            /* A reopened descriptor gets a fresh proxy and full contents. */
            init_file(&f, &original_ops);
            assert(!ksu_manual_rc_install(&f));
            read_all(&f, chunk, mode); close_file(&f, &original_ops);
        }
    }
    assert(live_blocks == 0);
    puts("PASS manual rc read/read_iter short reads, independent offsets and reopen");
}
static void test_copy_faults(void) {
    unsigned mode, segment;
    for (mode = 0; mode < 2; ++mode) {
        for (segment = 0; segment < 2; ++segment) {
            struct file f;
            char buf[16] = {0};
            const char *expected = segment ? MODULE_RC : KERNEL_SU_RC;
            size_t len = segment ? sizeof(MODULE_RC) - 1 : ksu_rc_len;
            loff_t pos, start;
            init_file(&f, &original_ops); assert(!ksu_manual_rc_install(&f));
            start = f.inode.size + (segment ? ksu_rc_len : 0); pos = start;
            copy_budget = 0;
            assert(proxy_read(&f, buf, 0, &pos, mode) == 0 && pos == start);
            assert(proxy_read(&f, buf, len, &pos, mode) == -EFAULT && pos == start);
            copy_budget = 2;
            assert(proxy_read(&f, buf, len, &pos, mode) == 2 && pos == start + 2);
            copy_budget = SIZE_MAX;
            assert(proxy_read(&f, buf + 2, len - 2, &pos, mode) == (ssize_t)(len - 2));
            assert(pos == start + (loff_t)len && !memcmp(buf, expected, len));
            close_file(&f, &original_ops);
        }
    }
    puts("PASS manual rc partial user-copy and iterator fault/retry offsets");
}
static void test_boundaries(void) {
    unsigned mode;
    for (mode = 0; mode < 2; ++mode) {
        struct file f;
        char buf[64] = {0};
        loff_t pos;
        init_file(&f, &original_ops); f.inode.size = 0;
        assert(!ksu_manual_rc_install(&f)); read_all(&f, 20, mode);
        close_file(&f, &original_ops);
        init_file(&f, &original_ops); module_rc_len = 0;
        assert(!ksu_manual_rc_install(&f)); read_all(&f, 20, mode);
        pos = f.inode.size + ksu_rc_len + 100;
        assert(proxy_read(&f, buf, sizeof(buf), &pos, mode) == 0);
        pos = -1; assert(proxy_read(&f, buf, 1, &pos, mode) == -EINVAL);
        test_task.pid = 2; pos = 0;
        assert(proxy_read(&f, buf, sizeof(buf), &pos, mode) == f.inode.size);
        assert(proxy_read(&f, buf, sizeof(buf), &pos, mode) == 0);
        close_file(&f, &original_ops);
    }
    puts("PASS manual rc empty stock/module, EOF and non-init delegation");
}
static void test_install_cleanup(void) {
    struct file f;
    struct file_operations no_read = { .owner = &owner_cookie };
    struct file_operations read_only = { .owner = &owner_cookie, .read = stock_read };
    struct file_operations iter_only = { .owner = &owner_cookie, .read_iter = stock_read_iter };
    init_file(&f, &original_ops); load_error = -EIO;
    assert(ksu_manual_rc_install(&f) == -EIO);
    assert(f.f_op == &original_ops && !live_blocks && !manual_rc_lock);
    load_error = 0; fail_alloc = 1;
    assert(ksu_manual_rc_install(&f) == -ENOMEM);
    assert(f.f_op == &original_ops && !live_blocks && !manual_rc_lock);
    fail_alloc = 0; assert(!ksu_manual_rc_install(&f));
    close_file(&f, &original_ops);
    init_file(&f, &no_read);
    assert(ksu_manual_rc_install(&f) == -EINVAL);
    assert(f.f_op == &no_read && !live_blocks && !manual_rc_lock);
    init_file(&f, &read_only); assert(!ksu_manual_rc_install(&f));
    assert(!f.f_op->read_iter); read_all(&f, 3, false); close_file(&f, &read_only);
    init_file(&f, &iter_only); assert(!ksu_manual_rc_install(&f));
    assert(!f.f_op->read); read_all(&f, 3, true); close_file(&f, &iter_only);
    assert(!live_blocks && !manual_rc_lock && release_calls > 0);
    puts("PASS manual rc install failure/retry, optional callbacks and fops ownership");
}
int main(void) {
    test_reads(); test_copy_faults(); test_boundaries(); test_install_cleanup();
    puts("All extracted manual rc helper regressions passed."); return 0;
}
'''


def main():
    text = SOURCE.read_text()
    proxy = re.search(r"^struct ksu_manual_rc_proxy \{.*?^\};", text, re.M | re.S)
    if not proxy:
        raise AssertionError("missing manual proxy struct")
    parts = [PRELUDE, proxy.group(), "static DEFINE_MUTEX(manual_rc_lock);"]
    parts += [function(text, name) for name in (
        "ksu_manual_rc_read", "ksu_manual_rc_read_iter",
        "ksu_manual_rc_release", "ksu_manual_rc_install")]
    parts.append(TESTS)
    with tempfile.TemporaryDirectory(prefix="ctg3-manual-rc-test-") as tmp:
        src, binary = Path(tmp) / "test.c", Path(tmp) / "test"
        src.write_text("\n\n".join(parts))
        command = shlex.split(os.environ.get("CC", "cc"))
        subprocess.run(command + ["-std=gnu11", "-O1", "-Wall", "-Wextra",
                                  "-Werror", "-Wno-sign-compare",
                                  str(src), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    main()
