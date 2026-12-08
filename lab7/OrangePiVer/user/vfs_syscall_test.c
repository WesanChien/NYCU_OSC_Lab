typedef unsigned long ulong;

#define O_CREAT 00000100

static long sys3(long number, ulong x, ulong y, ulong z) {
    register ulong a0 asm("a0") = x;
    register ulong a1 asm("a1") = y;
    register ulong a2 asm("a2") = z;
    register ulong a3 asm("a3") = 0;
    register ulong a4 asm("a4") = 0;
    register ulong a7 asm("a7") = number;

    asm volatile(
        "ecall"
        : "+r"(a0)
        : "r"(a1), "r"(a2), "r"(a3), "r"(a4), "r"(a7)
        : "memory"
    );

    return (long)a0;
}

static ulong length(const char *s) {
    ulong n = 0;
    while (s[n])
        n++;
    return n;
}

static int equal(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }

    return *a == *b;
}

static void say(const char *s) {
    /* 訊息沿用既有的 UART syscall 2。 */
    sys3(2, (ulong)s, length(s), 0);
}

static __attribute__((noreturn)) void fail(const char *why) {
    say("[USER] FAIL: ");
    say(why);
    say("\n");

    sys3(6, 1, 0, 0);
    for (;;) {}
}

static void check(int ok, const char *why) {
    if (!ok)
        fail(why);
}

static long u_open(const char *p, int flags) {
    return sys3(14, (ulong)p, flags, 0);
}

static long u_close(int fd) {
    return sys3(15, fd, 0, 0);
}

static long u_read(int fd, void *p, ulong n) {
    return sys3(16, fd, (ulong)p, n);
}

static long u_write(int fd, const void *p, ulong n) {
    return sys3(17, fd, (ulong)p, n);
}

static int mkdir_ok(const char *p) {
    long ret = sys3(18, (ulong)p, 0, 0);
    return ret == 0 || ret == -17;
}

static long u_chdir(const char *p) {
    return sys3(20, (ulong)p, 0, 0);
}

/* 放在 RX 程式映射內，用來測試跨頁的來源 buffer。 */
static const char big[5000] = { 'X' };

__attribute__((section(".text.start"), noreturn))
void _start(void) {
    char buffer[16];

    check(mkdir_ok("/usys"), "mkdir /usys");
    check(u_chdir("/usys") == 0, "chdir /usys");

    long fd = u_open("hello.txt", O_CREAT);
    check(fd >= 0, "open create");
    check(u_write(fd, "hello", 5) == 5, "write");
    check(u_close(fd) == 0, "close writer");

    check(mkdir_ok("mnt"), "mkdir mnt");

    check(
        sys3(19, 0, (ulong)"mnt", (ulong)"tmpfs") == 0,
        "mount"
    );

    check(u_chdir("mnt") == 0, "chdir mounted root");
    check(u_chdir("..") == 0, "leave mounted root");

    fd = u_open("./hello.txt", 0);
    check(fd >= 0, "open after mount ..");

    check(
        u_write(fd, (const void *)0x20000000UL, 1) < 0,
        "unmapped source"
    );

    check(
        u_read(fd, (void *)"readonly", 1) < 0,
        "read-only destination"
    );

    check(
        u_read(fd, (void *)(0x4000000000UL - 4), 8) < 0,
        "range beyond user space"
    );

    long n = u_read(fd, buffer, sizeof(buffer) - 1);
    check(n == 5, "read count and unchanged position");

    buffer[n] = '\0';
    check(equal(buffer, "hello"), "read contents");
    check(u_read(fd, buffer, 1) == 0, "EOF");
    check(u_close(fd) == 0, "close reader");
    check(u_close(-1) < 0, "invalid fd");

    check(
        u_open((const char *)0xffffffc000000000UL, 0) < 0,
        "kernel address as pathname"
    );

    fd = u_open("bulk.bin", O_CREAT);
    check(fd >= 0, "open bulk");

    check(
        u_write(fd, big, sizeof(big)) == 4096,
        "cross-page source and partial write"
    );

    check(u_close(fd) == 0, "close bulk");

    {
        long ramfs_fd = u_open("/ramfs/ramcheck/data.bin", 0);
        check(ramfs_fd >= 0, "ramfs open");
        
        ulong offset = 0;
        
        while (offset < 5000) {
            long got = u_read(ramfs_fd, buffer, sizeof(buffer));
        
            ulong expected = 5000 - offset;
        
            if (expected > sizeof(buffer))
                expected = sizeof(buffer);
        
            check(got == (long)expected, "ramfs read length");
        
            for (ulong i = 0; i < (ulong)got; i++) {
                check(
                    (unsigned char)buffer[i] ==
                        (unsigned char)((offset + i) & 255),
                    "ramfs read content"
                );
            }
        
            offset += (ulong)got;
        }
    
        check(u_read(ramfs_fd, buffer, 1) == 0, "ramfs EOF");
    
        check(
            u_write(ramfs_fd, "X", 1) == -30,
            "ramfs reject write"
        );
    
        check(
            u_read(ramfs_fd, buffer, 1) == 0,
            "ramfs position after rejected write"
        );
    
        check(u_close(ramfs_fd) == 0, "ramfs close");
    
        /*
         * O_CREAT 只有在檔案不存在時才需要 create。
         * 已存在的唯讀檔案仍應能開啟。
         */
        ramfs_fd = u_open("/ramfs/ramcheck/data.bin", O_CREAT);
        check(ramfs_fd >= 0, "ramfs existing O_CREAT");
        check(u_close(ramfs_fd) == 0, "ramfs existing close");
    
        check(
            u_open("/ramfs/ramcheck/new.txt", O_CREAT) == -30,
            "ramfs reject create"
        );
    
        check(
            sys3(18, (ulong)"/ramfs/ramcheck/newdir", 0, 0) == -30,
            "ramfs reject mkdir"
        );
    
        check(
            u_chdir("/ramfs/ramcheck") == 0,
            "ramfs chdir"
        );
    
        check(u_chdir("..") == 0, "ramfs parent");
    
        ramfs_fd = u_open("ramcheck/data.bin", 0);
        check(ramfs_fd >= 0, "ramfs relative open");
        check(u_close(ramfs_fd) == 0, "ramfs relative close");
    
        /*
         * 現在位於 /ramfs，往上一層應跨回根目錄。
         * /usys/hello.txt 是前面的 Basic3 測試建立的。
         */
        check(u_chdir("..") == 0, "ramfs mount parent");
    
        ramfs_fd = u_open("usys/hello.txt", 0);
        check(ramfs_fd >= 0, "ramfs crossed mount boundary");
        check(u_close(ramfs_fd) == 0, "ramfs boundary close");
    
        say("[USER] Basic4 ramfs PASS\n");
    }
    
    say("[USER] VFS syscalls PASS\n");
    sys3(6, 0, 0, 0);

    for (;;) {}
}