#include "libafp/vm/interpreter.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <utility>

namespace afp::vm {

namespace {

constexpr int kMaxCallDepth = 32;

constexpr std::uint16_t kBuiltinStop = 0x440;
constexpr std::uint16_t kBuiltinPlay = 0x441;
constexpr std::uint16_t kBuiltinGotoAndPlay = 0x442;
constexpr std::uint16_t kBuiltinGotoAndStop = 0x443;
constexpr std::uint16_t kBuiltinGetInstanceAtDepth = 0x465;
constexpr std::uint16_t kBuiltinDeepPlay = 0x813;
constexpr std::uint16_t kBuiltinDeepStop = 0x814;
constexpr std::uint16_t kBuiltinDeepGotoAndPlay = 0x815;
constexpr std::uint16_t kBuiltinDeepGotoAndStop = 0x816;
constexpr std::uint16_t kBuiltinAepSetFrameControl = 0x832;
constexpr std::uint16_t kBuiltinAepSetRectMask = 0x833;
constexpr std::uint16_t kBuiltinAepSetSetFrame = 0x836;
constexpr std::uint16_t kBuiltinGotoAndPlayLabel = 0x837;
constexpr std::uint16_t kBuiltinGotoAndStopLabel = 0x838;
constexpr std::uint16_t kBuiltinDeepGotoAndPlayLabel = 0x839;
constexpr std::uint16_t kBuiltinDeepGotoAndStopLabel = 0x83A;
constexpr std::uint16_t kBuiltinGotoPlay = 0x83B;
constexpr std::uint16_t kBuiltinGotoStop = 0x83C;
constexpr std::uint16_t kBuiltinSetText = 0x83D;
constexpr std::uint16_t kBuiltinGetTextData = 0x83E;
constexpr std::uint16_t kTimelineHideSymbol = 0x4C4;

struct BuiltinNameEntry {
    std::string_view name;
    std::uint16_t id;
};

constexpr BuiltinNameEntry kBuiltinNames[] = {
    {"stop", kBuiltinStop},
    {"play", kBuiltinPlay},
    {"gotoAndPlay", kBuiltinGotoAndPlay},
    {"gotoAndStop", kBuiltinGotoAndStop},
    {"getInstanceAtDepth", kBuiltinGetInstanceAtDepth},
    {"deepPlay", kBuiltinDeepPlay},
    {"deepStop", kBuiltinDeepStop},
    {"deepGotoAndPlay", kBuiltinDeepGotoAndPlay},
    {"deepGotoAndStop", kBuiltinDeepGotoAndStop},
    {"gotoAndPlayLabel", kBuiltinGotoAndPlayLabel},
    {"gotoAndStopLabel", kBuiltinGotoAndStopLabel},
    {"deepGotoAndPlayLabel", kBuiltinDeepGotoAndPlayLabel},
    {"deepGotoAndStopLabel", kBuiltinDeepGotoAndStopLabel},
    {"goto_play", kBuiltinGotoPlay},
    {"goto_stop", kBuiltinGotoStop},
    {"aep_set_frame_control", kBuiltinAepSetFrameControl},
    {"aep_set_set_frame", kBuiltinAepSetSetFrame},
    {"aep_set_rect_mask", kBuiltinAepSetRectMask},
    {"set_text", kBuiltinSetText},
    {"get_text_data", kBuiltinGetTextData},
};

std::optional<std::uint16_t> builtin_id_from_name(std::string_view name) {
    for (const auto& entry : kBuiltinNames) {
        if (entry.name == name) return entry.id;
    }
    return std::nullopt;
}

std::string_view builtin_name(std::uint16_t id) noexcept {
    if (id == 0u) return {};
    for (const auto& entry : kBuiltinNames) {
        if (entry.id == id) return entry.name;
    }
    return {};
}

std::string hex_byte(std::uint8_t v) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%02x", static_cast<unsigned>(v));
    return std::string(buf);
}

std::string hex_u16(std::uint16_t v) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%04x", static_cast<unsigned>(v));
    return std::string(buf);
}

bool value_less(const Value& a, const Value& b) {
    if (a.is_string() && b.is_string()) return a.as_string() < b.as_string();
    const double x = a.to_number();
    const double y = b.to_number();
    return !std::isnan(x) && !std::isnan(y) && x < y;
}

bool value_greater(const Value& a, const Value& b) {
    if (a.is_string() && b.is_string()) return a.as_string() > b.as_string();
    const double x = a.to_number();
    const double y = b.to_number();
    return !std::isnan(x) && !std::isnan(y) && x > y;
}

bool is_path_string(std::string_view s) {
    return s.find('/') != std::string_view::npos || s.find('.') != std::string_view::npos;
}

}

Interpreter::Interpreter(VmSharedState& shared, std::shared_ptr<const void> program_owner)
    : s_(shared), program_owner_(std::move(program_owner)) {}

void Interpreter::diagnose(
    VmDiagnostic::Kind kind, std::uint8_t opcode, std::size_t offset, std::string message,
    std::string_view function) {
    VmDiagnostic diagnostic;
    diagnostic.kind = kind;
    diagnostic.opcode = opcode;
    diagnostic.offset = offset;
    diagnostic.message = message;
    diagnostic.target = target_;
    diagnostic.builtin_id = builtin_context_;

    const std::string_view name = builtin_context_ != 0u ? builtin_name(builtin_context_) : function;
    if (!name.empty()) diagnostic.function = std::string(name);
    if (s_.bridge != nullptr) {
        const Value frame = s_.bridge->get_clip_property(target_, "_currentframe");
        if (frame.is_int()) diagnostic.frame = static_cast<std::int32_t>(frame.as_int());
    }

    s_.record_diagnostic(std::move(diagnostic));
    if (s_.host != nullptr) {
        s_.host->on_log(1, message);
    }
}

void Interpreter::push(Value v) {
    stack_.push_back(std::move(v));
}

Value Interpreter::pop() {
    if (stack_.empty()) {
        diagnose(VmDiagnostic::Kind::StackUnderflow, 0, 0, "VM operand stack underflow");
        return Value{};
    }
    Value v = std::move(stack_.back());
    stack_.pop_back();
    return v;
}

Value Interpreter::peek() const {
    if (stack_.empty()) return Value{};
    return stack_.back();
}

Value Interpreter::execute(const format::BytecodeProgram& program, ClipHandle target, int call_depth) {
    target_ = target;
    stack_.clear();
    registers_.fill(Value{});
    scopes_.scopes().clear();
    returned_ = false;
    builtin_context_ = 0;
    Scope target_scope;
    target_scope.kind = ScopeKind::Target;
    target_scope.target_clip = target;
    scopes_.push(std::move(target_scope));
    if (!program.is_ap2_bytecode) {

        return Value{};
    }
    const bool own_budget = !s_.budget_active;
    if (own_budget) {
        s_.reset_execution_budget();
        s_.budget_active = true;
    }
    struct BudgetGuard {
        VmSharedState& state;
        bool active;
        ~BudgetGuard() {
            if (active) state.budget_active = false;
        }
    } guard{s_, own_budget};
    return run(program, call_depth);
}

Value Interpreter::run(const format::BytecodeProgram& program, int call_depth) {
    if (s_.dialect.vm_tier == VmTier::Abc) {
        diagnose(VmDiagnostic::Kind::UnimplementedOpcode, 0, 0,
                 "ABC VM tier is not implemented");
        return Value{};
    }

    const bool strict = s_.dialect.vm_tier == VmTier::Ap2Strict;
    Value result;
    std::size_t pc = 0;

    while (pc < program.instructions.size()) {
        if (s_.instructions_remaining == 0u) {
            diagnose(VmDiagnostic::Kind::Guard, 0, 0, "VM instruction budget exhausted");
            break;
        }
        --s_.instructions_remaining;
        const format::BytecodeInstruction& inst = program.instructions[pc];
        std::size_t next_pc = pc + 1;

        if (strict && !inst.is_modern_core) {
            diagnose(
                VmDiagnostic::Kind::UnknownOpcode, inst.opcode, inst.offset,
                "unknown action(0x" + hex_byte(inst.opcode) + ":" + std::string(inst.mnemonic) + ")");
            pc = next_pc;
            continue;
        }

        switch (inst.opcode) {
            case 0x00u:
                return result;

            case 0x01u:
                if (s_.bridge) s_.bridge->clip_next_frame(target_);
                break;
            case 0x02u:
                if (s_.bridge) s_.bridge->clip_prev_frame(target_);
                break;
            case 0x03u:
                if (s_.bridge) s_.bridge->clip_play(target_);
                break;
            case 0x04u:
                if (s_.bridge) s_.bridge->clip_stop(target_);
                break;
            case 0x05u:
                if (s_.host) s_.host->on_event("stop_sound", "");
                break;

            case 0x07u: {
                const Value b = pop();
                const Value a = pop();
                push(Value{a.to_number() - b.to_number()});
                break;
            }
            case 0x08u: {
                const Value b = pop();
                const Value a = pop();
                push(Value{a.to_number() * b.to_number()});
                break;
            }
            case 0x09u: {
                const Value b = pop();
                const Value a = pop();
                push(Value{a.to_number() / b.to_number()});
                break;
            }
            case 0x0Cu:
                push(Value{!pop().to_bool()});
                break;

            case 0x0Du: {
                if (stack_.empty()) {
                    const bool next_is_end =
                        next_pc < program.instructions.size() &&
                        program.instructions[next_pc].opcode == 0x00u;
                    if (!next_is_end) {
                        diagnose(
                            VmDiagnostic::Kind::StackUnderflow, inst.opcode, inst.offset,
                            "POP on empty stack");
                    }
                } else {
                    stack_.pop_back();
                }
                break;
            }

            case 0x0Eu: {
                const Value name = pop();
                push(name.is_string() ? resolve_variable(name.as_string()) : resolve_variable(name.to_string()));
                break;
            }
            case 0x0Fu: {
                const Value v = pop();
                const Value name = pop();
                if (name.is_string()) set_variable(name.as_string(), v);
                else set_variable(name.to_string(), v);
                break;
            }
            case 0x10u: {
                const Value idx = pop();
                const Value obj = pop();
                push(get_property(obj, idx));
                break;
            }
            case 0x11u: {
                const Value v = pop();
                const Value idx = pop();
                const Value obj = pop();
                set_property(obj, idx, v);
                break;
            }
            case 0x14u: {
                const Value v = pop();
                if (s_.host) {
                    s_.host->on_event("trace", v.to_string());
                    s_.host->on_log(0, v.to_string());
                }
                break;
            }
            case 0x1Eu: {
                const Value name = pop();
                const Value n = pop();
                const int argc = std::clamp(Value::to_int32(n.to_number()), 0, 1024);
                args_.resize(static_cast<std::size_t>(argc));
                for (auto& arg : args_) arg = pop();
                push(call_function(name, args_, call_depth));
                args_.clear();
                break;
            }
            case 0x1Fu:
                result = pop();
                returned_ = true;
                return result;

            case 0x20u: {
                const Value b = pop();
                const Value a = pop();
                const double y = b.to_number();
                push(Value{y == 0.0 ? std::numeric_limits<double>::quiet_NaN()
                                    : std::fmod(a.to_number(), y)});
                break;
            }
            case 0x21u: {
                const Value name = pop();
                const Value n = pop();
                const int argc = std::clamp(Value::to_int32(n.to_number()), 0, 1024);
                Object obj;
                obj.is_array = name.is_string() && name.as_string() == "Array";
                if (obj.is_array) obj.elements.resize(static_cast<std::size_t>(argc));
                for (int i = 0; i < argc; ++i) {
                    auto arg = pop();
                    if (obj.is_array) obj.elements[static_cast<std::size_t>(i)] = std::move(arg);
                }
                push(Value{s_.objects.create(std::move(obj))});
                break;
            }
            case 0x23u: {
                const Value n = pop();
                const int count = std::clamp(Value::to_int32(n.to_number()), 0, 4096);
                Object arr;
                arr.is_array = true;
                arr.elements.resize(static_cast<std::size_t>(count));
                for (int i = 0; i < count; ++i) {
                    arr.elements[static_cast<std::size_t>(i)] = pop();
                }
                push(Value{s_.objects.create(std::move(arr))});
                break;
            }
            case 0x24u: {
                const Value n = pop();
                const int count = std::clamp(Value::to_int32(n.to_number()), 0, 4096);
                Object obj;
                for (int i = 0; i < count; ++i) {
                    const Value key = pop();
                    const Value val = pop();
                    obj.members[key.to_string()] = val;
                }
                push(Value{s_.objects.create(std::move(obj))});
                break;
            }
            case 0x25u: {
                const Value v = pop();
                if (v.is_object()) {
                    const Object* o = s_.objects.get(v.as_object());
                    if (o != nullptr && o->is_function) {
                        push(Value{std::string("function")});
                        break;
                    }
                }
                push(Value{std::string(v.type_name())});
                break;
            }
            case 0x27u: {
                const Value b = pop();
                const Value a = pop();
                if (a.is_string() || b.is_string()) {
                    const std::string sa = a.to_string();
                    const std::string sb = b.to_string();
                    if (sa.size() > s_.max_string_bytes || sb.size() > s_.max_string_bytes - sa.size()) {
                        diagnose(VmDiagnostic::Kind::Guard, inst.opcode, inst.offset,
                                 "VM string concatenation budget exhausted");
                        return result;
                    }
                    push(Value{sa + sb});
                } else {
                    push(Value{a.to_number() + b.to_number()});
                }
                break;
            }
            case 0x28u: {
                const Value b = pop();
                const Value a = pop();
                push(Value{value_less(a, b)});
                break;
            }
            case 0x29u: {
                const Value b = pop();
                const Value a = pop();
                push(Value{a.loose_equals(b)});
                break;
            }
            case 0x2Au:
                push(Value{pop().to_number()});
                break;
            case 0x2Bu:
                push(Value{pop().to_string()});
                break;
            case 0x2Cu:
                if (stack_.empty()) {
                    diagnose(VmDiagnostic::Kind::StackUnderflow, inst.opcode, inst.offset,
                             "PUSH_DUPLICATE on empty stack");
                }
                push(peek());
                break;
            case 0x2Du:
                if (stack_.size() >= 2u) {
                    std::swap(stack_[stack_.size() - 1u], stack_[stack_.size() - 2u]);
                } else {
                    diagnose(VmDiagnostic::Kind::StackUnderflow, inst.opcode, inst.offset,
                             "STACK_SWAP needs two values");
                }
                break;
            case 0x2Eu: {
                const Value name = pop();
                const Value obj = pop();
                push(get_member(obj, name.to_string()));
                break;
            }
            case 0x2Fu: {
                const Value v = pop();
                const Value name = pop();
                const Value obj = pop();
                set_member(obj, name.to_string(), v);
                break;
            }
            case 0x30u:
                push(Value{pop().to_number() + 1.0});
                break;
            case 0x31u:
                push(Value{pop().to_number() - 1.0});
                break;
            case 0x32u: {
                const Value name = pop();
                const Value obj = pop();
                const Value n = pop();
                const int argc = std::clamp(Value::to_int32(n.to_number()), 0, 1024);
                args_.resize(static_cast<std::size_t>(argc));
                for (auto& arg : args_) arg = pop();
                push(call_method(obj, name, args_, call_depth));
                args_.clear();
                break;
            }
            case 0x36u: {
                const Value b = pop();
                const Value a = pop();
                push(Value{Value::to_int32(a.to_number()) & Value::to_int32(b.to_number())});
                break;
            }
            case 0x37u: {
                const Value b = pop();
                const Value a = pop();
                push(Value{Value::to_int32(a.to_number()) | Value::to_int32(b.to_number())});
                break;
            }
            case 0x38u: {
                const Value b = pop();
                const Value a = pop();
                push(Value{Value::to_int32(a.to_number()) ^ Value::to_int32(b.to_number())});
                break;
            }
            case 0x39u: {
                const Value b = pop();
                const Value a = pop();
                const std::int32_t amt = Value::to_int32(b.to_number()) & 31;
                push(Value{static_cast<std::int32_t>(
                    static_cast<std::uint32_t>(Value::to_int32(a.to_number())) << amt)});
                break;
            }
            case 0x3Au: {
                const Value b = pop();
                const Value a = pop();
                const std::int32_t amt = Value::to_int32(b.to_number()) & 31;
                push(Value{Value::to_int32(a.to_number()) >> amt});
                break;
            }
            case 0x3Bu: {

                const Value b = pop();
                const Value a = pop();
                const std::int32_t amt = Value::to_int32(b.to_number()) & 31;
                push(Value{Value::to_int32(a.to_number()) >> amt});
                break;
            }
            case 0x3Cu: {
                const Value b = pop();
                const Value a = pop();
                push(Value{a.strict_equals(b)});
                break;
            }
            case 0x3Du: {
                const Value b = pop();
                const Value a = pop();
                push(Value{value_greater(a, b)});
                break;
            }
            case 0x3Fu: {
                const Value v = peek();
                for (std::uint8_t r : inst.registers) {
                    registers_[r] = v;
                }
                break;
            }
            case 0x40u: {
                Object fn;
                fn.is_function = true;
                fn.function_body = inst.fn_body;
                fn.function_name = inst.fn_name;
                fn.function_flags = inst.fn_flags;
                const ObjectRef ref = s_.objects.create(std::move(fn));
                if (ref.id == 0u) {
                    diagnose(VmDiagnostic::Kind::Guard, inst.opcode, inst.offset,
                             "VM object arena budget exhausted");
                    return result;
                }
                Value fv{ref};
                if (!inst.fn_name.empty()) {
                    set_variable(inst.fn_name, fv);
                } else {
                    push(std::move(fv));
                }
                break;
            }
            case 0x42u: {
                const Value obj = pop();
                if (inst.with_program) {
                    Scope with_scope;
                    with_scope.kind = ScopeKind::With;
                    if (obj.is_clip()) {
                        with_scope.target_clip = obj.as_clip();
                    } else if (obj.is_object()) {
                        with_scope.with_object = obj.as_object();
                    }
                    scopes_.push(std::move(with_scope));
                    Value r = run(*inst.with_program, call_depth);
                    scopes_.pop();
                    if (returned_) return r;
                } else {
                    diagnose(VmDiagnostic::Kind::UnimplementedOpcode, inst.opcode, inst.offset,
                             "WITH body not decoded");
                }
                break;
            }
            case 0x43u:
                for (const auto& item : inst.push_items) {
                    push(push_item_to_value(item));
                }
                break;
            case 0x44u: {
                std::size_t target_pc = 0;
                if (branch_to(program, inst.branch_target, target_pc)) next_pc = target_pc;
                else return result;
                break;
            }
            case 0x45u: {
                const Value url_target = pop();
                const Value url = pop();
                if (s_.host) s_.host->on_event("get_url", url.to_string());
                (void)url_target;
                break;
            }
            case 0x46u: {
                const Value cond = pop();
                if (cond.to_bool()) {
                    std::size_t target_pc = 0;
                    if (branch_to(program, inst.branch_target, target_pc)) next_pc = target_pc;
                    else return result;
                }
                break;
            }
            case 0x47u: {
                int frame = 0;
                if (inst.goto_frame.has_value()) {
                    frame = static_cast<int>(*inst.goto_frame);
                } else {
                    frame = Value::to_int32(pop().to_number());
                }
                const bool play = (inst.goto_flags & 0x01u) != 0u;
                if (s_.bridge) {
                    s_.bridge->clip_goto_frame(target_, frame, play);
                } else {
                    diagnose(VmDiagnostic::Kind::ResolveFailed, inst.opcode, inst.offset,
                             "GOTO_FRAME2 without timeline bridge");
                }
                break;
            }
            case 0x49u: {
                bool take = false;
                switch (inst.cmp_subtype) {
                    case 0u: {
                        const Value b = pop();
                        const Value a = pop();
                        take = a.loose_equals(b);
                        break;
                    }
                    case 1u: {
                        const Value b = pop();
                        const Value a = pop();
                        take = !a.loose_equals(b);
                        break;
                    }
                    case 2u: {
                        const Value b = pop();
                        const Value a = pop();
                        take = value_less(a, b);
                        break;
                    }
                    case 3u: {
                        const Value b = pop();
                        const Value a = pop();
                        take = value_greater(a, b);
                        break;
                    }
                    case 4u: {
                        const Value b = pop();
                        const Value a = pop();
                        take = value_less(a, b) || a.loose_equals(b);
                        break;
                    }
                    case 5u: {
                        const Value b = pop();
                        const Value a = pop();
                        take = value_greater(a, b) || a.loose_equals(b);
                        break;
                    }
                    case 6u:
                        take = !pop().to_bool();
                        break;
                    case 7u: {
                        const Value b = pop();
                        const Value a = pop();
                        take = (Value::to_int32(a.to_number()) & Value::to_int32(b.to_number())) != 0;
                        break;
                    }
                    case 8u: {
                        const Value b = pop();
                        const Value a = pop();
                        take = (Value::to_int32(a.to_number()) & Value::to_int32(b.to_number())) == 0;
                        break;
                    }
                    case 9u: {
                        const Value b = pop();
                        const Value a = pop();
                        take = a.strict_equals(b);
                        break;
                    }
                    case 10u: {
                        const Value b = pop();
                        const Value a = pop();
                        take = !a.strict_equals(b);
                        break;
                    }
                    case 11u:
                        take = pop().is_undefined();
                        break;
                    case 12u:
                        take = !pop().is_undefined();
                        break;
                    default:
                        diagnose(VmDiagnostic::Kind::TypeError, inst.opcode, inst.offset,
                                 "IF2 unknown subtype " + std::to_string(inst.cmp_subtype));
                        break;
                }
                if (take) {
                    std::size_t target_pc = 0;
                    if (branch_to(program, inst.branch_target, target_pc)) next_pc = target_pc;
                    else return result;
                }
                break;
            }
            case 0x4Au:
                registers_[inst.target_register] = pop();
                break;
            case 0x4Bu:
                for (std::uint8_t r : inst.registers) {
                    registers_[r] = Value{};
                }
                break;
            case 0x4Cu: {
                Value& reg = registers_[inst.target_register];
                reg = Value{reg.to_number() + static_cast<double>(inst.signed_arg)};
                break;
            }
            case 0x4Du: {
                const Value name = pop();
                const std::string converted = name.is_string() ? std::string{} : name.to_string();
                const std::string_view n = name.is_string() ? name.as_string() : converted;
                const Value cur = resolve_variable(n);
                set_variable(n, Value{cur.to_number() + static_cast<double>(inst.signed_arg)});
                break;
            }

            case 0x12u: case 0x13u: case 0x15u: case 0x16u: case 0x17u:
            case 0x18u: case 0x19u: case 0x1Au: case 0x1Bu: case 0x1Cu:
            case 0x1Du: case 0x22u: case 0x26u: case 0x33u: case 0x34u:
            case 0x35u: case 0x3Eu: case 0x48u:
                diagnose(VmDiagnostic::Kind::UnimplementedOpcode, inst.opcode, inst.offset,
                         "unimplemented legacy opcode " + std::string(inst.mnemonic));
                return result;

            default:
                if (!inst.is_known) {
                    diagnose(VmDiagnostic::Kind::UnknownOpcode, inst.opcode, inst.offset,
                             "unknown action(0x" + hex_byte(inst.opcode) + ":" +
                                 std::string(inst.mnemonic) + ")");
                } else {
                    diagnose(VmDiagnostic::Kind::UnimplementedOpcode, inst.opcode, inst.offset,
                             "unimplemented opcode " + std::string(inst.mnemonic));
                }
                break;
        }

        pc = next_pc;
    }

    return result;
}

bool Interpreter::branch_to(const format::BytecodeProgram& program, std::int64_t target_offset, std::size_t& pc) {
    if (target_offset >= 0) {
        const auto it = std::find_if(program.instructions.begin(), program.instructions.end(),
            [target_offset](const auto& inst) { return inst.offset == static_cast<std::size_t>(target_offset); });
        if (it != program.instructions.end()) {
            pc = static_cast<std::size_t>(it - program.instructions.begin());
            return true;
        }
    }
    return false;
}

Value Interpreter::push_item_to_value(const format::PushItem& item) {
    using format::PushItemKind;
    switch (item.kind) {
        case PushItemKind::Int0:
            return Value{std::int32_t{0}};
        case PushItemKind::Int8:
        case PushItemKind::Int32:
            return Value{static_cast<std::int32_t>(item.int_value)};
        case PushItemKind::Int64:
            return Value{item.int_value};
        case PushItemKind::Float32:
            return Value{item.float_value};
        case PushItemKind::Null:
            return Value::null();
        case PushItemKind::Undefined:
            return Value{};
        case PushItemKind::BoolTrue:
            return Value{true};
        case PushItemKind::BoolFalse:
            return Value{false};
        case PushItemKind::NaN:
            return Value::nan();
        case PushItemKind::PosInf:
            return Value{std::numeric_limits<double>::infinity()};
        case PushItemKind::NegInf:
            return Value{-std::numeric_limits<double>::infinity()};
        case PushItemKind::Register:
            return registers_[item.reg_index];
        case PushItemKind::StringIndex:
            return program_owner_ ? Value::shared_string(Value::StringPtr(program_owner_, &item.resolved_string))
                                  : Value{item.resolved_string};
        case PushItemKind::This:
        case PushItemKind::Clip:
            return Value{target_};
        case PushItemKind::Root:
            return s_.bridge ? Value{s_.bridge->root_clip()} : Value{};
        case PushItemKind::Parent:
            return s_.bridge ? Value{s_.bridge->clip_parent(target_)} : Value{};
        case PushItemKind::Global:
            return Value{s_.global_object};
        case PushItemKind::BuiltinSymbol:

            if ((item.raw_type == 0x11u || item.raw_type == 0x12u) &&
                item.alias_pool_index.has_value() && !item.resolved_string.empty()) {
                return program_owner_ ? Value::shared_string(Value::StringPtr(program_owner_, &item.resolved_string))
                                      : Value{item.resolved_string};
            }
            return Value::builtin(item.builtin_symbol_id);
    }
    return Value{};
}

ClipHandle Interpreter::resolve_target_path(std::string_view path) const {
    if (s_.bridge == nullptr) return ClipHandle{};
    ClipHandle cur = target_;
    if (path.starts_with("aep:")) {
        path.remove_prefix(4u);
        cur = s_.bridge->root_clip();
    } else if (!path.empty() && path.front() == '/') {
        cur = s_.bridge->root_clip();
    }
    std::size_t i = 0;
    while (i < path.size()) {

        if (path.compare(i, 2u, "..") == 0 &&
            (i + 2u >= path.size() || path[i + 2u] == '/' || path[i + 2u] == '.')) {
            cur = s_.bridge->clip_parent(cur);
            if (!cur.valid()) return ClipHandle{};
            i += 2u;
            continue;
        }
        if (path[i] == '/' || path[i] == '.') {
            ++i;
            continue;
        }
        const std::size_t sep = path.find_first_of("/.", i);
        const std::string_view seg = path.substr(i, sep == std::string_view::npos ? std::string_view::npos : sep - i);
        i = sep == std::string_view::npos ? path.size() : sep;
        if (seg == "_root") {
            cur = s_.bridge->root_clip();
        } else if (seg == "_parent") {
            cur = s_.bridge->clip_parent(cur);
        } else if (seg != "this") {
            cur = s_.bridge->resolve_child(cur, seg);
        }
        if (!cur.valid()) return ClipHandle{};
    }
    return cur;
}

Value Interpreter::resolve_variable(std::string_view name) {
    if (name == "this") return Value{target_};
    if (name == "_global") return Value{s_.global_object};
    if (s_.bridge != nullptr) {
        if (name == "_root") return Value{s_.bridge->root_clip()};
        if (name == "_parent") return Value{s_.bridge->clip_parent(target_)};
    }
    if (is_path_string(name)) {
        const ClipHandle h = resolve_target_path(name);
        return h.valid() ? Value{h} : Value{};
    }

    const auto& scopes = scopes_.scopes();
    for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) {
        const Scope& sc = *it;
        if (sc.kind == ScopeKind::With) {
            if (sc.with_object.id != 0u) {
                if (const Object* o = s_.objects.get(sc.with_object)) {
                    const auto f = o->members.find(name);
                    if (f != o->members.end()) return f->second;
                }
            }
            if (sc.target_clip.valid() && s_.bridge != nullptr) {
                if (const Value* v = s_.bridge->find_clip_variable(sc.target_clip, name)) return *v;
            }
        } else if (sc.kind == ScopeKind::Target) {
            if (s_.bridge != nullptr) {
                if (const Value* v = s_.bridge->find_clip_variable(sc.target_clip, name)) return *v;

                const ClipHandle child = s_.bridge->resolve_child(sc.target_clip, name);
                if (child.valid()) return Value{child};
                Value prop = s_.bridge->get_clip_property(sc.target_clip, name);
                if (!prop.is_undefined()) return prop;
            }
        } else {
            const auto f = sc.variables.find(name);
            if (f != sc.variables.end()) return f->second;
        }
    }
    const auto gf = s_.global_scope.variables.find(name);
    if (gf != s_.global_scope.variables.end()) return gf->second;
    if (const auto id = builtin_id_from_name(name)) return Value::builtin(*id);
    return Value{};
}

void Interpreter::set_variable(std::string_view name, const Value& v) {
    if (is_path_string(name)) {
        const std::size_t sep = name.find_last_of("/.");
        const std::string_view base = name.substr(0, sep);
        const std::string_view leaf = name.substr(sep + 1u);
        ClipHandle h = base.empty() ? target_ : resolve_target_path(base);
        if (h.valid() && s_.bridge != nullptr && !leaf.empty()) {
            s_.bridge->set_clip_variable(h, leaf, v);
        }
        return;
    }

    auto& scopes = scopes_.scopes();
    for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) {
        Scope& sc = *it;
        if (sc.kind == ScopeKind::With) {
            if (sc.with_object.id != 0u) {
                if (Object* o = s_.objects.get(sc.with_object)) {
                    const auto f = o->members.find(name);
                    if (f != o->members.end()) {
                        f->second = v;
                        return;
                    }
                }
            }
            if (sc.target_clip.valid() && s_.bridge != nullptr &&
                s_.bridge->find_clip_variable(sc.target_clip, name) != nullptr) {
                s_.bridge->set_clip_variable(sc.target_clip, name, v);
                return;
            }
        } else if (sc.kind == ScopeKind::Target) {
            if (s_.bridge != nullptr &&
                s_.bridge->find_clip_variable(sc.target_clip, name) != nullptr) {
                s_.bridge->set_clip_variable(sc.target_clip, name, v);
                return;
            }
        } else {
            const auto f = sc.variables.find(name);
            if (f != sc.variables.end()) {
                f->second = v;
                return;
            }
        }
    }
    const auto gf = s_.global_scope.variables.find(name);
    if (gf != s_.global_scope.variables.end()) {
        gf->second = v;
        return;
    }

    for (Scope& sc : scopes) {
        if (sc.kind == ScopeKind::Target && s_.bridge != nullptr) {
            s_.bridge->set_clip_variable(sc.target_clip, name, v);
            return;
        }
    }
    s_.global_scope.variables[std::string(name)] = v;
}

Value Interpreter::get_member(const Value& obj, std::string_view name) {
    if (obj.is_clip() && s_.bridge != nullptr) {
        return s_.bridge->get_clip_property(obj.as_clip(), name);
    }
    if (obj.is_object()) {
        if (obj.as_object() == s_.global_object) {
            const auto f = s_.global_scope.variables.find(name);
            return f != s_.global_scope.variables.end() ? f->second : Value{};
        }
        const Object* o = s_.objects.get(obj.as_object());
        if (o == nullptr) return Value{};
        if (o->is_array) {
            if (name == "length") return Value{static_cast<std::int64_t>(o->elements.size())};
            const double idx = Value::parse_number(name);
            if (std::isfinite(idx) && idx >= 0.0 && idx == std::trunc(idx) &&
                idx < static_cast<double>(o->elements.size())) {
                return o->elements[static_cast<std::size_t>(idx)];
            }
        }
        const auto f = o->members.find(name);
        return f != o->members.end() ? f->second : Value{};
    }
    if (obj.is_string() && name == "length") {
        return Value{static_cast<std::int64_t>(obj.as_string().size())};
    }
    return Value{};
}

void Interpreter::set_member(const Value& obj, std::string_view name, const Value& v) {
    if (obj.is_clip() && s_.bridge != nullptr) {
        if (!s_.bridge->set_clip_property(obj.as_clip(), name, v)) {
            s_.bridge->set_clip_variable(obj.as_clip(), name, v);
        }
        return;
    }
    if (obj.is_object()) {
        if (obj.as_object() == s_.global_object) {
            s_.global_scope.variables[std::string(name)] = v;
            return;
        }
        Object* o = s_.objects.get(obj.as_object());
        if (o == nullptr) return;
        if (o->is_array) {
            const double idx = Value::parse_number(name);
            if (std::isfinite(idx) && idx >= 0.0 && idx == std::trunc(idx)) {
                if (idx >= static_cast<double>(s_.max_array_length)) {
                    diagnose(VmDiagnostic::Kind::Guard, 0x2Fu, 0,
                             "VM array index exceeds safety budget");
                    return;
                }
                const auto i = static_cast<std::size_t>(idx);
                if (i >= o->elements.size()) o->elements.resize(i + 1u);
                o->elements[i] = v;
                return;
            }
        }
        o->members[std::string(name)] = v;
        return;
    }
    diagnose(VmDiagnostic::Kind::TypeError, 0x2Fu, 0,
             "SET_MEMBER on non-object value");
}

Value Interpreter::get_property(const Value& obj, const Value& idx) {
    if (idx.is_string()) return get_member(obj, idx.as_string());
    std::uint16_t id = 0;
    if (idx.is_builtin()) {
        id = idx.as_builtin();
    } else if (idx.is_number()) {
        id = static_cast<std::uint16_t>(0x100 + Value::to_int32(idx.to_number()));
    } else {
        diagnose(VmDiagnostic::Kind::TypeError, 0x10u, 0, "GET_PROPERTY with non-index operand");
        return Value{};
    }
    if (obj.is_clip() && s_.bridge != nullptr) {
        return s_.bridge->get_clip_property_by_id(obj.as_clip(), id);
    }
    return Value{};
}

void Interpreter::set_property(const Value& obj, const Value& idx, const Value& v) {
    if (idx.is_string()) {
        set_member(obj, idx.as_string(), v);
        return;
    }
    std::uint16_t id = 0;
    if (idx.is_builtin()) {
        id = idx.as_builtin();
    } else if (idx.is_number()) {
        id = static_cast<std::uint16_t>(0x100 + Value::to_int32(idx.to_number()));
    } else {
        diagnose(VmDiagnostic::Kind::TypeError, 0x11u, 0, "SET_PROPERTY with non-index operand");
        return;
    }
    if (obj.is_clip() && s_.bridge != nullptr) {
        if (!s_.bridge->set_clip_property_by_id(obj.as_clip(), id, v)) {
            diagnose(VmDiagnostic::Kind::ResolveFailed, 0x11u, 0,
                     "SET_PROPERTY unknown property id 0x" + hex_u16(id));
        }
    }
}

Value Interpreter::call_function(const Value& callee, std::vector<Value>& args, int call_depth) {
    if (callee.is_builtin()) {
        return invoke_builtin(callee.as_builtin(), target_, args);
    }
    if (callee.is_object()) {
        if (const Object* o = s_.objects.get(callee.as_object())) {
            if (o->is_function) return call_function_object(*o, target_, args, call_depth);
        }
    }
    if (callee.is_string()) {
        const Value resolved = resolve_variable(callee.as_string());
        if (resolved.is_builtin()) return invoke_builtin(resolved.as_builtin(), target_, args);
        if (resolved.is_object()) {
            if (const Object* o = s_.objects.get(resolved.as_object())) {
                if (o->is_function) return call_function_object(*o, target_, args, call_depth);
            }
        }
        if (const auto id = builtin_id_from_name(callee.as_string())) {
            return invoke_builtin(*id, target_, args);
        }
        diagnose(VmDiagnostic::Kind::ResolveFailed, 0x1Eu, 0,
                 "CALL_FUNCTION unresolved callee '" + callee.as_string() + "'", callee.as_string());
    }
    return Value{};
}

Value Interpreter::call_method(const Value& obj, const Value& name, std::vector<Value>& args, int call_depth) {
    const ClipHandle method_target = obj.is_clip() ? obj.as_clip() : target_;
    if (name.is_builtin()) {
        return invoke_builtin(name.as_builtin(), method_target, args);
    }
    if (name.is_string()) {
        if (obj.is_object()) {
            const Object* o = s_.objects.get(obj.as_object());
            if (o != nullptr) {
                const auto f = o->members.find(name.as_string());
                if (f != o->members.end() && f->second.is_object()) {
                    if (const Object* fn = s_.objects.get(f->second.as_object())) {
                        if (fn->is_function) {
                            return call_function_object(*fn, method_target, args, call_depth);
                        }
                    }
                }
            }
        }
        if (const auto id = builtin_id_from_name(name.as_string())) {
            return invoke_builtin(*id, method_target, args);
        }
        const Value member = get_member(obj, name.as_string());
        if (member.is_object()) {
            if (const Object* fn = s_.objects.get(member.as_object())) {
                if (fn->is_function) return call_function_object(*fn, method_target, args, call_depth);
            }
        }
        diagnose(VmDiagnostic::Kind::ResolveFailed, 0x32u, 0,
                 "CALL_METHOD unknown method '" + name.as_string() + "'", name.as_string());
    }
    return Value{};
}

Value Interpreter::call_function_object(
    const Object& fn, ClipHandle this_clip, std::vector<Value>& args, int call_depth) {
    if (call_depth >= kMaxCallDepth) {
        diagnose(VmDiagnostic::Kind::Guard, 0x1Eu, 0, "VM call depth budget exhausted");
        return Value{};
    }

    const std::shared_ptr<const format::BytecodeProgram> body = fn.function_body;
    const std::uint16_t fn_flags = fn.function_flags;
    if (!body) return Value{};

    Interpreter sub(s_, body);
    sub.target_ = this_clip;

    Object args_obj;
    args_obj.is_array = true;
    args_obj.elements = args;
    const ObjectRef args_ref = s_.objects.create(std::move(args_obj));
    if (args_ref.id == 0u) {
        diagnose(VmDiagnostic::Kind::Guard, 0x1Eu, 0, "VM object arena budget exhausted");
        return Value{};
    }
    const bool preload_all_default = (fn_flags == 0u);
    std::size_t reg = 1u;
    if (preload_all_default || (fn_flags & 0x0001u) != 0u) {
        sub.registers_[reg++] = Value{this_clip};
    }
    if (preload_all_default || (fn_flags & 0x0004u) != 0u) {
        sub.registers_[reg++] = Value{args_ref};
    }
    if (preload_all_default || (fn_flags & 0x0010u) != 0u) {
        sub.registers_[reg++] = Value{};
    }
    if (preload_all_default || (fn_flags & 0x0040u) != 0u) {
        sub.registers_[reg++] = s_.bridge ? Value{s_.bridge->root_clip()} : Value{};
    }
    if (preload_all_default || (fn_flags & 0x0080u) != 0u) {
        sub.registers_[reg++] = s_.bridge ? Value{s_.bridge->clip_parent(this_clip)} : Value{};
    }
    if (preload_all_default || (fn_flags & 0x0100u) != 0u) {
        sub.registers_[reg++] = Value{s_.global_object};
    }

    Scope target_scope;
    target_scope.kind = ScopeKind::Target;
    target_scope.target_clip = this_clip;
    sub.scopes_.push(std::move(target_scope));
    Scope local;
    local.kind = ScopeKind::Local;
    local.variables["this"] = Value{this_clip};
    local.variables["arguments"] = Value{args_ref};
    sub.scopes_.push(std::move(local));

    return sub.run(*body, call_depth + 1);
}

Value Interpreter::invoke_builtin(std::uint16_t id, ClipHandle target, std::vector<Value>& args) {

    struct BuiltinContext {
        std::uint16_t& slot;
        std::uint16_t previous;
        ~BuiltinContext() { slot = previous; }
    } context{builtin_context_, builtin_context_};
    builtin_context_ = id;
    StageBridge* b = s_.bridge;
    const auto arg = [&](std::size_t i) -> Value {
        return i < args.size() ? args[i] : Value{};
    };
    const auto num = [&](std::size_t i) -> double {
        return arg(i).to_number();
    };
    const auto frame_of = [&](std::size_t i) -> int {
        return Value::to_int32(num(i));
    };

    const auto receiver = [&](bool explicit_receiver) {
        if (!explicit_receiver) return target;
        if (args[0].is_clip()) return args[0].as_clip();
        diagnose(VmDiagnostic::Kind::ResolveFailed, 0x1Eu, 0, "builtin clip receiver did not resolve");
        return ClipHandle{};
    };
    const bool explicit_goto_clip = args.size() >= 2u;
    const std::size_t goto_value = explicit_goto_clip ? 1u : 0u;
    const auto goto_1based_or_label = [&](bool play, bool deep) {
        const auto goto_clip = receiver(explicit_goto_clip);
        if (!goto_clip.valid()) return;
        const Value a = arg(goto_value);
        if (a.is_string() || a.is_builtin()) {
            std::string_view label;
            if (a.is_string()) label = a.as_string();
            else if (a.as_builtin() == kTimelineHideSymbol) label = "hide";
            else label = builtin_name(a.as_builtin());
            if (label.empty()) return;
            if (deep) b->clip_deep_goto_label(goto_clip, label, play);
            else b->clip_goto_label(goto_clip, label, play);
        } else {

            const std::int64_t f64 = static_cast<std::int64_t>(Value::to_int32(a.to_number())) - 1;
            const int f = static_cast<int>(std::clamp<std::int64_t>(
                f64, 0, static_cast<std::int64_t>(std::numeric_limits<int>::max())));
            if (deep) b->clip_deep_goto_frame(goto_clip, f, play);
            else b->clip_goto_frame(goto_clip, f, play);
        }
    };

    switch (id) {
        case kBuiltinStop:
            if (b) {
                if (const auto clip = receiver(!args.empty()); clip.valid()) b->clip_stop(clip);
            }
            return Value{};
        case kBuiltinPlay:
            if (b) {
                if (const auto clip = receiver(!args.empty()); clip.valid()) b->clip_play(clip);
            }
            return Value{};
        case kBuiltinGotoAndPlay:
        case kBuiltinGotoAndStop:
            if (b) goto_1based_or_label(id == kBuiltinGotoAndPlay, false);
            return Value{};
        case kBuiltinGetInstanceAtDepth: {
            if (!b) return Value{};

            const ClipHandle h = b->get_instance_at_depth(target, frame_of(0));
            return h.valid() ? Value{h} : Value{};
        }
        case kBuiltinDeepPlay:
            if (b) {
                if (const auto clip = receiver(!args.empty()); clip.valid()) b->clip_deep_play(clip);
            }
            return Value{};
        case kBuiltinDeepStop:
            if (b) {
                if (const auto clip = receiver(!args.empty()); clip.valid()) b->clip_deep_stop(clip);
            }
            return Value{};
        case kBuiltinDeepGotoAndPlay:
        case kBuiltinDeepGotoAndStop:
            if (b) goto_1based_or_label(id == kBuiltinDeepGotoAndPlay, true);
            return Value{};
        case kBuiltinGotoAndPlayLabel:
        case kBuiltinGotoAndStopLabel:
            if (b) {
                if (const auto clip = receiver(explicit_goto_clip); clip.valid()) {
                    b->clip_goto_label(clip, arg(goto_value).to_string(), id == kBuiltinGotoAndPlayLabel);
                }
            }
            return Value{};
        case kBuiltinDeepGotoAndPlayLabel:
        case kBuiltinDeepGotoAndStopLabel:
            if (b) {
                if (const auto clip = receiver(explicit_goto_clip); clip.valid()) {
                    b->clip_deep_goto_label(clip, arg(goto_value).to_string(), id == kBuiltinDeepGotoAndPlayLabel);
                }
            }
            return Value{};
        case kBuiltinGotoPlay:
        case kBuiltinGotoStop:

            if (b) {
                if (const auto clip = receiver(explicit_goto_clip); clip.valid()) {
                    b->clip_goto_frame(clip, frame_of(goto_value), id == kBuiltinGotoPlay);
                }
            }
            return Value{};
        case kBuiltinAepSetFrameControl:
            if (args.size() != 3u) {
                diagnose(VmDiagnostic::Kind::TypeError, 0x1Eu, 0,
                         "aep_set_frame_control requires 3 arguments");
            } else if (b) {
                if (const auto clip = receiver(true); clip.valid()) b->clip_set_frame_control(clip, frame_of(1), frame_of(2));
            }
            return Value{};
        case kBuiltinAepSetSetFrame:
            if (args.size() != 2u) {
                diagnose(VmDiagnostic::Kind::TypeError, 0x1Eu, 0,
                         "aep_set_set_frame requires 2 arguments");
            } else if (b) {
                if (const auto clip = receiver(true); clip.valid()) b->clip_set_set_frame(clip, frame_of(1));
            }
            return Value{};
        case kBuiltinAepSetRectMask: {

            if (args.size() != 5u) {
                diagnose(VmDiagnostic::Kind::TypeError, 0x1Eu, 0,
                         "aep_set_rect_mask requires 5 arguments");
                return Value{};
            }
            if (!b) return Value{};
            const ClipHandle t = receiver(true);
            if (!t.valid()) return Value{};
            b->clip_set_rect_mask(
                t, static_cast<float>(num(1)), static_cast<float>(num(2)),
                static_cast<float>(num(3)), static_cast<float>(num(4)));
            return Value{};
        }
        case kBuiltinSetText: {
            if (!b) return Value{};
            const bool explicit_receiver = args.size() >= 2u;
            if (const auto clip = receiver(explicit_receiver); clip.valid()) {
                b->clip_set_text(clip, arg(explicit_receiver ? 1u : 0u).to_string());
            }
            return Value{};
        }
        case kBuiltinGetTextData: {
            if (!b) return Value{};
            const auto clip = receiver(!args.empty());
            return clip.valid() ? Value{b->clip_text(clip)} : Value{};
        }
        default:
            break;
    }

    if (s_.host != nullptr) {
        Value result;
        if (s_.host->call_builtin(id, target.id, args, result)) {
            return result;
        }
    }
    diagnose(VmDiagnostic::Kind::UnknownBuiltin, 0x1Eu, 0,
             "unknown builtin 0x" + hex_u16(id));
    return Value{};
}

}
