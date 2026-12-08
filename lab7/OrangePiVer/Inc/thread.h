#ifndef THREAD_H
#define THREAD_H

#include "trap.h"

#define MAX_THREADS 16
#define STACK_SIZE  16384
#define USER_STACK_SIZE 16384

#define MAX_SIGNALS        32
#define SIGNAL_STACK_SIZE  16384

#define TASK_MAX_FD 16

typedef void (*thread_fn_t)(void);

enum task_state {
    TASK_UNUSED = 0,
    TASK_RUNNABLE,
    TASK_RUNNING,
    TASK_ZOMBIE,
};

struct vnode;
struct file;

struct cpu_context {
    unsigned long ra;
    unsigned long sp;
    unsigned long s[12];
};

struct task_struct {
    /*
     * cpu_context 必須放在 struct 最前面。
     * 因 switch_to.S 假設：
     *   offset 0   = ra
     *   offset 8   = sp
     *   offset 16  = s0
     *   ...
     */
    struct cpu_context context; // thread 被切走時，要保存哪些 CPU registers

    int pid;
    enum task_state state; // 例如 RUNNABLE、RUNNING、ZOMBIE

    thread_fn_t entry; // thread 一開始要執行的 function

    unsigned long stack_base; // thread 的 stack 起點（stack grows downwards）
    struct task_struct *next;

    int is_user; // 區分 kernel thread / user process
    int exit_status; // kernel 需要記住它是用什麼 status 結束

    struct trap_frame trapframe; // 保存 user process 在 user-mode 的 register 狀態

    /*
     * Root page table of this process.
     *
     * 這是 kernel 可以 dereference 的 higher-half VA，
     * 不是 physical address。
     *
     * User process:
     *     pgd != NULL
     *
     * Kernel thread:
     *     暫時 pgd == NULL
     */
    unsigned long *pgd;

    /*
     * Lab6 user address space bookkeeping.
     *
     * *_kva 是 kernel 用來存取該 physical memory 的
     * higher-half virtual address。
     */
    void *user_code_kva; // kernel 要 copy / read user program 時使用的 pointer, e.g. 0xffffffc07dd20000
    unsigned long user_code_size;
    unsigned int user_code_order;

    void *user_stack_kva;

    /*
     * 這兩個則是 U-mode 看見的 virtual addresses。
     */
    unsigned long user_entry; // process 在 U-mode 執行時的 PC, e.g. 0x0
    unsigned long user_sp;

    unsigned long kernel_sp; // user process trap 進 kernel 時要切到哪個 kernel stack top
    unsigned long user_stack_base;
    unsigned long user_stack_top;

    struct task_struct *parent;

    unsigned long signal_handlers[MAX_SIGNALS]; // 記錄該 signal 對應的 user handler address, e.g. signal_handlers[15] = SIGTERM handler address

    unsigned long pending_signals; // 32 bitsets: bit 0 = signal 0, bit 1 = signal 1, ..., bit 31 = signal 31

    int handling_signal; // 目前是否正在 signal handler 裡, lab 不要求 nested signal，所以：if (current->handling_signal) return; 代表正在處理 signal 時，不再送入第二個 signal
    int current_signal; // 目前正在處理的 signal 編號

    struct trap_frame signal_saved_tf; // signal 發生前的 user context, sigreturn 時要用它恢復原本執行狀態, 因為 handler 要在 U-mode 執行，U-mode 和 S-mode 切換要保存 Trap frame
    struct vnode *fs_root;
    struct vnode *cwd;
    struct file *fd_table[TASK_MAX_FD];
};

static inline struct task_struct *get_current(void) {
    struct task_struct *current;
    asm volatile("mv %0, tp" : "=r"(current));
    return current;
}

void thread_init(void);
struct task_struct *thread_create(thread_fn_t fn);
void schedule(void);
void thread_exit(void);
void kill_zombies(void);
void idle(void);

void switch_to(struct task_struct *prev, struct task_struct *next);

int task_index(struct task_struct *task);
extern unsigned char user_stacks[MAX_THREADS][USER_STACK_SIZE];

struct task_struct *task_find_by_pid(long pid);
void task_reap(struct task_struct *task);
int task_kill(long pid, int status);
struct task_struct *thread_current(void);

#endif