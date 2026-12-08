#include <stddef.h>
#include "kerrno.h"

#define O_CREAT 00000100

struct vnode {
    struct mount* mount;
    struct vnode_operations* v_ops;
    struct file_operations* f_ops;
    void* internal;
    int is_dir;
    struct vnode *parent;
    struct vnode *mounted_on;
};

struct file {
    struct vnode* vnode;
    size_t f_pos;
    struct file_operations* f_ops;
    int flags;
    unsigned int ref_count;
};

struct mount {
    struct vnode* root;
    struct filesystem* fs;
};

struct filesystem {
    const char* name;
    int (*setup_mount)(struct filesystem* fs, struct mount* mount);
};

struct file_operations {
    int (*open)(struct vnode* file_node, struct file** target);
    int (*close)(struct file* file);
    int (*read)(struct file* file, void* buf, size_t len);
    int (*write)(struct file* file, const void* buf, size_t len);
};

struct vnode_operations {
    int (*lookup)(struct vnode* dir_node,
                  struct vnode** target,
                  const char* component_name);
    int (*create)(struct vnode* dir_node,
                  struct vnode** target,
                  const char* component_name);
    int (*mkdir)(struct vnode *dir_node,
             struct vnode **target,
             const char *component_name);
};

int register_filesystem(struct filesystem* fs);
int vfs_open(const char* pathname, int flags, struct file** target);
int vfs_close(struct file* file);
int vfs_read(struct file* file, void* buf, size_t len);
int vfs_write(struct file* file, const void* buf, size_t len);
int vfs_lookup(const char* pathname, struct vnode** target);

int tmpfs_setup_mount(struct filesystem* fs, struct mount* mnt);
int tmpfs_open(struct vnode* file_node, struct file** target);
int tmpfs_close(struct file* file);
int tmpfs_read(struct file* file, void* buf, size_t len);
int tmpfs_write(struct file* file, const void* buf, size_t len);
int tmpfs_lookup(struct vnode* dir_node,
                 struct vnode** target,
                 const char* component_name);
int tmpfs_create(struct vnode* dir_node,
                 struct vnode** target,
                 const char* component_name);
int vfs_init(void);

void *vfs_calloc(size_t count, size_t size);

int vfs_init(void);
int vfs_basic1_test(void);

extern struct mount *rootfs;

int vfs_basic1_edge_test(void);

int vfs_mkdir(const char *pathname);

int tmpfs_mkdir(struct vnode *dir_node,
                struct vnode **target,
                const char *component_name);

int vfs_basic2_directory_test(void);
int vfs_basic2_capacity_test(void);
int vfs_mount(const char *target, const char *filesystem);
int vfs_basic2_mount_test(void);

int vfs_chdir(const char *pathname);
int vfs_basic3_path_test(void);
int vfs_file_get(struct file *file);
int vfs_basic3_fd_test(void);