#include "fd.h"
#include "thread.h"
#include "vfs.h"

void fd_table_init(struct task_struct *task) {
    if (!task)
        return;

    for (int i = 0; i < TASK_MAX_FD; i++)
        task->fd_table[i] = NULL;
}

void fd_table_close_all(struct task_struct *task) {
    if (!task)
        return;

    for (int i = 0; i < TASK_MAX_FD; i++) {
        struct file *file = task->fd_table[i];
        task->fd_table[i] = NULL;

        if (file)
            vfs_close(file);
    }
}

int fd_table_clone(
    struct task_struct *dst,
    const struct task_struct *src
) {
    if (!dst || !src || dst == src)
        return -EINVAL;

    for (int i = 0; i < TASK_MAX_FD; i++) {
        if (dst->fd_table[i])
            return -EINVAL;
    }

    for (int i = 0; i < TASK_MAX_FD; i++) {
        struct file *file = src->fd_table[i];

        if (!file)
            continue;

        int ret = vfs_file_get(file);
        if (ret != 0) {
            fd_table_close_all(dst);
            return ret;
        }

        dst->fd_table[i] = file;
    }

    return 0;
}

static struct file *fd_get(int fd) {
    struct task_struct *task = thread_current();

    if (!task || fd < 0 || fd >= TASK_MAX_FD)
        return NULL;

    return task->fd_table[fd];
}

int fd_open(const char *pathname, int flags) {
    struct task_struct *task = thread_current();
    if (!task)
        return -EINVAL;

    int fd = -1;

    for (int i = 0; i < TASK_MAX_FD; i++) {
        if (!task->fd_table[i]) {
            fd = i;
            break;
        }
    }

    if (fd < 0)
        return -EMFILE;

    struct file *file = NULL;
    int ret = vfs_open(pathname, flags, &file);

    if (ret != 0)
        return ret;

    task->fd_table[fd] = file;
    return fd;
}

int fd_close(int fd) {
    struct task_struct *task = thread_current();

    if (!task || fd < 0 || fd >= TASK_MAX_FD ||
        !task->fd_table[fd])
        return -EBADF;

    struct file *file = task->fd_table[fd];
    task->fd_table[fd] = NULL;

    return vfs_close(file);
}

long fd_read(int fd, void *buf, unsigned long count) {
    struct file *file = fd_get(fd);
    if (!file)
        return -EBADF;

    return vfs_read(file, buf, count);
}

long fd_write(int fd, const void *buf, unsigned long count) {
    struct file *file = fd_get(fd);
    if (!file)
        return -EBADF;

    return vfs_write(file, buf, count);
}