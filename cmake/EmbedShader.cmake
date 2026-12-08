file(READ "${INPUT}" shader_hex HEX)
string(REGEX REPLACE "(..)" "0x\\1," shader_bytes "${shader_hex}")
string(REGEX REPLACE "((0x..,){16})" "\\1\n" shader_bytes "${shader_bytes}")
file(WRITE "${OUTPUT}" "inline constexpr unsigned char ${SYMBOL}[] = {\n${shader_bytes}\n};\n")
