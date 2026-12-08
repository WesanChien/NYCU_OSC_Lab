#include "syscall.h"
#include "trap.h"
#include "thread.h"
#include "uart.h"
#include "user.h"
#include "video.h"
#include "timer.h"
#include "signal.h"
#include "vfs.h"
#include "fd.h"
#include "uaccess.h"

#define SYSCALL_PATH_BUF 256
#define SYSCALL_IO_BUF   512

static long sys_getpid(void) {
    return get_current()->pid;
}

static long sys_uart_write(const char *buf, long count) {
    if (buf == 0 || count < 0)
        return -1;

    for (long i = 0; i < count; i++)
        uart_putc(buf[i]);

    return count;
}

static long sys_uart_read(char *buf, long count) {
    if (buf == 0 || count < 0)
        return -1;

    for (long i = 0; i < count; i++) {
        char c;

        /*
         * 沒有輸入時，不要卡在 kernel 裡 busy wait。
         * 主動 schedule()，讓 video child 或其他 process 可以繼續跑。
         */
        while (!uart_try_getc(&c)) {
            schedule();
        }

        buf[i] = c;
    }

    return count;
}

static long sys_exec(const char *path, struct trap_frame *tf) {
    return user_exec_current(path, tf);
}

static long sys_fork(struct trap_frame *tf) {
    return user_fork(tf);
}

static long sys_waitpid(long pid) {
    struct task_struct *current = get_current();
    struct task_struct *child = task_find_by_pid(pid);

    if (child == 0) {
        return -1;
    }

    uart_puts("\n");

    if (child->parent != current) {
        return -1;
    }

    /*
     * 如果 child 還沒結束，parent 就 schedule() 讓出 CPU。
     * child 才能跑、才能 exit()。
     */
    while (child->state != TASK_ZOMBIE && child->state != TASK_UNUSED) {
        schedule();
    }

    if (child->state == TASK_ZOMBIE)
        task_reap(child);

    return pid;
}

static long sys_exit(int status) {
    struct task_struct *current = get_current();

    current->exit_status = status;
    thread_exit();

    uart_puts("[sys_exit] should not return\n");

    return 0;
}

/*
 * stop(別人) 就是變成 zombie，stop() 自己等同於 exit()
 */
static long sys_stop(long pid) {
    return task_kill(pid, -1);
}

static long sys_display(unsigned int *bmp_image, unsigned int width, unsigned int height) { // 讓 user program 可以請 kernel 把 frame 畫到 framebuffer
    return video_display(bmp_image, width, height);
}

/* 讓 video process 每張 frame 之間可以 sleep, 控制播放速度
 * 讓 user process 暫停一段時間, 但不要讓 CPU 空轉卡住
 */
static long sys_usleep(unsigned int usec) {
    unsigned long start = timer_get_time_us();

    while (timer_get_time_us() - start < usec) { // 時間還沒到就 schedule(), 讓其他 task 跑, 下次切回 video child，再檢查時間
        schedule();
    }

    return 0;
}

static long sys_vfs_path(
    unsigned long user_path,
    long operation,
    int flags
) {
    char path[SYSCALL_PATH_BUF];

    int ret = copy_user_string(
        path, user_path, sizeof(path)
    );

    if (ret != 0)
        return ret;

    switch (operation) {
    case SYS_OPEN:
        return fd_open(path, flags);

    case SYS_MKDIR:
        return vfs_mkdir(path);

    case SYS_CHDIR:
        return vfs_chdir(path);

    default:
        return -EINVAL;
    }
}

static long sys_vfs_mount(
    unsigned long user_target,
    unsigned long user_filesystem
) {
    char target[SYSCALL_PATH_BUF];
    char filesystem[SYSCALL_PATH_BUF];

    int ret = copy_user_string(
        target, user_target, sizeof(target)
    );

    if (ret != 0)
        return ret;

    ret = copy_user_string(
        filesystem, user_filesystem, sizeof(filesystem)
    );

    if (ret != 0)
        return ret;

    return vfs_mount(target, filesystem);
}

static long sys_vfs_io(
    int fd,
    unsigned long user_buffer,
    unsigned long count,
    int to_file
) {
    struct task_struct *task = thread_current();

    if (!task || fd < 0 || fd >= TASK_MAX_FD ||
        !task->fd_table[fd])
        return -EBADF;

    if (count == 0) {
        return to_file
            ? fd_write(fd, NULL, 0)
            : fd_read(fd, NULL, 0);
    }

    if (user_buffer == 0)
        return -EFAULT;

    /*
     * write() 需要讀 user buffer；
     * read() 需要寫 user buffer。
     */
    int ret = user_range_check(
        user_buffer, count, !to_file
    );

    if (ret != 0)
        return ret;

    unsigned char buffer[SYSCALL_IO_BUF];
    unsigned long total = 0;

    while (total < count) {
        unsigned long part = count - total;

        if (part > sizeof(buffer))
            part = sizeof(buffer);

        long n;

        if (to_file) {
            ret = copy_from_user(
                buffer, user_buffer + total, part
            );

            if (ret != 0)
                return total ? (long)total : ret;

            n = fd_write(fd, buffer, part);
        } else {
            n = fd_read(fd, buffer, part);
        }

        if (n < 0)
            return total ? (long)total : n;

        if (n == 0)
            break;

        if (!to_file) {
            ret = copy_to_user(
                user_buffer + total, buffer, n
            );

            if (ret != 0)
                return total ? (long)total : ret;
        }

        total += (unsigned long)n;

        if ((unsigned long)n < part)
            break;
    }

    return (long)total;
}

long syscall_handler(struct trap_frame *tf) {
    /*
     * Allow S-mode to access pages marked PTE_U.
     *
     * Syscalls such as read/write/exec receive
     * user-space pointers directly in a0/a1...
     */
    asm volatile(
        "li t0, (1 << 18)\n"
        "csrs sstatus, t0\n"
        :
        :
        : "memory", "t0"
    );
    long syscall_no = tf->a7;

    switch (syscall_no) {
    case SYS_GETPID:
        return sys_getpid();

    case SYS_UART_READ:
        return sys_uart_read((char *)tf->a0, tf->a1);

    case SYS_UART_WRITE:
        return sys_uart_write((const char *)tf->a0, tf->a1);

    case SYS_EXEC:
        return sys_exec((const char *)tf->a0, tf);

    case SYS_FORK:
        return sys_fork(tf);

    case SYS_WAITPID:
        return sys_waitpid(tf->a0);

    case SYS_EXIT:
        return sys_exit((int)tf->a0);

    case SYS_STOP:
        return sys_stop(tf->a0);

    case SYS_DISPLAY:
        return sys_display((unsigned int *)tf->a0, (unsigned int)tf->a1, (unsigned int)tf->a2);

    case SYS_USLEEP:
        return sys_usleep((unsigned int)tf->a0);

    case SYS_SIGNAL:
        return sys_signal((int)tf->a0, tf->a1);

    case SYS_SIGRETURN:
        return sys_sigreturn(tf);

    case SYS_KILL:
        return sys_kill(tf->a0, (int)tf->a1);

    case SYS_OPEN:
    case SYS_MKDIR:
    case SYS_CHDIR:
        return sys_vfs_path(
            tf->a0, syscall_no, (int)tf->a1
        );  

    case SYS_CLOSE:
        return fd_close((int)tf->a0);   

    case SYS_READ:
        return sys_vfs_io(
            (int)tf->a0, tf->a1, tf->a2, 0
        );  

    case SYS_WRITE:
        return sys_vfs_io(
            (int)tf->a0, tf->a1, tf->a2, 1
        );  

    case SYS_MOUNT:
        return sys_vfs_mount(tf->a1, tf->a2);
            
    default:
        uart_puts("unknown syscall: ");
        uart_dec(syscall_no);
        uart_puts("\n");
        return -1;
    }
}