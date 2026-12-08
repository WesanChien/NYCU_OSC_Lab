#include "kstring.h"

unsigned long kstrlen(const char *s) {
    unsigned long n = 0;
    while (s[n])
        n++;
    return n;
}

int kstrcmp(const char *a, const char *b) {
    while (*a && *b) {
        if (*a != *b)
            return (unsigned char)*a - (unsigned char)*b;
        a++;
        b++;
    }

    return (unsigned char)*a - (unsigned char)*b;
}

int kstrncmp(const char *a, const char *b, unsigned long n) {
    while (n > 0 && *a && *b) {
        if (*a != *b)
            return (unsigned char)*a - (unsigned char)*b;

        a++;
        b++;
        n--;
    }

    if (n == 0)
        return 0;

    return (unsigned char)*a - (unsigned char)*b;
}

int str_eq(const char *a, const char *b) {
    return kstrcmp(a, b) == 0;
}

int starts_with(const char *s, const char *prefix) {
    while (*prefix) {
        if (*s != *prefix)
            return 0;

        s++;
        prefix++;
    }

    return 1;
}

unsigned long hextoi(const char *s, int n) {
    unsigned long r = 0;

    while (n-- > 0) {
        r <<= 4;

        if (*s >= '0' && *s <= '9')
            r += *s - '0';
        else if (*s >= 'a' && *s <= 'f')
            r += *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'F')
            r += *s - 'A' + 10;

        s++;
    }

    return r;
}

const char *skip_spaces(const char *s) {
    while (*s == ' ')
        s++;

    return s;
}

void *kmemset(void *dst, int value, unsigned long size)
{
    unsigned char *p = (unsigned char *)dst;

    for (unsigned long i = 0; i < size; i++) {
        p[i] = (unsigned char)value;
    }

    return dst;
}

void *kmemcpy(void *dst, const void *src, unsigned long size)
{
    unsigned char *d =
        (unsigned char *)dst;

    const unsigned char *s =
        (const unsigned char *)src;

    for (unsigned long i = 0; i < size; i++) {
        d[i] = s[i];
    }

    return dst;
}

/*
 * 提供編譯器可能產生的 memset 呼叫入口。
 */
void *memset(void *dst, int value, unsigned long size)
{
    return kmemset(dst, value, size);
}

char *kstrncpy(char *dst, const char *src, unsigned long n) {
    unsigned long i = 0;

    while (i < n && src[i]) {
        dst[i] = src[i];
        i++;
    }

    while (i < n)
        dst[i++] = '\0';

    return dst;
}

const char *kstrchr(const char *s, int c) {
    while (1) {
        if (*s == (char)c)
            return s;

        if (*s == '\0')
            return 0;

        s++;
    }
}