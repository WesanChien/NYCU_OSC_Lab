#include "ramfs.h"
#include "vfs.h"
#include "initrd.h"
#include "kstring.h"
#include "kerrno.h"
#include "mm.h"

#define RAMFS_PATH_SIZE 256

#define CPIO_TYPE_MASK 0170000
#define CPIO_DIRECTORY 0040000
#define CPIO_REGULAR   0100000

struct ramfs_node {
    char path[RAMFS_PATH_SIZE];

    /* 借用 CPIO 中的資料，不另配檔案內容的 buffer。 */
    const char *data;
    unsigned long size;

    /* 已建立的子 vnode cache。 */
    struct vnode *children;
    struct vnode *next;
};

static int ramfs_lookup(
    struct vnode *dir,
    struct vnode **target,
    const char *name
);

static int ramfs_readonly(
    struct vnode *dir,
    struct vnode **target,
    const char *name
);

static int ramfs_open(struct vnode *node, struct file **target);
static int ramfs_close(struct file *file);
static int ramfs_read(struct file *file, void *buf, size_t len);
static int ramfs_write(struct file *file, const void *buf, size_t len);

static struct vnode_operations ramfs_v_ops = {
    .lookup = ramfs_lookup,
    .create = ramfs_readonly,
    .mkdir = ramfs_readonly,
};

static struct file_operations ramfs_f_ops = {
    .open = ramfs_open,
    .close = ramfs_close,
    .read = ramfs_read,
    .write = ramfs_write,
};

static struct vnode *ramfs_new_node(
    const char *path,
    int is_dir,
    const char *data,
    unsigned long size,
    struct vnode *parent
) {
    unsigned long length = kstrlen(path);

    if (length >= RAMFS_PATH_SIZE)
        return 0;

    struct vnode *node = vfs_calloc(1, sizeof(*node));

    if (!node)
        return 0;

    struct ramfs_node *info = vfs_calloc(1, sizeof(*info));

    if (!info) {
        free(node);
        return 0;
    }

    kmemcpy(info->path, path, length + 1);
    info->data = data;
    info->size = size;

    node->v_ops = &ramfs_v_ops;
    node->f_ops = &ramfs_f_ops;
    node->internal = info;
    node->is_dir = is_dir;
    node->parent = parent ? parent : node;
    node->mount = 0;
    node->mounted_on = 0;

    return node;
}

static int ramfs_lookup(
    struct vnode *dir,
    struct vnode **target,
    const char *name
) {
    if (!dir || !target || !name)
        return -EINVAL;

    *target = 0;

    if (!dir->is_dir)
        return -ENOTDIR;

    unsigned long name_len = kstrlen(name);

    if (name_len == 0 ||
        str_eq(name, ".") ||
        str_eq(name, ".."))
        return -EINVAL;

    for (unsigned long i = 0; i < name_len; i++) {
        if (name[i] == '/')
            return -EINVAL;
    }

    struct ramfs_node *parent = dir->internal;
    unsigned long base_len = kstrlen(parent->path);
    unsigned long separator = base_len ? 1 : 0;

    if (base_len + separator + name_len >= RAMFS_PATH_SIZE)
        return -ENAMETOOLONG;

    char path[RAMFS_PATH_SIZE];
    unsigned long position = base_len;

    kmemcpy(path, parent->path, base_len);

    if (separator)
        path[position++] = '/';

    kmemcpy(path + position, name, name_len + 1);

    /* 同一個目錄項目重用同一個 vnode。 */
    struct vnode *child = parent->children;

    while (child) {
        struct ramfs_node *info = child->internal;

        if (str_eq(info->path, path)) {
            *target = child;
            return 0;
        }

        child = info->next;
    }

    const char *data;
    unsigned long size;
    unsigned long mode;

    int ret = initrd_find_entry(path, &data, &size, &mode);

    if (ret != 0)
        return ret;

    unsigned long type = mode & CPIO_TYPE_MASK;

    if (type != CPIO_DIRECTORY && type != CPIO_REGULAR)
        return -ENODEV;

    child = ramfs_new_node(
        path,
        type == CPIO_DIRECTORY,
        data,
        size,
        dir
    );

    if (!child)
        return -ENOMEM;

    struct ramfs_node *info = child->internal;

    info->next = parent->children;
    parent->children = child;

    *target = child;
    return 0;
}

static int ramfs_readonly(
    struct vnode *dir,
    struct vnode **target,
    const char *name
) {
    (void)dir;
    (void)name;

    if (target)
        *target = 0;

    return -EROFS;
}

static int ramfs_open(struct vnode *node, struct file **target)
{
    if (!node || !target || !*target)
        return -EINVAL;

    /* struct file 已由 vfs_open() 配置。 */
    struct file *file = *target;

    file->vnode = node;
    file->f_ops = &ramfs_f_ops;
    file->f_pos = 0;

    return 0;
}

static int ramfs_close(struct file *file)
{
    /* VFS 已確認這是最後一個 reference。 */
    free(file);
    return 0;
}

static int ramfs_read(struct file *file, void *buf, size_t len)
{
    if (!file || !file->vnode || (!buf && len != 0))
        return -EINVAL;

    if (file->vnode->is_dir)
        return -EISDIR;

    struct ramfs_node *info = file->vnode->internal;

    if (len == 0 || file->f_pos >= info->size)
        return 0;

    unsigned long available = info->size - file->f_pos;

    if (len > available)
        len = available;

    /* read callback 的回傳型別是 int。 */
    if (len > 0x7fffffffUL)
        len = 0x7fffffffUL;

    kmemcpy(buf, info->data + file->f_pos, len);
    file->f_pos += len;

    return (int)len;
}

static int ramfs_write(struct file *file, const void *buf, size_t len)
{
    (void)file;
    (void)buf;
    (void)len;

    return -EROFS;
}

static int ramfs_setup_mount(
    struct filesystem *fs,
    struct mount *mount
) {
    if (!fs || !mount)
        return -EINVAL;

    if (!initrd_available())
        return -ENODEV;

    struct vnode *root = ramfs_new_node("", 1, 0, 0, 0);

    if (!root)
        return -ENOMEM;

    mount->fs = fs;
    mount->root = root;

    return 0;
}

static struct filesystem ramfs_type = {
    .name = "ramfs",
    .setup_mount = ramfs_setup_mount,
};

int ramfs_init(void)
{
    int ret = register_filesystem(&ramfs_type);

    if (ret < 0)
        return ret;

    ret = vfs_mkdir("/ramfs");

    if (ret != 0 && ret != -EEXIST)
        return ret;

    return vfs_mount("/ramfs", "ramfs");
}