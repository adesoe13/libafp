#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "libafp/core/dialect.hpp"
#include "libafp/format/bytecode.hpp"
#include "libafp/host/host_interface.hpp"
#include "libafp/vm/object.hpp"
#include "libafp/vm/scope.hpp"
#include "libafp/vm/stage_bridge.hpp"
#include "libafp/vm/value.hpp"

namespace afp::vm {

struct VmDiagnostic {
    enum class Kind : std::uint8_t {
        UnknownOpcode = 0,
        UnimplementedOpcode,
        StackUnderflow,
        UnknownBuiltin,
        TypeError,
        ResolveFailed,
        Guard,
    };
    Kind kind = Kind::UnknownOpcode;
    std::uint8_t opcode = 0;
    std::size_t offset = 0;
    std::string message;

    ClipHandle target{};
    std::uint64_t tick = 0;
    std::int32_t frame = -1;
    std::uint16_t builtin_id = 0;
    std::string function;
};

struct VmSharedState {
    static constexpr std::size_t kDefaultInstructionBudget = 200000u;
    static constexpr std::size_t kDefaultMaxStringBytes = 1u << 20u;
    static constexpr std::size_t kDefaultMaxArrayLength = 65536u;
    static constexpr std::size_t kMaxDiagnostics = 4096u;

    Dialect dialect;
    host::HostInterface* host = nullptr;
    StageBridge* bridge = nullptr;
    ObjectStore objects;
    Scope global_scope;
    ObjectRef global_object;
    std::vector<VmDiagnostic> diagnostics;
    std::uint64_t diagnostics_dropped = 0;
    std::uint64_t tick = 0;
    std::size_t instructions_remaining = kDefaultInstructionBudget;
    std::size_t max_string_bytes = kDefaultMaxStringBytes;
    std::size_t max_array_length = kDefaultMaxArrayLength;
    bool budget_active = false;

    void reset_execution_budget() noexcept {
        instructions_remaining = kDefaultInstructionBudget;
    }

    void clear_diagnostics() noexcept {
        diagnostics.clear();
        diagnostics_dropped = 0;
    }

    void record_diagnostic(VmDiagnostic diagnostic) {
        diagnostic.tick = tick;
        if (diagnostics.size() < kMaxDiagnostics) diagnostics.push_back(std::move(diagnostic));
        else ++diagnostics_dropped;
    }

    VmSharedState() {
        global_scope.kind = ScopeKind::Global;
        global_object = objects.create(Object{});
    }
};

class Interpreter {
public:

    explicit Interpreter(VmSharedState& shared, std::shared_ptr<const void> program_owner = {});

    Value execute(const format::BytecodeProgram& program, ClipHandle target, int call_depth = 0);

    [[nodiscard]] std::size_t stack_depth() const noexcept { return stack_.size(); }
    [[nodiscard]] const std::array<Value, 256>& registers() const noexcept { return registers_; }

private:
    Value run(const format::BytecodeProgram& program, int call_depth);

    void diagnose(VmDiagnostic::Kind kind, std::uint8_t opcode, std::size_t offset, std::string message,
                  std::string_view function = {});
    void push(Value v);
    Value pop();
    Value peek() const;

    Value resolve_variable(std::string_view name);
    void set_variable(std::string_view name, const Value& v);
    ClipHandle resolve_target_path(std::string_view path) const;
    Value get_member(const Value& obj, std::string_view name);
    void set_member(const Value& obj, std::string_view name, const Value& v);
    Value get_property(const Value& obj, const Value& idx);
    void set_property(const Value& obj, const Value& idx, const Value& v);

    Value call_function(const Value& callee, std::vector<Value>& args, int call_depth);
    Value call_method(const Value& obj, const Value& name, std::vector<Value>& args, int call_depth);
    Value invoke_builtin(std::uint16_t id, ClipHandle target, std::vector<Value>& args);
    Value call_function_object(const Object& fn, ClipHandle this_clip, std::vector<Value>& args, int call_depth);

    Value push_item_to_value(const format::PushItem& item);
    static bool branch_to(const format::BytecodeProgram& program,
                          std::int64_t target_offset, std::size_t& pc);

    VmSharedState& s_;
    ClipHandle target_;
    std::vector<Value> stack_;
    std::vector<Value> args_;
    std::array<Value, 256> registers_{};
    ScopeChain scopes_;
    bool returned_ = false;
    std::uint16_t builtin_context_ = 0;
    std::shared_ptr<const void> program_owner_;

};

}
