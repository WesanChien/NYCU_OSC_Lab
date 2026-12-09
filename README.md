# NYCU Operating System Capstone 2026

在 **Orange Pi RV2（RISC-V 64-bit）** 上以 C 與 RISC-V 組合語言實作的教學用核心。專案從 bare-metal 啟動與 UART shell 開始，逐步加入記憶體配置、中斷處理、執行緒排程、Sv39 虛擬記憶體與虛擬檔案系統（VFS）。各 Lab 保留獨立的原始碼，方便追蹤核心如何逐步演進。

## Lab 實作

| Lab | 主題 | 實作內容 |
| --- | --- | --- |
| [Lab 0](lab0/) | 開發環境 | 最小 RISC-V 程式、linker script 與 U-Boot FIT 映像設定。 |
| [Lab 1](lab1/) | UART 與 Shell | 清除 `.bss`、設定 stack，透過 memory-mapped UART 實作互動式 shell，並以 SBI 讀取 OpenSBI 資訊。 |
| [Lab 2](lab2/) | 核心啟動 | 透過 UART 傳輸與啟動核心映像，解析 Device Tree 取得平台資訊，並從 CPIO initramfs 讀取檔案。 |
| [Lab 3](lab3/) | 實體記憶體配置 | 以 buddy allocator 管理 page frame，以 chunk pool 配置小物件。開機時依 DTB 取得 RAM 範圍並保留已占用區段。 |
| [Lab 4](lab4/) | 例外與中斷 | 實作 S-mode 與 U-mode 切換、trap handling、SBI timer 與 PLIC UART 中斷，並支援延時回呼。 |
| [Lab 5](lab5/) | 執行緒與行程 | 實作 context switch、由 timer 中斷觸發的使用者行程搶占、`fork`、`exec`、`waitpid` 與 signal handler。另在 QEMU 練習以 `ramfb` 顯示動畫。 |
| [Lab 6](lab6/) | 虛擬記憶體 | 啟用 Sv39 分頁與 higher-half kernel，為使用者行程建立獨立頁表，由 `fork` 複製子行程的程式映像與堆疊。 |
| [Lab 7](lab7/) | 虛擬檔案系統 | 實作可寫的 `tmpfs` 根目錄、由 initramfs 提供內容的唯讀 `ramfs`、跨掛載點的路徑解析、各行程獨立的檔案描述符表及檔案操作的 system calls。 |

板端核心位於各 Lab 的 `OrangePiVer/`（Lab 1–7）。`exXX/` 收錄個別練習，執行方式以各目錄的 Makefile 為準。

## 如何建置與執行

### Orange Pi RV2

在 Linux 安裝 GNU Make、`riscv64-unknown-elf` 工具鏈、`cpio`、`mkimage`（`u-boot-tools`）與 `dtc`（`device-tree-compiler`）。從 repo 根目錄建置 Lab 7：

```sh
make -C lab7/OrangePiVer
```

將產生的 `lab7/OrangePiVer/kernel.fit` 放入已依課程指引準備好的 microSD 開機分割區，並以 **115200 baud** 開啟 UART 主控台。FIT 映像內含核心、DTB 與從 `rootfs/` 打包而成的 initramfs。[課程的板端啟動指引](https://nycu-caslab.github.io/OSC2026/labs/lab0.html#deploy-to-orangepi-rv2)

### QEMU

安裝 `qemu-system-riscv64` 並備妥 RISC-V 工具鏈後，可從 repo 根目錄執行 Lab 6 的分頁練習，從終端機查看輸出：

```sh
make -C lab6/ex61 run
```

## 板端驗證

以下是 Lab 7 在 Orange Pi RV2 上的 UART 輸出節錄，涵蓋檔案系統掛載、路徑解析、檔案描述符，以及由使用者程式呼叫檔案系統的測試。

```text
OrangePi RV2> vfsmounttest
[VFS] Basic2 mount PASS
OrangePi RV2> vfspathtest
[VFS] Basic3 paths PASS
OrangePi RV2> vfsfdtest
[VFS] Basic3 fd PASS
OrangePi RV2> exec vfs_syscall.bin
[USER] Basic4 ramfs PASS
[USER] VFS syscalls PASS
```

## 課程來源

此專案依據 NYCU CAS Lab 的課程規格與練習骨架完成。[OSC 2026 課程網站](https://nycu-caslab.github.io/OSC2026/) · [官方練習程式](https://github.com/nycu-caslab/OSC-2026-Exercise)
