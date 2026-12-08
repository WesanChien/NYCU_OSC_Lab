#include "initrd.h"
#include "common.h"
#include "kstring.h"
#include "uart.h"
#include "kerrno.h"

struct cpio_newc_header {
    char c_magic[6];
    char c_ino[8];
    char c_mode[8];
    char c_uid[8];
    char c_gid[8];
    char c_nlink[8];
    char c_mtime[8];
    char c_filesize[8];
    char c_devmajor[8];
    char c_devminor[8];
    char c_rdevmajor[8];
    char c_rdevminor[8];
    char c_namesize[8];
    char c_check[8];
};

static const void *initrd_start = 0;
static const void *initrd_end = 0;

void initrd_set_range(const void *start, const void *end) {
    initrd_start = start;
    initrd_end = end;
}

int initrd_available(void) {
    return initrd_start &&
           initrd_end &&
           ((unsigned long)initrd_end > (unsigned long)initrd_start);
}

/*
 * 支援 "./filename" 和 "filename" 兩種格式
 */
static int filename_match(const char *archive_name, const char *want) {
    if (str_eq(archive_name, want))
        return 1;

    if (archive_name[0] == '.' &&
        archive_name[1] == '/' &&
        str_eq(archive_name + 2, want)) {
        return 1;
    }

    return 0;
}

void initrd_list(void) {
    if (!initrd_available()) {
        uart_puts("No initrd loaded\n");
        return;
    }

    const char *p = (const char *)initrd_start;

    while (1) {
        const struct cpio_newc_header *hdr = (const struct cpio_newc_header *)p;

        if (kstrncmp(hdr->c_magic, "070701", 6) != 0) {
            uart_puts("Bad cpio magic\n");
            return;
        }

        unsigned long namesize = hextoi(hdr->c_namesize, 8);
        unsigned long filesize = hextoi(hdr->c_filesize, 8);
        const char *name = p + sizeof(struct cpio_newc_header);

        if (str_eq(name, "TRAILER!!!"))
            break;

        uart_puts(name);
        uart_puts("  size=");
        uart_hex(filesize);
        uart_puts("\n");

        unsigned long off = sizeof(struct cpio_newc_header) + namesize;
        off = align_up_val(off, 4);
        off += filesize;
        off = align_up_val(off, 4);

        p += off;

        if ((unsigned long)p >= (unsigned long)initrd_end)
            break;
    }
}

void initrd_cat(const char* filename) {
    if (!initrd_available()) {
        uart_puts("No initrd loaded\n");
        return;
    }

    const char *p = (const char *)initrd_start;

    while (1) {
        const struct cpio_newc_header *hdr = (const struct cpio_newc_header *)p;

        if (kstrncmp(hdr->c_magic, "070701", 6) != 0) {
            uart_puts("Bad cpio magic\n");
            return;
        }

        unsigned long namesize = hextoi(hdr->c_namesize, 8);
        unsigned long filesize = hextoi(hdr->c_filesize, 8);
        const char *name = p + sizeof(struct cpio_newc_header);

        if (str_eq(name, "TRAILER!!!"))
            break;

        unsigned long name_end = sizeof(struct cpio_newc_header) + namesize;
        unsigned long data_off = align_up_val(name_end, 4);
        const char *data = p + data_off;

        if (filename_match(name, filename)) {
            for (unsigned long i = 0; i < filesize; i++)
                uart_putc(data[i]);

            uart_puts("\n");
            return;
        }

        unsigned long off = data_off + filesize;
        off = align_up_val(off, 4);
        p += off;

        if ((unsigned long)p >= (unsigned long)initrd_end)
            break;
    }

    uart_puts("File not found: ");
    uart_puts(filename);
    uart_puts("\n");
}

int initrd_find_entry(
    const char *path,
    const char **data,
    unsigned long *size,
    unsigned long *mode
) {
    if (!path)
        return -EINVAL;

    if (data)
        *data = 0;
    if (size)
        *size = 0;
    if (mode)
        *mode = 0;

    if (!initrd_available())
        return -ENODEV;

    const char *p = (const char *)initrd_start;
    const char *end = (const char *)initrd_end;

    while (p < end) {
        unsigned long remaining =
            (unsigned long)end - (unsigned long)p;

        if (remaining < sizeof(struct cpio_newc_header))
            return -EINVAL;

        const struct cpio_newc_header *hdr =
            (const struct cpio_newc_header *)p;

        if (kstrncmp(hdr->c_magic, "070701", 6) != 0)
            return -EINVAL;

        unsigned long namesize = hextoi(hdr->c_namesize, 8);
        unsigned long filesize = hextoi(hdr->c_filesize, 8);

        if (namesize == 0 ||
            namesize > remaining - sizeof(*hdr))
            return -EINVAL;

        const char *name = p + sizeof(*hdr);

        if (name[namesize - 1] != '\0')
            return -EINVAL;

        unsigned long data_off =
            align_up_val(sizeof(*hdr) + namesize, 4);

        if (data_off > remaining ||
            filesize > remaining - data_off)
            return -EINVAL;

        if (str_eq(name, "TRAILER!!!"))
            return -ENOENT;

        if (filename_match(name, path)) {
            if (data)
                *data = p + data_off;
            if (size)
                *size = filesize;
            if (mode)
                *mode = hextoi(hdr->c_mode, 8);

            return 0;
        }

        unsigned long next_off =
            align_up_val(data_off + filesize, 4);

        if (next_off > remaining)
            return -EINVAL;

        p += next_off;
    }

    return -ENOENT;
}

/* 保留舊介面，讓既有的 exec 等呼叫端繼續使用。 */
int initrd_find_file(
    const char *path,
    const char **data,
    unsigned long *size
) {
    int ret = initrd_find_entry(path, data, size, 0);
    return ret == 0 ? 0 : -1;
}