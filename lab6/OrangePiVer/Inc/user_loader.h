#ifndef USER_LOADER_H
#define USER_LOADER_H

struct task_struct;

int user_load_image(
    struct task_struct *task,
    const void *image,
    unsigned long size
);

int user_load_image_from_initrd(const char *path, void **entry);

void user_vm_loader_test(
    struct task_struct *task,
    const void *image,
    unsigned long size
);

int user_load_task_from_initrd(struct task_struct *task, const char *path);

#endif