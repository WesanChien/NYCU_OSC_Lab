#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PATH      4096
#define MAX_COMPONENT 256

const char* curr_working_dir = "/path/to/current/directory";

char* my_realpath(const char* path, char* resolved_path) {
    if (!path || !resolved_path) {
        errno = EINVAL;
        return NULL;
    }

    char combined[MAX_PATH];

    int n;
    if (path[0] == '/') {
        n = snprintf(combined, sizeof(combined), "%s", path);
    } else {
        n = snprintf(combined, sizeof(combined),
                     "%s/%s", curr_working_dir, path);
    }

    if (n < 0 || (size_t)n >= sizeof(combined)) {
        errno = ENAMETOOLONG;
        return NULL;
    }

    const char* parts[MAX_COMPONENT];
    size_t lengths[MAX_COMPONENT];
    size_t depth = 0;

    const char* p = combined;

    while (*p) {
        /* 略過分隔符號，也處理連續的斜線。 */
        while (*p == '/')
            p++;

        if (!*p)
            break;

        const char* start = p;

        while (*p && *p != '/')
            p++;

        size_t len = (size_t)(p - start);

        if (len == 1 && start[0] == '.') {
            continue;
        }

        if (len == 2 && start[0] == '.' && start[1] == '.') {
            if (depth > 0)
                depth--;
            continue;
        }

        if (depth >= MAX_COMPONENT) {
            errno = ENAMETOOLONG;
            return NULL;
        }

        parts[depth] = start;
        lengths[depth] = len;
        depth++;
    }

    size_t pos = 0;
    resolved_path[pos++] = '/';

    for (size_t i = 0; i < depth; i++) {
        size_t separator = i > 0 ? 1 : 0;

        if (pos + separator + lengths[i] >= MAX_PATH) {
            errno = ENAMETOOLONG;
            return NULL;
        }

        if (separator)
            resolved_path[pos++] = '/';

        memcpy(resolved_path + pos, parts[i], lengths[i]);
        pos += lengths[i];
    }

    resolved_path[pos] = '\0';
    return resolved_path;
}

int main() {
    char resolved[MAX_PATH];
    const char* test_paths[] = {
        ".",
        "..",
        "./test",
        "../parent",
        "dir1/dir2/../../dir3",
        "/absolute/path",
        "relative/./path",
        NULL,
    };
    for (int i = 0; test_paths[i] != NULL; i++) {
        printf("[%d] \"%s\"", i, test_paths[i]);
        if (my_realpath(test_paths[i], resolved))
            printf(" --> \"%s\"\n", resolved);
    }
    return 0;
}
