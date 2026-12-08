#include "vfs.h"
#include "mm.h"
#include "kstring.h"
#include "thread.h"

#define MAX_FS   16
#define MAX_FD   16
#define PATH_MAX 255

struct mount* rootfs;
struct filesystem fs_list[MAX_FS];

static struct mount root_mount;

static struct filesystem tmpfs_type = {
    .name = "tmpfs",
    .setup_mount = tmpfs_setup_mount,
};

int vfs_init(void) {
    int ret = register_filesystem(&tmpfs_type);
    if (ret < 0)
        return ret;

    ret = tmpfs_type.setup_mount(&tmpfs_type, &root_mount);
    if (ret != 0)
        return ret;

    if (!root_mount.root)
        return -ENOMEM;

    rootfs = &root_mount;
    return 0;
}

int register_filesystem(struct filesystem* fs) {
    for (int i = 0; i < MAX_FS; i++) {
        if (fs_list[i].name == NULL) {
            fs_list[i].name = fs->name;
            fs_list[i].setup_mount = fs->setup_mount;
            return i;
        }
    }
    return -1;
}

static int vfs_lookup_parent(
    const char *pathname,
    struct vnode **parent,
    char *name
) {
    if (!pathname || !parent || !name)
        return -EINVAL;

    unsigned long length = kstrlen(pathname);

    if (length == 0)
        return -EINVAL;

    if (length > PATH_MAX)
        return -ENAMETOOLONG;

    while (length > 0 && pathname[length - 1] == '/')
        length--;

    if (length == 0)
        return -EEXIST;

    unsigned long split = length;

    while (split > 0 && pathname[split - 1] != '/')
        split--;

    char parent_path[PATH_MAX + 1];

    if (split == 0) {
        parent_path[0] = '.';
        parent_path[1] = '\0';
    } else if (split == 1) {
        parent_path[0] = '/';
        parent_path[1] = '\0';
    } else {
        kmemcpy(parent_path, pathname, split - 1);
        parent_path[split - 1] = '\0';
    }

    unsigned long name_length = length - split;

    kmemcpy(name, pathname + split, name_length);
    name[name_length] = '\0';

    int ret = vfs_lookup(parent_path, parent);
    if (ret != 0)
        return ret;

    return (*parent)->is_dir ? 0 : -ENOTDIR;
}

int vfs_open(const char *pathname, int flags,
             struct file **target) {
    if (!pathname || !target)
        return -EINVAL;

    *target = NULL;

    unsigned long length = kstrlen(pathname);
    if (length > PATH_MAX)
        return -ENAMETOOLONG;

    struct vnode *vnode = NULL;
    int ret = vfs_lookup(pathname, &vnode);

    if (ret != 0) {
        if (ret != -ENOENT || !(flags & O_CREAT))
            return ret;

        unsigned long length = kstrlen(pathname);

        /* 尾端斜線要求目錄，不在此建立一般檔案。 */
        if (length > 0 && pathname[length - 1] == '/')
            return ret;

        struct vnode *dir = NULL;
        char name[PATH_MAX + 1];

        ret = vfs_lookup_parent(pathname, &dir, name);
        if (ret != 0)
            return ret;

        if (!dir->v_ops || !dir->v_ops->create)
            return -EINVAL;

        ret = dir->v_ops->create(dir, &vnode, name);
        if (ret != 0)
            return ret;
    }

    *target = allocate(sizeof(struct file));
    if (!*target)
        return -ENOMEM;

    (*target)->flags = flags;

    ret = vnode->f_ops->open(vnode, target);

    if (ret != 0) {
        free(*target);
        *target = NULL;
        return ret;
    }   

    (*target)->ref_count = 1;
    return 0;
}

int vfs_close(struct file *file) {
    if (!file || !file->f_ops || !file->f_ops->close ||
        file->ref_count == 0)
        return -EINVAL;

    file->ref_count--;

    if (file->ref_count != 0)
        return 0;

    return file->f_ops->close(file);
}

int vfs_read(struct file* file, void* buf, size_t len) {
    return file->f_ops->read(file, buf, len);
}

int vfs_write(struct file* file, const void* buf, size_t len) {
    return file->f_ops->write(file, buf, len);
}

static struct vnode *vfs_follow_mount(struct vnode *node) {
    while (node && node->mount)
        node = node->mount->root;

    return node;
}

static struct vnode *vfs_parent_node(struct vnode *node) {
    while (node && node->mounted_on)
        node = node->mounted_on;

    return node && node->parent ? node->parent : node;
}

int vfs_lookup(const char *pathname, struct vnode **target) {
    if (!pathname || !target || !rootfs || !rootfs->root)
        return -EINVAL;

    *target = NULL;

    if (kstrlen(pathname) > PATH_MAX)
        return -ENAMETOOLONG;

    struct task_struct *task = thread_current();

    struct vnode *root = vfs_follow_mount(
        task && task->fs_root
        ? task->fs_root : rootfs->root
    );

    if (!root)
        return -EINVAL;

    struct vnode *node =
        pathname[0] == '/'
        ? root
        : (task && task->cwd ? task->cwd : root);

    const char *p = pathname;
    char component[PATH_MAX + 1];

    while (*p) {
        while (*p == '/')
            p++;

        if (!*p) {
            if (!node->is_dir)
                return -ENOTDIR;
            break;
        }

        if (!node->is_dir)
            return -ENOTDIR;

        unsigned long length = 0;

        while (*p && *p != '/')
            component[length++] = *p++;

        component[length] = '\0';

        if (kstrcmp(component, ".") == 0)
            continue;

        if (kstrcmp(component, "..") == 0) {
            if (node != root)
                node = vfs_parent_node(node);

            if (!node)
                return -EINVAL;

            continue;
        }

        if (!node->v_ops || !node->v_ops->lookup)
            return -EINVAL;

        struct vnode *next = NULL;

        int ret = node->v_ops->lookup(
            node, &next, component
        );

        if (ret != 0)
            return ret;

        node = vfs_follow_mount(next);
        if (!node)
            return -EINVAL;
    }

    *target = node;
    return 0;
}

void *vfs_calloc(size_t count, size_t size) {
    if (size != 0 && count > (size_t)-1 / size)
        return NULL;

    size_t bytes = count * size;

    void *ptr = allocate(bytes);
    if (ptr)
        kmemset(ptr, 0, bytes);

    return ptr;
}

int vfs_mkdir(const char *pathname) {
    if (!pathname || pathname[0] == '\0')
        return -EINVAL;

    struct vnode *existing = NULL;
    int ret = vfs_lookup(pathname, &existing);

    if (ret == 0)
        return -EEXIST;

    if (ret != -ENOENT)
        return ret;

    struct vnode *dir = NULL;
    struct vnode *created = NULL;
    char name[PATH_MAX + 1];

    ret = vfs_lookup_parent(pathname, &dir, name);
    if (ret != 0)
        return ret;

    if (!dir->v_ops || !dir->v_ops->mkdir)
        return -EINVAL;

    return dir->v_ops->mkdir(dir, &created, name);
}

int vfs_mount(const char *target, const char *filesystem) {
    if (!target || !filesystem || filesystem[0] == '\0')
        return -EINVAL;

    struct filesystem *fs = NULL;

    for (int i = 0; i < MAX_FS; i++) {
        if (fs_list[i].name &&
            kstrcmp(fs_list[i].name, filesystem) == 0) {
            fs = &fs_list[i];
            break;
        }
    }

    if (!fs || !fs->setup_mount)
        return -ENODEV;

    struct vnode *point = NULL;

    int ret = vfs_lookup(target, &point);
    if (ret != 0)
        return ret;

    if (!point->is_dir)
        return -ENOTDIR;

    struct mount *mnt = vfs_calloc(1, sizeof(*mnt));
    if (!mnt)
        return -ENOMEM;

    mnt->fs = fs;

    ret = fs->setup_mount(fs, mnt);

    if (ret != 0 || !mnt->root) {
        free(mnt);
        return ret != 0 ? ret : -ENOMEM;
    }

    mnt->root->mounted_on = point;
    point->mount = mnt;
    return 0;
}

int vfs_chdir(const char *pathname) {
    struct task_struct *task = thread_current();
    if (!task)
        return -EINVAL;

    struct vnode *node = NULL;

    int ret = vfs_lookup(pathname, &node);
    if (ret != 0)
        return ret;

    if (!node->is_dir)
        return -ENOTDIR;

    task->cwd = node;
    return 0;
}

int vfs_file_get(struct file *file) {
    if (!file || file->ref_count == 0 ||
        file->ref_count == (unsigned int)-1)
        return -EINVAL;

    file->ref_count++;
    return 0;
}