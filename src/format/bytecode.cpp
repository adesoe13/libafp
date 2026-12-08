#include "libafp/format/bytecode.hpp"

#include <array>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>

namespace afp::format {

namespace {

constexpr OpcodeInfo kOpcodeTable[] = {
    {0x00, "END",              true,  true},
    {0x01, "NEXT_FRAME",       false, true},
    {0x02, "PREVIOUS_FRAME",   false, true},
    {0x03, "PLAY",             false, true},
    {0x04, "STOP",             false, true},
    {0x05, "STOP_SOUND",       false, true},
    {0x07, "SUBTRACT",         false, true},
    {0x08, "MULTIPLY",         false, true},
    {0x09, "DIVIDE",           false, true},
    {0x0C, "NOT",              false, true},
    {0x0D, "POP",              true,  true},
    {0x0E, "GET_VARIABLE",     true,  true},
    {0x0F, "SET_VARIABLE",     false, true},
    {0x10, "GET_PROPERTY",     false, true},
    {0x11, "SET_PROPERTY",     false, true},
    {0x12, "CLONE_SPRITE",     false, true},
    {0x13, "REMOVE_SPRITE",    false, true},
    {0x14, "TRACE",            false, true},
    {0x15, "START_DRAG",       false, true},
    {0x16, "END_DRAG",         false, true},
    {0x17, "THROW",            false, true},
    {0x18, "CAST_OP",          false, true},
    {0x19, "IMPLEMENTS_OP",    false, true},
    {0x1A, "GET_TIME",         false, true},
    {0x1B, "DELETE",           false, true},
    {0x1C, "DELETE2",          false, true},
    {0x1D, "DEFINE_LOCAL",     false, true},
    {0x1E, "CALL_FUNCTION",    true,  true},
    {0x1F, "RETURN",           false, true},
    {0x20, "MODULO",           false, true},
    {0x21, "NEW_OBJECT",       false, true},
    {0x22, "DEFINE_LOCAL2",    false, true},
    {0x23, "INIT_ARRAY",       false, true},
    {0x24, "INIT_OBJECT",      false, true},
    {0x25, "TYPEOF",           false, true},
    {0x26, "TARGET_PATH",      false, true},
    {0x27, "ADD2",             false, true},
    {0x28, "LESS2",            false, true},
    {0x29, "EQUALS2",          false, true},
    {0x2A, "TO_NUMBER",        false, true},
    {0x2B, "TO_STRING",        false, true},
    {0x2C, "PUSH_DUPLICATE",   false, true},
    {0x2D, "STACK_SWAP",       false, true},
    {0x2E, "GET_MEMBER",       false, true},
    {0x2F, "SET_MEMBER",       true,  true},
    {0x30, "INCREMENT",        false, true},
    {0x31, "DECREMENT",        false, true},
    {0x32, "CALL_METHOD",      true,  true},
    {0x33, "NEW_METHOD",       false, true},
    {0x34, "INSTANCEOF",       false, true},
    {0x35, "ENUMERATE2",       false, true},
    {0x36, "BIT_AND",          false, true},
    {0x37, "BIT_OR",           false, true},
    {0x38, "BIT_XOR",          false, true},
    {0x39, "BIT_L_SHIFT",      false, true},
    {0x3A, "BIT_R_SHIFT",      false, true},
    {0x3B, "BIT_U_R_SHIFT",    false, true},
    {0x3C, "STRICT_EQUALS",    false, true},
    {0x3D, "GREATER",          false, true},
    {0x3E, "EXTENDS",          false, true},
    {0x3F, "STORE_REGISTER",   true,  true},
    {0x40, "DEFINE_FUNCTION2", false, true},
    {0x42, "WITH",             false, true},
    {0x43, "PUSH",             true,  true},
    {0x44, "JUMP",             false, true},
    {0x45, "GET_URL2",         false, true},
    {0x46, "IF",               false, true},
    {0x47, "GOTO_FRAME2",      true,  true},
    {0x48, "GET_TARGET",       false, true},
    {0x49, "IF2",              false, true},
    {0x4A, "STORE_REGISTER2",  false, true},
    {0x4B, "INIT_REGISTER",    false, true},
    {0x4C, "ADD_NUM_REGISTER", false, true},
    {0x4D, "ADD_NUM_VARIABLE", false, true},
};

std::string resolve_pool_string(
    std::uint16_t pool_index,
    std::span<const std::uint16_t> pool,
    const StringRefResolver& resolver) {
    if (!resolver || pool_index >= pool.size()) {
        return {};
    }
    return resolver(pool[pool_index]);
}

[[nodiscard]] Result<PushItem> decode_push_item(
    BinaryReader& reader,
    const Dialect& dialect,
    std::span<const std::uint16_t> string_pool,
    const StringRefResolver& resolver) {
    std::uint8_t type = 0;
    if (!reader.read_u8(type)) {
        return Result<PushItem>::failure(ErrorCode::UnexpectedEof, "truncated PUSH item type");
    }

    PushItem item;
    item.raw_type = type;

    auto read_builtin = [&](std::uint16_t base, int alias_bytes) -> Result<PushItem> {
        std::uint8_t off = 0;
        if (!reader.read_u8(off)) {
            return Result<PushItem>::failure(ErrorCode::UnexpectedEof, "truncated PUSH builtin offset");
        }
        item.kind = PushItemKind::BuiltinSymbol;
        item.builtin_symbol_id = static_cast<std::uint16_t>(base + off);
        if (alias_bytes == 1) {
            std::uint8_t idx = 0;
            if (!reader.read_u8(idx)) {
                return Result<PushItem>::failure(ErrorCode::UnexpectedEof, "truncated PUSH u8 alias");
            }
            item.alias_pool_index = idx;
            item.resolved_string = resolve_pool_string(idx, string_pool, resolver);
        } else if (alias_bytes == 2) {
            std::uint16_t idx = 0;
            if (!reader.read_u16_be(idx)) {
                return Result<PushItem>::failure(ErrorCode::UnexpectedEof, "truncated PUSH u16 alias");
            }
            item.alias_pool_index = idx;
            item.resolved_string = resolve_pool_string(idx, string_pool, resolver);
        }
        return Result<PushItem>::success(std::move(item));
    };

    switch (type) {
        case 0x00u:
            item.kind = PushItemKind::Int0;
            item.int_value = 0;
            return Result<PushItem>::success(std::move(item));
        case 0x01u:
            item.kind = PushItemKind::Float32;
            if (!reader.read_f32_be(item.float_value)) {
                return Result<PushItem>::failure(ErrorCode::UnexpectedEof, "truncated PUSH f32");
            }
            return Result<PushItem>::success(std::move(item));
        case 0x02u:
            item.kind = PushItemKind::Null;
            return Result<PushItem>::success(std::move(item));
        case 0x03u:
            item.kind = PushItemKind::Undefined;
            return Result<PushItem>::success(std::move(item));
        case 0x04u:
            item.kind = PushItemKind::Register;
            if (!reader.read_u8(item.reg_index)) {
                return Result<PushItem>::failure(ErrorCode::UnexpectedEof, "truncated PUSH register");
            }
            return Result<PushItem>::success(std::move(item));
        case 0x05u:
            item.kind = PushItemKind::BoolTrue;
            item.int_value = 1;
            return Result<PushItem>::success(std::move(item));
        case 0x06u:
            item.kind = PushItemKind::BoolFalse;
            item.int_value = 0;
            return Result<PushItem>::success(std::move(item));
        case 0x07u: {
            item.kind = PushItemKind::Int32;
            std::int32_t v = 0;
            if (!reader.read_i32_be(v)) {
                return Result<PushItem>::failure(ErrorCode::UnexpectedEof, "truncated PUSH i32");
            }
            item.int_value = v;
            return Result<PushItem>::success(std::move(item));
        }
        case 0x08u: {
            item.kind = PushItemKind::StringIndex;
            std::uint8_t idx = 0;
            if (!reader.read_u8(idx)) {
                return Result<PushItem>::failure(ErrorCode::UnexpectedEof, "truncated PUSH u8 string index");
            }
            item.string_pool_index = idx;
            item.resolved_string = resolve_pool_string(idx, string_pool, resolver);
            return Result<PushItem>::success(std::move(item));
        }
        case 0x09u: {
            item.kind = PushItemKind::StringIndex;
            std::uint16_t idx = 0;
            if (!reader.read_u16_be(idx)) {
                return Result<PushItem>::failure(ErrorCode::UnexpectedEof, "truncated PUSH u16 string index");
            }
            item.string_pool_index = idx;
            item.resolved_string = resolve_pool_string(idx, string_pool, resolver);
            return Result<PushItem>::success(std::move(item));
        }
        case 0x0Au:
            item.kind = PushItemKind::NaN;
            item.float_value = std::numeric_limits<float>::quiet_NaN();
            return Result<PushItem>::success(std::move(item));
        case 0x0Bu:
            item.kind = PushItemKind::PosInf;
            item.float_value = std::numeric_limits<float>::infinity();
            return Result<PushItem>::success(std::move(item));
        case 0x0Cu:
            item.kind = PushItemKind::This;
            return Result<PushItem>::success(std::move(item));
        case 0x0Du:
            item.kind = PushItemKind::Root;
            return Result<PushItem>::success(std::move(item));
        case 0x0Eu:
            item.kind = PushItemKind::Parent;
            return Result<PushItem>::success(std::move(item));
        case 0x0Fu:
            item.kind = PushItemKind::Clip;
            return Result<PushItem>::success(std::move(item));

        case 0x10u: return read_builtin(0x100u, 0);
        case 0x11u: return read_builtin(0x100u, 1);
        case 0x12u: return read_builtin(0x100u, 2);

        case 0x13u: return read_builtin(0x300u, 0);
        case 0x16u: return read_builtin(0x400u, 0);
        case 0x19u: return read_builtin(0x200u, 0);
        case 0x1Cu: return read_builtin(0x500u, 0);
        case 0x1Fu: return read_builtin(0x600u, 0);

        case 0x14u:
            if (dialect.allow_legacy_push_aliases) return read_builtin(0x300u, 1);
            break;
        case 0x17u:
            if (dialect.allow_legacy_push_aliases) return read_builtin(0x400u, 1);
            break;
        case 0x1Au:
            if (dialect.allow_legacy_push_aliases) return read_builtin(0x200u, 1);
            break;
        case 0x1Du:
            if (dialect.allow_legacy_push_aliases) return read_builtin(0x500u, 1);
            break;
        case 0x20u:
            if (dialect.allow_legacy_push_aliases) return read_builtin(0x600u, 1);
            break;

        case 0x22u:
            item.kind = PushItemKind::Global;
            return Result<PushItem>::success(std::move(item));
        case 0x23u:
            item.kind = PushItemKind::NegInf;
            item.float_value = -std::numeric_limits<float>::infinity();
            return Result<PushItem>::success(std::move(item));

        case 0x24u: return read_builtin(0x700u, 0);
        case 0x27u: return read_builtin(0x800u, 0);
        case 0x2Au: return read_builtin(0x900u, 0);
        case 0x2Du: return read_builtin(0xA00u, 0);
        case 0x30u: return read_builtin(0xB00u, 0);
        case 0x33u:
            item.kind = PushItemKind::Int64;
            if (!reader.read_i64_be(item.int_value)) {
                return Result<PushItem>::failure(ErrorCode::UnexpectedEof, "truncated PUSH i64");
            }
            return Result<PushItem>::success(std::move(item));
        case 0x34u: return read_builtin(0xC00u, 0);
        case 0x37u: {
            item.kind = PushItemKind::Int8;
            std::int8_t v = 0;
            if (!reader.read_i8(v)) {
                return Result<PushItem>::failure(ErrorCode::UnexpectedEof, "truncated PUSH i8");
            }
            item.int_value = v;
            return Result<PushItem>::success(std::move(item));
        }
        case 0x38u: return read_builtin(0xD00u, 0);
        default:
            break;
    }

    return Result<PushItem>::failure(
        ErrorCode::CorruptData,
        "unknown/unsupported PUSH item type 0x" +
            ([](std::uint8_t v) {
                std::ostringstream oss;
                oss << std::hex << std::setw(2) << std::setfill('0') << static_cast<unsigned>(v);
                return oss.str();
            })(type));
}

}

OpcodeInfo lookup_opcode(std::uint8_t opcode) noexcept {
    for (const OpcodeInfo& info : kOpcodeTable) {
        if (info.code == opcode) {
            return info;
        }
    }
    return OpcodeInfo{opcode, "UNKNOWN", false, false};
}

namespace {

constexpr std::size_t kMaxBytecodeNestingDepth = 32;
constexpr std::size_t kMaxBytecodeTotalOps = 200000;

Result<BytecodeProgram> decode_bytecode_impl(
    ByteSpan data,
    const Dialect& dialect,
    const StringRefResolver& resolve_string,
    std::span<const std::uint16_t> inherited_string_refs,
    std::size_t depth,
    std::size_t& remaining_ops);

}

Result<BytecodeProgram> decode_bytecode(
    ByteSpan data,
    const Dialect& dialect,
    const StringRefResolver& resolve_string,
    std::span<const std::uint16_t> inherited_string_refs) {
    std::size_t remaining_ops = kMaxBytecodeTotalOps;
    return decode_bytecode_impl(data, dialect, resolve_string, inherited_string_refs, 0u, remaining_ops);
}

namespace {

Result<BytecodeProgram> decode_bytecode_impl(
    ByteSpan data,
    const Dialect& dialect,
    const StringRefResolver& resolve_string,
    std::span<const std::uint16_t> inherited_string_refs,
    std::size_t depth,
    std::size_t& remaining_ops) {
    if (depth >= kMaxBytecodeNestingDepth) {
        return Result<BytecodeProgram>::failure(
            ErrorCode::CorruptData, "bytecode nesting depth exceeds limit");
    }
    if (data.empty()) {
        return Result<BytecodeProgram>::failure(ErrorCode::UnexpectedEof, "empty bytecode buffer");
    }

    if (data.size() >= 3u) {
        const auto c0 = std::to_integer<char>(data[0]);
        const auto c1 = std::to_integer<char>(data[1]);
        const auto c2 = std::to_integer<char>(data[2]);
        if ((c0 == 'F' || c0 == 'C') && c1 == 'W' && c2 == 'S') {
            return Result<BytecodeProgram>::failure(
                ErrorCode::UnsupportedFormat, "raw SWF bytecode (FWS/CWS) is not supported");
        }
    }

    BytecodeProgram prog;
    prog.sentinel = std::to_integer<std::uint8_t>(data[0]);
    if (prog.sentinel != 0xFFu) {

        prog.is_ap2_bytecode = false;
        prog.bytes_consumed = data.size();
        prog.warnings.push_back("non-0xFF bytecode sentinel skipped");
        return Result<BytecodeProgram>::success(std::move(prog));
    }

    if (data.size() < 2u) {
        return Result<BytecodeProgram>::failure(ErrorCode::UnexpectedEof, "truncated AP2 bytecode flags");
    }

    prog.is_ap2_bytecode = true;
    prog.flags = std::to_integer<std::uint8_t>(data[1]);

    BinaryReader reader(data, 2u);
    if ((prog.flags & 0x01u) != 0u) {
        std::uint16_t count = 0;
        if (!reader.read_u16_le(count)) {
            return Result<BytecodeProgram>::failure(
                ErrorCode::UnexpectedEof, "truncated AP2 bytecode string pool count");
        }
        if (static_cast<std::size_t>(count) > reader.remaining() / 2u) {
            return Result<BytecodeProgram>::failure(
                ErrorCode::UnexpectedEof, "AP2 bytecode string pool count exceeds buffer");
        }
        prog.local_string_refs.reserve(count);
        for (std::uint16_t i = 0; i < count; ++i) {
            std::uint16_t ref = 0;
            if (!reader.read_u16_le(ref)) {
                return Result<BytecodeProgram>::failure(
                    ErrorCode::UnexpectedEof, "truncated AP2 bytecode string pool entry");
            }
            prog.local_string_refs.push_back(ref);
        }
    }

    const std::span<const std::uint16_t> active_pool =
        !prog.local_string_refs.empty()
            ? std::span<const std::uint16_t>(prog.local_string_refs)
            : inherited_string_refs;

    while (!reader.eof()) {
        if (remaining_ops == 0u) {
            return Result<BytecodeProgram>::failure(
                ErrorCode::CorruptData, "bytecode decode instruction budget exceeded");
        }
        --remaining_ops;
        const std::size_t op_offset = reader.offset();
        std::uint8_t op = 0;
        if (!reader.read_u8(op)) {
            break;
        }

        const OpcodeInfo info = lookup_opcode(op);
        BytecodeInstruction inst;
        inst.offset = op_offset;
        inst.opcode = op;
        inst.mnemonic = info.mnemonic;
        inst.is_modern_core = info.is_modern_core;
        inst.is_known = info.is_known;

        if (op == 0x00u) {
            prog.instructions.push_back(std::move(inst));
            prog.bytes_consumed = reader.offset();
            return Result<BytecodeProgram>::success(std::move(prog));
        }

        switch (op) {
            case 0x15u: {
                if (!reader.read_i8(inst.signed_arg)) {
                    return Result<BytecodeProgram>::failure(ErrorCode::UnexpectedEof, "truncated START_DRAG");
                }
                break;
            }
            case 0x3Fu:
            case 0x4Bu: {
                std::uint8_t count = 0;
                if (!reader.read_u8(count)) {
                    return Result<BytecodeProgram>::failure(ErrorCode::UnexpectedEof, "truncated register list count");
                }
                inst.registers.reserve(count);
                for (std::uint8_t i = 0; i < count; ++i) {
                    std::uint8_t r = 0;
                    if (!reader.read_u8(r)) {
                        return Result<BytecodeProgram>::failure(ErrorCode::UnexpectedEof, "truncated register list");
                    }
                    inst.registers.push_back(r);
                }
                break;
            }
            case 0x40u: {
                std::uint8_t pad = 0;
                if (!reader.read_u16_be(inst.fn_flags) ||
                    !reader.read_u16_be(inst.fn_name_ref) ||
                    !reader.read_u16_be(inst.fn_body_offset_x3) ||
                    !reader.read_u8(pad) ||
                    !reader.read_u16_be(inst.fn_body_length)) {
                    return Result<BytecodeProgram>::failure(
                        ErrorCode::UnexpectedEof, "truncated DEFINE_FUNCTION2 header");
                }
                if (resolve_string && inst.fn_name_ref != 0u) {
                    inst.fn_name = resolve_string(inst.fn_name_ref);
                }
                const std::size_t param_bytes = static_cast<std::size_t>(inst.fn_body_offset_x3) * 3u;
                if (!reader.skip(param_bytes)) {
                    return Result<BytecodeProgram>::failure(
                        ErrorCode::UnexpectedEof, "truncated DEFINE_FUNCTION2 param descriptors");
                }
                ByteSpan body_span;
                if (!reader.read_bytes(inst.fn_body_length, body_span)) {
                    return Result<BytecodeProgram>::failure(
                        ErrorCode::UnexpectedEof, "truncated DEFINE_FUNCTION2 body");
                }
                auto body_res = decode_bytecode_impl(
                    body_span, dialect, resolve_string, active_pool, depth + 1u, remaining_ops);
                if (!body_res.ok()) {
                    return Result<BytecodeProgram>::failure(
                        body_res.error.code,
                        "DEFINE_FUNCTION2 body decode failed: " + body_res.error.message);
                }
                inst.fn_body = std::make_shared<const BytecodeProgram>(std::move(*body_res.value));
                break;
            }
            case 0x42u: {
                std::uint16_t len = 0;
                if (!reader.read_u16_be(len)) {
                    return Result<BytecodeProgram>::failure(ErrorCode::UnexpectedEof, "truncated WITH length");
                }
                ByteSpan body;
                if (!reader.read_bytes(len, body)) {
                    return Result<BytecodeProgram>::failure(ErrorCode::UnexpectedEof, "truncated WITH body");
                }
                auto with_res = decode_bytecode_impl(
                    body, dialect, resolve_string, active_pool, depth + 1u, remaining_ops);
                if (with_res.ok()) {
                    inst.with_program = std::make_shared<const BytecodeProgram>(std::move(*with_res.value));
                } else if (with_res.error.code == ErrorCode::CorruptData) {
                    return Result<BytecodeProgram>::failure(
                        with_res.error.code,
                        "WITH body decode failed: " + with_res.error.message);
                } else {
                    inst.with_body.assign(body.begin(), body.end());
                    prog.warnings.push_back("WITH body decode failed: " + with_res.error.message);
                }
                break;
            }
            case 0x43u: {
                std::uint8_t count = 0;
                if (!reader.read_u8(count)) {
                    return Result<BytecodeProgram>::failure(ErrorCode::UnexpectedEof, "truncated PUSH count");
                }
                inst.push_items.reserve(count);
                for (std::uint8_t i = 0; i < count; ++i) {
                    auto item_res = decode_push_item(reader, dialect, active_pool, resolve_string);
                    if (!item_res.ok()) {
                        return Result<BytecodeProgram>::failure(item_res.error.code, item_res.error.message);
                    }
                    inst.push_items.push_back(std::move(*item_res.value));
                }
                break;
            }
            case 0x44u:
            case 0x46u: {
                if (!reader.read_i16_be(inst.branch_rel)) {
                    return Result<BytecodeProgram>::failure(ErrorCode::UnexpectedEof, "truncated JUMP/IF offset");
                }
                inst.branch_target = static_cast<std::int64_t>(op_offset) + 3 + inst.branch_rel;
                break;
            }
            case 0x45u: {
                if (!reader.read_u8(inst.url_method_bits)) {
                    return Result<BytecodeProgram>::failure(ErrorCode::UnexpectedEof, "truncated GET_URL2");
                }
                break;
            }
            case 0x47u: {
                if (!reader.read_u8(inst.goto_flags)) {
                    return Result<BytecodeProgram>::failure(ErrorCode::UnexpectedEof, "truncated GOTO_FRAME2 flags");
                }
                if ((inst.goto_flags & 0x02u) != 0u) {
                    std::uint16_t frame = 0;
                    if (!reader.read_u16_be(frame)) {
                        return Result<BytecodeProgram>::failure(
                            ErrorCode::UnexpectedEof, "truncated GOTO_FRAME2 frame");
                    }
                    inst.goto_frame = frame;
                }
                break;
            }
            case 0x49u: {
                if (!reader.read_u8(inst.cmp_subtype) || !reader.read_i16_be(inst.branch_rel)) {
                    return Result<BytecodeProgram>::failure(ErrorCode::UnexpectedEof, "truncated IF2");
                }
                inst.branch_target = static_cast<std::int64_t>(op_offset) + 4 + inst.branch_rel;
                break;
            }
            case 0x4Au: {
                if (!reader.read_u8(inst.target_register)) {
                    return Result<BytecodeProgram>::failure(ErrorCode::UnexpectedEof, "truncated STORE_REGISTER2");
                }
                break;
            }
            case 0x4Cu: {
                if (!reader.read_u8(inst.target_register) || !reader.read_i8(inst.signed_arg)) {
                    return Result<BytecodeProgram>::failure(ErrorCode::UnexpectedEof, "truncated ADD_NUM_REGISTER");
                }
                break;
            }
            case 0x4Du: {
                if (!reader.read_i8(inst.signed_arg)) {
                    return Result<BytecodeProgram>::failure(ErrorCode::UnexpectedEof, "truncated ADD_NUM_VARIABLE");
                }
                break;
            }
            default:
                if (!info.is_known) {
                    prog.warnings.push_back("unknown AP2 opcode 0x" + ([](std::uint8_t v) {
                        std::ostringstream oss;
                        oss << std::hex << std::setw(2) << std::setfill('0') << static_cast<unsigned>(v);
                        return oss.str();
                    })(op));
                }
                break;
        }

        prog.instructions.push_back(std::move(inst));
    }

    prog.bytes_consumed = reader.offset();
    return Result<BytecodeProgram>::success(std::move(prog));
}

}

std::string disassemble_bytecode(const BytecodeProgram& program) {
    std::ostringstream oss;
    for (const BytecodeInstruction& inst : program.instructions) {
        oss << std::setw(4) << std::setfill('0') << std::hex << inst.offset << std::dec << ": "
            << inst.mnemonic;
        if (inst.opcode == 0x43u) {
            oss << " (";
            for (std::size_t i = 0; i < inst.push_items.size(); ++i) {
                if (i > 0u) oss << ", ";
                const PushItem& item = inst.push_items[i];
                switch (item.kind) {
                    case PushItemKind::Int0:
                    case PushItemKind::Int8:
                    case PushItemKind::Int32:
                    case PushItemKind::Int64:
                        oss << item.int_value;
                        break;
                    case PushItemKind::Float32:
                        oss << item.float_value;
                        break;
                    case PushItemKind::Null: oss << "null"; break;
                    case PushItemKind::Undefined: oss << "undefined"; break;
                    case PushItemKind::BoolTrue: oss << "true"; break;
                    case PushItemKind::BoolFalse: oss << "false"; break;
                    case PushItemKind::NaN: oss << "NaN"; break;
                    case PushItemKind::PosInf: oss << "+Inf"; break;
                    case PushItemKind::NegInf: oss << "-Inf"; break;
                    case PushItemKind::Register:
                        oss << "r" << static_cast<unsigned>(item.reg_index);
                        break;
                    case PushItemKind::StringIndex:
                        oss << "\"" << item.resolved_string << "\"";
                        break;
                    case PushItemKind::This: oss << "this"; break;
                    case PushItemKind::Root: oss << "_root"; break;
                    case PushItemKind::Parent: oss << "_parent"; break;
                    case PushItemKind::Clip: oss << "_clip"; break;
                    case PushItemKind::Global: oss << "_global"; break;
                    case PushItemKind::BuiltinSymbol:
                        oss << "sym(0x" << std::hex << item.builtin_symbol_id << std::dec;
                        if (item.alias_pool_index.has_value()) {
                            oss << ",\"" << item.resolved_string << "\"";
                        }
                        oss << ")";
                        break;
                }
            }
            oss << ")";
        } else if (inst.opcode == 0x44u || inst.opcode == 0x46u || inst.opcode == 0x49u) {
            oss << " -> 0x" << std::hex << inst.branch_target << std::dec;
        } else if (inst.opcode == 0x47u) {
            oss << " flags=0x" << std::hex << static_cast<unsigned>(inst.goto_flags) << std::dec;
            if (inst.goto_frame.has_value()) {
                oss << " frame=" << *inst.goto_frame;
            }
        }
        oss << "\n";
    }
    return oss.str();
}

}
