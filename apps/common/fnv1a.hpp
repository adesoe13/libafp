#pragma once

#include <cstdint>
#include <cstdio>
#include <span>
#include <string>

namespace afp_apps {

[[nodiscard]] inline std::uint64_t fnv1a64(std::span<const std::uint8_t> bytes) noexcept {
    std::uint64_t value = 0xcbf29ce484222325ull;
    for (const std::uint8_t byte : bytes) {
        value ^= byte;
        value *= 0x100000001b3ull;
    }
    return value;
}

[[nodiscard]] inline std::string hex64(std::uint64_t value) {
    char buffer[20];
    std::snprintf(buffer, sizeof(buffer), "0x%016llx", static_cast<unsigned long long>(value));
    return buffer;
}

}
