#include "arcx/arcx.h"

#include <stdio.h>
#include <string.h>

int main(void) {
    /* 1. Output-error pointer initialized to NULL on entry */
    arcx_error *err = (arcx_error *)(void *)0x1;
    arcx_context_options opts;
    if (arcx_context_options_init(&opts, (uint32_t)sizeof(opts), &err) != ARCX_STATUS_OK ||
        err != NULL) {
        fprintf(stderr, "FAIL: options_init did not clear out_err to NULL\n");
        return 1;
    }

    /* 2. Status vs Error category vs OS domain string helpers */
    if (strcmp(arcx_result_status_name(ARCX_STATUS_OK), "OK") != 0 ||
        strcmp(arcx_result_status_name(ARCX_STATUS_PARTIAL_SUCCESS), "PARTIAL_SUCCESS") != 0 ||
        strcmp(arcx_result_status_name(ARCX_STATUS_CANCELLED), "CANCELLED") != 0 ||
        strcmp(arcx_result_status_name(ARCX_STATUS_ERROR), "ERROR") != 0) {
        fprintf(stderr, "FAIL: arcx_result_status_name mismatch\n");
        return 1;
    }
    if (strcmp(arcx_error_category_name(ARCX_ERR_INVALID_ARGUMENT), "INVALID_ARGUMENT") != 0 ||
        strcmp(arcx_error_category_name(ARCX_ERR_CANCELLED), "CANCELLED") != 0 ||
        strcmp(arcx_error_category_name(ARCX_ERR_RESOURCE_LIMIT), "RESOURCE_LIMIT") != 0 ||
        strcmp(arcx_os_error_domain_name(ARCX_OS_ERR_DOMAIN_POSIX_ERRNO), "POSIX_ERRNO") != 0 ||
        strcmp(arcx_os_error_domain_name(ARCX_OS_ERR_DOMAIN_WIN32_ERROR), "WIN32_ERROR") != 0) {
        fprintf(stderr, "FAIL: category/domain label mismatch\n");
        return 1;
    }

    /* 3. Error create, query, NULL-safe query, cause chain (bounded <= 4), and free */
    if (arcx_error_create(ARCX_ERR_NONE, 0, ARCX_OS_ERR_DOMAIN_NONE, 0,
                          "s", "src", "msg", "dtl") != NULL) {
        fprintf(stderr, "FAIL: ARCX_ERR_NONE should return NULL\n");
        return 1;
    }

    arcx_error *root = arcx_error_create(
        ARCX_ERR_IO, -5, ARCX_OS_ERR_DOMAIN_WIN32_ERROR, 32,
        "commit_stage", "MoveFileExW", "Sharing violation", "target locked"
    );
    arcx_error *c1 = arcx_error_create(
        ARCX_ERR_BACKEND_FAILURE, -9, ARCX_OS_ERR_DOMAIN_POSIX_ERRNO, 13,
        "read_header", NULL, "Permission denied", NULL
    );
    arcx_error *c2 = arcx_error_create(
        ARCX_ERR_SECURITY_REJECTED, -6, ARCX_OS_ERR_DOMAIN_NONE, 0,
        "path_check", "validator", "Reserved name", "CON"
    );
    arcx_error *c3 = arcx_error_create(
        ARCX_ERR_INTERNAL, -70, ARCX_OS_ERR_DOMAIN_NONE, 0,
        "leaf", "leaf_src", "Leaf reason", ""
    );
    arcx_error *c4 = arcx_error_create(
        ARCX_ERR_INTERNAL, -71, ARCX_OS_ERR_DOMAIN_NONE, 0,
        "extra", "extra_src", "Too deep", ""
    );
    if (!root || !c1 || !c2 || !c3 || !c4) {
        arcx_error_free(root);
        arcx_error_free(c1);
        arcx_error_free(c2);
        arcx_error_free(c3);
        arcx_error_free(c4);
        return 1;
    }

    if (arcx_error_get_category(root) != ARCX_ERR_IO ||
        arcx_error_get_code(root) != -5 ||
        arcx_error_get_os_domain(root) != ARCX_OS_ERR_DOMAIN_WIN32_ERROR ||
        arcx_error_get_os_code(root) != 32 ||
        strcmp(arcx_error_get_stage(root), "commit_stage") != 0 ||
        strcmp(arcx_error_get_source(root), "MoveFileExW") != 0 ||
        strcmp(arcx_error_get_message(root), "Sharing violation") != 0 ||
        strcmp(arcx_error_get_detail(root), "target locked") != 0) {
        fprintf(stderr, "FAIL: error field mismatch\n");
        arcx_error_free(root);
        arcx_error_free(c1);
        arcx_error_free(c2);
        arcx_error_free(c3);
        arcx_error_free(c4);
        return 1;
    }

    /* NULL inputs -> empty string / NONE */
    if (strcmp(arcx_error_get_source(c1), "") != 0 ||
        strcmp(arcx_error_get_detail(c1), "") != 0 ||
        arcx_error_get_category(NULL) != ARCX_ERR_NONE ||
        strcmp(arcx_error_get_message(NULL), "") != 0) {
        fprintf(stderr, "FAIL: NULL field guard failed\n");
        arcx_error_free(root);
        arcx_error_free(c1);
        arcx_error_free(c2);
        arcx_error_free(c3);
        arcx_error_free(c4);
        return 1;
    }

    /* Build chain of 4: root -> c1 -> c2 -> c3 (total 4 nodes = OK) */
    if (arcx_error_attach_cause(root, root) != ARCX_STATUS_ERROR ||
        arcx_error_attach_cause(c2, c3) != ARCX_STATUS_OK ||
        arcx_error_attach_cause(c1, c2) != ARCX_STATUS_OK ||
        arcx_error_attach_cause(root, c1) != ARCX_STATUS_OK) {
        fprintf(stderr, "FAIL: valid 4-node cause chain attach failed\n");
        arcx_error_free(root);
        arcx_error_free(c4);
        return 1;
    }

    /* Chain of 5 (c4 -> root) must be rejected cleanly */
    if (arcx_error_attach_cause(c4, root) != ARCX_STATUS_ERROR) {
        fprintf(stderr, "FAIL: depth > 4 was not rejected\n");
        arcx_error_free(c4);
        return 1;
    }
    if (arcx_error_get_cause(root) != c1 ||
        arcx_error_get_cause(arcx_error_get_cause(arcx_error_get_cause(root))) != c3) {
        fprintf(stderr, "FAIL: cause chain traversal mismatch\n");
        arcx_error_free(root);
        arcx_error_free(c4);
        return 1;
    }

    arcx_error_free(root);
    arcx_error_free(c4);
    arcx_error_free(NULL);

    printf("[P1-02A ErrorModel] PASS\n");
    return 0;
}
