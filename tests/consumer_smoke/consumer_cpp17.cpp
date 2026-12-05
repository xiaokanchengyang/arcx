#include <arcx/version.h>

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
    std::cout << "[Consumer C++17] version=" << info.version_string
              << " status=" << info.api_status
              << " frozen=" << info.abi_frozen << " PASS\n";
    return 0;
}
