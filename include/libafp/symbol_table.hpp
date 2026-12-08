#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace afp {

using SymbolId = std::uint32_t;

class SymbolTable {
public:
    SymbolTable() = default;
    SymbolTable(const SymbolTable&) = delete;
    SymbolTable& operator=(const SymbolTable&) = delete;

    SymbolId intern(std::string_view name);
    [[nodiscard]] SymbolId find(std::string_view name) const;
    [[nodiscard]] std::string_view resolve(SymbolId id) const noexcept;

private:
    struct Hash {
        using is_transparent = void;
        std::size_t operator()(std::string_view name) const noexcept {
            return std::hash<std::string_view>{}(name);
        }
    };
    std::unordered_map<std::string, SymbolId, Hash, std::equal_to<>> ids_;
    std::vector<std::string_view> names_;
};

}
