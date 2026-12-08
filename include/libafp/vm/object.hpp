#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "libafp/format/bytecode.hpp"
#include "libafp/vm/value.hpp"

namespace afp::vm {

struct Object {
    bool is_array = false;
    bool is_function = false;
    std::map<std::string, Value, std::less<>> members;
    std::vector<Value> elements;
    std::shared_ptr<const format::BytecodeProgram> function_body;
    std::string function_name;
    std::uint16_t function_flags = 0;
};

class ObjectStore {
public:
    static constexpr std::size_t kMaxObjects = 65536u;

    ObjectRef create(Object obj) {
        if (objects_.size() >= kMaxObjects) {
            return ObjectRef{0u};
        }
        objects_.push_back(std::move(obj));
        return ObjectRef{objects_.size()};
    }

    [[nodiscard]] Object* get(ObjectRef ref) noexcept {
        if (ref.id == 0u || ref.id > objects_.size()) return nullptr;
        return &objects_[static_cast<std::size_t>(ref.id - 1u)];
    }

    [[nodiscard]] const Object* get(ObjectRef ref) const noexcept {
        if (ref.id == 0u || ref.id > objects_.size()) return nullptr;
        return &objects_[static_cast<std::size_t>(ref.id - 1u)];
    }

    [[nodiscard]] std::size_t size() const noexcept { return objects_.size(); }

private:
    std::vector<Object> objects_;
};

}
