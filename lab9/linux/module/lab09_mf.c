// SPDX-License-Identifier: GPL-2.0
/* Lab-09-mf: observe successful directory-entry creation/deletion. */
#define pr_fmt(fmt) "lab09_mf: " fmt
#include <linux/module.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/namei.h>
#include <linux/mount.h>
#include <linux/dcache.h>
#include <linux/fsnotify_backend.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/timekeeping.h>
#include <linux/workqueue.h>
#include <linux/completion.h>
#include <linux/limits.h>

static char *watch_dir;
module_param(watch_dir, charp, 0400);
MODULE_PARM_DESC(watch_dir, "Absolute path to a test directory");

#define QUEUE_SIZE 256
struct lab_event {
    struct timespec64 utc;
    u64 seq;
    bool created;
    unsigned int len;
    char name[NAME_MAX + 1];
};

static struct fsnotify_group *group;
static struct fsnotify_mark *watch_mark;
static DECLARE_COMPLETION(mark_freed);
static DEFINE_SPINLOCK(queue_lock);
static struct lab_event queue[QUEUE_SIZE];
static unsigned int head, tail, queued;
static u64 accepted, dropped, logged;

static void drain_events(struct work_struct *work);
static DECLARE_WORK(log_work, drain_events);

/* Percent-encode unsafe bytes; a NAME_MAX-byte name fits one log line. */
static void escape_name(const struct lab_event *ev, char *out)
{
    static const char hex[] = "0123456789abcdef";
    unsigned int i;
    char *p = out;

    for (i = 0; i < ev->len; ++i) {
        unsigned char c = ev->name[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-') {
            *p++ = c;
        } else {
            *p++ = '%';
            *p++ = hex[c >> 4];
            *p++ = hex[c & 15];
        }
    }
    *p = '\0';
}

static void drain_events(struct work_struct *work)
{
    static struct lab_event ev;
    unsigned long flags;
    static char escaped[3 * NAME_MAX + 1];

    for (;;) {
        spin_lock_irqsave(&queue_lock, flags);
        if (!queued) {
            spin_unlock_irqrestore(&queue_lock, flags);
            return;
        }
        ev = queue[tail];
        tail = (tail + 1) % QUEUE_SIZE;
        --queued;
        spin_unlock_irqrestore(&queue_lock, flags);

        escape_name(&ev, escaped);
        pr_info("seq=%llu op=%s name=%s utc=%lld.%09ld\n",
            (unsigned long long)ev.seq, ev.created ? "CREATE" : "DELETE",
            escaped, (long long)ev.utc.tv_sec, ev.utc.tv_nsec);
        ++logged; /* only this single work item writes logged */
    }
}

/* fsnotify delivers these notifications after the VFS entry change succeeds.
 * No syscall is intercepted and no user pointer is accessed.
 */
static int observe(struct fsnotify_mark *mark, u32 mask,
                   struct inode *inode, struct inode *dir,
                   const struct qstr *name, u32 cookie)
{
    struct timespec64 utc;
    struct lab_event *ev;
    unsigned long flags;

    if (!(mask & (FS_CREATE | FS_DELETE)) || (mask & FS_ISDIR))
        return 0;
    ktime_get_real_ts64(&utc);

    spin_lock_irqsave(&queue_lock, flags);
    if (!name || !name->name || !name->len ||
        name->len > NAME_MAX || queued == QUEUE_SIZE) {
        ++dropped;
        spin_unlock_irqrestore(&queue_lock, flags);
        return 0; /* monitoring must never veto filesystem operations */
    }
    ev = &queue[head];
    ev->utc = utc;
    ev->seq = ++accepted;
    ev->created = !!(mask & FS_CREATE);
    ev->len = name->len;
    memcpy(ev->name, name->name, ev->len);
    ev->name[ev->len] = '\0';
    head = (head + 1) % QUEUE_SIZE;
    ++queued;
    spin_unlock_irqrestore(&queue_lock, flags);
    schedule_work(&log_work);
    return 0;
}

static void free_watch_mark(struct fsnotify_mark *mark)
{
    kfree(mark);
    complete(&mark_freed);
}

static const struct fsnotify_ops lab_ops = {
    .handle_inode_event = observe,
    .free_mark = free_watch_mark,
};

/* We retain the initial mark reference until explicit unload, so even
 * automatic invalidation of the watch cannot free our pointer early.
 */
static void release_watch(bool attached)
{
    if (attached)
        fsnotify_destroy_mark(watch_mark, group);
    fsnotify_put_mark(watch_mark);
    wait_for_completion(&mark_freed);
    /* Finish the fsnotify worker/SRCU grace period before unloading its
     * callback code. The external group reference remains alive until then.
     */
    fsnotify_wait_marks_destroyed();
    watch_mark = NULL;
    fsnotify_put_group(group);
    group = NULL;
    flush_work(&log_work);
}

static int __init lab09_init(void)
{
    struct path path;
    struct inode *dir;
    unsigned long ino;
    int err;

    if (!watch_dir || watch_dir[0] != '/' || watch_dir[1] == '\0') {
        pr_err("specify an absolute non-root test directory\n");
        return -EINVAL;
    }
    err = kern_path(watch_dir, LOOKUP_FOLLOW | LOOKUP_DIRECTORY, &path);
    if (err) {
        pr_err("watch path unavailable error=%d\n", err);
        return err;
    }
    if (path.dentry == path.mnt->mnt_root) {
        path_put(&path);
        pr_err("watching a mount root is not allowed\n");
        return -EINVAL;
    }
    dir = d_inode(path.dentry);
    ino = dir->i_ino;
    group = fsnotify_alloc_group(&lab_ops, 0);
    if (IS_ERR(group)) {
        err = PTR_ERR(group);
        group = NULL;
        path_put(&path);
        return err;
    }
    watch_mark = kzalloc(sizeof(*watch_mark), GFP_KERNEL);
    if (!watch_mark) {
        fsnotify_put_group(group);
        group = NULL;
        path_put(&path);
        return -ENOMEM;
    }
    reinit_completion(&mark_freed);
    fsnotify_init_mark(watch_mark, group);
    watch_mark->mask = FS_CREATE | FS_DELETE;
    err = fsnotify_add_inode_mark(watch_mark, dir, 0);
    path_put(&path);
    if (err) {
        release_watch(false);
        return err;
    }
    pr_info("loaded directory_inode=%lu scope=one-directory\n", ino);
    return 0;
}

static void __exit lab09_exit(void)
{
    release_watch(true);
    pr_info("unloaded accepted=%llu logged=%llu dropped=%llu\n",
        (unsigned long long)accepted, (unsigned long long)logged,
        (unsigned long long)dropped);
}

module_init(lab09_init);
module_exit(lab09_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("T. F. Marushko");
MODULE_DESCRIPTION("Lab-09-mf: scoped filesystem CREATE/DELETE log");
