#include "ezdesk_native.h"

#include <cstdlib>
#include <cstring>
#include <iostream>

namespace
{

bool require(const bool condition, const char* const message)
{
    if (!condition)
    {
        std::cerr << "FAILED: " << message << '\n';
        return false;
    }

    return true;
}

} // namespace

int main()
{
    bool passed = true;
    passed &= require(ezdesk_get_abi_version() == EZDESK_NATIVE_ABI_VERSION, "ABI version");
    passed &= require(
        ezdesk_get_runtime_info(nullptr) == EZDESK_STATUS_INVALID_ARGUMENT,
        "null runtime info must be rejected");

    ezdesk_runtime_info invalid{};
    invalid.struct_size = sizeof(invalid) - 1;
    passed &= require(
        ezdesk_get_runtime_info(&invalid) == EZDESK_STATUS_ABI_MISMATCH,
        "invalid structure size must be rejected");

    ezdesk_runtime_info info{};
    info.struct_size = sizeof(info);
    passed &= require(ezdesk_get_runtime_info(&info) == EZDESK_STATUS_OK, "runtime info query");
    passed &= require(info.abi_version == EZDESK_NATIVE_ABI_VERSION, "runtime ABI version");
    passed &= require(
        info.version_major == EZDESK_EXPECTED_VERSION_MAJOR &&
            info.version_minor == EZDESK_EXPECTED_VERSION_MINOR &&
            info.version_patch == EZDESK_EXPECTED_VERSION_PATCH,
        "semantic version");
    passed &= require(std::strlen(info.build_id) > 0, "build id");
    passed &= require(std::strcmp(ezdesk_status_message(EZDESK_STATUS_OK), "ok") == 0, "status message");

    if (!passed)
    {
        return EXIT_FAILURE;
    }

    std::cout << "EzDesk native smoke test passed: " << info.version_major << '.' << info.version_minor << '.'
              << info.version_patch << " (ABI " << info.abi_version << ", " << info.build_id << ")\n";
    return EXIT_SUCCESS;
}
