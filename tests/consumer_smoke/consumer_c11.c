#include <arcx/arcx.h>

#include <stdio.h>
#include <string.h>

int main(void) {
    arcx_version_info info;
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);

    if (arcx_get_version_info(&info) != 0) {
        fprintf(stderr, "FAIL: arcx_get_version_info returned error\n");
        return 1;
    }
    if (info.abi_frozen != 0u || strcmp(info.api_status, "UNFROZEN") != 0 ||
        strcmp(info.version_string, "0.1.0-dev") != 0) {
        fprintf(stderr, "FAIL: unexpected unfrozen version metadata\n");
        return 1;
    }

    arcx_error *err = NULL;
    arcx_context *ctx = arcx_context_create(NULL, &err);
    if (ctx == NULL || err != NULL) {
        fprintf(stderr, "FAIL: arcx_context_create failed\n");
        arcx_error_free(err);
        return 1;
    }
    arcx_context_request_cancel(ctx);
    if (arcx_context_check_checkpoint(ctx, 0u, &err) != ARCX_STATUS_CANCELLED ||
        err == NULL || arcx_error_get_category(err) != ARCX_ERR_CANCELLED) {
        fprintf(stderr, "FAIL: context cancel/error check failed\n");
        arcx_error_free(err);
        arcx_context_destroy(ctx);
        return 1;
    }
    arcx_error_free(err);
    arcx_context_destroy(ctx);

    /* Verify P1-02B draft path types and stable diagnostic subcodes compile cleanly in C11 */
    const uint8_t sample_path[] = "dir/file.txt";
    arcx_path_input pin;
    memset(&pin, 0, sizeof(pin));
    pin.struct_size = (uint32_t)sizeof(pin);
    pin.version = ARCX_API_DRAFT_VERSION;
    pin.raw_bytes = sample_path;
    pin.raw_len = sizeof(sample_path) - 1u;
    if (pin.raw_len != 12u || ARCX_PERR_WIN_RESERVED != 1208 ||
        ARCX_PATH_POLICY_CROSS_STRICT != 4) {
        fprintf(stderr, "FAIL: path draft type/subcode check failed\n");
        return 1;
    }

    printf("[Consumer C11] version=%s status=%s frozen=%u PASS\n",
           info.version_string, info.api_status, info.abi_frozen);
    return 0;
}
