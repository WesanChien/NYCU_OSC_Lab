#ifndef USER_ADDR_H
#define USER_ADDR_H

/*
 * User program 載入位置
 *
 * 這個位址要滿足：
 * 1. 不和 kernel image 重疊
 * 2. 不和 initrd / DTB / allocator 管理區衝突
 * 3. 若 user binary 是用固定位址 link，這裡要和 user linker script 一致
 * 
 * 當你執行 exec XXXX
 * kernel 會把 XXXX 的內容 copy 到 0x03000000
 */
#define USER_PROG_BASE      0x03000000UL
#define USER_PROG_MAX_SIZE  0x00400000UL   /* 4 MB */

/*
 * user program 最後一 page 保留給 signal trampoline
 * trampoline 是一段 user-mode code，會在 signal handler return 後被執行
 * signal handler 不是正常由 user program call 進去的。
 * 是 kernel 強制修改：tf->sepc = handler;
 * 所以 handler 結束後，不能直接回原本程式，因為原本程式的完整 context 存在 kernel 的 signal_saved_tf 裡。
 * 因此需要 trampoline：
 * handler ret
 *     ↓
 * USER_SIGTRAMP_BASE
 *     ↓
 * 執行 SYS_SIGRETURN
 */
#define USER_SIGTRAMP_SIZE      0x1000UL
#define USER_SIGTRAMP_BASE      (USER_PROG_BASE + USER_PROG_MAX_SIZE - USER_SIGTRAMP_SIZE)

/*
 * 真正 user binary 可使用的最大大小
 * Loader 的最大檔案大小也要縮小，避免 user program 載入後把 signal trampoline 蓋掉
 */
#define USER_PROG_LOAD_MAX_SIZE (USER_PROG_MAX_SIZE - USER_SIGTRAMP_SIZE)

/*
 * Lab6 user virtual address layout
 *
 * User program starts from VA 0.
 *
 * Sv39 lower canonical range ends at:
 *   0x0000003fffffffff
 *
 * Therefore the last 4 KiB page is used as user stack.
 */
#define USER_CODE_BASE       0x0000000000000000UL

#define USER_STACK_TOP       0x0000004000000000UL
#define USER_STACK_BOTTOM    0x0000003ffffff000UL
#define USER_VM_STACK_SIZE       0x0000000000001000UL

#endif
