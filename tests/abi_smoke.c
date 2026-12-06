/* 纯 C 的 ABI 冒烟测试：只通过 sgpk.h 解析夹具，证明非 C++ 绑定可用。
 * 用法：sgpk_abi_smoke <conformance_dir>
 */
#include "sgpk.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t fnv_grid(const int32_t* grid, size_t count) {
    uint64_t hash = 1469598103934665603ull;
    for (size_t i = 0; i < count; ++i) {
        uint32_t raw = (uint32_t)grid[i];
        for (int byte = 0; byte < 4; ++byte) {
            hash ^= (uint8_t)((raw >> (8 * byte)) & 0xFF);
            hash *= 1099511628211ull;
        }
    }
    return hash;
}

int main(int argc, char** argv) {
    const char* dir = argc > 1 ? argv[1] : "conformance";
    char sample[1024];
    snprintf(sample, sizeof(sample), "%s/sample.sgpk", dir);

    /* 先读期望值，避免在结构循环里反复读同一文件。 */
    char expected_path[1024];
    snprintf(expected_path, sizeof(expected_path), "%s/expected.txt", dir);
    char expected_lines[8][512];
    size_t expected_count = 0;
    FILE* expected = fopen(expected_path, "r");
    if (expected != NULL) {
        while (expected_count < 8 && fgets(expected_lines[expected_count], 512, expected)) {
            ++expected_count;
        }
        fclose(expected);
    }

    const char* error = NULL;
    sgpk_reader* reader = sgpk_open(sample, &error);
    if (reader == NULL) {
        printf("[FAIL] open: %s\n", error ? error : "?");
        return 1;
    }

    int failures = 0;
    size_t const count = sgpk_structure_count(reader);
    printf("structures: %zu, format %u.%u\n", count, sgpk_format_major(), sgpk_format_minor());
    if (count != 2) ++failures;

    for (size_t index = 0; index < count; ++index) {
        sgpk_structure_info info;
        if (sgpk_structure_at(reader, index, &info) != 0) {
            ++failures;
            continue;
        }
        size_t const paletteCount = sgpk_palette_count(reader, index);
        printf("  [%zu] %s %dx%dx%d palette=%zu cells=%" PRIu64 "\n", index, info.name, info.size[0],
               info.size[1], info.size[2], paletteCount, info.cells);

        size_t const volume =
            (size_t)info.size[0] * (size_t)info.size[1] * (size_t)info.size[2];
        int32_t* grid = (int32_t*)malloc(volume * sizeof(int32_t));
        if (grid == NULL) {
            ++failures;
            continue;
        }
        if (sgpk_decode_grid(reader, index, grid) != 0) {
            ++failures;
            free(grid);
            continue;
        }
        uint64_t const hash = fnv_grid(grid, volume);
        printf("      grid fnv1a64 = 0x%016" PRIx64 "\n", hash);

        if (index < expected_count) {
            char name[128];
            int sx = 0, sy = 0, sz = 0;
            unsigned long long cells = 0;
            unsigned long long want = 0;
            if (sscanf(expected_lines[index], "%127s %d %d %d %llu 0x%llx", name, &sx, &sy, &sz, &cells,
                       &want)
                != 6) {
                printf("[FAIL] expected.txt 行无法解析\n");
                ++failures;
            } else if (strcmp(name, info.name) != 0 || hash != (uint64_t)want) {
                printf("[FAIL] expected mismatch for %s\n", info.name);
                ++failures;
            }
        }
        free(grid);
    }

    sgpk_close(reader);
    if (failures != 0) {
        printf("[FAIL] %d checks failed\n", failures);
        return 1;
    }
    printf("[ok] C ABI smoke passed\n");
    return 0;
}
