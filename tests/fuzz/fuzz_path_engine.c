#include "arcx/arcx.h"
#include "path/path_internal.h"

#include <stddef.h>
#include <stdint.h>

/* Standalone LibFuzzer entry point (compile with -fsanitize=fuzzer,address,undefined). */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size == 0u || data == NULL) {
        return 0;
    }

    uint8_t mode = data[0];
    const uint8_t *raw = data + 1u;
    size_t raw_len = size - 1u;
    arcx_path_policy pol = (arcx_path_policy)((mode % 4u) + 1u);
    uint8_t is_dir = (mode & 0x10u) ? 1u : 0u;

    arcx_collision_options opts;
    arcx_collision_options_init(&opts, pol, NULL);
    arcx_collision_index *idx = NULL;
    arcx_error *err = NULL;
    if (arcx_collision_index_create(&opts, &idx, &err) != ARCX_STATUS_OK) {
        arcx_error_free(err);
        return 0;
    }

    arcx_path_input in;
    arcx_path_input_init(&in, raw, raw_len, is_dir);
    arcx_prepared_path *pp = NULL;
    if (arcx_collision_index_insert_input(idx, &in, &pp, &err) == ARCX_STATUS_OK) {
        (void)arcx_prepared_path_as_view(pp);
        arcx_prepared_path_destroy(pp);
    } else {
        arcx_error_free(err);
    }

    arcx_collision_index_destroy(idx);
    return 0;
}
