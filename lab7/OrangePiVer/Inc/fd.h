#ifndef FD_H
#define FD_H

struct task_struct;

void fd_table_init(struct task_struct *task);

int fd_table_clone(
    struct task_struct *dst,
    const struct task_struct *src
);

void fd_table_close_all(struct task_struct *task);

int fd_open(const char *pathname, int flags);
int fd_close(int fd);

long fd_read(int fd, void *buf, unsigned long count);
long fd_write(int fd, const void *buf, unsigned long count);

#endif