#include <arcx/arcx.h>

#include <cstring>
#include <iostream>

int main() {
    arcx_version_info info{};
    info.struct_size = static_cast<uint32_t>(sizeof(info));

    if (arcx_get_version_info(&info) != 0) {
        std::cerr << "FAIL: arcx_get_version_info failed\n";
        return 1;
    }
    if (info.abi_frozen != 0u || std::strcmp(info.api_status, "UNFROZEN") != 0 ||
        std::strcmp(info.version_string, "0.1.0-dev") != 0) {
        std::cerr << "FAIL: unexpected unfrozen version metadata\n";
        return 1;
    }

    arcx_error *err = nullptr;
    arcx_context *ctx = arcx_context_create(nullptr, &err);
    if (ctx == nullptr || err != nullptr) {
        std::cerr << "FAIL: arcx_context_create failed\n";
        arcx_error_free(err);
        return 1;
    }
    arcx_context_request_cancel(ctx);
    if (arcx_context_check_checkpoint(ctx, 0u, &err) != ARCX_STATUS_CANCELLED ||
        err == nullptr || arcx_error_get_category(err) != ARCX_ERR_CANCELLED) {
        std::cerr << "FAIL: context cancel/error check failed\n";
        arcx_error_free(err);
        arcx_context_destroy(ctx);
        return 1;
    }
    arcx_error_free(err);
    arcx_context_destroy(ctx);

    std::cout << "[Consumer C++17] version=" << info.version_string
              << " status=" << info.api_status
              << " frozen=" << info.abi_frozen << " PASS\n";
    return 0;
}
