#include "uart.h"
#include "fdt.h"
#include "initrd.h"
#include "mm.h"
#include "shell.h"
#include "vm.h"
#include "timer.h"
#include "thread.h"
#include "plic.h"
#include "task.h"
#include "vfs.h"
#include "ramfs.h"

void start_kernel(unsigned long fdt_addr)
{
    const void *fdt = (const void *)fdt_addr;

    /*
     * DTB 裡讀到的是 UART physical address。
     */
    unsigned long uart_pa =
        get_uart_base_from_dtb(fdt);

    if (!uart_pa) {
        while (1) {
        }
    }

    /*
     * CPU 現在不能直接使用 PA，因此轉成
     * kernel higher-half VA。
     */
    unsigned long uart_va =
        phys_to_virt_addr(uart_pa);

    uart_init(uart_va);

    uart_puts("\n[VM] Higher-half kernel is running\n");

    /*
     * DTB property 本身保存 physical address。
     */
    unsigned long rd_start_pa =
        dtb_get_u64_prop(
            fdt,
            "/chosen",
            "linux,initrd-start"
        );

    unsigned long rd_end_pa =
        dtb_get_u64_prop(
            fdt,
            "/chosen",
            "linux,initrd-end"
        );

    /*
     * initrd parser 會直接讀 archive memory，
     * 所以它需要的是可以 dereference 的 VA。
     */
    const void *rd_start_va =
        (const void *)phys_to_virt_addr(rd_start_pa);

    const void *rd_end_va =
        (const void *)phys_to_virt_addr(rd_end_pa);

    initrd_set_range(
        rd_start_va,
        rd_end_va
    );

    /*
     * mm_init 裡管理的仍是 physical memory。
     */
    mm_init(
        fdt,
        rd_start_pa,
        rd_end_pa
    );

    vm_user_mapping_test();

    vm_user_mapping_test();

    if (vfs_init() != 0) {
        uart_puts("[VFS] rootfs initialization failed\n");
    
        while (1)
            asm volatile("wfi");
    }

    uart_puts("[VFS] tmpfs mounted at /\n");

    task_init();

    task_init();
    timer_init();

    plic_init(0); // 設 PLIC (UART0 IRQ priority / enable / threshold)

    uart_enable_interrupt();
    asm volatile(
    "csrs sie, %0"
    :
    : "r"(1UL << 9)
    );

    enable_external_interrupt();

    int ramfs_result = ramfs_init();

    if (ramfs_result == 0) {
        uart_puts("[VFS] /ramfs mounted\n");
    } else {
        uart_puts("[VFS] /ramfs mount failed, error=");
        uart_dec((unsigned long)(-ramfs_result));
        uart_puts("\n");
    }
    thread_init();

    shell_run(fdt_addr);

    while (1) {
    }
}