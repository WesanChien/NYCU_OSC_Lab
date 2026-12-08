#include "uaccess.h"
#include "thread.h"
#include "vm.h"
#include "kstring.h"
#include "kerrno.h"

#define USER_VA_LIMIT (1UL << 38)

static int user_bounds(
    unsigned long addr,
    unsigned long size
) {
    if (size == 0)
        return 0;

    if (addr >= USER_VA_LIMIT ||
        size > USER_VA_LIMIT - addr)
        return -EFAULT;

    return 0;
}

static unsigned long user_piece(
    unsigned long addr,
    unsigned long remaining
) {
    unsigned long size =
        SV39_PAGE_SIZE - (addr & (SV39_PAGE_SIZE - 1));

    return remaining < size ? remaining : size;
}

static int user_translate(
    unsigned long addr,
    int writable,
    void **kva
) {
    struct task_struct *task = thread_current();

    if (!task || !task->is_user || !task->pgd ||
        addr >= USER_VA_LIMIT)
        return -EFAULT;

    unsigned long *table = task->pgd;

    /* 目前 user mappings 使用三層、4 KiB leaf。 */
    for (int level = 2; level > 0; level--) {
        unsigned long index =
            (addr >> (12 + 9 * level)) & 0x1ffUL;

        unsigned long entry = table[index];

        if (!(entry & PTE_V) ||
            (entry & (PTE_R | PTE_W | PTE_X)))
            return -EFAULT;

        table = (unsigned long *)phys_to_virt_addr(
            PTE_TO_PA(entry)
        );
    }

    unsigned long entry = table[(addr >> 12) & 0x1ffUL];

    unsigned long required = PTE_V | PTE_U | PTE_R;
    if (writable)
        required |= PTE_W;

    if ((entry & required) != required)
        return -EFAULT;

    unsigned long pa =
        PTE_TO_PA(entry) + (addr & (SV39_PAGE_SIZE - 1));

    *kva = (void *)phys_to_virt_addr(pa);
    return 0;
}

int user_range_check(
    unsigned long addr,
    unsigned long size,
    int writable
) {
    int ret = user_bounds(addr, size);
    if (ret != 0)
        return ret;

    while (size) {
        void *unused;

        ret = user_translate(addr, writable, &unused);
        if (ret != 0)
            return ret;

        unsigned long part = user_piece(addr, size);
        addr += part;
        size -= part;
    }

    return 0;
}

int copy_from_user(
    void *dst,
    unsigned long src,
    unsigned long size
) {
    if (!dst && size)
        return -EINVAL;

    int ret = user_bounds(src, size);
    if (ret != 0)
        return ret;

    unsigned char *out = dst;

    while (size) {
        void *kva;

        ret = user_translate(src, 0, &kva);
        if (ret != 0)
            return ret;

        unsigned long part = user_piece(src, size);
        kmemcpy(out, kva, part);

        out += part;
        src += part;
        size -= part;
    }

    return 0;
}

int copy_to_user(
    unsigned long dst,
    const void *src,
    unsigned long size
) {
    if (!src && size)
        return -EINVAL;

    int ret = user_bounds(dst, size);
    if (ret != 0)
        return ret;

    const unsigned char *in = src;

    while (size) {
        void *kva;

        ret = user_translate(dst, 1, &kva);
        if (ret != 0)
            return ret;

        unsigned long part = user_piece(dst, size);
        kmemcpy(kva, in, part);

        in += part;
        dst += part;
        size -= part;
    }

    return 0;
}

int copy_user_string(
    char *dst,
    unsigned long src,
    unsigned long capacity
) {
    if (!dst || capacity == 0)
        return -EINVAL;

    if (src == 0)
        return -EFAULT;

    for (unsigned long i = 0; i < capacity; i++) {
        int ret = copy_from_user(dst + i, src + i, 1);
        if (ret != 0)
            return ret;

        if (dst[i] == '\0')
            return 0;
    }

    return -ENAMETOOLONG;
}