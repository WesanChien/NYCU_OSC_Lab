#include "thread.h"
#include "trap.h"
#include "user.h"
#include "uart.h"
#include "user_loader.h"
#include "signal.h"
#include "vm.h"
#include "user_addr.h"
#include "mm.h"
#include "initrd.h"
#include "fd.h"

extern void user_program(void);
extern void user_fork_test(void);
extern void user_stop_test(void);
extern void user_exec_test(void);

static void mem_zero(void *dst, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;

    for (unsigned long i = 0; i < n; i++)
        d[i] = 0;
}

static void mem_copy(void *dst, const void *src, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;

    for (unsigned long i = 0; i < n; i++)
        d[i] = s[i];
}

static int str_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a != *b)
            return 0;

        a++;
        b++;
    }

    return *a == 0 && *b == 0;
}

static void setup_user_sstatus(struct trap_frame *tf)
{
    unsigned long sstatus;

    asm volatile(
        "csrr %0, sstatus"
        : "=r"(sstatus)
    );

    /*
     * SPP = 0
     *
     * sret 後進入 U-mode。
     */
    sstatus &= ~(1UL << 8);

    /*
     * SIE = 0
     *
     * 在真正執行 sret 以前，
     * S-mode interrupt 必須保持關閉。
     *
     * 避免 return_to_user() restore registers 到一半時
     * 被 timer/UART interrupt 插入。
     */
    sstatus &= ~(1UL << 1);

    /*
     * SPIE = 1
     *
     * sret 時：
     *
     * SIE <- SPIE
     *
     * 因此真正進入 U-mode 後，
     * interrupt 可以正常工作。
     */
    sstatus |= (1UL << 5);

    /*
     * SUM = 0
     *
     * kernel 平常不應隨意 dereference user memory。
     * 需要 copy_from_user/copy_to_user 時，
     * 再局部暫時打開。
     */
    sstatus &= ~(1UL << 18);

    tf->sstatus = sstatus;
}

static void setup_user_trapframe(
    struct task_struct *task,
    struct trap_frame *tf,
    void (*entry)(void)
) {
    mem_zero(tf, sizeof(struct trap_frame));

    tf->sepc = (unsigned long)entry;

    tf->sp = task->user_stack_top;

    tf->tp = (unsigned long)task;

    setup_user_sstatus(tf);
}

void user_process_entry(void)
{
    struct task_struct *current = get_current();

    if (current == 0) {
        while (1);
    }

    /*
     * user trap 發生時：
     *
     * sscratch 裡保存 kernel stack top。
     *
     * kernel_sp 是 higher-half kernel VA。
     */
    asm volatile(
        "csrw sscratch, %0"
        :
        : "r"(current->kernel_sp)
        : "memory"
    );

    /*
     * 現在 Process PGD：
     *
     * VA 0
     *   -> user code PA
     *
     * VA 0x3ffffff000
     *   -> user stack PA
     *
     * VA 0xffffffc0...
     *   -> shared kernel
     */

    return_to_user(&current->trapframe);

    while (1);
}

struct task_struct *user_process_create(void (*entry)(void)) {
    struct task_struct *task = thread_create(user_process_entry);// 透過 user_process_entry 的 return_to_user 切回 U-mode 執行 user program

    if (task == 0)
        return 0;

    int idx = task_index(task);

    task->is_user = 1;
    task->exit_status = 0;
    task->parent = get_current();

    signal_task_init(task); // 建立 user process 時初始化 signal

    task->user_stack_base = (unsigned long)user_stacks[idx];
    task->user_stack_top = (unsigned long)&user_stacks[idx][USER_STACK_SIZE];
    task->user_stack_top &= ~0xFUL; // stack pointer 16-byte alignment

    /*
     * kernel_sp 是這個 task 的 kernel stack top。
     * 你如果用 static stacks[idx] 作 kernel stack，就可以這樣設。
     */
    task->kernel_sp = task->context.sp;

    mem_zero((void *)task->user_stack_base, USER_STACK_SIZE);

    setup_user_trapframe(task, &task->trapframe, entry);

    return task;
}

struct task_struct * user_process_create_from_file(const char *path) {
    if (path == 0) return 0;
    /*
     * ------------------------------------------------
     * 1. 建立 kernel-side thread/task
     * ------------------------------------------------
     *
     * 第一次被 scheduler 選到時，
     * 從 user_process_entry() 開始。
     */
    struct task_struct *task =
        thread_create(
            user_process_entry
        );

    if (task == 0) {
        uart_puts("[UserVM] thread_create failed\n");

        return 0;
    }

    task->is_user = 1;
    task->exit_status = 0;
    task->parent = get_current();

    /*
     * kernel_sp 仍然是 kernel higher-half VA。
     */
    task->kernel_sp =
        task->context.sp;

    /*
     * signal metadata 可以先初始化。
     *
     * 注意：
     * Lab5 的 signal trampoline 還沒轉成
     * per-process VM，所以現在先不要測 signal。
     */
    signal_task_init(task);

    /*
     * ------------------------------------------------
     * 2. 建立這個 process 自己的 root PGD
     * ------------------------------------------------
     */
    task->pgd =
        vm_create_user_pgd();

    if (task->pgd == 0) {
        uart_puts(
            "[UserVM] vm_create_user_pgd failed\n"
        );

        return 0;
    }

    /*
     * ------------------------------------------------
     * 3. Load binary + 建立 user mapping
     * ------------------------------------------------
     */
    if (user_load_task_from_initrd(
            task,
            path) < 0) {

        uart_puts(
            "[UserVM] load image failed\n"
        );

        return 0;
    }

    /*
     * user_load_image() 已經設定：
     *
     * user_entry = 0
     * user_sp    = 0x4000000000
     *
     * 這兩個 legacy 欄位目前也讓它們代表
     * USER VIRTUAL ADDRESS。
     */
    task->user_stack_base =
        USER_STACK_BOTTOM;

    task->user_stack_top =
        USER_STACK_TOP;

    /*
     * ------------------------------------------------
     * 4. 建立第一次 sret 所需的 trap frame
     * ------------------------------------------------
     *
     * entry 現在不是 PA，也不是 KVA。
     *
     * 它是 USER VA = 0。
     */
    setup_user_trapframe(
        task,
        &task->trapframe,
        (void (*)(void))
            task->user_entry
    );

    uart_puts(
        "[UserVM] process created\n"
    );

    uart_puts("[UserVM] pid: ");
    uart_dec(task->pid);
    uart_puts("\n");

    uart_puts("[UserVM] PGD KVA: ");
    uart_hex(
        (unsigned long)task->pgd
    );
    uart_puts("\n");

    uart_puts("[UserVM] entry UVA: ");
    uart_hex(
        task->trapframe.sepc
    );
    uart_puts("\n");

    uart_puts("[UserVM] stack UVA: ");
    uart_hex(
        task->trapframe.sp
    );
    uart_puts("\n");

    return task;
}

long user_fork(struct trap_frame *parent_tf)
{
    struct task_struct *parent =
        get_current();

    if (parent == 0 ||
        !parent->is_user ||
        parent_tf == 0) {
        return -1;
    }

    /*
     * 只支援新的 per-process VM user process。
     */
    if (parent->pgd == 0 ||
        parent->user_code_kva == 0 ||
        parent->user_stack_kva == 0) {

        uart_puts(
            "[UserVM] fork: parent VM is invalid\n"
        );

        return -1;
    }

    /*
     * ------------------------------------------------
     * 1. 建立 child kernel task
     * ------------------------------------------------
     */
    struct task_struct *child =
        thread_create(
            user_process_entry
        );

    if (child == 0)
        return -1;

    child->is_user = 1;
    child->exit_status = 0;
    child->parent = parent;

    /*
     * kernel_sp 是 kernel higher-half VA。
     */
    child->kernel_sp =
        child->context.sp;

    /*
     * ------------------------------------------------
     * 2. Child 建立自己的 PGD
     * ------------------------------------------------
     */
    child->pgd =
        vm_create_user_pgd();

    if (child->pgd == 0) {
        uart_puts(
            "[UserVM] fork: create child PGD failed\n"
        );

        return -1;
    }

    /*
     * ------------------------------------------------
     * 3. 複製 user program physical pages
     * ------------------------------------------------
     *
     * parent->user_code_kva：
     * kernel 可以 dereference 的 higher-half VA。
     *
     * 所以這裡完全不需要 SUM。
     */
    unsigned int code_order =
        parent->user_code_order;

    unsigned long code_alloc_size =
        (1UL << code_order) *
        PAGE_SIZE;

    void *child_code_kva =
        alloc_pages(code_order);

    if (child_code_kva == 0) {
        uart_puts(
            "[UserVM] fork: alloc child code failed\n"
        );

        return -1;
    }

    /*
     * 清整個 buddy block，
     * 再 copy 真正的 binary size。
     */
    mem_zero(
        child_code_kva,
        code_alloc_size
    );

    mem_copy(
        child_code_kva,
        parent->user_code_kva,
        parent->user_code_size
    );

    unsigned long child_code_pa =
        virt_to_phys_addr(
            (unsigned long)child_code_kva
        );

    unsigned long code_map_size =
        (parent->user_code_size +
         PAGE_SIZE - 1) &
        ~(PAGE_SIZE - 1);

    /*
     * Parent / Child 都使用 USER_CODE_BASE = 0。
     *
     * 但背後 PA 不同。
     */
    if (map_pages_to(
            child->pgd,
            USER_CODE_BASE,
            code_map_size,
            child_code_pa,
            USER_CODE_FLAGS) < 0) {

        uart_puts(
            "[UserVM] fork: map child code failed\n"
        );

        return -1;
    }

    /*
     * ------------------------------------------------
     * 4. 建立並複製 child user stack
     * ------------------------------------------------
     */
    void *child_stack_kva =
        alloc_pages(0);

    if (child_stack_kva == 0) {
        uart_puts(
            "[UserVM] fork: alloc child stack failed\n"
        );

        return -1;
    }

    /*
     * 這裡最重要：
     *
     * 不再使用：
     *
     * parent->user_stack_base
     *
     * 因為那是 User VA。
     *
     * 改成：
     *
     * parent->user_stack_kva
     *
     * 它是 kernel direct-map VA。
     */
    mem_copy(
        child_stack_kva,
        parent->user_stack_kva,
        USER_VM_STACK_SIZE
    );

    unsigned long child_stack_pa =
        virt_to_phys_addr(
            (unsigned long)child_stack_kva
        );

    if (map_pages_to(
            child->pgd,
            USER_STACK_BOTTOM,
            USER_VM_STACK_SIZE,
            child_stack_pa,
            USER_STACK_FLAGS) < 0) {

        uart_puts(
            "[UserVM] fork: map child stack failed\n"
        );

        return -1;
    }

    /*
     * ------------------------------------------------
     * 5. 保存 child VM bookkeeping
     * ------------------------------------------------
     */
    child->user_code_kva =
        child_code_kva;

    child->user_code_size =
        parent->user_code_size;

    child->user_code_order =
        parent->user_code_order;

    child->user_stack_kva =
        child_stack_kva;

    /*
     * User VA layout 與 parent 完全相同。
     */
    child->user_entry =
        parent->user_entry;

    child->user_sp =
        parent->user_sp;

    child->user_stack_base =
        USER_STACK_BOTTOM;

    child->user_stack_top =
        USER_STACK_TOP;

    /*
     * ------------------------------------------------
     * 6. 複製 parent trap frame
     * ------------------------------------------------
     *
     * parent_tf 和 child->trapframe
     * 都是 kernel memory，
     * 因此這個 mem_copy 是合法的。
     */
    mem_copy(
        &child->trapframe,
        parent_tf,
        sizeof(struct trap_frame)
    );

    /*
     * fork convention：
     *
     * child sees fork() return 0
     *
     * parent 的 return value
     * 由 syscall handler 回傳 child pid。
     */
    child->trapframe.a0 = 0;

    child->trapframe.tp = (unsigned long)child;

    /*
     * ------------------------------------------------
     * 重要：
     *
     * 不再 translate sp / s0。
     * ------------------------------------------------
     *
     * Parent：
     *
     * VA 0x3ffffffxxx
     *      ↓
     * Parent PGD
     *      ↓
     * Parent stack PA
     *
     * Child：
     *
     * VA 0x3ffffffxxx
     *      ↓
     * Child PGD
     *      ↓
     * Child stack PA
     *
     * 所以 user virtual register value 不需要修改。
     */

    /*
     * 新 physical code page 已經被寫入。
     */
    asm volatile(
        "fence.i"
        ::: "memory"
    );

    /*
     * signal handler metadata 繼承。
     *
     * signal trampoline 的 VM mapping
     * 我們之後再處理。
     */
    signal_fork(parent, child);

    if (fd_table_clone(child, parent) != 0) {
        task_kill(child->pid, -1);
        task_reap(child);
        return -1;
    }

    uart_puts(
        "[UserVM] fork success, child pid: "
    );

    uart_dec(child->pid);
    uart_puts("\n");

    return child->pid;
}

int user_exec_current(const char *path, struct trap_frame *tf){
    struct task_struct *current = get_current();

    if (current == 0 ||
        !current->is_user ||
        path == 0 ||
        tf == 0) {
        return -1;
    }

    /*
     * ------------------------------------------------
     * 1. 先在「舊 address space」找到檔案
     * ------------------------------------------------
     *
     * path 是 User VA。
     *
     * 所以一定要在切換 PGD 前使用它。
     *
     * syscall handler 目前已經開 SUM，
     * kernel 才能讀 PTE_U 的 user memory。
     */
    const char *file_data = 0;
    unsigned long file_size = 0;

    if (initrd_find_file(
            path,
            &file_data,
            &file_size) < 0) {

        uart_puts(
            "[UserVM] exec: file not found\n"
        );

        return -1;
    }

    if (file_size == 0 ||
        file_size > USER_PROG_MAX_SIZE) {

        uart_puts(
            "[UserVM] exec: invalid image size\n"
        );

        return -1;
    }

    /*
     * ------------------------------------------------
     * 2. 保存舊 address space 資訊
     * ------------------------------------------------
     *
     * 等新的 address space 完成後，
     * current process 就不再使用這些 backing pages。
     */
    unsigned long *old_pgd = current->pgd;

    void *old_code_kva = current->user_code_kva;

    unsigned int old_code_order = current->user_code_order;

    void *old_stack_kva = current->user_stack_kva;

    /*
     * ------------------------------------------------
     * 3. 建立新的 PGD
     * ------------------------------------------------
     */
    unsigned long *new_pgd = vm_create_user_pgd();

    if (new_pgd == 0) {
        uart_puts("[UserVM] exec: create PGD failed\n");

        return -1;
    }

    /*
     * user_load_image() 會使用 task->pgd
     * 建立：
     *
     * VA 0                -> new code PA
     * VA 0x3ffffff000     -> new stack PA
     */
    current->pgd = new_pgd;

    /*
     * ------------------------------------------------
     * 4. 安裝新的 user image
     * ------------------------------------------------
     */
    if (user_load_image(
            current,
            file_data,
            file_size) < 0) {

        /*
         * 新 image 建立失敗，
         * current 繼續使用舊 address space。
         */
        current->pgd = old_pgd;

        uart_puts("[UserVM] exec: load image failed\n");

        return -1;
    }
    
    /*
     * ------------------------------------------------
     * 5. 新 process layout
     * ------------------------------------------------
     */
    current->user_stack_base = USER_STACK_BOTTOM;

    current->user_stack_top = USER_STACK_TOP;

    /*
     * exec() 會丟掉原程式的 signal execution state。
     */
    signal_task_init(current);

    /*
     * ------------------------------------------------
     * 6. 重建目前的 trap frame
     * ------------------------------------------------
     *
     * user_load_image() 已經設定：
     *
     * current->user_entry = 0
     * current->user_sp    = 0x4000000000
     *
     * setup_user_trapframe() 會清掉原程式 registers，
     * 讓 trap return 時從新程式開始。
     */
    setup_user_trapframe(
        current,
        tf,
        (void (*)(void))
            current->user_entry
    );

    /*
     * ------------------------------------------------
     * 7. 立即切換到新的 process PGD
     * ------------------------------------------------
     *
     * 現在 syscall 還在 S-mode。
     *
     * 新 PGD 一樣包含 kernel higher-half，
     * 所以 kernel 可以繼續執行。
     *
     * 等 do_trap() 最後 restore tf + sret：
     *
     * sepc = 0
     * sp   = 0x4000000000
     */
    vm_switch_pgd(
        current->pgd
    );

    /*
     * ------------------------------------------------
     * 8. 舊 user backing pages 已經不需要
     * ------------------------------------------------
     *
     * old_pgd 的 page-table pages目前還沒有
     * recursive free function，因此先留下。
     *
     * 但 code / stack backing pages可以回收。
     */
    if (old_code_kva != 0) {
        free_pages(
            old_code_kva
        );
    }

    if (old_stack_kva != 0) {
        free_pages(
            old_stack_kva
        );
    }

    /*
     * old_code_order 目前 free_pages() 如果會從 metadata
     * 自己知道 order，就不需要使用。
     */
    (void)old_code_order;

    return 0;
}