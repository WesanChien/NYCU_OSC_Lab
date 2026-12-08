#include "vfs.h"
#include "mm.h"
#include "kstring.h"

#define TMPFS_MAX_FILE_NAME 15
#define TMPFS_MAX_DIR_ENTRY 16
#define TMPFS_MAX_FILE_SIZE 4096

enum fsnode_type { FS_DIR, FS_FILE };

struct tmpfs_vnode {
    enum fsnode_type type;
    char name[TMPFS_MAX_FILE_NAME + 1];
    struct vnode* entry[TMPFS_MAX_DIR_ENTRY];
    char* data;
    size_t size;
};

struct file_operations tmpfs_file_ops = {
    .open = tmpfs_open,
    .close = tmpfs_close,
    .read = tmpfs_read,
    .write = tmpfs_write
};

struct vnode_operations tmpfs_vnode_ops = {
    .lookup = tmpfs_lookup,
    .create = tmpfs_create,
    .mkdir = tmpfs_mkdir,
};

struct vnode* tmpfs_create_vnode(enum fsnode_type type) {
    struct vnode* node = vfs_calloc(1, sizeof(*node)); // node 保存 VFS 共通欄位
    if (!node)
        return NULL;

    struct tmpfs_vnode* inode = vfs_calloc(1, sizeof(*inode)); // inode 保存 tmpfs 自己的名稱、內容、大小與子節點
    if (!inode) {
        free(node);
        return NULL;
    }

    inode->type = type;

    node->mount = NULL;
    node->v_ops = &tmpfs_vnode_ops;
    node->f_ops = &tmpfs_file_ops;
    node->internal = inode; // internal 將兩者連起來。VFS 不需要知道 tmpfs 的內容如何存放；tmpfs 操作函式才會透過 internal 取得自己的資料。
    node->is_dir = (type == FS_DIR);
    node->parent = node;
    node->mounted_on = NULL;

    return node;
}

int tmpfs_setup_mount(struct filesystem* fs, struct mount* mnt) {
    mnt->root = tmpfs_create_vnode(FS_DIR);
    if (!mnt->root) return -ENOMEM;

    mnt->fs = fs;
    return 0;
}

int tmpfs_open(struct vnode* file_node, struct file** target) {
    (*target)->vnode = file_node;
    (*target)->f_ops = &tmpfs_file_ops;
    (*target)->f_pos = 0;
    return 0;
}

int tmpfs_close(struct file* file) {
    free(file);
    return 0;
}

int tmpfs_read(struct file* file, void* buf, size_t len) {
    if (!file || !file->vnode || (!buf && len != 0))
        return -EINVAL;

    struct tmpfs_vnode* inode = file->vnode->internal;
    if (!inode || inode->type != FS_FILE)
        return -EISDIR;

    if (len == 0 || file->f_pos >= inode->size)
        return 0;

    size_t available = inode->size - file->f_pos;
    size_t n = len < available ? len : available;

    kmemcpy(buf, inode->data + file->f_pos, n);

    file->f_pos += n;

    return (int)n;
}

int tmpfs_write(struct file* file, const void* buf, size_t len) {
    if (!file || !file->vnode || (!buf && len != 0))
        return -EINVAL;

    struct tmpfs_vnode* inode = file->vnode->internal;
    if (!inode || inode->type != FS_FILE)
        return -EISDIR;

    if (len == 0)
        return 0;

    if (file->f_pos >= TMPFS_MAX_FILE_SIZE)
        return -ENOSPC;

    size_t available = TMPFS_MAX_FILE_SIZE - file->f_pos;
    size_t n = len < available ? len : available;

    if (!inode->data) {
        inode->data = vfs_calloc(TMPFS_MAX_FILE_SIZE, 1);
        if (!inode->data)
            return -ENOMEM;
    }

    /*
     * 將 buf 的內容寫入 inode->data，從 file->f_pos 開始寫入 n 個位元組
     * 原內容：abcdef, f_pos：2, 寫入：XY
     * 結果：abXYef, f_pos：4, 檔案大小仍是 6
     */
    kmemcpy(inode->data + file->f_pos, buf, n); 

    file->f_pos += n;

    if (file->f_pos > inode->size)
        inode->size = file->f_pos;

    return (int)n;
}

int tmpfs_lookup(struct vnode* dir_node,
                 struct vnode** target,
                 const char* component_name) {
    struct tmpfs_vnode* dentry = dir_node->internal;
    for (int i = 0; i < TMPFS_MAX_DIR_ENTRY; i++) {
        if (!dentry->entry[i])
            return -ENOENT;
        struct tmpfs_vnode* inode = dentry->entry[i]->internal;
        if (!kstrcmp(inode->name, component_name)) {
            *target = dentry->entry[i];
            return 0;
        }
    }
    return -ENOENT;
}

/*
 * 把新檔案 or directory 登記到父目錄。
 * 建立 /file.txt 包含兩件事：
 * 建立檔案節點，再讓根目錄記錄這個子節點。
 */
static int tmpfs_add_entry(struct vnode *dir_node,
                           struct vnode **target,
                           const char *component_name,
                           enum fsnode_type type) {
    if (!dir_node || !target || !component_name)
        return -EINVAL;

    struct tmpfs_vnode* dir = dir_node->internal;
    if (!dir || dir->type != FS_DIR)
        return -ENOTDIR;

    size_t name_len = kstrlen(component_name);

    if (name_len == 0)
        return -EINVAL;
    if (name_len > TMPFS_MAX_FILE_NAME)
        return -ENAMETOOLONG;

    if (kstrchr(component_name, '/') ||
        kstrcmp(component_name, ".") == 0 ||
        kstrcmp(component_name, "..") == 0)
        return -EINVAL;

    int free_slot = -1;

    for (int i = 0; i < TMPFS_MAX_DIR_ENTRY; i++) {
        if (!dir->entry[i]) {
            if (free_slot < 0)
                free_slot = i;
            continue;
        }

        struct tmpfs_vnode* child = dir->entry[i]->internal;

        if (kstrcmp(child->name, component_name) == 0)
            return -EEXIST;
    }

    if (free_slot < 0)
        return -ENOSPC;

    struct vnode* node = tmpfs_create_vnode(type);
    if (!node)
        return -ENOMEM;

    struct tmpfs_vnode* inode = node->internal;
    kmemcpy(inode->name, component_name, name_len + 1);

    dir->entry[free_slot] = node;
    *target = node;

    node->parent = dir_node;

    return 0;
}

int tmpfs_create(struct vnode *dir_node,
                 struct vnode **target,
                 const char *component_name) {
    return tmpfs_add_entry(
        dir_node, target, component_name, FS_FILE
    );
}

int tmpfs_mkdir(struct vnode *dir_node,
                struct vnode **target,
                const char *component_name) {
    return tmpfs_add_entry(
        dir_node, target, component_name, FS_DIR
    );
}