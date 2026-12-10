/* 在非 Windows 主机上验证 ASI 使用的 BML 原地字符串补丁表。 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

typedef uint32_t DWORD;
typedef struct BmlStringEdit {
    DWORD offset;
    DWORD capacity;
    const char *expected;
    const char *replacement;
} BmlStringEdit;
#include "../src/bmlconfig.h"

static DWORD hash_data(const unsigned char *data, size_t size) {
    size_t i;
    DWORD hash = 2166136261u;
    for (i = 0; i < size; ++i) hash = (hash ^ data[i]) * 16777619u;
    return hash;
}

static size_t ascii_length(const char *text) {
    size_t length = 0;
    while (text[length]) ++length;
    return length;
}

static int patch_resource(unsigned char *data, size_t size, DWORD original_hash,
                          DWORD patched_hash, const BmlStringEdit *edits, size_t count) {
    unsigned char *scratch;
    size_t i, j, old_length, new_length, capacity;
    if (hash_data(data, size) != original_hash) return 0;
    scratch = (unsigned char *)malloc(size);
    if (!scratch) return 0;
    memcpy(scratch, data, size);
    for (i = 0; i < count; ++i) {
        const BmlStringEdit *edit = &edits[i];
        old_length = ascii_length(edit->expected);
        new_length = ascii_length(edit->replacement);
        if (edit->offset < 4 || edit->offset + edit->capacity > size ||
            new_length > old_length || old_length * 2 + 2 > edit->capacity) goto fail;
        capacity = (size_t)scratch[edit->offset - 4] |
                   ((size_t)scratch[edit->offset - 3] << 8) |
                   ((size_t)scratch[edit->offset - 2] << 16) |
                   ((size_t)scratch[edit->offset - 1] << 24);
        if (capacity != edit->capacity) goto fail;
        for (j = 0; j < old_length; ++j) {
            if (scratch[edit->offset + j * 2] != (unsigned char)edit->expected[j] ||
                scratch[edit->offset + j * 2 + 1] != 0) goto fail;
        }
        for (j = old_length * 2; j < capacity; ++j) {
            if (scratch[edit->offset + j] != 0) goto fail;
        }
        memset(scratch + edit->offset, 0, capacity);
        for (j = 0; j < new_length; ++j)
            scratch[edit->offset + j * 2] = (unsigned char)edit->replacement[j];
    }
    if (hash_data(scratch, size) != patched_hash) goto fail;
    memcpy(data, scratch, size);
    free(scratch);
    return 1;
fail:
    free(scratch);
    return 0;
}

static unsigned char *read_file(const char *path, size_t *size) {
    FILE *file = fopen(path, "rb");
    unsigned char *data;
    long length;
    if (!file) return NULL;
    if (fseek(file, 0, SEEK_END) != 0 || (length = ftell(file)) < 0 ||
        fseek(file, 0, SEEK_SET) != 0) { fclose(file); return NULL; }
    data = (unsigned char *)malloc((size_t)length);
    if (!data || fread(data, 1, (size_t)length, file) != (size_t)length) {
        free(data); fclose(file); return NULL;
    }
    fclose(file);
    *size = (size_t)length;
    return data;
}

int main(int argc, char **argv) {
    size_t size;
    unsigned char *data;
    int ok;
    if (argc != 3) return 2;
    data = read_file(argv[1], &size);
    if (!data) return 3;
    if (strcmp(argv[2], "intro") == 0) {
        ok = patch_resource(data, size, WRC3_INTRO_BML_HASH, WRC3_INTRO_BML_PATCHED_HASH,
                            wrc3_intro_edits, sizeof(wrc3_intro_edits) / sizeof(wrc3_intro_edits[0]));
    } else if (strcmp(argv[2], "online") == 0) {
        ok = patch_resource(data, size, WRC3_ONLINE_BML_HASH, WRC3_ONLINE_BML_PATCHED_HASH,
                            wrc3_online_edits, sizeof(wrc3_online_edits) / sizeof(wrc3_online_edits[0]));
    } else {
        free(data); return 2;
    }
    free(data);
    if (!ok) return 4;
    puts("[通过] C 补丁表与目标 BML 指纹一致。");
    return 0;
}
