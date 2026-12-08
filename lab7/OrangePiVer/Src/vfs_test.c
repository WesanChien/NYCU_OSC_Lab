#include "vfs.h"
#include "kstring.h"
#include "thread.h"
#include "fd.h"

int vfs_basic1_test(void) {
    struct file *a = NULL;
    struct file *b = NULL;

    char first[4] = {0};
    char second[4] = {0};

    int result = -1;

    if (vfs_open("/hello.txt", O_CREAT, &a) != 0)
        goto out;

    result = -2;
    if (vfs_write(a, "abcdef", 6) != 6)
        goto out;

    int close_ret = vfs_close(a);
    a = NULL;

    result = -3;
    if (close_ret != 0)
        goto out;

    result = -4;
    if (vfs_open("/hello.txt", 0, &a) != 0)
        goto out;

    result = -5;
    if (vfs_open("/hello.txt", 0, &b) != 0)
        goto out;

    result = -6;
    if (a->vnode != b->vnode ||
        vfs_read(a, first, 3) != 3 ||
        kstrcmp(first, "abc") != 0 ||
        a->f_pos != 3)
        goto out;

    result = -7;
    if (vfs_read(b, second, 3) != 3 ||
        kstrcmp(second, "abc") != 0 ||
        b->f_pos != 3)
        goto out;

    result = -8;
    if (vfs_read(a, first, 3) != 3 ||
        kstrcmp(first, "def") != 0)
        goto out;

    result = -9;
    if (vfs_read(a, first, 1) != 0)
        goto out;

    result = 0;

out:
    if (a) {
        int ret = vfs_close(a);
        if (result == 0 && ret != 0)
            result = -10;
    }

    if (b) {
        int ret = vfs_close(b);
        if (result == 0 && ret != 0)
            result = -10;
    }

    return result;
}

int vfs_basic1_edge_test(void) {
    /*
     * 使用 static，避免大型 buffer 佔用 kernel stack。
     */
    static char buffer[4097];

    struct file *file = NULL;
    int result = -11;
    int ret;

    /* 不存在的檔案，沒有 O_CREAT。 */
    ret = vfs_open("/vfs_missing", 0, &file);
    if (ret >= 0)
        goto out;

    file = NULL;

    /* 此 component 有 16 個字元，超過限制。 */
    result = -12;
    ret = vfs_open("/1234567890123456", O_CREAT, &file);
    if (ret >= 0)
        goto out;

    file = NULL;

    result = -13;
    if (vfs_open("/limit.txt", O_CREAT, &file) != 0)
        goto out;

    /* 零長度操作不應移動 f_pos。 */
    result = -14;
    if (vfs_read(file, NULL, 0) != 0 ||
        vfs_write(file, NULL, 0) != 0 ||
        file->f_pos != 0)
        goto out;

    kmemset(buffer, 'X', sizeof(buffer));

    /* 要求 4097 bytes，目前只剩 4096 bytes 容量。 */
    result = -15;
    if (vfs_write(file, buffer, sizeof(buffer)) != 4096 ||
        file->f_pos != 4096)
        goto out;

    /* 已經寫滿，不能再增加內容或移動位置。 */
    result = -16;
    if (vfs_write(file, buffer, 1) > 0 ||
        file->f_pos != 4096)
        goto out;

    result = -17;
    ret = vfs_close(file);
    file = NULL;

    if (ret != 0)
        goto out;

    if (vfs_open("/limit.txt", 0, &file) != 0)
        goto out;

    result = -18;
    if (vfs_read(file, buffer, 4095) != 4095)
        goto out;

    /* 只剩一個 byte，即使要求兩個，也只能讀到一個。 */
    result = -19;
    if (vfs_read(file, buffer, 2) != 1)
        goto out;

    result = -20;
    if (vfs_read(file, buffer, 1) != 0)
        goto out;

    result = 0;

out:
    if (file) {
        ret = vfs_close(file);
        if (result == 0 && ret != 0)
            result = -21;
    }

    return result;
}

int vfs_basic2_directory_test(void) {
    int ret = vfs_mkdir("/notes");
    if (ret != 0 && ret != -EEXIST)
        return -1;

    ret = vfs_mkdir("/notes/sub");
    if (ret != 0 && ret != -EEXIST)
        return -2;

    /* 已存在的目錄，再次建立應失敗。 */
    if (vfs_mkdir("/notes/sub") != -EEXIST)
        return -3;

    struct file *file = NULL;
    char buffer[32] = {0};

    if (vfs_open("/notes/sub/test.txt", O_CREAT, &file) != 0)
        return -4;

    int result = -5;

    if (vfs_write(file, "nested VFS", 10) != 10)
        goto out;

    ret = vfs_close(file);
    file = NULL;

    if (ret != 0)
        return -6;

    if (vfs_open("/notes/sub/test.txt", 0, &file) != 0)
        return -7;

    result = -8;

    if (vfs_read(file, buffer, sizeof(buffer) - 1) != 10 ||
        kstrcmp(buffer, "nested VFS") != 0)
        goto out;

    /* 一般檔案不能作為父目錄。 */
    result = -9;

    if (vfs_mkdir("/notes/sub/test.txt/child") != -ENOTDIR)
        goto out;

    result = 0;

out:
    if (file) {
        ret = vfs_close(file);
        if (result == 0 && ret != 0)
            result = -10;
    }

    return result;
}

int vfs_basic2_capacity_test(void) {
    int ret = vfs_mkdir("/capacity");

    if (ret != 0 && ret != -EEXIST)
        return -21;

    char path[32];
    kmemcpy(path, "/capacity/f00", sizeof("/capacity/f00"));

    unsigned long length = kstrlen(path);

    /* 建立 f00 到 f15，共 16 筆 entry。 */
    for (int i = 0; i < 16; i++) {
        path[length - 2] = '0' + i / 10;
        path[length - 1] = '0' + i % 10;

        struct file *file = NULL;

        ret = vfs_open(path, O_CREAT, &file);
        if (ret != 0)
            return -22;

        ret = vfs_close(file);
        if (ret != 0)
            return -23;
    }

    /* 第 17 筆：f16，應因目錄已滿而失敗。 */
    path[length - 2] = '1';
    path[length - 1] = '6';

    struct file *file = NULL;

    ret = vfs_open(path, O_CREAT, &file);

    if (ret >= 0) {
        if (file)
            vfs_close(file);

        return -24;
    }

    if (ret != -ENOSPC)
        return -25;

    /* 目錄已滿，仍應能開啟既有的 f00。 */
    path[length - 2] = '0';
    path[length - 1] = '0';

    ret = vfs_open(path, 0, &file);
    if (ret != 0)
        return -26;

    ret = vfs_close(file);
    if (ret != 0)
        return -27;

    return 0;
}

int vfs_basic2_mount_test(void) {
    int ret = vfs_mkdir("/mnt");
    if (ret != 0 && ret != -EEXIST)
        return -31;

    struct file *file = NULL;
    struct file *old = NULL;
    struct vnode *before = NULL;
    struct vnode *after = NULL;
    struct vnode *hidden = NULL;

    char buffer[4] = {0};
    int result = -32;

    if (vfs_lookup("/mnt", &before) != 0)
        goto out;

    result = -33;
    if (vfs_open("/mnt/before.txt", O_CREAT, &file) != 0)
        goto out;

    result = -34;
    if (vfs_write(file, "old", 3) != 3)
        goto out;

    ret = vfs_close(file);
    file = NULL;

    result = -35;
    if (ret != 0)
        goto out;

    /* 保留一個掛載前開啟的 handle，位置從 0 開始。 */
    result = -36;
    if (vfs_open("/mnt/before.txt", 0, &old) != 0)
        goto out;

    /* 驗證錯誤情境。 */
    result = -37;
    if (vfs_mount("/mnt/before.txt", "tmpfs") != -ENOTDIR ||
        vfs_mount("/mnt", "not_registered") != -ENODEV)
        goto out;

    result = -38;
    if (vfs_mount("/mnt", "tmpfs") != 0)
        goto out;

    /* 掛載後應查找到另一個 root vnode。 */
    result = -39;
    if (vfs_lookup("/mnt", &after) != 0 || before == after)
        goto out;

    /* 新 tmpfs 裡沒有 before.txt。 */
    result = -40;
    if (vfs_lookup("/mnt/before.txt", &hidden) >= 0)
        goto out;

    /* 舊 handle 仍指向原本的檔案。 */
    result = -41;
    if (vfs_read(old, buffer, 3) != 3 ||
        kstrcmp(buffer, "old") != 0)
        goto out;

    result = -42;
    if (vfs_open("/mnt/after.txt", O_CREAT, &file) != 0 ||
        vfs_write(file, "new", 3) != 3)
        goto out;

    ret = vfs_close(file);
    file = NULL;

    result = -43;
    if (ret != 0 ||
        vfs_open("/mnt/after.txt", 0, &file) != 0)
        goto out;

    result = -44;
    if (vfs_read(file, buffer, 3) != 3 ||
        kstrcmp(buffer, "new") != 0)
        goto out;

    result = 0;

out:
    if (file) {
        ret = vfs_close(file);
        if (result == 0 && ret != 0)
            result = -45;
    }

    if (old) {
        ret = vfs_close(old);
        if (result == 0 && ret != 0)
            result = -45;
    }

    return result;
}

static int vfs_test_lookup_is(
    const char *path,
    struct vnode *expected
) {
    struct vnode *node = NULL;
    return vfs_lookup(path, &node) == 0 && node == expected;
}

static int vfs_test_mkdir_ok(const char *path) {
    int ret = vfs_mkdir(path);
    return ret == 0 || ret == -EEXIST;
}

int vfs_basic3_path_test(void) {
    struct task_struct *task = thread_current();

    if (!task || !task->cwd || !task->fs_root)
        return -51;

    struct vnode *saved = task->cwd;
    struct vnode *root = NULL;
    struct vnode *work = NULL;
    struct vnode *a = NULL;
    struct vnode *local = NULL;
    struct vnode *probe = NULL;
    struct file *file = NULL;

    int ret;
    int result = -52;

    if (!vfs_test_mkdir_ok("/work") ||
        !vfs_test_mkdir_ok("/work/a") ||
        !vfs_test_mkdir_ok("/work/mnt"))
        goto out;

    result = -53;
    if (vfs_lookup("/", &root) != 0 ||
        vfs_lookup("/work", &work) != 0 ||
        vfs_lookup("/work/a", &a) != 0)
        goto out;

    result = -54;
    if (vfs_chdir("/work/a") != 0 ||
        !vfs_test_lookup_is("", a) ||
        !vfs_test_lookup_is(".", a) ||
        !vfs_test_lookup_is("..", work) ||
        !vfs_test_lookup_is("///work//a/.", a) ||
        !vfs_test_lookup_is("/../../..", root))
        goto out;

    /* 相對路徑建立檔案。 */
    result = -55;
    if (vfs_open("local.txt", O_CREAT, &file) != 0)
        goto out;

    local = file->vnode;
    ret = vfs_close(file);
    file = NULL;

    result = -56;
    if (ret != 0 ||
        !vfs_test_lookup_is("local.txt", local) ||
        !vfs_test_lookup_is("/work/a/local.txt", local))
        goto out;

    /* cwd 在子目錄，絕對路徑仍應從根目錄開始。 */
    result = -57;
    if (vfs_open("/abscheck.txt", O_CREAT, &file) != 0)
        goto out;

    if (!vfs_test_lookup_is("/abscheck.txt", file->vnode))
        goto out;

    ret = vfs_close(file);
    file = NULL;

    if (ret != 0 ||
        vfs_lookup("/work/a/abscheck.txt", &probe) != -ENOENT)
        goto out;

    result = -58;
    if (!vfs_test_mkdir_ok("rdir") ||
        vfs_lookup("/work/a/rdir", &probe) != 0 ||
        !vfs_test_lookup_is("rdir", probe))
        goto out;

    /* 相對路徑掛載，以及掛載根目錄的 ..。 */
    result = -59;
    if (vfs_chdir("/work") != 0 ||
        vfs_mount("mnt", "tmpfs") != 0 ||
        vfs_chdir("mnt") != 0)
        goto out;

    result = -60;
    if (!vfs_test_lookup_is("..", work) ||
        !vfs_test_lookup_is("../a", a) ||
        !vfs_test_lookup_is("../../..", root))
        goto out;

    /* chdir 失敗必須保留原本 cwd。 */
    probe = task->cwd;
    result = -61;

    if (vfs_chdir("/work/a/local.txt") != -ENOTDIR ||
        task->cwd != probe ||
        vfs_lookup("/work/a/local.txt/..", &probe) != -ENOTDIR)
        goto out;

    result = -62;
    if (vfs_chdir("..") != 0 || task->cwd != work ||
        vfs_chdir("/") != 0 ||
        vfs_chdir("..") != 0 || task->cwd != root)
        goto out;

    result = 0;

out:
    if (file) {
        ret = vfs_close(file);
        if (result == 0 && ret != 0)
            result = -63;
    }

    task->cwd = saved;
    return result;
}

static int fd_test_shared_fd;
static int fd_test_child_result;

static void fd_test_child(void) {
    char buffer[4] = {0};

    fd_test_child_result = -91;

    if (fd_read(fd_test_shared_fd, buffer, 3) != 3 ||
        kstrcmp(buffer, "def") != 0)
        return;

    fd_test_child_result = 0;

    /* 返回後，由 thread_exit() 關閉 child 的 fd。 */
}

int vfs_basic3_fd_test(void) {
    struct task_struct *parent = thread_current();
    if (!parent)
        return -71;

    /* 此測試使用一張原本為空的表格。 */
    for (int i = 0; i < TASK_MAX_FD; i++) {
        if (parent->fd_table[i])
            return -72;
    }

    struct task_struct *child = NULL;
    struct vnode *unused = NULL;
    char buffer[4] = {0};

    int result = -73;
    int fd = fd_open("/fdtest.txt", O_CREAT);

    if (fd < 0)
        goto out;

    result = -74;
    if (fd_write(fd, "abcdef", 6) != 6 ||
        fd_close(fd) != 0)
        goto out;

    /* 填滿 16 個描述符。 */
    result = -75;
    for (int i = 0; i < TASK_MAX_FD; i++) {
        fd = fd_open("/fdtest.txt", 0);
        if (fd < 0 || fd >= TASK_MAX_FD)
            goto out;
    }

    result = -76;
    if (fd_open("/fd-extra.txt", O_CREAT) != -EMFILE)
        goto out;

    result = -77;
    if (vfs_lookup("/fd-extra.txt", &unused) != -ENOENT)
        goto out;

    /* 只剩槽位 5 可用，應能回收重用。 */
    result = -78;
    if (fd_close(5) != 0 ||
        fd_open("/fdtest.txt", 0) != 5)
        goto out;

    fd_table_close_all(parent);

    result = -79;
    if (fd_read(-1, buffer, 1) != -EBADF ||
        fd_close(TASK_MAX_FD) != -EBADF ||
        fd_close(0) != -EBADF)
        goto out;

    result = -80;
    fd = fd_open("/fdtest.txt", 0);
    if (fd < 0)
        goto out;

    fd_test_shared_fd = fd;
    fd_test_child_result = -91;

    result = -81;
    child = thread_create(fd_test_child);
    if (!child)
        goto out;

    child->parent = parent;

    result = -82;
    if (fd_table_clone(child, parent) != 0)
        goto out;

    /* 複製表格後，parent 才推進共享位置。 */
    result = -83;
    if (fd_read(fd, buffer, 3) != 3 ||
        kstrcmp(buffer, "abc") != 0)
        goto out;

    /* parent 重用相同 fd 編號，指向另一個檔案。 */
    result = -84;
    if (fd_close(fd) != 0 ||
        fd_open("/fd-other.txt", O_CREAT) != fd)
        goto out;

    while (child->state != TASK_ZOMBIE &&
           child->state != TASK_UNUSED)
        schedule();

    if (fd_test_child_result != 0) {
        result = fd_test_child_result;
        goto out;
    }

    result = -85;
    if (child->state != TASK_ZOMBIE ||
        child->fd_table[fd] != NULL ||
        parent->fd_table[fd] == NULL)
        goto out;

    result = -86;
    if (fd_write(fd, "ok", 2) != 2)
        goto out;

    result = 0;

out:
    if (child) {
        if (child->state != TASK_ZOMBIE &&
            child->state != TASK_UNUSED)
            task_kill(child->pid, -1);

        if (child->state == TASK_ZOMBIE)
            task_reap(child);
    }

    fd_table_close_all(parent);
    return result;
}