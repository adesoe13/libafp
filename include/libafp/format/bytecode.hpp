#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "libafp/core/dialect.hpp"
#include "libafp/format/binary_reader.hpp"
#include "libafp/types.hpp"

namespace afp::format {

struct OpcodeInfo {
    std::uint8_t code = 0;
    std::string_view mnemonic;
    bool is_modern_core = false;
    bool is_known = false;
};

[[nodiscard]] OpcodeInfo lookup_opcode(std::uint8_t opcode) noexcept;

enum class PushItemKind : std::uint8_t {
    Int0 = 0x00,
    Float32 = 0x01,
    Null = 0x02,
    Undefined = 0x03,
    Register = 0x04,
    BoolTrue = 0x05,
    BoolFalse = 0x06,
    Int32 = 0x07,
    StringIndex = 0x08,
    NaN = 0x0A,
    PosInf = 0x0B,
    This = 0x0C,
    Root = 0x0D,
    Parent = 0x0E,
    Clip = 0x0F,
    Global = 0x22,
    NegInf = 0x23,
    Int64 = 0x33,
    Int8 = 0x37,
    BuiltinSymbol = 0xFE,
};

struct PushItem {
    PushItemKind kind = PushItemKind::Undefined;
    std::uint8_t raw_type = 0;
    std::int64_t int_value = 0;
    float float_value = 0.0f;
    std::uint8_t reg_index = 0;
    std::uint16_t string_pool_index = 0;
    std::uint16_t builtin_symbol_id = 0;
    std::optional<std::uint16_t> alias_pool_index;
    std::string resolved_string;
};

struct BytecodeProgram;

struct BytecodeInstruction {
    std::size_t offset = 0;
    std::uint8_t opcode = 0;
    std::string_view mnemonic;
    bool is_modern_core = false;
    bool is_known = false;

    std::vector<PushItem> push_items;
    std::vector<std::uint8_t> registers;
    std::int16_t branch_rel = 0;
    std::int64_t branch_target = 0;
    std::uint8_t cmp_subtype = 0;
    std::uint8_t goto_flags = 0;
    std::optional<std::uint16_t> goto_frame;
    std::uint8_t url_method_bits = 0;
    std::int8_t signed_arg = 0;
    std::uint8_t target_register = 0;

    std::uint16_t fn_flags = 0;
    std::uint16_t fn_name_ref = 0;
    std::string fn_name;
    std::uint16_t fn_body_offset_x3 = 0;
    std::uint16_t fn_body_length = 0;
    std::shared_ptr<const BytecodeProgram> fn_body;

    std::vector<std::byte> with_body;
    std::shared_ptr<const BytecodeProgram> with_program;
};

struct BytecodeProgram {
    std::uint8_t sentinel = 0;
    std::uint8_t flags = 0;
    bool is_ap2_bytecode = false;
    std::vector<std::uint16_t> local_string_refs;
    std::vector<BytecodeInstruction> instructions;
    std::size_t bytes_consumed = 0;
    std::vector<std::string> warnings;
};

using StringRefResolver = std::function<std::string(std::uint16_t)>;

[[nodiscard]] Result<BytecodeProgram> decode_bytecode(
    ByteSpan data,
    const Dialect& dialect = {},
    const StringRefResolver& resolve_string = {},
    std::span<const std::uint16_t> inherited_string_refs = {});

[[nodiscard]] std::string disassemble_bytecode(const BytecodeProgram& program);

}
