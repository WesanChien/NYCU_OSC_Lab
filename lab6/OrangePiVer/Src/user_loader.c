#include "user_loader.h"
#include "user_addr.h"
#include "initrd.h"
#include "uart.h"
#include "signal.h"
#include "thread.h"
#include "vm.h"
#include "mm.h"
#include "kstring.h"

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

int user_load_image_from_initrd(const char *path, void **entry) {
    const char *file_data = 0;
    unsigned long file_size = 0;

    if (path == 0 || entry == 0)
        return -1;

    if (initrd_find_file(path, &file_data, &file_size) < 0) {
        uart_puts("[exec] file not found: ");
        uart_puts(path);
        uart_puts("\n");
        return -1;
    }

    if (file_size == 0 || file_size > USER_PROG_MAX_SIZE) {
        uart_puts("[exec] invalid file size\n");
        return -1;
    }

    mem_zero((void *)USER_PROG_BASE, USER_PROG_MAX_SIZE); // 清空舊的 user program 載入區
    mem_copy((void *)USER_PROG_BASE, file_data, file_size); // 把 initrd 裡的 binary copy 到固定 user program base(執行位置 0x03000000)

    /*
     * exec 會清掉整個 USER_PROG_BASE 區域，
     * 所以每次載入 user program 後都要重新放 signal trampoline。
     */
    signal_install_trampoline();

    asm volatile("fence.i" ::: "memory"); // 如果沒有 fence.i，instruction side 可能還不知道這段 memory: 0x03000000 已經被改成新的 code
    *entry = (void *)USER_PROG_BASE; // entry 必須是 USER_PROG_BASE，不是 file_data

    return 0;
}

int user_load_task_from_initrd(
    struct task_struct *task,
    const char *path
)
{
    const char *file_data = 0;
    unsigned long file_size = 0;

    if (task == 0 || path == 0)
        return -1;

    /*
     * initrd_find_file() 回傳的 file_data
     * 已經是 kernel 可以 dereference 的 VA。
     *
     * 因為我們之前已經把 initrd 本身轉成
     * higher-half mapping。
     */
    if (initrd_find_file(
            path,
            &file_data,
            &file_size) < 0) {

        uart_puts("[UserVM] file not found: ");
        uart_puts(path);
        uart_puts("\n");

        return -1;
    }

    if (file_size == 0 ||
        file_size > USER_PROG_MAX_SIZE) {

        uart_puts(
            "[UserVM] invalid user image size\n"
        );

        return -1;
    }

    uart_puts("[UserVM] loading: ");
    uart_puts(path);
    uart_puts("\n");

    uart_puts("[UserVM] image KVA: ");
    uart_hex((unsigned long)file_data);
    uart_puts("\n");

    uart_puts("[UserVM] image size: ");
    uart_hex(file_size);
    uart_puts("\n");

    /*
     * 真正的 Lab6 loader。
     *
     * 它會：
     *
     * 1. alloc physical pages
     * 2. binary copy 到 code_kva
     * 3. map User VA 0 -> code PA
     * 4. allocate stack page
     * 5. map User VA 0x3ffffff000 -> stack PA
     */
    return user_load_image(
        task,
        file_data,
        file_size
    );
}

/*
 * Buddy allocator 以 2^order pages 分配。
 *
 * 例如：
 *
 * size = 6000 bytes
 *   -> 2 pages
 *   -> order 1
 *
 * size = 20000 bytes
 *   -> 5 pages
 *   -> 需要 8 pages
 *   -> order 3
 */
static unsigned int size_to_order(unsigned long size)
{
    unsigned long pages =
        (size + PAGE_SIZE - 1) / PAGE_SIZE;

    unsigned int order = 0;
    unsigned long block_pages = 1;

    while (block_pages < pages) {
        block_pages <<= 1;
        order++;
    }

    return order;
}

int user_load_image(struct task_struct *task, const void *image, unsigned long size) {
    if (!task || !task->pgd || !image || size == 0)
        return -1;

    /*
     * ------------------------------------------------
     * 1. Allocate physical memory for user program
     * ------------------------------------------------
     *
     * alloc_pages() 回傳 kernel higher-half VA。
     */
    unsigned int code_order =
        size_to_order(size);

    void *code_kva =
        alloc_pages(code_order);

    if (!code_kva) {
        uart_puts(
            "[UserVM] Failed to allocate code pages\n"
        );
        return -1;
    }

    unsigned long allocated_size =
        (1UL << code_order) * PAGE_SIZE;

    /*
     * 先清成 0。
     *
     * image size 不一定剛好填滿 page，
     * 後半部不要留下舊資料。
     */
    kmemset(
        code_kva,
        0,
        allocated_size
    );

    /*
     * initramfs 的 image 本身已經是 kernel 可存取的 VA，
     * code_kva 也是 kernel VA。
     *
     * 所以這個 kmemcpy 是：
     *
     * kernel VA → kernel VA
     */
    kmemcpy(
        code_kva,
        image,
        size
    );

    /*
     * 剛剛 kernel 透過 store 把新的 machine code
     * 寫進 physical memory。
     *
     * fence.i 確保之後 instruction fetch 能看到
     * 最新寫入的 instruction。
     */
    asm volatile("fence.i" ::: "memory");

    /*
     * ------------------------------------------------
     * 2. Map program to USER_CODE_BASE = VA 0
     * ------------------------------------------------
     */

    unsigned long code_pa =
        virt_to_phys_addr(
            (unsigned long)code_kva
        );

    unsigned long code_map_size =
        (size + PAGE_SIZE - 1) &
        ~(PAGE_SIZE - 1);

    if (map_pages_to(
            task->pgd,
            USER_CODE_BASE,
            code_map_size,
            code_pa,
            USER_CODE_FLAGS) < 0) {

        uart_puts(
            "[UserVM] Failed to map user code\n"
        );

        free_pages(code_kva);

        return -1;
    }

    /*
     * ------------------------------------------------
     * 3. Allocate one physical page for user stack
     * ------------------------------------------------
     */

    void *stack_kva =
        alloc_pages(0);

    if (!stack_kva) {
        uart_puts(
            "[UserVM] Failed to allocate user stack\n"
        );
        return -1;
    }

    kmemset(
        stack_kva,
        0,
        PAGE_SIZE
    );

    unsigned long stack_pa =
        virt_to_phys_addr((unsigned long)stack_kva);

    /*
     * ------------------------------------------------
     * 4. Map stack at top of user address space
     * ------------------------------------------------
     *
     * VA:
     *
     * 0x3ffffff000
     *        ~
     * 0x3fffffffff
     */
    if (map_pages_to(
            task->pgd,
            USER_STACK_BOTTOM,
            USER_VM_STACK_SIZE,
            stack_pa,
            USER_STACK_FLAGS) < 0) {

        uart_puts(
            "[UserVM] Failed to map user stack\n"
        );

        free_pages(stack_kva);

        return -1;
    }

    /*
     * ------------------------------------------------
     * 5. Save process VM information
     * ------------------------------------------------
     */

    task->user_code_kva =
        code_kva;

    task->user_code_size =
        size;

    task->user_code_order =
        code_order;

    task->user_stack_kva =
        stack_kva;

    /*
     * U-mode 看的是 user VA。
     */
    task->user_entry =
        USER_CODE_BASE;

    task->user_sp =
        USER_STACK_TOP;

    uart_puts(
        "[UserVM] User address space prepared\n"
    );

    uart_puts("[UserVM] code KVA: ");
    uart_hex((unsigned long)code_kva);
    uart_puts("\n");

    uart_puts("[UserVM] code PA : ");
    uart_hex(code_pa);
    uart_puts("\n");

    uart_puts("[UserVM] code UVA: ");
    uart_hex(USER_CODE_BASE);
    uart_puts("\n");

    uart_puts("[UserVM] stack KVA: ");
    uart_hex((unsigned long)stack_kva);
    uart_puts("\n");

    uart_puts("[UserVM] stack PA : ");
    uart_hex(stack_pa);
    uart_puts("\n");

    uart_puts("[UserVM] stack UVA: ");
    uart_hex(USER_STACK_BOTTOM);
    uart_puts("\n");

    uart_puts("[UserVM] initial SP: ");
    uart_hex(USER_STACK_TOP);
    uart_puts("\n");

    return 0;
}

void user_vm_loader_test(
    struct task_struct *task,
    const void *image,
    unsigned long size
)
{
    uart_puts(
        "\n[UserVM] Loader test start\n"
    );

    if (!task->pgd) {
        task->pgd =
            vm_create_user_pgd();

        if (!task->pgd) {
            uart_puts(
                "[UserVM] Failed to create PGD\n"
            );
            return;
        }
    }

    if (user_load_image(
            task,
            image,
            size) < 0) {

        uart_puts(
            "[UserVM] Loader test failed\n"
        );

        return;
    }

    uart_puts(
        "[UserVM] Loader test success\n"
    );
}