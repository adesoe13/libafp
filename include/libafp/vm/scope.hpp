#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "libafp/vm/value.hpp"

namespace afp::vm {

enum class ScopeKind : std::uint8_t {
    Global = 0,
    Target,
    Local,
    With,
};

struct Scope {
    ScopeKind kind = ScopeKind::Local;
    std::map<std::string, Value, std::less<>> variables;
    ClipHandle target_clip;
    ObjectRef with_object;
};

class ScopeChain {
public:
    void push(Scope s) { scopes_.push_back(std::move(s)); }
    void pop() {
        if (!scopes_.empty()) scopes_.pop_back();
    }

    [[nodiscard]] const std::vector<Scope>& scopes() const noexcept { return scopes_; }
    [[nodiscard]] std::vector<Scope>& scopes() noexcept { return scopes_; }
    [[nodiscard]] bool empty() const noexcept { return scopes_.empty(); }

private:
    std::vector<Scope> scopes_;
};

}
