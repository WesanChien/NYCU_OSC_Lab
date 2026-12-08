#ifndef UACCESS_H
#define UACCESS_H

#include <stddef.h>

int user_range_check(
    unsigned long addr,
    unsigned long size,
    int writable
);

int copy_from_user(
    void *dst,
    unsigned long src,
    unsigned long size
);

int copy_to_user(
    unsigned long dst,
    const void *src,
    unsigned long size
);

int copy_user_string(
    char *dst,
    unsigned long src,
    unsigned long capacity
);

#endif