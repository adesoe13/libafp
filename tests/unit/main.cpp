#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <iostream>
#include <map>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "libafp/libafp.hpp"
#include "libafp/render/draw_list_validator.hpp"

namespace {
thread_local bool count_allocations = false;
thread_local std::size_t allocation_count = 0;
}

void* operator new(std::size_t size) {
    if (count_allocations) ++allocation_count;
    if (auto* p = std::malloc(size == 0 ? 1 : size)) return p;
    throw std::bad_alloc{};
}

void* operator new[](std::size_t size) { return ::operator new(size); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { ::operator delete(p); }
void operator delete(void* p, std::size_t) noexcept { ::operator delete(p); }
void operator delete[](void* p, std::size_t) noexcept { ::operator delete(p); }

namespace {

int g_failures = 0;

void expect_true(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "[FAIL] line " << line << ": " << expr << "\n";
        ++g_failures;
    }
}

#define EXPECT_TRUE(expr) expect_true(static_cast<bool>(expr), #expr, __LINE__)
#define EXPECT_NEAR(a, b, eps) expect_true(std::fabs((a) - (b)) < (eps), #a " ~= " #b, __LINE__)

void push_u8(std::vector<std::byte>& out, std::uint8_t v) {
    out.push_back(static_cast<std::byte>(v));
}

void push_i8(std::vector<std::byte>& out, std::int8_t v) {
    push_u8(out, static_cast<std::uint8_t>(v));
}

void push_u16_le(std::vector<std::byte>& out, std::uint16_t v) {
    push_u8(out, static_cast<std::uint8_t>(v & 0xFFu));
    push_u8(out, static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
}

void push_i16_le(std::vector<std::byte>& out, std::int16_t v) {
    push_u16_le(out, static_cast<std::uint16_t>(v));
}

void push_u16_be(std::vector<std::byte>& out, std::uint16_t v) {
    push_u8(out, static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    push_u8(out, static_cast<std::uint8_t>(v & 0xFFu));
}

void push_i16_be(std::vector<std::byte>& out, std::int16_t v) {
    push_u16_be(out, static_cast<std::uint16_t>(v));
}

void push_u32_le(std::vector<std::byte>& out, std::uint32_t v) {
    push_u8(out, static_cast<std::uint8_t>((v >> 0u) & 0xFFu));
    push_u8(out, static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    push_u8(out, static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
    push_u8(out, static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
}

void push_i32_le(std::vector<std::byte>& out, std::int32_t v) {
    push_u32_le(out, static_cast<std::uint32_t>(v));
}

void push_u32_be(std::vector<std::byte>& out, std::uint32_t v) {
    push_u8(out, static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
    push_u8(out, static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
    push_u8(out, static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    push_u8(out, static_cast<std::uint8_t>((v >> 0u) & 0xFFu));
}

void push_i32_be(std::vector<std::byte>& out, std::int32_t v) {
    push_u32_be(out, static_cast<std::uint32_t>(v));
}

void push_f32_le(std::vector<std::byte>& out, float f) {
    push_u32_le(out, std::bit_cast<std::uint32_t>(f));
}

void push_f32_be(std::vector<std::byte>& out, float f) {
    push_u32_be(out, std::bit_cast<std::uint32_t>(f));
}

void push_str(std::vector<std::byte>& out, std::string_view s) {
    for (char c : s) {
        out.push_back(static_cast<std::byte>(static_cast<unsigned char>(c)));
    }
}

void push_align4(std::vector<std::byte>& out) {
    while ((out.size() & 3u) != 0u) {
        out.push_back(std::byte{0});
    }
}

void test_math_dialect_and_draw_list() {
    const afp::Mat2x3 translate{1.0f, 0.0f, 0.0f, 1.0f, 10.0f, 20.0f};
    const afp::Mat2x3 scale{2.0f, 0.0f, 0.0f, 3.0f, 0.0f, 0.0f};
    const afp::Mat2x3 combined = afp::Mat2x3::multiply(translate, scale);
    const afp::Vec2 p = combined.transform_point(afp::Vec2{4.0f, 5.0f});
    EXPECT_NEAR(p.x, 18.0f, 1e-5f);
    EXPECT_NEAR(p.y, 35.0f, 1e-5f);

    const afp::ColorTransform parent{afp::Color4{0.5f, 1.0f, 1.0f, 0.5f}, afp::Color4{0.1f, 0.0f, 0.0f, 0.0f}};
    const afp::ColorTransform child{afp::Color4{0.5f, 1.0f, 1.0f, 1.0f}, afp::Color4{0.2f, 0.0f, 0.0f, 0.0f}};
    const afp::ColorTransform composed = afp::ColorTransform::compose(parent, child);
    EXPECT_NEAR(composed.mul.r, 0.25f, 1e-5f);
    EXPECT_NEAR(composed.add.r, 0.2f, 1e-5f);

    const auto d_modern = afp::Dialect::ap2_modern();
    const auto d_screen = afp::Dialect::swf_screen();
    EXPECT_TRUE(afp::render::resolve_blend_mode(4, d_modern) == afp::render::BlendMode::Additive);
    EXPECT_TRUE(afp::render::resolve_blend_mode(4, d_screen) == afp::render::BlendMode::Screen);

    EXPECT_TRUE(afp::render::resolve_blend_mode(68, d_modern) == afp::render::BlendMode::Custom);
    EXPECT_TRUE(afp::render::resolve_blend_mode(82, d_modern) == afp::render::BlendMode::Custom);
    EXPECT_TRUE(afp::render::blend_preserves_previous(68, d_modern));
    EXPECT_TRUE(afp::render::blend_preserves_previous(86, d_screen));
    EXPECT_TRUE(!afp::render::blend_preserves_previous(4, d_screen));
    EXPECT_TRUE(!afp::render::blend_preserves_previous(8, d_modern));
    EXPECT_TRUE(!afp::render::blend_preserves_previous(70, d_modern));
    EXPECT_TRUE(!afp::render::blend_preserves_previous(75, d_modern));
    EXPECT_TRUE(!afp::render::blend_preserves_previous(79, d_modern));
    EXPECT_TRUE(afp::render::resolve_blend_mode(79, d_modern) == afp::render::BlendMode::Additive);
    EXPECT_TRUE(afp::render::resolve_blend_mode(3, d_modern) == afp::render::BlendMode::Multiply);
    EXPECT_TRUE(afp::render::is_valid_wire_blend_id(0));
    EXPECT_TRUE(afp::render::is_valid_wire_blend_id(14));
    EXPECT_TRUE(!afp::render::is_valid_wire_blend_id(15));
    EXPECT_TRUE(!afp::render::is_valid_wire_blend_id(52));
    EXPECT_TRUE(afp::render::is_valid_wire_blend_id(53));
    EXPECT_TRUE(afp::render::is_valid_wire_blend_id(86));
    EXPECT_TRUE(!afp::render::is_valid_wire_blend_id(87));

    afp::render::DrawList list;
    list.push_blend_layer(afp::render::PushBlendLayerCmd{afp::render::BlendMode::Additive, 8});
    list.push_mask(afp::render::PushMaskCmd{5, false});
    list.draw_vector_mask(afp::render::DrawVectorMaskCmd{});
    list.activate_mask();
    list.push_filter(afp::render::PushFilterCmd{});
    list.set_rect_clip(afp::render::SetRectClipCmd{afp::Rect{0.0f, 0.0f, 640.0f, 480.0f}});
    list.draw_shape(afp::render::DrawShapeCmd{1, 7});
    list.pop_filter();
    list.deactivate_mask();
    list.pop_mask();
    list.pop_blend_layer();
    EXPECT_TRUE(list.size() == 11u);

    afp::vm::VirtualMachine vm;
    vm.emit_draw_list(list);
    EXPECT_TRUE(list.empty());
}

void test_lz_codecs_roundtrip() {

    std::string payload = "AAAAAAAAAAAAAAAAAAAA_libafp_modern_lz77_and_legacy_lzss_test_";
    for (int i = 0; i < 12; ++i) {
        payload += "AFP_TEST_PATTERN_0123456789_";
    }
    const afp::format::ByteSpan raw{
        reinterpret_cast<const std::byte*>(payload.data()),
        payload.size(),
    };

    const auto comp_avslz = afp::format::compress_avslz_framed(raw);
    EXPECT_TRUE(comp_avslz.size() < raw.size());
    const auto dec_avslz = afp::format::decompress_avslz_framed(comp_avslz);
    EXPECT_TRUE(dec_avslz.ok());
    EXPECT_TRUE(dec_avslz.value->size() == raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        EXPECT_TRUE((*dec_avslz.value)[i] == raw[i]);
    }

    const auto comp_lzss = afp::format::compress_legacy_lzss_framed(raw);
    EXPECT_TRUE(comp_lzss.size() < raw.size());
    const auto dec_lzss = afp::format::decompress_legacy_lzss_framed(comp_lzss);
    EXPECT_TRUE(dec_lzss.ok());
    EXPECT_TRUE(dec_lzss.value->size() == raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        EXPECT_TRUE((*dec_lzss.value)[i] == raw[i]);
    }

    std::vector<std::byte> pes_raw;
    push_u32_be(pes_raw, 4u);
    push_u32_be(pes_raw, 0u);
    push_str(pes_raw, "TEST");
    const auto pes_dec = afp::format::decompress_legacy_lzss_framed(pes_raw);
    EXPECT_TRUE(pes_dec.ok());
    EXPECT_TRUE(pes_dec.value->size() == 4u);
    EXPECT_TRUE(std::to_integer<char>((*pes_dec.value)[0]) == 'T');
}

void test_bsi_and_strings() {

    std::vector<std::byte> buf(278u, std::byte{0});
    buf[0] = std::byte{0x12}; buf[1] = std::byte{0x34};
    buf[2] = std::byte{0x56}; buf[3] = std::byte{0x78};
    buf[8] = std::byte{0xAA}; buf[9] = std::byte{0xBB}; buf[10] = std::byte{0xCC}; buf[11] = std::byte{0xDD};
    for (std::size_t i = 0; i < 8u; ++i) {
        buf[12u + i] = static_cast<std::byte>(0x10u + i);
    }
    buf[276] = std::byte{0xDE}; buf[277] = std::byte{0xAD};

    auto make_bsi_word = [](unsigned type, unsigned loops, unsigned skip_words) -> std::uint16_t {
        return static_cast<std::uint16_t>(((type & 7u) << 13u) | ((loops & 0x3Fu) << 7u) | (skip_words & 0x7Fu));
    };

    std::vector<std::byte> bsi;
    push_u16_le(bsi, make_bsi_word(1, 1, 0));
    push_u16_le(bsi, make_bsi_word(2, 0, 2));
    push_u16_le(bsi, make_bsi_word(3, 0, 0));
    push_u16_le(bsi, make_bsi_word(0, 1, 0));
    push_u16_le(bsi, make_bsi_word(1, 0, 0));
    push_u16_le(bsi, 0x0000u);

    const auto err = afp::format::apply_bsi(buf, bsi);
    EXPECT_TRUE(err.ok());
    EXPECT_TRUE(buf[0] == std::byte{0x34} && buf[1] == std::byte{0x12});
    EXPECT_TRUE(buf[2] == std::byte{0x78} && buf[3] == std::byte{0x56});
    EXPECT_TRUE(buf[8] == std::byte{0xDD} && buf[11] == std::byte{0xAA});
    EXPECT_TRUE(buf[12] == std::byte{0x17} && buf[19] == std::byte{0x10});
    EXPECT_TRUE(buf[276] == std::byte{0xAD} && buf[277] == std::byte{0xDE});

    std::vector<std::byte> bad_bsi;
    push_u16_le(bad_bsi, make_bsi_word(4, 0, 0));
    push_u16_le(bad_bsi, 0x0000u);
    const auto bad_err = afp::format::apply_bsi(buf, bad_bsi);
    EXPECT_TRUE(!bad_err.ok());
    EXPECT_TRUE(bad_err.code == afp::ErrorCode::CorruptData);

    std::string plain_st;
    plain_st.push_back('\0');
    plain_st.append("hello");
    plain_st.push_back('\0');
    std::vector<std::byte> obf_st(plain_st.size());
    for (std::size_t i = 0; i < plain_st.size(); ++i) {
        obf_st[i] = static_cast<std::byte>(
            static_cast<std::uint8_t>(static_cast<unsigned char>(plain_st[i]) + ((0x80u + i) & 0xFFu)));
    }
    EXPECT_TRUE(!afp::format::deobfuscate_ap2_string_table(obf_st, 1u));
    EXPECT_TRUE(afp::format::deobfuscate_ap2_string_table(obf_st, 0x200u));
    EXPECT_TRUE(std::string_view(reinterpret_cast<const char*>(obf_st.data() + 1), 5) == "hello");

    const auto enc_ref = afp::format::encode_packed_string_ref(0x31234u);
    EXPECT_TRUE(enc_ref.ok());
    EXPECT_TRUE(*enc_ref.value == 0x1237u);
    EXPECT_TRUE(afp::format::decode_packed_string_ref(*enc_ref.value) == 0x31234u);
}

void test_pman_and_tdxt() {

    const std::uint32_t crc_a = afp::format::pman_crc32("alpha");
    const std::uint32_t crc_b = afp::format::pman_crc32("beta");
    EXPECT_TRUE(crc_a != 0u && crc_b != 0u && crc_a != crc_b);

    std::vector<std::byte> namp;
    push_str(namp, "NAMP");
    push_u32_be(namp, 0u);
    push_u32_be(namp, 1u);
    push_u32_be(namp, 2u);
    push_u32_be(namp, 2u);
    push_u32_be(namp, 3u);
    push_u32_be(namp, 28u);

    push_u32_be(namp, crc_b);
    push_u32_be(namp, 1u);
    push_u32_be(namp, 58u);
    push_u32_be(namp, crc_a);
    push_u32_be(namp, 0u);
    push_u32_be(namp, 52u);
    push_str(namp, "alpha"); push_u8(namp, 0u);
    push_str(namp, "beta"); push_u8(namp, 0u);

    const auto pman_res = afp::format::parse_pman(namp, 0u, false, true);
    EXPECT_TRUE(pman_res.ok());
    EXPECT_TRUE(pman_res.value->endian == afp::format::Endian::Big);
    EXPECT_TRUE(pman_res.value->ordered_names.size() == 2u);
    EXPECT_TRUE(pman_res.value->ordered_names[0] == "alpha");
    EXPECT_TRUE(pman_res.value->ordered_names[1] == "beta");

    EXPECT_TRUE(afp::format::texture_format_table().size() == 61u);
    const auto f01 = afp::format::lookup_texture_format(0x01u);
    const auto f01_mga = afp::format::lookup_texture_format(0x01u, afp::TextureFormatDialect::Mga);
    const auto f1e = afp::format::lookup_texture_format(0x1Eu);
    const auto f1f = afp::format::lookup_texture_format(0x1Fu);
    const auto f1f_ddr = afp::format::lookup_texture_format(0x1Fu, afp::TextureFormatDialect::Ddr);
    const auto f1a = afp::format::lookup_texture_format(0x1Au);
    EXPECT_TRUE(f01.has_value() && f01->name == "a8" && f01->bpp == 8);
    EXPECT_TRUE(f01_mga.has_value() && f01_mga->name == "l8");
    EXPECT_TRUE(f1e.has_value() && f1e->name == "al88" && f1e->bpp == 16);
    EXPECT_TRUE(f1f.has_value() && f1f->name == "argb4444" && f1f->bpp == 16);
    EXPECT_TRUE(f1f_ddr.has_value() && f1f_ddr->name == "rgb565");
    EXPECT_TRUE(f1a.has_value() && f1a->name == "dxt5" && f1a->swap_16bit_words_on_be);
    EXPECT_TRUE(!afp::format::lookup_texture_format(0x3Du).has_value());

    std::vector<std::byte> tdxt(64u + 16u, std::byte{0});
    tdxt[0] = std::byte{'T'}; tdxt[1] = std::byte{'D'}; tdxt[2] = std::byte{'X'}; tdxt[3] = std::byte{'T'};

    tdxt[12] = std::byte{80};

    tdxt[16] = std::byte{4};
    tdxt[18] = std::byte{4};

    tdxt[20] = std::byte{0x1A};
    tdxt[44] = std::byte{3};
    const auto tdxt_res = afp::format::parse_tdxt(tdxt);
    EXPECT_TRUE(tdxt_res.ok());
    EXPECT_TRUE(tdxt_res.value->width == 4u && tdxt_res.value->height == 4u);
    EXPECT_TRUE(tdxt_res.value->format_id == 0x1Au);
    EXPECT_TRUE(tdxt_res.value->pixel_data_size == 16u);
    EXPECT_TRUE(tdxt_res.value->header_flags3 == 3u);
}

void test_ge2d_le_be_and_flags() {
    auto build_ge2d = [](bool big_endian, std::uint32_t file_flags, std::uint16_t last_index = 2u) {
        std::vector<std::byte> buf;
        auto pu16 = [&](std::uint16_t v) { if (big_endian) push_u16_be(buf, v); else push_u16_le(buf, v); };
        auto pu32 = [&](std::uint32_t v) { if (big_endian) push_u32_be(buf, v); else push_u32_le(buf, v); };
        auto pf32 = [&](float f) { if (big_endian) push_f32_be(buf, f); else push_f32_le(buf, f); };

        const bool has_bounds = (file_flags & 0x04u) != 0u;
        const std::uint32_t header_sz = has_bounds ? 0x44u : 0x34u;
        const std::uint32_t v_off = header_sz;
        const std::uint32_t uv_off = v_off + 24u;
        const std::uint32_t col_off = uv_off + 24u;
        const std::uint32_t lbl_off = col_off + 12u;
        const std::uint32_t prim_off = lbl_off + 4u;
        const std::uint32_t idx_off = prim_off + 16u;
        const std::uint32_t str_off = idx_off + 8u;
        const std::uint32_t total_sz = str_off + 8u;

        push_str(buf, big_endian ? "GE2D" : "D2EG");
        pu32(1u);
        pu32(2u);
        pu32(total_sz);
        pu32(file_flags);
        pu16(3u); pu16(3u); pu16(3u); pu16(1u); pu16(1u); pu16(0u);
        pu32(v_off); pu32(uv_off); pu32(col_off); pu32(lbl_off); pu32(prim_off);
        if (has_bounds) {
            pf32(-10.0f); pf32(50.0f); pf32(-5.0f); pf32(40.0f);
        }

        pf32(0.0f); pf32(0.0f);
        pf32(32.0f); pf32(0.0f);
        pf32(32.0f); pf32(16.0f);

        pf32(0.0f); pf32(0.0f);
        pf32(1.0f); pf32(0.0f);
        pf32(1.0f); pf32(1.0f);

        pu32(0xFF0000FFu); pu32(0x00FF00FFu); pu32(0x0000FFFFu);

        pu32(str_off);

        push_u8(buf, 4u);
        push_u8(buf, 0x0Fu);
        push_u8(buf, 0u);
        push_u8(buf, 0xFFu);
        pu16(3u);
        pu16(0u);
        pu32(0x804020FFu);
        pu32(idx_off);

        pu16(0u); pu16(1u); pu16(last_index);
        push_align4(buf);

        push_str(buf, "reg0");
        push_u8(buf, 0u);
        push_align4(buf);
        return buf;
    };

    const auto ge_le = build_ge2d(false, 0x04u | 0x20u);
    const auto res_le = afp::format::parse_ge2d(ge_le);
    EXPECT_TRUE(res_le.ok());
    EXPECT_TRUE(res_le.value->has_bounds_rect);
    EXPECT_TRUE((res_le.value->file_flags & 0x20u) != 0u);
    EXPECT_NEAR(res_le.value->bounds_lrtb[0], -10.0f, 1e-5f);
    EXPECT_NEAR(res_le.value->bounds_lrtb[1], 50.0f, 1e-5f);
    EXPECT_TRUE(res_le.value->vertices.size() == 3u);
    EXPECT_TRUE(res_le.value->primitives.size() == 1u);
    EXPECT_TRUE(res_le.value->primitives[0].region_label == "reg0");
    EXPECT_TRUE(res_le.value->primitives[0].indices.size() == 3u);

    const auto ge_be = build_ge2d(true, 0x20u);
    const auto res_be = afp::format::parse_ge2d(ge_be);
    EXPECT_TRUE(res_be.ok());
    EXPECT_TRUE(res_be.value->endian == afp::format::Endian::Big);
    EXPECT_TRUE(!res_be.value->has_bounds_rect);
    EXPECT_NEAR(res_be.value->bounds_lrtb[1], 32.0f, 1e-5f);
    EXPECT_NEAR(res_be.value->bounds_lrtb[3], 16.0f, 1e-5f);
    for (bool big_endian : {false, true}) {
        const auto malformed = build_ge2d(big_endian, 0u, 3u);
        EXPECT_TRUE(!afp::format::parse_ge2d(malformed).ok());
    }
}

void test_ifs_and_kbin_xml() {

    EXPECT_TRUE(afp::format::md5_hex("abc") == "900150983cd24fb0d6963f7d28e17f72");

    const std::string afp_name = "demo_clip";
    const std::string tex_name = "tex0";
    const std::string afp_hash = afp::format::md5_hex(afp_name);
    const std::string tex_hash = afp::format::md5_hex(tex_name);

    const std::string afplist_xml =
        "<afplist><afp name=\"demo_clip\"><geo __type=\"u16\">1</geo></afp></afplist>";
    const std::string texlist_xml =
        "<texturelist compress=\"avslz\">"
        "<texture name=\"canvas\" size=\"32 16\" format=\"argb8888rev\" filter=\"linear\">"
        "<image name=\"tex0\" uvrect=\"2 62 2 30\"><imgrect>0 64 0 32</imgrect></image>"
        "</texture></texturelist>";
    const std::string raw_tex_payload = "TEXTURE_PIXELS_TEXTURE_PIXELS_TEXTURE_PIXELS";
    const auto comp_tex = afp::format::compress_avslz_framed(afp::format::ByteSpan{
        reinterpret_cast<const std::byte*>(raw_tex_payload.data()),
        raw_tex_payload.size(),
    });

    const std::size_t off_afplist = 0;
    const std::size_t off_texlist = afplist_xml.size();
    const std::size_t off_texblob = off_texlist + texlist_xml.size();

    auto escape_ifs = [](std::string_view name) {
        std::string out;
        if (!name.empty() && name[0] >= '0' && name[0] <= '9') {
            out.push_back('_');
        }
        for (char c : name) {
            if (c == '.') out += "_E";
            else if (c == '_') out += "__";
            else out.push_back(c);
        }
        return out;
    };

    const std::string manifest_xml =
        "<imgfs>"
        "<afp>"
        "<afplist_Exml __type=\"3s32\">" + std::to_string(off_afplist) + " " + std::to_string(afplist_xml.size()) + " 0</afplist_Exml>"
        "</afp>"
        "<tex>"
        "<texturelist_Exml __type=\"3s32\">" + std::to_string(off_texlist) + " " + std::to_string(texlist_xml.size()) + " 0</texturelist_Exml>"
        "<" + escape_ifs(tex_hash) + " __type=\"3s32\">" + std::to_string(off_texblob) + " " + std::to_string(comp_tex.size()) + " 0</" + escape_ifs(tex_hash) + ">"
        "<canvas __type=\"3s32\">" + std::to_string(off_texblob) + " " + std::to_string(comp_tex.size()) + " 0</canvas>"
        "</tex>"
        "</imgfs>";

    std::vector<std::byte> ifs_buf;
    const std::uint32_t data_index = static_cast<std::uint32_t>(20u + manifest_xml.size());
    push_u32_be(ifs_buf, 0x6CAD8F89u);
    push_u16_be(ifs_buf, 1u);
    push_u16_be(ifs_buf, 0xFFFEu);
    push_u32_be(ifs_buf, 12345u);
    push_u32_be(ifs_buf, static_cast<std::uint32_t>(manifest_xml.size()));
    push_u32_be(ifs_buf, data_index);
    push_str(ifs_buf, manifest_xml);
    push_str(ifs_buf, afplist_xml);
    push_str(ifs_buf, texlist_xml);
    ifs_buf.insert(ifs_buf.end(), comp_tex.begin(), comp_tex.end());

    const auto ifs_res = afp::format::parse_ifs(ifs_buf);
    EXPECT_TRUE(ifs_res.ok());
    EXPECT_TRUE(ifs_res.value->afp_list.size() == 1u);
    EXPECT_TRUE(ifs_res.value->afp_list[0].name == "demo_clip");
    EXPECT_TRUE(ifs_res.value->texture_list.has_value());
    EXPECT_TRUE(ifs_res.value->texture_list->compress_avslz);
    const auto& canvas = ifs_res.value->texture_list->canvases.at(0);
    EXPECT_TRUE(canvas.size[0] == 32 && canvas.size[1] == 16);
    EXPECT_TRUE(canvas.images.at(0).has_uvrect && canvas.images.at(0).uvrect_2x[1] == 62);
    const auto* whole = ifs_res.value->find_entry(canvas.path);
    EXPECT_TRUE(whole && whole->is_avslz_compressed);
    const auto* tex_entry = ifs_res.value->find_entry("tex/tex0");
    EXPECT_TRUE(tex_entry != nullptr);
    EXPECT_TRUE(tex_entry->is_avslz_compressed);
    const auto ext_res = afp::format::extract_ifs_entry(ifs_buf, *tex_entry, true);
    EXPECT_TRUE(ext_res.ok());
    EXPECT_TRUE(
        std::string_view(reinterpret_cast<const char*>(ext_res.value->data()), ext_res.value->size()) ==
        raw_tex_payload);
    (void)afp_hash;
}

void test_bytecode_decoder() {

    std::vector<std::byte> bc;
    push_u8(bc, 0xFFu);
    push_u8(bc, 0x01u);
    push_u16_le(bc, 2u);
    push_u16_le(bc, 4u);
    push_u16_le(bc, 12u);

    push_u8(bc, 0x43u);
    push_u8(bc, 6u);
    push_u8(bc, 0x00u);
    push_u8(bc, 0x07u); push_i32_be(bc, -42);
    push_u8(bc, 0x08u); push_u8(bc, 0u);
    push_u8(bc, 0x11u); push_u8(bc, 5u); push_u8(bc, 1u);
    push_u8(bc, 0x27u); push_u8(bc, 0x33u);
    push_u8(bc, 0x37u); push_i8(bc, -5);

    push_u8(bc, 0x3Fu); push_u8(bc, 2u); push_u8(bc, 1u); push_u8(bc, 2u);

    push_u8(bc, 0x1Eu);

    push_u8(bc, 0x47u); push_u8(bc, 0x03u); push_u16_be(bc, 12u);

    push_u8(bc, 0x44u); push_i16_be(bc, 2);

    push_u8(bc, 0x49u); push_u8(bc, 0u); push_i16_be(bc, 0);

    push_u8(bc, 0x00u);
    push_u8(bc, 0xAAu);
    push_u8(bc, 0xBBu);

    auto resolver = [](std::uint16_t ref) -> std::string {
        if (ref == 4u) return "foo";
        if (ref == 12u) return "bar";
        return "";
    };

    const auto res = afp::format::decode_bytecode(bc, afp::Dialect::ap2_modern(), resolver);
    EXPECT_TRUE(res.ok());
    EXPECT_TRUE(res.value->is_ap2_bytecode);
    EXPECT_TRUE(res.value->instructions.size() == 7u);
    EXPECT_TRUE(res.value->bytes_consumed == bc.size() - 2u);
    const auto& push_inst = res.value->instructions[0];
    EXPECT_TRUE(push_inst.opcode == 0x43u && push_inst.push_items.size() == 6u);
    EXPECT_TRUE(push_inst.push_items[1].int_value == -42);
    EXPECT_TRUE(push_inst.push_items[2].resolved_string == "foo");
    EXPECT_TRUE(push_inst.push_items[3].builtin_symbol_id == 0x105u);
    EXPECT_TRUE(push_inst.push_items[3].resolved_string == "bar");
    EXPECT_TRUE(push_inst.push_items[4].builtin_symbol_id == 0x833u);
    EXPECT_TRUE(push_inst.push_items[5].int_value == -5);
    EXPECT_TRUE(res.value->instructions[3].goto_frame == 12u);

    std::vector<std::byte> alias14;
    push_u8(alias14, 0xFFu); push_u8(alias14, 0x00u);
    push_u8(alias14, 0x43u); push_u8(alias14, 1u);
    push_u8(alias14, 0x14u); push_u8(alias14, 2u); push_u8(alias14, 0u);
    push_u8(alias14, 0x00u);
    EXPECT_TRUE(!afp::format::decode_bytecode(alias14, afp::Dialect::ap2_modern()).ok());
    EXPECT_TRUE(afp::format::decode_bytecode(alias14, afp::Dialect::ap2_legacy()).ok());
}

void test_ap2_place_object_and_tags() {

    std::vector<std::byte> strtab(20u, std::byte{0});
    strtab[4] = std::byte{'h'}; strtab[5] = std::byte{'e'}; strtab[6] = std::byte{'r'}; strtab[7] = std::byte{'o'};
    strtab[12] = std::byte{'i'}; strtab[13] = std::byte{'n'}; strtab[14] = std::byte{'s'}; strtab[15] = std::byte{'t'}; strtab[16] = std::byte{'0'};
    for (std::size_t i = 0; i < strtab.size(); ++i) {
        const auto v = std::to_integer<std::uint8_t>(strtab[i]);
        strtab[i] = static_cast<std::byte>(static_cast<std::uint8_t>(v + ((0x80u + i) & 0xFFu)));
    }

    std::vector<std::byte> flt_block;
    push_u16_le(flt_block, 2u);
    const std::uint16_t rec0_off = 8u;
    const std::uint16_t rec1_off = 20u;
    const std::uint16_t flt_total = static_cast<std::uint16_t>(rec1_off + 88u);
    push_u16_le(flt_block, flt_total);
    push_u16_le(flt_block, rec0_off);
    push_u16_le(flt_block, rec1_off);

    push_u8(flt_block, 1u); push_u8(flt_block, 0u); push_u8(flt_block, 0u); push_u8(flt_block, 0u);
    push_i32_le(flt_block, 4 * 65536);
    push_i32_le(flt_block, 8 * 65536);

    push_u8(flt_block, 6u); push_u8(flt_block, 0u); push_u8(flt_block, 101u); push_u8(flt_block, 0u);
    for (int i = 0; i < 20; ++i) {
        push_i32_le(flt_block, (i % 6 == 0) ? 65536 : 0);
    }
    push_i16_le(flt_block, -30);
    push_i8(flt_block, 50);
    push_i8(flt_block, -25);
    EXPECT_TRUE(flt_block.size() == flt_total);

    std::vector<std::byte> po;
    const std::uint32_t flags1 =
        0x80000000u |
        0x00000004u |
        0x00000008u |
        0x00000002u |
        0x00000020u |
        0x00000040u |
        0x00020000u |
        0x00000400u |
        0x00002000u |
        0x00010000u |
        0x01000000u |
        0x02000000u |
        0x00100000u |
        0x00200000u |
        0x20000000u;
    const std::uint32_t flags2 =
        0x01u |
        0x04u |
        0x08u |
        0x20u |
        0x40u;

    push_u32_le(po, flags1);
    push_u16_le(po, 10u);
    push_u16_le(po, 77u);
    push_u32_le(po, flags2);

    push_u16_le(po, 3u);
    push_u16_le(po, 12u);
    push_u16_le(po, 25u);
    push_u8(po, 79u);
    push_align4(po);

    push_i32_le(po, 200);
    push_i32_le(po, -400);
    push_u32_le(po, 0xFF8040CCu);

    po.insert(po.end(), flt_block.begin(), flt_block.end());

    push_i32_le(po, 1000);
    push_i32_le(po, 2000);
    push_u32_le(po, 0x12345678u);
    push_u16_le(po, 0xABCDu);
    push_align4(po);

    push_i16_le(po, 90); push_i8(po, 20); push_i8(po, -10);

    push_u32_le(po, 0x7u);
    for (int i = 0; i < 8; ++i) push_u8(po, 0xEEu);

    push_u32_le(po, (1u << 0u) | (1u << 2u));
    push_u16_le(po, 0x00u); push_i16_le(po, 3);
    push_i16_le(po, 0); push_i16_le(po, 0);
    push_i16_le(po, 200); push_i16_le(po, 0);
    push_i16_le(po, 200); push_i16_le(po, 200);
    push_u16_le(po, 0x11u); push_i16_le(po, 1);
    push_i32_le(po, 40); push_i32_le(po, 60);
    push_i32_le(po, 20); push_i32_le(po, 20);
    push_i32_le(po, 60); push_i32_le(po, 80);

    push_u16_le(po, 9u); push_i16_le(po, 16); push_i16_le(po, 32);
    push_align4(po);

    push_u32_le(po, 0x7u);
    push_u32_le(po, 1u);
    push_u16_le(po, 0x00u); push_i16_le(po, 3);
    push_i16_le(po, 0); push_i16_le(po, 0);
    push_i16_le(po, 40); push_i16_le(po, 0);
    push_i16_le(po, 40); push_i16_le(po, 40);
    push_u32_le(po, 1u);
    push_u32_le(po, 0xFF0000FFu);
    push_u8(po, 0u);

    std::vector<std::byte> ap2;
    const std::uint32_t strtab_off = 56u;
    const std::uint32_t root_off = static_cast<std::uint32_t>(strtab_off + strtab.size());

    std::vector<std::byte> blk;
    const std::uint32_t frames_rel = 24u;
    const std::uint32_t tags_rel = 28u;
    push_u16_le(blk, 0u);
    push_u16_le(blk, 0u);
    push_u32_le(blk, 1u);
    push_u32_le(blk, 2u);
    push_u32_le(blk, 24u);
    push_u32_le(blk, frames_rel);
    push_u32_le(blk, tags_rel);

    push_u32_le(blk, (2u << 20u) | 0u);

    push_u32_le(blk, (0x84u << 22u) | 4u);
    push_u16_le(blk, 0u); push_u16_le(blk, 5u);

    push_u32_le(blk, (0x7Fu << 22u) | static_cast<std::uint32_t>(po.size()));
    blk.insert(blk.end(), po.begin(), po.end());
    push_align4(blk);

    const std::uint32_t total_len = static_cast<std::uint32_t>(root_off + blk.size());

    push_u8(ap2, 11u);
    push_u8(ap2, static_cast<std::uint8_t>('2' | 0x80u));
    push_u8(ap2, static_cast<std::uint8_t>('P' | 0x80u));
    push_u8(ap2, static_cast<std::uint8_t>('A' | 0x80u));
    push_u32_le(ap2, total_len);
    push_u16_le(ap2, 0x200u);
    push_u16_le(ap2, 4u);
    push_u32_le(ap2, 0x3u);
    push_u16_le(ap2, 0u); push_u16_le(ap2, 1280u); push_u16_le(ap2, 0u); push_u16_le(ap2, 720u);
    push_i32_le(ap2, 60 * 1024);
    push_u32_le(ap2, 0xFF000000u);
    push_u16_le(ap2, 0u);
    push_i16_le(ap2, 0);
    push_u32_le(ap2, root_off);
    push_u32_le(ap2, 0u);
    push_u32_le(ap2, 0u);
    push_u32_le(ap2, strtab_off);
    push_u32_le(ap2, static_cast<std::uint32_t>(strtab.size()));
    ap2.insert(ap2.end(), strtab.begin(), strtab.end());
    ap2.insert(ap2.end(), blk.begin(), blk.end());

    const auto res = afp::format::parse_ap2(ap2, {}, afp::Dialect::pes_compat());
    EXPECT_TRUE(res.ok());
    const auto& mv = *res.value;
    EXPECT_TRUE(mv.string_table_was_obfuscated);
    EXPECT_TRUE(mv.header.container_version == 11u);
    EXPECT_TRUE(mv.header.exported_name == "hero");
    EXPECT_NEAR(mv.header.fps, 60.0f, 1e-4f);
    EXPECT_TRUE(mv.root.tags.size() == 2u);

    const auto* shp = std::get_if<afp::format::Ap2ShapeTag>(&mv.root.tags[0].payload);
    EXPECT_TRUE(shp != nullptr && shp->shape_reference == "hero_shape5");

    const auto* place = std::get_if<afp::format::Ap2PlaceObjectTag>(&mv.root.tags[1].payload);
    EXPECT_TRUE(place != nullptr);
    EXPECT_TRUE(place->unhandled_flags == 0u);
    EXPECT_TRUE(place->name == "inst0");
    EXPECT_TRUE(place->clip_depth == 25u);
    EXPECT_TRUE(place->blend == 79u);
    EXPECT_NEAR(place->transform_2d.tx, 10.0f, 1e-4f);
    EXPECT_NEAR(place->transform_2d.ty, -20.0f, 1e-4f);
    EXPECT_TRUE(place->dummy_class_id == 0x12345678u);
    EXPECT_NEAR(place->rotation_origin[0], 0.0f, 1e-5f);
    EXPECT_NEAR(place->rotation_origin[1], 0.0f, 1e-5f);
    EXPECT_TRUE(place->class_name_or_unk == 0xABCDu);
    EXPECT_TRUE(place->pes_flag_0x200000);
    EXPECT_TRUE(place->filters.size() == 2u);
    EXPECT_TRUE(place->filters[0].spec.kind == afp::render::FilterKind::Blur);
    EXPECT_NEAR(place->filters[0].spec.blur_x, 4.0f, 1e-4f);
    EXPECT_TRUE(place->filters[1].is_hybrid_color_matrix_hsv);
    EXPECT_TRUE(place->filters[1].effective_type == 101u);
    EXPECT_NEAR(place->filters[1].spec.hsv_hue, 330.0f, 1e-4f);
    EXPECT_NEAR(place->filters[1].spec.hsv_saturation, 50.0f, 1e-4f);
    EXPECT_NEAR(place->filters[1].spec.hsv_value, -25.0f, 1e-4f);
    EXPECT_TRUE(place->hsl_shift.has_value() && place->hsl_shift->hue == 90 && place->hsl_shift->mono);
    EXPECT_TRUE(place->discarded_flags2_0x4_mask == 0x7u);
    EXPECT_TRUE(place->vector_mask.size() == 2u);
    EXPECT_TRUE(place->vector_mask[0].slot == 0u && place->vector_mask[0].anchors.size() == 3u);
    EXPECT_TRUE(place->vector_mask[1].slot == 2u && place->vector_mask[1].has_bezier_handles);
    EXPECT_NEAR(place->vector_mask[1].anchors[0].x, 2.0f, 1e-4f);
    EXPECT_TRUE(place->image_placement.has_value() && place->image_placement->src_id == 9u);
    EXPECT_TRUE(place->colored_vector_mask.has_value());
    EXPECT_TRUE(place->colored_vector_mask->contours.size() == 1u);
    EXPECT_TRUE(place->colored_vector_mask->palette.size() == 1u);
    EXPECT_TRUE(place->colored_vector_mask->slot_color_indices.size() == 1u);

    const std::size_t blend_pos = root_off + tags_rel + 4u + 4u + 4u + 12u + 6u;
    ap2[blend_pos] = std::byte{20u};
    const auto bad_blend_res = afp::format::parse_ap2(ap2, {}, afp::Dialect::pes_compat());
    EXPECT_TRUE(!bad_blend_res.ok());
    EXPECT_TRUE(bad_blend_res.error.code == afp::ErrorCode::CorruptData);
}

void test_vm_and_container_probe() {
    const std::array<std::byte, 8> ifs_header{
        std::byte{0x6C}, std::byte{0xAD}, std::byte{0x8F}, std::byte{0x89},
        std::byte{0x00}, std::byte{0x00}, std::byte{0x00}, std::byte{0x03},
    };
    const auto probe = afp::format::probe_container(ifs_header);
    EXPECT_TRUE(probe.kind == afp::format::ContainerKind::IfsArchive);
    EXPECT_TRUE(probe.byte_size == 8u);

    const auto empty_res = afp::format::inspect_package({});
    EXPECT_TRUE(!empty_res.ok());
    EXPECT_TRUE(empty_res.error.code == afp::ErrorCode::UnexpectedEof);

    afp::vm::VirtualMachine vm;
    vm.push(afp::vm::Value{42.0});
    const auto popped = vm.pop();
    EXPECT_TRUE(popped.ok());
    EXPECT_NEAR(popped.value->to_number(), 42.0, 1e-9);
    EXPECT_TRUE(!vm.pop().ok());
    EXPECT_TRUE(vm.state() == afp::vm::VmState::Faulted);
    vm.reset();
    EXPECT_TRUE(vm.state() == afp::vm::VmState::Idle);
}

struct TestStrings {
    std::vector<std::byte> table{std::byte{0}, std::byte{0}, std::byte{0}, std::byte{0}};
    std::map<std::string, std::uint16_t> refs;

    std::uint16_t add(std::string_view s) {
        const std::string key(s);
        const auto it = refs.find(key);
        if (it != refs.end()) return it->second;
        push_align4(table);
        const auto off = static_cast<std::uint32_t>(table.size());
        push_str(table, s);
        push_u8(table, 0u);
        const auto packed = afp::format::encode_packed_string_ref(off);
        const std::uint16_t ref = packed.ok() ? *packed.value : 0u;
        refs.emplace(key, ref);
        return ref;
    }

    [[nodiscard]] std::string resolve(std::uint16_t ref) const {
        const std::uint32_t off = afp::format::decode_packed_string_ref(ref);
        if (off == 0u || off >= table.size()) return {};
        std::string out;
        for (std::size_t i = off; i < table.size() && table[i] != std::byte{0}; ++i) {
            out.push_back(std::to_integer<char>(table[i]));
        }
        return out;
    }

    [[nodiscard]] std::vector<std::byte> obfuscated() const {
        auto out = table;
        for (std::size_t i = 0; i < out.size(); ++i) {
            const auto v = std::to_integer<std::uint8_t>(out[i]);
            out[i] = static_cast<std::byte>(static_cast<std::uint8_t>(v + ((0x80u + i) & 0xFFu)));
        }
        return out;
    }
};

struct TestBlock {
    std::vector<std::byte> tags;
    std::vector<std::uint32_t> frames;
    std::vector<std::pair<std::uint16_t, std::uint16_t>> labels;
    std::uint32_t tag_count = 0;
    std::uint32_t frame_start = 0;

    void tag(std::uint16_t id, const std::vector<std::byte>& payload) {
        push_u32_le(tags, (static_cast<std::uint32_t>(id) << 22u) |
                              static_cast<std::uint32_t>(payload.size()));
        tags.insert(tags.end(), payload.begin(), payload.end());
        push_align4(tags);
        ++tag_count;
    }

    void end_frame() {
        frames.push_back(((tag_count - frame_start) << 20u) | frame_start);
        frame_start = tag_count;
    }

    [[nodiscard]] std::vector<std::byte> finish() const {
        std::vector<std::byte> out;
        const std::uint32_t labels_rel = 24u;
        const std::uint32_t frames_rel =
            labels_rel + static_cast<std::uint32_t>(labels.size()) * 4u;
        const std::uint32_t tags_rel =
            frames_rel + static_cast<std::uint32_t>(frames.size()) * 4u;
        push_u16_le(out, labels.empty() ? 0u : 0x4u);
        push_u16_le(out, static_cast<std::uint16_t>(labels.size()));
        push_u32_le(out, static_cast<std::uint32_t>(frames.size()));
        push_u32_le(out, tag_count);
        push_u32_le(out, labels_rel);
        push_u32_le(out, frames_rel);
        push_u32_le(out, tags_rel);
        for (const auto& [f, r] : labels) {
            push_u16_le(out, f);
            push_u16_le(out, r);
        }
        for (const auto w : frames) push_u32_le(out, w);
        out.insert(out.end(), tags.begin(), tags.end());
        return out;
    }
};

struct PlaceOpts {
    bool update = false;
    bool has_char = true;
    std::uint16_t char_id = 0;
    std::uint16_t object_id = 0;
    std::optional<std::uint16_t> name_ref;
    bool transform = false;
    float a = 1.0f, b = 0.0f, c = 0.0f, d = 1.0f, tx = 0.0f, ty = 0.0f;
    std::optional<std::uint8_t> blend;
    std::optional<std::uint16_t> clip_depth;
    std::optional<std::uint32_t> mul_rgba;
    std::optional<std::uint32_t> add_rgba;
    std::optional<std::array<int, 3>> hsl;
    bool mono = false;
    std::vector<std::byte> filter_block;
    std::vector<std::byte> vector_mask_payload;
    std::vector<std::byte> colored_mask_payload;
};

[[nodiscard]] std::vector<std::byte> build_place(std::uint16_t depth, const PlaceOpts& o) {
    std::uint32_t f1 = 0;
    if (o.update) f1 |= 0x1u;
    if (o.has_char) f1 |= 0x2u;
    if (o.transform) f1 |= 0x4u | 0x100u | 0x200u | 0x400u;
    if (o.name_ref.has_value()) f1 |= 0x20u;
    if (o.blend.has_value()) f1 |= 0x20000u;
    if (o.clip_depth.has_value()) f1 |= 0x40u;
    if (o.mul_rgba.has_value()) f1 |= 0x2000u;
    if (o.add_rgba.has_value()) f1 |= 0x4000u;
    if (!o.filter_block.empty()) f1 |= 0x10000u;
    if (o.hsl.has_value()) f1 |= 0x20000000u;
    std::uint32_t f2 = 0;
    if (o.mono) f2 |= 0x1u;
    if (!o.vector_mask_payload.empty()) f2 |= 0x8u;
    if (!o.colored_mask_payload.empty()) f2 |= 0x40u;
    if (f2 != 0u) f1 |= 0x80000000u;

    std::vector<std::byte> p;
    push_u32_le(p, f1);
    push_u16_le(p, depth);
    push_u16_le(p, o.object_id);
    if (f2 != 0u) push_u32_le(p, f2);
    if (o.has_char) push_u16_le(p, o.char_id);
    if (o.name_ref.has_value()) push_u16_le(p, *o.name_ref);
    if (o.clip_depth.has_value()) push_u16_le(p, *o.clip_depth);
    if (o.blend.has_value()) push_u8(p, *o.blend);
    push_align4(p);
    if (o.transform) {
        push_i32_le(p, static_cast<std::int32_t>(o.a * 1024.0f));
        push_i32_le(p, static_cast<std::int32_t>(o.d * 1024.0f));
        push_i32_le(p, static_cast<std::int32_t>(o.b * 1024.0f));
        push_i32_le(p, static_cast<std::int32_t>(o.c * 1024.0f));
        push_i32_le(p, static_cast<std::int32_t>(o.tx * 20.0f));
        push_i32_le(p, static_cast<std::int32_t>(o.ty * 20.0f));
    }
    if (o.mul_rgba.has_value()) push_u32_le(p, *o.mul_rgba);
    if (o.add_rgba.has_value()) push_u32_le(p, *o.add_rgba);
    p.insert(p.end(), o.filter_block.begin(), o.filter_block.end());
    push_align4(p);
    if (o.hsl.has_value()) {
        push_i16_le(p, static_cast<std::int16_t>((*o.hsl)[0]));
        push_i8(p, static_cast<std::int8_t>((*o.hsl)[1]));
        push_i8(p, static_cast<std::int8_t>((*o.hsl)[2]));
    }
    p.insert(p.end(), o.vector_mask_payload.begin(), o.vector_mask_payload.end());
    if (!o.colored_mask_payload.empty()) {
        push_align4(p);
        p.insert(p.end(), o.colored_mask_payload.begin(), o.colored_mask_payload.end());
    }
    return p;
}

[[nodiscard]] std::vector<std::byte> shape_def(std::uint16_t shape_id) {
    std::vector<std::byte> p;
    push_u16_le(p, 0u);
    push_u16_le(p, shape_id);
    return p;
}

[[nodiscard]] std::vector<std::byte> sprite_def(std::uint16_t sprite_id, const std::vector<std::byte>& block) {
    std::vector<std::byte> p;
    push_u16_le(p, 0u);
    push_u16_le(p, sprite_id);
    p.insert(p.end(), block.begin(), block.end());
    return p;
}

[[nodiscard]] std::vector<std::byte> remove_tag(std::uint16_t object_id, std::uint16_t depth) {
    std::vector<std::byte> p;
    push_u16_le(p, object_id);
    push_u16_le(p, depth);
    return p;
}

[[nodiscard]] std::vector<std::byte> assemble_movie(
    TestStrings& ts, std::string_view export_name, float fps, const std::vector<std::byte>& root,
    std::uint16_t initializer_character = 0, std::span<const std::byte> initializer = {}) {
    const std::uint16_t name_ref = ts.add(export_name);
    const auto strtab = ts.obfuscated();
    const std::uint32_t strtab_off = initializer.empty() ? 56u : 60u;
    const std::uint32_t root_off = strtab_off + static_cast<std::uint32_t>(strtab.size());
    const std::uint32_t init_off = root_off + static_cast<std::uint32_t>(root.size());
    const std::uint32_t total = initializer.empty() ? init_off
        : init_off + 16u + static_cast<std::uint32_t>(initializer.size());
    std::vector<std::byte> m;
    push_u8(m, 10u);
    push_u8(m, static_cast<std::uint8_t>('2' | 0x80u));
    push_u8(m, static_cast<std::uint8_t>('P' | 0x80u));
    push_u8(m, static_cast<std::uint8_t>('A' | 0x80u));
    push_u32_le(m, total);
    push_u16_le(m, 0x200u);
    push_u16_le(m, name_ref);
    push_u32_le(m, initializer.empty() ? 0x2u : 0x6u);
    push_u16_le(m, 0u); push_u16_le(m, 1280u); push_u16_le(m, 0u); push_u16_le(m, 720u);
    push_i32_le(m, static_cast<std::int32_t>(fps * 1024.0f));
    push_u32_le(m, 0u);
    push_u16_le(m, 0u);
    push_i16_le(m, 0);
    push_u32_le(m, root_off);
    push_u32_le(m, 0u);
    push_u32_le(m, 0u);
    push_u32_le(m, strtab_off);
    push_u32_le(m, static_cast<std::uint32_t>(strtab.size()));
    if (!initializer.empty()) push_u32_le(m, init_off);
    m.insert(m.end(), strtab.begin(), strtab.end());
    m.insert(m.end(), root.begin(), root.end());
    if (!initializer.empty()) {
        push_u16_le(m, 0); push_u16_le(m, 1);
        push_u16_le(m, initializer_character); push_u16_le(m, 0);
        push_u32_le(m, 16); push_u32_le(m, static_cast<std::uint32_t>(initializer.size()));
        m.insert(m.end(), initializer.begin(), initializer.end());
    }
    return m;
}

struct Bc {
    TestStrings* strings = nullptr;
    std::vector<std::byte> ops;
    std::vector<std::uint16_t> pool;
    std::map<std::string, std::size_t> pool_idx;
    std::map<std::string, std::size_t> labels;
    std::vector<std::pair<std::size_t, std::string>> patches;

    explicit Bc(TestStrings* ts) : strings(ts) {}

    void op(std::uint8_t o) { push_u8(ops, o); }

    std::uint8_t pool_ref(std::string_view s) {
        const std::string key(s);
        const auto it = pool_idx.find(key);
        if (it != pool_idx.end()) return static_cast<std::uint8_t>(it->second);
        pool.push_back(strings->add(s));
        pool_idx[key] = pool.size() - 1u;
        return static_cast<std::uint8_t>(pool.size() - 1u);
    }

    void push_i32(std::int32_t v) { op(0x43u); push_u8(ops, 1u); push_u8(ops, 0x07u); push_i32_be(ops, v); }
    void push_f32(float f) { op(0x43u); push_u8(ops, 1u); push_u8(ops, 0x01u); push_f32_be(ops, f); }
    void push_bool(bool v) { op(0x43u); push_u8(ops, 1u); push_u8(ops, v ? 0x05u : 0x06u); }
    void push_null() { op(0x43u); push_u8(ops, 1u); push_u8(ops, 0x02u); }
    void push_undef() { op(0x43u); push_u8(ops, 1u); push_u8(ops, 0x03u); }
    void push_str(std::string_view s) { op(0x43u); push_u8(ops, 1u); push_u8(ops, 0x08u); push_u8(ops, pool_ref(s)); }
    void push_reg(std::uint8_t r) { op(0x43u); push_u8(ops, 1u); push_u8(ops, 0x04u); push_u8(ops, r); }
    void push_this() { op(0x43u); push_u8(ops, 1u); push_u8(ops, 0x0Cu); }
    void push_root() { op(0x43u); push_u8(ops, 1u); push_u8(ops, 0x0Du); }
    void push_parent() { op(0x43u); push_u8(ops, 1u); push_u8(ops, 0x0Eu); }
    void push_builtin(std::uint16_t base, std::uint8_t off) {
        struct BaseType { std::uint16_t base; std::uint8_t type; };
        static constexpr BaseType kBaseTypes[] = {
            {0x100u, 0x10u}, {0x200u, 0x19u}, {0x300u, 0x13u}, {0x400u, 0x16u},
            {0x500u, 0x1Cu}, {0x600u, 0x1Fu}, {0x700u, 0x24u}, {0x800u, 0x27u},
            {0x900u, 0x2Au}, {0xA00u, 0x2Du}, {0xB00u, 0x30u}, {0xC00u, 0x34u},
            {0xD00u, 0x38u},
        };
        std::uint8_t type = 0x10u;
        for (const auto& bt : kBaseTypes) {
            if (bt.base == base) type = bt.type;
        }
        op(0x43u); push_u8(ops, 1u); push_u8(ops, type); push_u8(ops, off);
    }

    void store_reg(std::initializer_list<std::uint8_t> regs) {
        op(0x3Fu);
        push_u8(ops, static_cast<std::uint8_t>(regs.size()));
        for (std::uint8_t r : regs) push_u8(ops, r);
    }
    void store_reg2(std::uint8_t r) { op(0x4Au); push_u8(ops, r); }
    void init_reg(std::initializer_list<std::uint8_t> regs) {
        op(0x4Bu);
        push_u8(ops, static_cast<std::uint8_t>(regs.size()));
        for (std::uint8_t r : regs) push_u8(ops, r);
    }
    void add_num_reg(std::uint8_t r, std::int8_t amt) { op(0x4Cu); push_u8(ops, r); push_i8(ops, amt); }

    void label(std::string_view name) { labels[std::string(name)] = ops.size(); }
    void jump(std::string_view target) {
        op(0x44u);
        patches.emplace_back(ops.size(), std::string(target));
        push_i16_be(ops, 0);
    }
    void if_(std::string_view target) {
        op(0x46u);
        patches.emplace_back(ops.size(), std::string(target));
        push_i16_be(ops, 0);
    }
    void if2(std::uint8_t subtype, std::string_view target) {
        op(0x49u); push_u8(ops, subtype);
        patches.emplace_back(ops.size(), std::string(target));
        push_i16_be(ops, 0);
    }

    void goto_frame2(std::uint8_t flags, std::uint16_t frame) {
        op(0x47u); push_u8(ops, flags); push_u16_be(ops, frame);
    }

    void define_function(std::string_view name, const Bc& body) {
        op(0x40u);
        push_u16_be(ops, 0u);
        push_u16_be(ops, name.empty() ? 0u : strings->add(name));
        push_u16_be(ops, 0u);
        push_u8(ops, 0u);
        const auto body_bytes = body.finish();
        push_u16_be(ops, static_cast<std::uint16_t>(body_bytes.size()));
        ops.insert(ops.end(), body_bytes.begin(), body_bytes.end());
    }

    void end() { op(0x00u); }

    [[nodiscard]] std::vector<std::byte> finish() const {
        std::vector<std::byte> out;
        push_u8(out, 0xFFu);
        push_u8(out, pool.empty() ? 0u : 0x01u);
        if (!pool.empty()) {
            push_u16_le(out, static_cast<std::uint16_t>(pool.size()));
            for (std::uint16_t r : pool) push_u16_le(out, r);
        }
        auto patched = ops;
        for (const auto& [pos, target] : patches) {
            const auto lit = labels.find(target);
            const std::int16_t rel = lit != labels.end()
                ? static_cast<std::int16_t>(static_cast<std::ptrdiff_t>(lit->second) -
                                            static_cast<std::ptrdiff_t>(pos) - 2)
                : 0;
            patched[pos] = static_cast<std::byte>(static_cast<std::uint8_t>((rel >> 8) & 0xFF));
            patched[pos + 1u] = static_cast<std::byte>(static_cast<std::uint8_t>(rel & 0xFF));
        }
        out.insert(out.end(), patched.begin(), patched.end());
        return out;
    }
};

struct TestHost : afp::host::HostInterface {
    std::vector<std::string> traces;
    std::vector<std::string> set_frames;
    std::vector<std::string> logs;
    std::map<std::string, std::uint64_t> textures;
    std::map<std::string, afp::host::TextureOverride> overrides;
    std::map<std::uint64_t, afp::host::TextureOverride> clip_overrides;
    int custom_calls = 0;

    void on_event(std::string_view name, std::string_view payload) override {
        if (name == "trace") traces.emplace_back(payload);
        if (name == "set_set_frame") set_frames.emplace_back(payload);
    }
    void on_log(int, std::string_view message) override { logs.emplace_back(message); }
    [[nodiscard]] std::optional<std::uint64_t> resolve_texture(std::string_view name) override {
        const auto it = textures.find(std::string(name));
        if (it != textures.end()) return it->second;
        return std::nullopt;
    }
    [[nodiscard]] std::optional<afp::host::TextureOverride> texture_override(std::string_view name) override {
        const auto it = overrides.find(std::string(name));
        if (it != overrides.end()) return it->second;
        return std::nullopt;
    }
    [[nodiscard]] std::optional<afp::host::TextureOverride> clip_texture_override(std::uint64_t handle) override {
        const auto it = clip_overrides.find(handle);
        if (it != clip_overrides.end()) return it->second;
        return std::nullopt;
    }
    bool call_builtin(
        std::uint16_t id, std::uint64_t, const std::vector<afp::vm::Value>& args,
        afp::vm::Value& result) override {
        if (id == 0x901u) {
            ++custom_calls;
            result = afp::vm::Value{args.empty() ? 0.0 : args[0].to_number() * 2.0};
            return true;
        }
        return false;
    }
};

[[nodiscard]] afp::format::StringRefResolver test_resolver(const TestStrings& ts) {
    return [&ts](std::uint16_t ref) -> std::string { return ts.resolve(ref); };
}

void test_value_compact_and_coercion() {
    using afp::vm::Value;
    EXPECT_TRUE(sizeof(Value) <= 24u);

    EXPECT_TRUE(Value{}.is_undefined());
    EXPECT_TRUE(Value{afp::vm::Null{}}.is_null());
    EXPECT_TRUE(Value::nan().is_nan());
    EXPECT_TRUE(Value{true}.is_bool());
    EXPECT_TRUE(Value{std::int32_t{7}}.is_int());
    EXPECT_TRUE(Value{std::int64_t{1ll << 40}}.is_number());
    EXPECT_TRUE(Value{1.5f}.is_number());
    EXPECT_TRUE(Value{2.5}.is_number());
    EXPECT_TRUE(Value{std::string("s")}.is_string());
    EXPECT_TRUE(Value{afp::vm::ClipHandle{9}}.is_clip());
    EXPECT_TRUE(Value::builtin(0x440).is_builtin());

    EXPECT_NEAR(Value{std::string("12")}.to_number(), 12.0, 1e-9);
    EXPECT_NEAR(Value{std::string("")}.to_number(), 0.0, 1e-9);
    EXPECT_TRUE(std::isnan(Value{std::string("abc")}.to_number()));
    EXPECT_NEAR(Value{afp::vm::Null{}}.to_number(), 0.0, 1e-9);
    EXPECT_TRUE(std::isnan(Value{}.to_number()));
    EXPECT_NEAR(Value{std::string("0x10")}.to_number(), 16.0, 1e-9);

    EXPECT_TRUE(Value{1.0}.to_string() == "1");
    EXPECT_TRUE(Value{2.5}.to_string() == "2.5");
    EXPECT_TRUE(Value{true}.to_string() == "true");
    EXPECT_TRUE(Value{afp::vm::Null{}}.to_string() == "null");
    EXPECT_TRUE(Value::nan().to_string() == "NaN");
    EXPECT_TRUE(Value{}.to_string() == "undefined");

    EXPECT_TRUE(!Value{}.to_bool());
    EXPECT_TRUE(!Value{0.0}.to_bool());
    EXPECT_TRUE(Value{std::string("x")}.to_bool());
    EXPECT_TRUE(!Value{std::string("")}.to_bool());

    EXPECT_TRUE(Value{1}.strict_equals(Value{1.0}));
    EXPECT_TRUE(!Value{1}.strict_equals(Value{std::string("1")}));
    EXPECT_TRUE(Value{1}.loose_equals(Value{std::string("1")}));
    EXPECT_TRUE(Value{afp::vm::Null{}}.loose_equals(Value{}));
    EXPECT_TRUE(!Value::nan().strict_equals(Value::nan()));
    EXPECT_TRUE(Value{std::string("a")}.strict_equals(Value{std::string("a")}));

    EXPECT_TRUE(Value::to_int32(4294967296.0 + 5.0) == 5);
    EXPECT_TRUE(Value::to_int32(-1.0) == -1);
    EXPECT_TRUE(Value{1}.type_name() == std::string("number"));
    EXPECT_TRUE(Value{afp::vm::ClipHandle{1}}.type_name() == std::string("movieclip"));
}

void test_vm_strict_nine_opcodes() {
    TestStrings ts;
    TestHost host;
    TestBlock root;
    root.tag(0x84u, shape_def(5));
    PlaceOpts po;
    po.char_id = 5;
    po.name_ref = ts.add("hero");
    root.tag(0x7Fu, build_place(1, po));

    Bc bc(&ts);

    bc.push_this(); bc.push_str("score"); bc.push_i32(42); bc.op(0x2Fu);

    bc.push_str("score"); bc.op(0x0Eu); bc.store_reg({3}); bc.op(0x0Du);

    bc.push_this(); bc.push_str("_x"); bc.push_reg(3); bc.op(0x2Fu);

    bc.op(0x27u);

    bc.push_builtin(0x400u, 0x40u); bc.push_i32(0); bc.op(0x1Eu);

    bc.goto_frame2(0x03u, 2u);

    bc.op(0x0Du); bc.op(0x0Du);
    bc.end();
    root.tag(0x7Au, bc.finish());
    root.end_frame();
    root.end_frame();
    root.end_frame();

    const auto movie_bytes = assemble_movie(ts, "strict", 60.0f, root.finish());
    const auto parsed = afp::format::parse_ap2(movie_bytes, {}, afp::Dialect::ap2_modern());
    EXPECT_TRUE(parsed.ok());
    afp::stage::Stage stage(afp::Dialect::ap2_modern(), &host);
    EXPECT_TRUE(stage.load(*parsed.value));

    EXPECT_TRUE(stage.current_frame(stage.root()) == 2);
    EXPECT_TRUE(stage.get_transform(stage.root()).tx == 42.0f);
    const auto score = stage.get_clip_property(stage.root(), "score");
    EXPECT_TRUE(score.is_number());
    EXPECT_NEAR(score.to_number(), 42.0, 1e-9);

    std::size_t unknown = 0;
    std::size_t underflow = 0;
    for (const auto& d : stage.vm_state().diagnostics) {
        if (d.kind == afp::vm::VmDiagnostic::Kind::UnknownOpcode) ++unknown;
        if (d.kind == afp::vm::VmDiagnostic::Kind::StackUnderflow) ++underflow;
    }
    EXPECT_TRUE(unknown == 1u);
    EXPECT_TRUE(underflow == 0u);

    TestStrings ts2;
    Bc bc2(&ts2);
    bc2.push_i32(1); bc2.op(0x0Du); bc2.op(0x0Du); bc2.push_i32(2); bc2.end();
    const auto prog = afp::format::decode_bytecode(bc2.finish(), afp::Dialect::ap2_modern(), test_resolver(ts2));
    EXPECT_TRUE(prog.ok());
    afp::vm::StageConfig cfg;
    cfg.dialect = afp::Dialect::ap2_modern();
    afp::vm::VirtualMachine vm(cfg, nullptr);
    vm.execute(*prog.value);
    std::size_t vm_underflow = 0;
    for (const auto& d : vm.diagnostics()) {
        if (d.kind == afp::vm::VmDiagnostic::Kind::StackUnderflow) ++vm_underflow;
    }
    EXPECT_TRUE(vm_underflow == 1u);
}

void test_vm_legacy_arithmetic_and_trace() {
    TestStrings ts;
    TestHost host;
    Bc bc(&ts);
    bc.push_i32(10); bc.push_i32(3); bc.op(0x07u); bc.op(0x14u);
    bc.push_i32(10); bc.push_i32(3); bc.op(0x08u); bc.op(0x14u);
    bc.push_i32(10); bc.push_i32(4); bc.op(0x09u); bc.op(0x14u);
    bc.push_i32(10); bc.push_i32(3); bc.op(0x20u); bc.op(0x14u);
    bc.push_i32(10); bc.push_i32(3); bc.op(0x27u); bc.op(0x14u);
    bc.push_str("a"); bc.push_str("b"); bc.op(0x27u); bc.op(0x14u);
    bc.push_i32(1); bc.op(0x0Cu); bc.op(0x14u);
    bc.push_i32(2); bc.push_i32(3); bc.op(0x28u); bc.op(0x14u);
    bc.push_i32(3); bc.push_i32(2); bc.op(0x3Du); bc.op(0x14u);
    bc.push_i32(1); bc.push_str("1"); bc.op(0x29u); bc.op(0x14u);
    bc.push_i32(1); bc.push_str("1"); bc.op(0x3Cu); bc.op(0x14u);
    bc.push_i32(1); bc.push_f32(1.0f); bc.op(0x3Cu); bc.op(0x14u);
    bc.push_i32(12); bc.push_i32(10); bc.op(0x36u); bc.op(0x14u);
    bc.push_i32(12); bc.push_i32(10); bc.op(0x37u); bc.op(0x14u);
    bc.push_i32(12); bc.push_i32(10); bc.op(0x38u); bc.op(0x14u);
    bc.push_i32(1); bc.push_i32(4); bc.op(0x39u); bc.op(0x14u);
    bc.push_i32(-16); bc.push_i32(2); bc.op(0x3Au); bc.op(0x14u);
    bc.push_i32(-16); bc.push_i32(2); bc.op(0x3Bu); bc.op(0x14u);
    bc.push_i32(5); bc.op(0x30u); bc.op(0x14u);
    bc.push_i32(5); bc.op(0x31u); bc.op(0x14u);
    bc.push_str("12"); bc.op(0x2Au); bc.op(0x14u);
    bc.push_i32(12); bc.op(0x2Bu); bc.op(0x14u);
    bc.push_i32(1); bc.op(0x25u); bc.op(0x14u);
    bc.push_str("s"); bc.op(0x25u); bc.op(0x14u);
    bc.push_bool(true); bc.op(0x25u); bc.op(0x14u);
    bc.push_i32(9); bc.op(0x2Cu); bc.op(0x14u); bc.op(0x14u);
    bc.push_i32(1); bc.push_i32(2); bc.op(0x2Du); bc.op(0x14u); bc.op(0x14u);
    bc.end();

    const auto prog = afp::format::decode_bytecode(bc.finish(), afp::Dialect::ap2_legacy(), test_resolver(ts));
    EXPECT_TRUE(prog.ok());
    afp::vm::StageConfig cfg;
    cfg.dialect = afp::Dialect::ap2_legacy();
    afp::vm::VirtualMachine vm(cfg, &host);
    vm.execute(*prog.value);

    const std::vector<std::string> expected = {
        "7", "30", "2.5", "1", "13", "ab", "false", "true", "true", "true", "false", "true",
        "8", "14", "6", "16", "-4", "-4", "6", "4", "12", "12", "number", "string", "boolean",
        "9", "9", "1", "2",
    };
    EXPECT_TRUE(host.traces.size() == expected.size());
    for (std::size_t i = 0; i < expected.size() && i < host.traces.size(); ++i) {
        EXPECT_TRUE(host.traces[i] == expected[i]);
    }

    TestStrings ts2;
    Bc bc2(&ts2);
    bc2.push_i32(99); bc2.op(0x1Fu); bc2.push_i32(1); bc2.end();
    const auto prog2 = afp::format::decode_bytecode(bc2.finish(), afp::Dialect::ap2_legacy(), test_resolver(ts2));
    EXPECT_TRUE(prog2.ok());
    afp::vm::VirtualMachine vm2(cfg, nullptr);
    const auto ret = vm2.execute(*prog2.value);
    EXPECT_NEAR(ret.to_number(), 99.0, 1e-9);
}

void test_vm_legacy_branch_and_objects() {
    TestStrings ts;
    TestHost host;
    Bc bc(&ts);

    bc.push_i32(0); bc.store_reg2(1);
    bc.push_i32(1); bc.store_reg2(2);
    bc.label("loop");
    bc.push_reg(1); bc.push_reg(2); bc.op(0x27u); bc.store_reg2(1);
    bc.add_num_reg(2, 1);
    bc.push_reg(2); bc.push_i32(6); bc.if2(2u, "loop");
    bc.push_reg(1); bc.op(0x14u);

    bc.jump("after");
    bc.push_i32(-1); bc.op(0x14u);
    bc.label("after");

    bc.push_bool(true); bc.if_("yes");
    bc.push_i32(-2); bc.op(0x14u);
    bc.label("yes");
    bc.push_i32(42); bc.op(0x14u);

    bc.init_reg({7});
    bc.push_reg(7); bc.if2(11u, "undef_ok");
    bc.push_i32(-3); bc.op(0x14u);
    bc.label("undef_ok");
    bc.push_i32(43); bc.op(0x14u);

    bc.push_i32(3); bc.push_i32(2); bc.push_i32(1); bc.push_i32(3); bc.op(0x23u);
    bc.store_reg2(5);
    bc.push_reg(5); bc.push_str("length"); bc.op(0x2Eu); bc.op(0x14u);
    bc.push_reg(5); bc.push_i32(0); bc.op(0x2Eu); bc.op(0x14u);
    bc.push_reg(5); bc.push_i32(2); bc.op(0x2Eu); bc.op(0x14u);

    bc.push_i32(33); bc.push_i32(22); bc.push_i32(11);
    bc.push_i32(3); bc.push_str("Array"); bc.op(0x21u); bc.store_reg2(5);
    bc.push_reg(5); bc.push_i32(0); bc.op(0x2Eu); bc.op(0x14u);
    bc.push_reg(5); bc.push_i32(2); bc.op(0x2Eu); bc.op(0x14u);

    bc.push_i32(7); bc.push_str("v"); bc.push_i32(1); bc.op(0x24u);
    bc.store_reg2(6);
    bc.push_reg(6); bc.push_str("v"); bc.op(0x2Eu); bc.op(0x14u);
    bc.push_reg(6); bc.push_str("w"); bc.push_i32(8); bc.op(0x2Fu);
    bc.push_reg(6); bc.push_str("w"); bc.op(0x2Eu); bc.op(0x14u);

    Bc body(&ts);
    body.push_reg(2); body.push_i32(0); body.op(0x2Eu); body.op(0x1Fu); body.end();
    bc.define_function("f", body);
    bc.push_i32(66); bc.push_i32(55); bc.push_i32(2); bc.push_str("f"); bc.op(0x1Eu); bc.op(0x14u);
    bc.push_str("f"); bc.op(0x0Eu); bc.push_str("method"); bc.push_i32(1); bc.op(0x24u);
    bc.store_reg2(8);
    bc.push_i32(88); bc.push_i32(77); bc.push_i32(2);
    bc.push_reg(8); bc.push_str("method"); bc.op(0x32u); bc.op(0x14u);
    bc.end();

    const auto prog = afp::format::decode_bytecode(bc.finish(), afp::Dialect::ap2_legacy(), test_resolver(ts));
    EXPECT_TRUE(prog.ok());
    afp::vm::StageConfig cfg;
    cfg.dialect = afp::Dialect::ap2_legacy();
    afp::vm::VirtualMachine vm(cfg, &host);
    vm.execute(*prog.value);

    const std::vector<std::string> expected = {"15", "42", "43", "3", "1", "3", "11", "33", "7", "8", "55", "77"};
    EXPECT_TRUE(host.traces.size() == expected.size());
    for (std::size_t i = 0; i < expected.size() && i < host.traces.size(); ++i) {
        EXPECT_TRUE(host.traces[i] == expected[i]);
    }
    for (const auto& d : vm.diagnostics()) {
        EXPECT_TRUE(d.kind != afp::vm::VmDiagnostic::Kind::Guard);
    }
}

void test_vm_if2_all_subtypes() {
    TestStrings ts;
    TestHost host;
    Bc bc(&ts);

    const auto case_ = [&](std::uint8_t subtype, auto operands) {
        operands();
        const std::string taken = "t" + std::to_string(subtype);
        const std::string done = "d" + std::to_string(subtype);
        bc.if2(subtype, taken);
        bc.push_str("miss"); bc.op(0x14u);
        bc.jump(done);
        bc.label(taken);
        bc.push_str("hit"); bc.op(0x14u);
        bc.label(done);
    };
    case_(0u, [&] { bc.push_i32(1); bc.push_str("1"); });
    case_(1u, [&] { bc.push_i32(1); bc.push_i32(2); });
    case_(2u, [&] { bc.push_i32(1); bc.push_i32(2); });
    case_(3u, [&] { bc.push_i32(2); bc.push_i32(1); });
    case_(4u, [&] { bc.push_i32(2); bc.push_i32(2); });
    case_(5u, [&] { bc.push_i32(2); bc.push_i32(2); });
    case_(6u, [&] { bc.push_bool(false); });
    case_(7u, [&] { bc.push_i32(3); bc.push_i32(1); });
    case_(8u, [&] { bc.push_i32(2); bc.push_i32(1); });
    case_(9u, [&] { bc.push_i32(1); bc.push_f32(1.0f); });
    case_(10u, [&] { bc.push_i32(1); bc.push_str("1"); });
    case_(11u, [&] { bc.push_undef(); });
    case_(12u, [&] { bc.push_i32(1); });
    bc.end();

    const auto prog = afp::format::decode_bytecode(bc.finish(), afp::Dialect::ap2_legacy(), test_resolver(ts));
    EXPECT_TRUE(prog.ok());
    afp::vm::StageConfig cfg;
    cfg.dialect = afp::Dialect::ap2_legacy();
    afp::vm::VirtualMachine vm(cfg, &host);
    vm.execute(*prog.value);
    EXPECT_TRUE(host.traces.size() == 13u);
    for (const auto& tr : host.traces) {
        EXPECT_TRUE(tr == "hit");
    }
}

void test_stage_independent_timelines_and_quantizer() {
    TestStrings ts;

    TestBlock child;
    child.tag(0x84u, shape_def(6));
    PlaceOpts leaf;
    leaf.char_id = 6;
    leaf.name_ref = ts.add("leaf");
    child.tag(0x7Fu, build_place(1, leaf));
    child.end_frame();
    for (int i = 0; i < 4; ++i) child.end_frame();

    TestBlock root;
    root.tag(0x79u, sprite_def(10, child.finish()));
    PlaceOpts cp;
    cp.char_id = 10;
    cp.name_ref = ts.add("child");
    root.tag(0x7Fu, build_place(1, cp));
    root.end_frame();
    root.end_frame();

    const auto bytes = assemble_movie(ts, "tl", 10.0f, root.finish());
    const auto parsed = afp::format::parse_ap2(bytes, {}, afp::Dialect::ap2_legacy());
    EXPECT_TRUE(parsed.ok());
    afp::stage::Stage stage(afp::Dialect::ap2_legacy(), nullptr);
    EXPECT_TRUE(stage.load(bytes));
    EXPECT_NEAR(stage.fps(), 10.0f, 1e-3f);

    const auto root_h = stage.root();
    const auto child_h = stage.find_path("child");
    const auto leaf_h = stage.find_path("child/leaf");
    EXPECT_TRUE(child_h.valid());
    EXPECT_TRUE(leaf_h.valid());
    EXPECT_TRUE(stage.frame_count(child_h) == 5);
    EXPECT_TRUE(stage.frame_count(root_h) == 2);
    EXPECT_TRUE(stage.current_frame(child_h) == 0);

    stage.step(0.05f);
    EXPECT_TRUE(stage.tick_count() == 0u);
    stage.step(0.05f);
    EXPECT_TRUE(stage.tick_count() == 1u);
    EXPECT_TRUE(stage.current_frame(child_h) == 1);
    EXPECT_TRUE(stage.current_frame(root_h) == 1);

    stage.step(0.1f);
    stage.step(0.1f);
    stage.step(0.1f);
    EXPECT_TRUE(stage.tick_count() == 4u);
    EXPECT_TRUE(stage.current_frame(child_h) == 4);

    EXPECT_TRUE(stage.current_frame(root_h) == 0);
    EXPECT_TRUE(stage.loop_count(root_h) == 2);
    EXPECT_TRUE(stage.loop_count(child_h) == 0);

    stage.step(0.1f);
    EXPECT_TRUE(stage.current_frame(child_h) == 0);
    EXPECT_TRUE(stage.current_frame(root_h) == 1);
    EXPECT_TRUE(stage.loop_count(child_h) == 1);
    EXPECT_TRUE(stage.find_path("child/leaf").valid());

    stage.set_speed(0.0f);
    stage.step(1.0f);
    EXPECT_TRUE(stage.tick_count() == 5u);
    stage.set_speed(2.0f);
    stage.step(0.1f);
    EXPECT_TRUE(stage.tick_count() == 7u);

    stage.set_speed(1.0f);
    stage.stop(root_h);
    const int root_before = stage.current_frame(root_h);
    const int child_before = stage.current_frame(child_h);
    stage.step(0.1f);
    EXPECT_TRUE(stage.current_frame(root_h) == root_before);
    EXPECT_TRUE(stage.current_frame(child_h) == child_before + 1);
}

void test_embedded_stage() {
    using namespace afp;
    using namespace afp::format;
    using namespace afp::render;
    using stage::LoadedMovie;
    using stage::Stage;

    TestStrings strings;
    Bc script(&strings);
    script.push_this();
    script.push_str("frame_marker");
    script.push_i32(21);
    script.op(0x2Fu);
    script.end();
    const auto decoded = decode_bytecode(script.finish(), Dialect::ap2_legacy(), test_resolver(strings));
    EXPECT_TRUE(decoded.ok());
    if (!decoded.ok()) return;

    auto child = std::make_shared<Ap2ContainerBlock>();
    Ap2PlaceObjectTag leaf;
    leaf.src_tag_id = std::uint16_t{6};
    leaf.depth = 1;
    leaf.name_ref = std::uint16_t{0};
    leaf.name = "leaf";
    child->tags = {{0x7Fu, 0, 0, leaf}, {0x7Au, 0, 0, Ap2DoActionTag{*decoded.value}}};
    child->frames = {{0, 1}, {1, 1}, {2, 0}};

    Ap2Movie parsed;
    parsed.header.fps = 8;
    parsed.header.exported_name = "embed";
    Ap2PlaceObjectTag place;
    place.src_tag_id = std::uint16_t{5};
    place.depth = 1;
    place.name_ref = std::uint16_t{0};
    place.name = "sprite";
    Ap2PlaceObjectTag rotate;
    rotate.is_update = true;
    rotate.depth = 1;
    rotate.flags1 = 0x700u;
    rotate.transform_2d = {-1, 0, 0, -1, 20, 8};
    rotate.has_color_mul = true;
    rotate.color.mul.r = 0;
    auto birth = leaf;
    birth.depth = 2;
    birth.name = "new";
    birth.transform_2d.tx = 80;
    parsed.root.tags = {
        {0x84u, 0, 0, Ap2ShapeTag{.shape_id = 6, .shape_reference = "embed_shape6"}},
        {0x79u, 0, 0, Ap2DefineSpriteTag{0, 5, child}},
        {0x7Fu, 0, 0, place}, {0x7Fu, 0, 0, rotate}, {0x7Fu, 0, 0, birth}};
    parsed.root.frames = {{0, 3}, {3, 2}, {5, 0}};
    const auto movie = LoadedMovie::create(parsed);
    EXPECT_TRUE(!movie->analyze_script_purity().has_external_dependencies());
    EXPECT_TRUE(movie->symbols().resolve(movie->symbols().find("embed_shape6")) == "embed_shape6");

    Bc external(&strings);
    external.push_str("host_dynamic_setting");
    external.op(0x0Eu);
    external.end();
    auto read = decode_bytecode(external.finish(), Dialect::ap2_legacy(), test_resolver(strings));
    EXPECT_TRUE(read.ok());
    if (!read.ok()) return;
    place.events.push_back(Ap2ClipEvent{.trigger_bits = 2, .bytecode = std::move(*read.value)});
    parsed.root.tags[2].payload = std::move(place);
    const auto audit = LoadedMovie::create(std::move(parsed))->analyze_script_purity();
    EXPECT_TRUE(audit.has_external_dependencies());
    EXPECT_TRUE(audit.variable_read_candidates.contains("host_dynamic_setting"));

    TestHost host;
    host.textures["embed_shape6"] = 5;
    Stage a(Dialect::ap2_legacy(), &host), b(Dialect::ap2_legacy(), &host);
    EXPECT_TRUE(a.load(movie) && b.load(movie));
    EXPECT_TRUE(a.loaded_movie() == b.loaded_movie());
    EXPECT_TRUE(&a.characters() == &b.characters());
    const auto sprite = a.find_path("sprite");
    const auto h = a.find_path("sprite/leaf");
    EXPECT_TRUE(h.valid());
    a.set_interpolation_enabled(true);

    DrawList list, previous, current;
    a.emit_draw_list(previous);
    EXPECT_TRUE(a.step_ticks(1).ticks_advanced == 1);
    EXPECT_TRUE(b.current_frame(b.root()) == 0 && b.current_frame(b.find_path("sprite")) == 0);
    a.emit_draw_list(current);
    const auto draw = [](const DrawList& frame, std::size_t i = 0) -> const DrawShapeCmd& {
        return std::get<DrawShapeCmd>(frame.commands().at(i));
    };
    a.emit_interpolated_draw_list(list, 0.0f);
    EXPECT_TRUE(list.size() == 2 && draw(list).transform.tx == draw(previous).transform.tx);
    EXPECT_TRUE(draw(list).color.mul.r == draw(previous).color.mul.r);
    EXPECT_TRUE(draw(list, 1).transform.tx == 80);
    a.emit_interpolated_draw_list(list, 0.5f);
    EXPECT_NEAR(draw(list).transform.tx, 10.0f, 1e-5f);
    EXPECT_NEAR(draw(list).transform.ty, 4.0f, 1e-5f);
    EXPECT_NEAR(draw(list).transform.a, 0.0f, 1e-5f);
    EXPECT_NEAR(std::abs(draw(list).transform.b), 1.0f, 1e-5f);
    EXPECT_NEAR(draw(list).color.mul.r, 0.5f, 1e-5f);
    EXPECT_TRUE(draw(list, 1).transform.tx == 80);
    a.emit_interpolated_draw_list(list, 1.0f);
    EXPECT_TRUE(draw(list).transform.a == draw(current).transform.a);
    EXPECT_TRUE(draw(list).transform.tx == draw(current).transform.tx);
    EXPECT_TRUE(draw(list).color.mul.r == draw(current).color.mul.r);
    EXPECT_TRUE(a.current_frame(sprite) == 1 && a.tick_count() == 1);
    const auto* marker = a.find_clip_variable(sprite, "frame_marker");
    EXPECT_TRUE(marker && marker->to_number() == 21);
    a.goto_frame(a.root(), 0, true);
    a.emit_interpolated_draw_list(list, 0.0f);
    a.emit_draw_list(current);
    EXPECT_TRUE(draw(list).transform.tx == draw(current).transform.tx);

    a.set_texture_override("embed_shape6", host::TextureOverride{17});
    a.set_texture_override(h, host::TextureOverride{99});
    a.set_text(h, "Dynamic text exceeding the short string buffer");
    a.emit_draw_list(list);
    EXPECT_TRUE(draw(list).texture_id == 99 && list.text(draw(list)) == a.get_text(h));
    allocation_count = 0;
    count_allocations = true;
    for (int i = 0; i < 10; ++i) a.emit_draw_list(list);
    count_allocations = false;
    EXPECT_TRUE(allocation_count == 0);
    a.clear_texture_override(h);
    a.emit_draw_list(list);
    EXPECT_TRUE(draw(list).texture_id == 17);

    a.set_texture_override(h, host::TextureOverride{18});
    b.set_texture_override(h, host::TextureOverride{18});
    b.set_texture_override(movie->symbols().find("embed_shape6"), host::TextureOverride{17});
    a.set_clip_variable(a.root(), "stale", vm::Value{99});
    EXPECT_TRUE(a.reset());
    EXPECT_TRUE(a.root() == b.root() && a.find_path("sprite/leaf") == b.find_path("sprite/leaf"));
    EXPECT_TRUE(a.find_clip_variable(a.root(), "stale") == nullptr);
    EXPECT_TRUE(a.find_clip_variable(sprite, "frame_marker") == nullptr);
    a.emit_draw_list(list);
    EXPECT_TRUE(draw(list).texture_id == 18);

    const auto transform_fields = [](auto& m) { return std::tie(m.a, m.b, m.c, m.d, m.tx, m.ty); };
    const auto rect_fields = [](auto& r) { return std::tie(r.x, r.y, r.width, r.height); };
    const auto color_fields = [](auto& c) { return std::tie(c.r, c.g, c.b, c.a); };
    for (int i = 0; i < 20; ++i) {
        a.emit_draw_list(list);
        b.emit_draw_list(current);
        EXPECT_TRUE(list.size() == current.size());
        for (std::size_t j = 0; j < std::min(list.size(), current.size()); ++j) {
            const auto& x = draw(list, j);
            const auto& y = draw(current, j);
            EXPECT_TRUE(x.shape_id == y.shape_id && x.texture_id == y.texture_id && x.blend == y.blend &&
                        x.raw_blend_id == y.raw_blend_id && x.use_3d == y.use_3d &&
                        x.transform_3d.m == y.transform_3d.m && x.ge2d_uv_remap == y.ge2d_uv_remap &&
                        transform_fields(x.transform) == transform_fields(y.transform) &&
                        rect_fields(x.src_uv) == rect_fields(y.src_uv) &&
                        rect_fields(x.dst_local) == rect_fields(y.dst_local) &&
                        color_fields(x.color.mul) == color_fields(y.color.mul) &&
                        color_fields(x.color.add) == color_fields(y.color.add) &&
                        list.shape_reference(x) == current.shape_reference(y) &&
                        list.texture_name(x) == current.texture_name(y) && list.text(x) == current.text(y));
        }
        (void)a.step_ticks(1);
        (void)b.step_ticks(1);
    }

    EXPECT_TRUE(a.reset());
    auto result = a.step_ex(10.0625f, 64);
    EXPECT_TRUE(result.ticks_advanced == 64 && result.ticks_dropped == 16 && result.root_wrapped);
    EXPECT_NEAR(a.frame_alpha(), 0.5f, 1e-6f);
    EXPECT_TRUE(a.reset());
    result = a.step_ex(10.0625f, 0);
    EXPECT_TRUE(result.ticks_advanced == 80 && result.ticks_dropped == 0);
    EXPECT_NEAR(a.frame_alpha(), 0.5f, 1e-6f);
    a.set_speed(0);
    EXPECT_TRUE(a.step_ticks(73).ticks_advanced == 73 && a.tick_count() == 153);
    a.set_loop_root(false);
    EXPECT_TRUE(a.reset());
    result = a.step_ticks(2);
    EXPECT_TRUE(!result.root_finished && a.current_frame(a.root()) == 2);
    result = a.step_ticks(5);
    EXPECT_TRUE(result.root_finished && !result.root_wrapped && a.is_finished());
    EXPECT_TRUE(a.current_frame(a.root()) == 2 && a.loop_count(a.root()) == 0);
    EXPECT_TRUE(a.step_ticks(1).ticks_advanced == 0);
    a.goto_frame(a.root(), 0, true);
    EXPECT_TRUE(!a.is_finished());

    FilterSpec filter;
    filter.kind = FilterKind::LookupTable;
    filter.lut_data.resize(128, 1);
    const std::array<Vec2, 3> triangle{{{0, 0}, {10, 0}, {10, 10}}};
    const std::array<std::uint16_t, 3> indices{0, 1, 2};
    const auto emit_payloads = [&] {
        list.clear();
        list.push_filter(filter);
        list.draw_vector_mask({}, triangle, indices);
    };
    emit_payloads();
    allocation_count = 0;
    count_allocations = true;
    for (int i = 0; i < 10; ++i) emit_payloads();
    count_allocations = false;
#if !defined(_ITERATOR_DEBUG_LEVEL) || _ITERATOR_DEBUG_LEVEL == 0

    EXPECT_TRUE(allocation_count == 0);
#endif
    EXPECT_TRUE(std::get<PushFilterCmd>(list.commands()[0]).filter.lut_data == filter.lut_data);
    EXPECT_TRUE(std::get<DrawVectorMaskCmd>(list.commands()[1]).indices.size() == indices.size());
}

void test_stage_goto_rewind_and_forward_skip() {
    TestStrings ts;
    TestBlock root;
    root.tag(0x84u, shape_def(5));
    root.tag(0x84u, shape_def(6));

    PlaceOpts hero;
    hero.char_id = 5;
    hero.name_ref = ts.add("hero");
    root.tag(0x7Fu, build_place(1, hero));
    Bc bc0(&ts);
    bc0.push_this(); bc0.push_str("mark0"); bc0.push_i32(1); bc0.op(0x2Fu); bc0.end();
    root.tag(0x7Au, bc0.finish());
    root.end_frame();

    PlaceOpts extra;
    extra.char_id = 6;
    extra.name_ref = ts.add("extra");
    root.tag(0x7Fu, build_place(2, extra));
    root.end_frame();

    Bc bc2(&ts);
    bc2.push_this(); bc2.push_str("mark2"); bc2.push_i32(1); bc2.op(0x2Fu); bc2.end();
    root.tag(0x7Au, bc2.finish());
    root.end_frame();

    root.tag(0x80u, remove_tag(0, 2));
    root.end_frame();

    const auto bytes = assemble_movie(ts, "goto", 60.0f, root.finish());
    const auto parsed = afp::format::parse_ap2(bytes, {}, afp::Dialect::ap2_modern());
    EXPECT_TRUE(parsed.ok());

    {
        afp::stage::Stage stage(afp::Dialect::ap2_modern(), nullptr);
        EXPECT_TRUE(stage.load(*parsed.value));
        const auto root_h = stage.root();
        const auto hero_h = stage.find_path("hero");
        EXPECT_TRUE(hero_h.valid());

        stage.goto_frame(root_h, 2, false);
        EXPECT_TRUE(stage.current_frame(root_h) == 2);
        EXPECT_TRUE(stage.find_path("extra").valid());
        EXPECT_TRUE(stage.get_clip_property(root_h, "mark2").to_number() == 1.0);

        stage.goto_frame(root_h, 0, true);
        EXPECT_TRUE(stage.current_frame(root_h) == 0);
        EXPECT_TRUE(stage.find_path("hero") == hero_h);
        EXPECT_TRUE(!stage.find_path("extra").valid());
        EXPECT_TRUE(stage.get_clip_property(root_h, "mark0").to_number() == 1.0);
    }
    {
        afp::stage::Stage stage(afp::Dialect::ap2_modern(), nullptr);
        EXPECT_TRUE(stage.load(*parsed.value));
        const auto root_h = stage.root();

        stage.goto_frame(root_h, 3, false);
        EXPECT_TRUE(stage.current_frame(root_h) == 3);
        EXPECT_TRUE(stage.get_clip_property(root_h, "mark2").is_undefined());
        EXPECT_TRUE(!stage.find_path("extra").valid());
        EXPECT_TRUE(stage.find_path("hero").valid());
    }
}

void test_aeplib_builtins_and_rect_mask() {
    TestStrings ts;
    TestHost host;

    TestBlock a_block;
    a_block.tag(0x84u, shape_def(6));
    PlaceOpts leaf;
    leaf.char_id = 6;
    leaf.name_ref = ts.add("leaf");
    a_block.tag(0x7Fu, build_place(1, leaf));
    a_block.end_frame();
    a_block.end_frame();
    a_block.end_frame();
    a_block.labels.emplace_back(std::uint16_t{1}, ts.add("mid"));
    a_block.labels.emplace_back(std::uint16_t{2}, ts.add("end"));

    TestBlock b_block;
    b_block.end_frame();
    b_block.end_frame();

    TestBlock w_block;
    w_block.tag(0x84u, shape_def(5));
    PlaceOpts dummy;
    dummy.char_id = 5;
    dummy.name_ref = ts.add("aep_dummy");
    w_block.tag(0x7Fu, build_place(1, dummy));

    Bc mask(&ts);
    mask.push_f32(20.0f); mask.push_f32(3.0f);
    mask.push_f32(10.0f); mask.push_f32(2.0f); mask.push_this();
    mask.push_i32(5); mask.push_builtin(0x800u, 0x33u); mask.op(0x1Eu); mask.end();
    w_block.tag(0x7Au, mask.finish());
    w_block.end_frame();

    TestBlock root;
    root.tag(0x79u, sprite_def(10, a_block.finish()));
    root.tag(0x79u, sprite_def(11, b_block.finish()));
    root.tag(0x79u, sprite_def(12, w_block.finish()));
    PlaceOpts pa; pa.char_id = 10; pa.name_ref = ts.add("a");
    PlaceOpts pb; pb.char_id = 11; pb.name_ref = ts.add("b");
    PlaceOpts pw; pw.char_id = 12; pw.name_ref = ts.add("wrapper");
    root.tag(0x7Fu, build_place(1, pa));
    root.tag(0x7Fu, build_place(2, pb));
    root.tag(0x7Fu, build_place(5, pw));

    Bc bc(&ts);

    bc.push_i32(0); bc.op(0x24u); bc.store_reg2(7);
    const auto library_method = [&](int argc, std::string_view name) {
        bc.push_i32(argc); bc.push_reg(7); bc.push_str(name); bc.op(0x32u); bc.op(0x0Du);
    };

    bc.push_i32(2); bc.push_i32(1);
    bc.push_str("a"); bc.op(0x0Eu);
    bc.push_str("gotoAndPlay"); bc.op(0x32u); bc.op(0x0Du);
    bc.push_str("a"); bc.op(0x0Eu);
    bc.push_str("current_frame"); bc.op(0x2Eu); bc.op(0x14u);

    bc.push_str("end"); bc.push_str("a"); bc.op(0x0Eu);
    library_method(2, "gotoAndPlay");
    bc.push_str("a"); bc.op(0x0Eu);
    bc.push_str("current_frame"); bc.op(0x2Eu); bc.op(0x14u);
    bc.push_i32(1); bc.push_str("a"); bc.op(0x0Eu);
    library_method(2, "goto_stop");

    bc.push_i32(1 - 16384); bc.push_i32(1);
    bc.push_builtin(0x400u, 0x65u); bc.op(0x1Eu);
    bc.push_str("name"); bc.op(0x2Eu); bc.op(0x14u);

    bc.push_i32(3); bc.push_i32(1); bc.push_this();
    library_method(3, "aep_set_frame_control");
    bc.push_i32(2); bc.push_str("a"); bc.op(0x0Eu);
    library_method(2, "aep_set_set_frame");
    bc.push_i32(21); bc.push_i32(1); bc.push_builtin(0x900u, 0x01u); bc.op(0x1Eu); bc.op(0x14u);

    bc.push_str("b"); bc.op(0x0Eu);
    library_method(1, "deepStop");
    bc.end();
    root.tag(0x7Au, bc.finish());
    root.end_frame();
    root.end_frame();
    root.end_frame();

    const auto bytes = assemble_movie(ts, "aep", 60.0f, root.finish());
    const auto parsed = afp::format::parse_ap2(bytes, {}, afp::Dialect::ap2_legacy());
    EXPECT_TRUE(parsed.ok());
    afp::stage::Stage stage(afp::Dialect::ap2_legacy(), &host);
    EXPECT_TRUE(stage.load(*parsed.value));

    const auto a_h = stage.find_path("a");
    const auto b_h = stage.find_path("b");
    const auto wrapper_h = stage.find_path("wrapper");
    const auto dummy_h = stage.find_path("wrapper/aep_dummy");
    EXPECT_TRUE(a_h.valid() && b_h.valid() && wrapper_h.valid() && dummy_h.valid());

    const std::vector<std::string> expected_traces{"1", "2", "a", "42"};
    EXPECT_TRUE(host.traces == expected_traces);
    EXPECT_TRUE(host.custom_calls == 1);
    EXPECT_TRUE(host.set_frames == std::vector<std::string>{"2"});
    EXPECT_TRUE(stage.current_frame(a_h) == 1);
    EXPECT_TRUE(stage.clip(stage.root())->playing);
    EXPECT_TRUE(!stage.clip(b_h)->playing);
    EXPECT_TRUE(stage.clip(stage.root())->frame_control == -1);
    EXPECT_TRUE(stage.clip(a_h)->frame_control == 3);
    EXPECT_TRUE(stage.clip(b_h)->frame_control == -1);
    stage.set_frame_control(stage.root(), 99, 4);
    EXPECT_TRUE(!host.logs.empty() && host.logs.back().find("wire depth 99") != std::string::npos);

    EXPECT_TRUE(stage.hit_test(dummy_h, 5.0f, 5.0f));
    EXPECT_TRUE(stage.hit_test(dummy_h, 2.0f, 3.0f));
    EXPECT_TRUE(stage.hit_test(dummy_h, 10.0f, 20.0f));
    EXPECT_TRUE(!stage.hit_test(dummy_h, 10.5f, 5.0f));
    EXPECT_TRUE(!stage.hit_test(dummy_h, 1.5f, 5.0f));
    EXPECT_TRUE(!stage.hit_test(wrapper_h, 5.0f, 5.0f));

    afp::render::DrawList list;
    const auto leaf_drawn = [&] {
        stage.emit_draw_list(list);
        return std::any_of(list.commands().begin(), list.commands().end(), [&](const auto& cmd) {
            const auto* ds = std::get_if<afp::render::DrawShapeCmd>(&cmd);
            return ds && list.shape_reference(*ds) == "aep_shape6";
        });
    };
    EXPECT_TRUE(!leaf_drawn());
    stage.play(a_h);
    stage.step(1.0f / 60.0f);
    EXPECT_TRUE(stage.current_frame(a_h) == 2);
    EXPECT_TRUE(leaf_drawn());
}

void test_deep_goto_uses_placement_frames() {
    TestStrings ts;
    TestBlock grandchild;
    for (int i = 0; i < 4; ++i) grandchild.end_frame();
    TestBlock child;
    child.tag(0x79u, sprite_def(11, grandchild.finish()));
    child.end_frame();
    PlaceOpts pg; pg.char_id = 11; pg.name_ref = ts.add("grandchild");
    child.tag(0x7Fu, build_place(1, pg));
    for (int i = 1; i < 5; ++i) child.end_frame();
    child.labels.emplace_back(std::uint16_t{4}, ts.add("target"));

    TestBlock root;
    root.tag(0x79u, sprite_def(10, child.finish()));
    Bc bc(&ts);
    bc.push_str("target"); bc.push_this(); bc.push_i32(2);
    bc.push_i32(0); bc.op(0x24u);
    bc.push_str("deepGotoAndPlay"); bc.op(0x32u); bc.end();
    root.tag(0x7Au, bc.finish());
    root.end_frame();
    root.end_frame();
    PlaceOpts pc; pc.char_id = 10; pc.name_ref = ts.add("child");
    root.tag(0x7Fu, build_place(1, pc));
    root.end_frame();
    root.tag(0x7Fu, build_place(1, pc));
    root.end_frame();
    root.end_frame();
    root.end_frame();
    root.tag(0x80u, remove_tag(0, 1));
    root.end_frame();
    root.tag(0x7Fu, build_place(1, pc));
    root.end_frame();
    root.labels.emplace_back(std::uint16_t{5}, ts.add("target"));

    const auto bytes = assemble_movie(ts, "deep", 60.0f, root.finish());
    const auto parsed = afp::format::parse_ap2(bytes, {}, afp::Dialect::ap2_legacy());
    EXPECT_TRUE(parsed.ok());
    afp::stage::Stage stage(afp::Dialect::ap2_legacy());
    EXPECT_TRUE(stage.load(*parsed.value));
    const auto root_handle = stage.root();
    auto child_handle = stage.find_path("child");
    auto grandchild_handle = stage.find_path("child/grandchild");
    EXPECT_TRUE(stage.current_frame(root_handle) == 5);
    EXPECT_TRUE(stage.clip(child_handle) && stage.clip(child_handle)->birth_frame == 2);
    EXPECT_TRUE(stage.current_frame(child_handle) == 3);
    EXPECT_TRUE(stage.current_frame(grandchild_handle) == 2);

    stage.goto_frame(root_handle, 6, false);
    stage.deep_goto_frame(root_handle, 4, false);
    child_handle = stage.find_path("child");
    EXPECT_TRUE(stage.clip(child_handle) && stage.clip(child_handle)->birth_frame == 2);
    EXPECT_TRUE(stage.current_frame(child_handle) == 2);
    EXPECT_TRUE(stage.current_frame(stage.find_path("child/grandchild")) == 1);
    EXPECT_TRUE(stage.clip(child_handle) && !stage.clip(child_handle)->playing);

    stage.goto_frame(root_handle, 7, false);
    child_handle = stage.find_path("child");
    EXPECT_TRUE(stage.clip(child_handle) && stage.clip(child_handle)->birth_frame == 7);
    stage.deep_goto_frame(root_handle, 3, true);
    EXPECT_TRUE(stage.find_path("child") == child_handle);
    EXPECT_TRUE(stage.clip(child_handle) && stage.clip(child_handle)->birth_frame == 7);
    EXPECT_TRUE(stage.current_frame(child_handle) == 1);
}

void test_get_instance_at_depth_negative_bias() {

    TestStrings ts;
    TestHost host;
    TestBlock root;
    root.tag(0x84u, shape_def(5));
    for (std::uint16_t d : {std::uint16_t{21}, std::uint16_t{22}, std::uint16_t{23}}) {
        PlaceOpts po;
        po.char_id = 5;
        po.name_ref = ts.add("layer" + std::to_string(d));
        root.tag(0x7Fu, build_place(d, po));
    }

    Bc bc(&ts);
    bc.push_i32(-16363); bc.push_i32(1);
    bc.push_this();
    bc.push_str("getInstanceAtDepth"); bc.op(0x32u);
    bc.push_str("name"); bc.op(0x2Eu); bc.op(0x14u);
    bc.end();
    root.tag(0x7Au, bc.finish());
    root.end_frame();

    const auto bytes = assemble_movie(ts, "bias", 60.0f, root.finish());
    const auto parsed = afp::format::parse_ap2(bytes, {}, afp::Dialect::ap2_legacy());
    EXPECT_TRUE(parsed.ok());
    afp::stage::Stage stage(afp::Dialect::ap2_legacy(), &host);
    EXPECT_TRUE(stage.load(*parsed.value));

    const auto h21 = stage.get_instance_at_depth(stage.root(), -16363);
    const auto h22 = stage.get_instance_at_depth(stage.root(), -16362);
    const auto h23 = stage.get_instance_at_depth(stage.root(), -16361);
    EXPECT_TRUE(h21.valid() && h22.valid() && h23.valid());
    EXPECT_TRUE(stage.clip_name(h21) == "layer21");
    EXPECT_TRUE(stage.clip_name(h22) == "layer22");
    EXPECT_TRUE(stage.clip_name(h23) == "layer23");
    EXPECT_TRUE(h21 == stage.find_path("layer21"));

    EXPECT_TRUE(!stage.get_instance_at_depth(stage.root(), -20000).valid());

    EXPECT_TRUE(host.traces.size() == 1u && host.traces[0] == "layer21");
}

void test_emit_draw_list_scopes() {
    TestStrings ts;
    TestHost host;
    host.textures["emit_shape5"] = 77u;
    afp::host::TextureOverride ov6;
    ov6.texture_id = 88u;
    ov6.u0 = 0.25f; ov6.v0 = 0.1f; ov6.u1 = 0.75f; ov6.v1 = 0.9f;
    host.overrides["emit_shape6"] = ov6;

    std::vector<std::byte> flt;
    push_u16_le(flt, 2u);
    const std::uint16_t rec0 = 8u;
    const std::uint16_t rec1 = 20u;
    push_u16_le(flt, static_cast<std::uint16_t>(rec1 + 84u));
    push_u16_le(flt, rec0);
    push_u16_le(flt, rec1);
    push_u8(flt, 1u); push_u8(flt, 0u); push_u8(flt, 0u); push_u8(flt, 0u);
    push_i32_le(flt, 2 * 65536);
    push_i32_le(flt, 3 * 65536);
    push_u8(flt, 6u); push_u8(flt, 0u); push_u8(flt, 0u); push_u8(flt, 0u);
    for (int i = 0; i < 20; ++i) push_i32_le(flt, (i % 6 == 0) ? 65536 : 0);

    TestBlock nested;
    nested.tag(0x84u, shape_def(10));
    PlaceOpts inner;
    inner.char_id = 10;
    inner.name_ref = ts.add("inner");
    inner.hsl = std::array<int, 3>{30, 0, 0};
    nested.tag(0x7Fu, build_place(1, inner));
    nested.end_frame();

    TestBlock root;
    for (std::uint16_t id : {std::uint16_t{5}, std::uint16_t{6}, std::uint16_t{7}, std::uint16_t{8}, std::uint16_t{9}}) {
        root.tag(0x84u, shape_def(id));
    }
    root.tag(0x79u, sprite_def(20, nested.finish()));

    PlaceOpts masker;
    masker.char_id = 5; masker.name_ref = ts.add("masker");
    masker.transform = true; masker.tx = 10.0f; masker.ty = 20.0f;
    masker.clip_depth = std::uint16_t{3};
    root.tag(0x7Fu, build_place(1, masker));

    PlaceOpts masked;
    masked.char_id = 6; masked.name_ref = ts.add("masked");
    masked.blend = std::uint8_t{8};
    masked.mul_rgba = 0xFFFFFF80u;
    root.tag(0x7Fu, build_place(2, masked));

    PlaceOpts masked2;
    masked2.char_id = 7; masked2.name_ref = ts.add("masked2");
    masked2.hsl = std::array<int, 3>{90, 20, -10};
    root.tag(0x7Fu, build_place(3, masked2));

    PlaceOpts free;
    free.char_id = 8; free.name_ref = ts.add("free");
    root.tag(0x7Fu, build_place(4, free));

    PlaceOpts filtered;
    filtered.char_id = 9; filtered.name_ref = ts.add("filtered");
    filtered.filter_block = flt;
    root.tag(0x7Fu, build_place(5, filtered));

    PlaceOpts outer;
    outer.char_id = 20; outer.name_ref = ts.add("outer");
    outer.blend = std::uint8_t{8};
    outer.hsl = std::array<int, 3>{20, 0, 0};
    root.tag(0x7Fu, build_place(6, outer));
    root.end_frame();

    const auto bytes = assemble_movie(ts, "emit", 60.0f, root.finish());
    const auto parsed = afp::format::parse_ap2(bytes, {}, afp::Dialect::ap2_modern());
    EXPECT_TRUE(parsed.ok());
    afp::stage::Stage stage(afp::Dialect::ap2_modern(), &host);
    EXPECT_TRUE(stage.load(*parsed.value));

    const auto free_h = stage.find_path("free");
    afp::host::TextureOverride ov8;
    ov8.texture_id = 99u;
    host.clip_overrides[free_h.id] = ov8;

    stage.set_rect_mask(free_h, 1.0f, 9.0f, 2.0f, 8.0f);

    afp::render::DrawList list;
    stage.emit_draw_list(list);
    const auto& cmds = list.commands();
    EXPECT_TRUE(!cmds.empty());

    using namespace afp::render;

    bool saw_push_mask = false, saw_activate = false, saw_deactivate = false, saw_pop_mask = false;
    bool saw_blend_layer = false, saw_blend_pop = false;
    bool saw_rect = false, saw_rect_clear = false;
    int filter_pushes = 0, filter_pops = 0;
    bool blur_before_cm = false;
    bool hsv90 = false, hsv20 = false, hsv50 = false;
    bool inner_inherits_additive = false;
    std::vector<FilterKind> filter_stack;
    std::size_t masker_shape_pos = 0, activate_pos = 0;
    for (std::size_t i = 0; i < cmds.size(); ++i) {
        if (const auto* pm = std::get_if<PushMaskCmd>(&cmds[i])) {
            saw_push_mask = pm->clip_depth == 3u;
        } else if (std::holds_alternative<ActivateMaskCmd>(cmds[i])) {
            saw_activate = true;
            activate_pos = i;
        } else if (std::holds_alternative<DeactivateMaskCmd>(cmds[i])) {
            saw_deactivate = true;
        } else if (std::holds_alternative<PopMaskCmd>(cmds[i])) {
            saw_pop_mask = true;
        } else if (const auto* pb = std::get_if<PushBlendLayerCmd>(&cmds[i])) {
            saw_blend_layer = saw_blend_layer || pb->blend == BlendMode::Additive;
        } else if (std::holds_alternative<PopBlendLayerCmd>(cmds[i])) {
            saw_blend_pop = true;
        } else if (const auto* pf = std::get_if<PushFilterCmd>(&cmds[i])) {
            ++filter_pushes;
            filter_stack.push_back(pf->filter.kind);
            if (pf->filter.kind == FilterKind::Hsv || pf->filter.kind == FilterKind::HsvMono) {
                if (std::fabs(pf->filter.hsv_hue - 90.0f) < 1e-3f &&
                    std::fabs(pf->filter.hsv_saturation - 20.0f) < 1e-3f &&
                    std::fabs(pf->filter.hsv_value + 10.0f) < 1e-3f) hsv90 = true;
                if (std::fabs(pf->filter.hsv_hue - 20.0f) < 1e-3f) hsv20 = true;
                if (std::fabs(pf->filter.hsv_hue - 50.0f) < 1e-3f) hsv50 = true;
            }
            if (pf->filter.kind == FilterKind::ColorMatrix && !filter_stack.empty()) {

                for (auto k : filter_stack) {
                    if (k == FilterKind::Blur) blur_before_cm = true;
                }
            }
        } else if (std::holds_alternative<PopFilterCmd>(cmds[i])) {
            ++filter_pops;
            if (!filter_stack.empty()) filter_stack.pop_back();
        } else if (const auto* rc = std::get_if<SetRectClipCmd>(&cmds[i])) {
            if (rc->local_rect.has_value()) {
                saw_rect = std::fabs(rc->local_rect->x - 1.0f) < 1e-4f &&
                           std::fabs(rc->local_rect->y - 2.0f) < 1e-4f &&
                           std::fabs(rc->local_rect->width - 8.0f) < 1e-4f &&
                           std::fabs(rc->local_rect->height - 6.0f) < 1e-4f;
            } else {
                saw_rect_clear = true;
            }
        } else if (const auto* ds = std::get_if<DrawShapeCmd>(&cmds[i])) {
            if (list.shape_reference(*ds) == "emit_shape5") {
                masker_shape_pos = i;

                EXPECT_NEAR(ds->transform.tx, 10.0f, 1e-4f);
                EXPECT_NEAR(ds->transform.ty, 20.0f, 1e-4f);
                EXPECT_TRUE(ds->texture_id == 77u);
            }
            if (list.shape_reference(*ds) == "emit_shape6") {
                EXPECT_TRUE(ds->texture_id == 88u);
                EXPECT_NEAR(ds->src_uv.x, 0.25f, 1e-4f);
                EXPECT_NEAR(ds->src_uv.width, 0.5f, 1e-4f);
                EXPECT_NEAR(ds->color.mul.a, 128.0f / 255.0f, 1e-3f);
                EXPECT_TRUE(ds->blend == BlendMode::Additive);
            }
            if (list.shape_reference(*ds) == "emit_shape8") {
                EXPECT_TRUE(ds->texture_id == 99u);
            }
            if (list.shape_reference(*ds) == "emit_shape10") {
                inner_inherits_additive = ds->blend == BlendMode::Additive;
            }
        }
    }
    EXPECT_TRUE(saw_push_mask && saw_activate && saw_deactivate && saw_pop_mask);
    EXPECT_TRUE(masker_shape_pos < activate_pos);
    EXPECT_TRUE(saw_blend_layer && saw_blend_pop);
    EXPECT_TRUE(saw_rect && saw_rect_clear);
    EXPECT_TRUE(filter_pushes == filter_pops);
    EXPECT_TRUE(filter_stack.empty());
    EXPECT_TRUE(blur_before_cm);
    EXPECT_TRUE(hsv90 && hsv20 && hsv50);
    EXPECT_TRUE(inner_inherits_additive);

    TestStrings ts2;
    TestBlock root2;
    root2.tag(0x84u, shape_def(5));
    PlaceOpts vm;
    vm.char_id = 5; vm.name_ref = ts2.add("vmask");

    std::vector<std::byte> vmp;
    push_u32_le(vmp, 1u);
    push_u16_le(vmp, 0u); push_i16_le(vmp, 3);
    push_i16_le(vmp, 0); push_i16_le(vmp, 0);
    push_i16_le(vmp, 200); push_i16_le(vmp, 0);
    push_i16_le(vmp, 200); push_i16_le(vmp, 200);
    vm.vector_mask_payload = vmp;

    std::vector<std::byte> cvm;
    push_u32_le(cvm, 0x7u);
    push_u32_le(cvm, 1u << 1u);
    push_u16_le(cvm, 0u); push_i16_le(cvm, 3);
    push_i16_le(cvm, 0); push_i16_le(cvm, 0);
    push_i16_le(cvm, 40); push_i16_le(cvm, 0);
    push_i16_le(cvm, 40); push_i16_le(cvm, 40);
    push_u32_le(cvm, 1u << 0u);
    push_u32_le(cvm, 0xFF0000FFu);
    push_u8(cvm, 0u);
    vm.colored_mask_payload = cvm;
    root2.tag(0x7Fu, build_place(1, vm));
    root2.end_frame();
    const auto bytes2 = assemble_movie(ts2, "vm", 60.0f, root2.finish());
    const auto parsed2 = afp::format::parse_ap2(bytes2, {}, afp::Dialect::ap2_modern());
    EXPECT_TRUE(parsed2.ok());
    afp::stage::Stage stage2(afp::Dialect::ap2_modern(), nullptr);
    EXPECT_TRUE(stage2.load(*parsed2.value));
    afp::render::DrawList list2;
    stage2.emit_draw_list(list2);
    std::size_t plain_masks = 0, colored_masks = 0;
    for (const auto& cmd : list2.commands()) {
        if (const auto* dv = std::get_if<afp::render::DrawVectorMaskCmd>(&cmd)) {
            EXPECT_TRUE(dv->indices.size() == 3u);
            EXPECT_TRUE(dv->vertices.size() == 3u);
            if (dv->colored) {
                ++colored_masks;
                EXPECT_NEAR(dv->color.r, 1.0f, 1e-3f);
                EXPECT_NEAR(dv->color.g, 0.0f, 1e-3f);
            } else {
                ++plain_masks;
                EXPECT_NEAR(dv->vertices[1].x, 10.0f, 1e-3f);
            }
        }
    }
    EXPECT_TRUE(plain_masks == 1u);
    EXPECT_TRUE(colored_masks == 1u);
}

void test_host_surface_paths_and_properties() {
    TestStrings ts;
    TestBlock child;
    child.tag(0x84u, shape_def(6));
    PlaceOpts leaf;
    leaf.char_id = 6;
    leaf.name_ref = ts.add("leaf");
    child.tag(0x7Fu, build_place(1, leaf));
    child.end_frame();
    child.end_frame();
    child.labels.emplace_back(std::uint16_t{1}, ts.add("here"));

    TestBlock root;
    root.tag(0x79u, sprite_def(10, child.finish()));
    root.tag(0x84u, shape_def(5));
    PlaceOpts ca; ca.char_id = 10; ca.name_ref = ts.add("a");
    PlaceOpts d1; d1.char_id = 5; d1.name_ref = ts.add("dup");
    PlaceOpts d2; d2.char_id = 5; d2.name_ref = ts.add("dup");
    root.tag(0x7Fu, build_place(1, ca));
    root.tag(0x7Fu, build_place(7, d1));
    root.tag(0x7Fu, build_place(8, d2));
    root.end_frame();
    root.end_frame();

    const auto bytes = assemble_movie(ts, "host", 60.0f, root.finish());
    const auto parsed = afp::format::parse_ap2(bytes, {}, afp::Dialect::ap2_modern());
    EXPECT_TRUE(parsed.ok());
    afp::stage::Stage stage(afp::Dialect::ap2_modern(), nullptr);
    EXPECT_TRUE(stage.load(*parsed.value));

    const auto root_h = stage.root();
    const auto a_h = stage.find_path("a");
    const auto leaf_h = stage.find_path("a/leaf");
    EXPECT_TRUE(a_h.valid() && leaf_h.valid());

    EXPECT_TRUE(stage.find_path("") == root_h);
    EXPECT_TRUE(stage.find_path("aep:a") == a_h);
    EXPECT_TRUE(stage.find_path("/a") == a_h);
    EXPECT_TRUE(stage.find_path("a.leaf") == leaf_h);
    EXPECT_TRUE(stage.find_path("a/..") == root_h);
    EXPECT_TRUE(stage.find_path("a/_parent") == root_h);
    EXPECT_TRUE(stage.find_path("_root/a") == a_h);
    EXPECT_TRUE(!stage.find_path("a/nope").valid());
    EXPECT_TRUE(stage.find_path_from(a_h, "leaf") == leaf_h);

    using afp::stage::Traversal;
    EXPECT_TRUE(stage.traverse(root_h, Traversal::FirstChild) == a_h);
    EXPECT_TRUE(stage.traverse(root_h, Traversal::TreeHead) == root_h);
    EXPECT_TRUE(stage.traverse(a_h, Traversal::DfsNext) == leaf_h);
    EXPECT_TRUE(stage.traverse(leaf_h, Traversal::DfsPrev) == a_h);
    EXPECT_TRUE(stage.traverse(a_h, Traversal::Timeline) == a_h);
    const auto dup1 = stage.find_path("dup");
    const auto dup2 = stage.traverse(dup1, Traversal::NextSameNameSibling);
    EXPECT_TRUE(dup2.valid() && dup2 != dup1);
    EXPECT_TRUE(stage.traverse(dup2, Traversal::PrevSameNameSibling) == dup1);
    EXPECT_TRUE(stage.traverse(root_h, Traversal::TreeTail).valid());

    EXPECT_TRUE(stage.get_visible(a_h));
    stage.set_visible(a_h, false);
    EXPECT_TRUE(!stage.get_visible(a_h));
    stage.set_visible(a_h, true);

    afp::Mat2x3 m{2.0f, 0.0f, 0.0f, 3.0f, 40.0f, 50.0f};
    stage.set_transform(a_h, m);
    EXPECT_NEAR(stage.get_transform(a_h).a, 2.0f, 1e-5f);
    EXPECT_NEAR(stage.get_transform(a_h).tx, 40.0f, 1e-5f);

    afp::ColorTransform ct{afp::Color4{0.5f, 1.0f, 1.0f, 0.25f}, afp::Color4{0.1f, 0.0f, 0.0f, 0.0f}};
    stage.set_color_transform(a_h, ct);
    EXPECT_NEAR(stage.get_color_transform(a_h).mul.a, 0.25f, 1e-5f);

    stage.set_text(a_h, "hello");
    EXPECT_TRUE(stage.get_text(a_h) == "hello");

    EXPECT_TRUE(stage.frame_count(a_h) == 2);
    EXPECT_TRUE(stage.current_frame(a_h) == 0);
    stage.goto_label(a_h, "here", false);
    EXPECT_TRUE(stage.current_frame(a_h) == 1);
    EXPECT_TRUE(stage.loop_count(a_h) == 0);

    const auto cf = stage.get_clip_property_by_id(a_h, 0x1010u);
    EXPECT_TRUE(cf.is_int() && cf.as_int() == 1);
    const auto fc = stage.get_clip_property_by_id(a_h, 0x1011u);
    EXPECT_TRUE(fc.is_int() && fc.as_int() == 2);
    EXPECT_TRUE(stage.set_clip_property_by_id(a_h, 0x1007u, afp::vm::Value{false}));
    EXPECT_TRUE(!stage.get_visible(a_h));
    EXPECT_TRUE(stage.get_clip_property(a_h, "_x").to_number() == 40.0);
    EXPECT_TRUE(stage.set_clip_property(a_h, "_y", afp::vm::Value{7.5}));
    EXPECT_NEAR(stage.get_transform(a_h).ty, 7.5f, 1e-4f);
}

void test_review_child_script_removes_self_and_sibling() {
    TestStrings ts;

    TestBlock child_a;
    Bc kill_both(&ts);
    kill_both.push_i32(2);
    kill_both.push_i32(1);
    kill_both.push_parent();
    kill_both.push_builtin(0x400u, 0x43u);
    kill_both.op(0x32u);
    kill_both.op(0x0Du);
    kill_both.end();
    child_a.tag(0x7Au, kill_both.finish());
    child_a.end_frame();
    child_a.end_frame();

    TestBlock child_b;
    child_b.end_frame();
    Bc sib_mark(&ts);
    sib_mark.push_root();
    sib_mark.push_str("sib_ran");
    sib_mark.push_i32(1);
    sib_mark.op(0x2Fu);
    sib_mark.end();
    child_b.tag(0x7Au, sib_mark.finish());
    child_b.end_frame();

    TestBlock root;
    root.tag(0x79u, sprite_def(20, child_a.finish()));
    root.tag(0x79u, sprite_def(21, child_b.finish()));

    PlaceOpts pa; pa.char_id = 20; pa.name_ref = ts.add("ca");
    PlaceOpts pb; pb.char_id = 21; pb.name_ref = ts.add("cb");
    root.tag(0x7Fu, build_place(1, pa));
    root.tag(0x7Fu, build_place(2, pb));
    root.end_frame();

    root.tag(0x80u, remove_tag(0, 1));
    root.tag(0x80u, remove_tag(0, 2));
    root.end_frame();

    const auto bytes = assemble_movie(ts, "uaf_guard", 60.0f, root.finish());
    const auto parsed = afp::format::parse_ap2(bytes, {}, afp::Dialect::ap2_modern());
    EXPECT_TRUE(parsed.ok());

    afp::stage::Stage stage(afp::Dialect::ap2_modern(), nullptr);
    EXPECT_TRUE(stage.load(*parsed.value));

    EXPECT_TRUE(stage.current_frame(stage.root()) == 1);
    EXPECT_TRUE(!stage.find_path("ca").valid());
    EXPECT_TRUE(!stage.find_path("cb").valid());
    stage.step(1.0f / 60.0f);
    EXPECT_TRUE(stage.get_clip_property(stage.root(), "sib_ran").is_undefined());
}

void test_review_malformed_inputs_and_vm_bounds() {

    {
        const std::array<std::byte, 4> tiny{};
        const auto res = afp::format::decompress_avslz(tiny, std::size_t{1024u} * 1024u * 1024u);
        EXPECT_TRUE(!res.ok());
        const auto res2 = afp::format::decompress_legacy_lzss(tiny, std::size_t{1024u} * 1024u * 1024u);
        EXPECT_TRUE(!res2.ok());
    }

    {
        std::vector<std::byte> bad_pman(28u, std::byte{0});
        bad_pman[0] = std::byte{'P'}; bad_pman[1] = std::byte{'M'};
        bad_pman[2] = std::byte{'A'}; bad_pman[3] = std::byte{'N'};
        bad_pman[16] = std::byte{0xFF}; bad_pman[17] = std::byte{0xFF};
        bad_pman[18] = std::byte{0xFF}; bad_pman[19] = std::byte{0x7F};
        const auto res = afp::format::parse_pman(bad_pman, 0u, false, false);
        EXPECT_TRUE(!res.ok());
    }

    {
        std::string deep_xml;
        for (int i = 0; i < 200; ++i) deep_xml += "<a>";
        for (int i = 0; i < 200; ++i) deep_xml += "</a>";
        const auto res = afp::format::parse_kbin_or_xml(
            afp::format::ByteSpan{reinterpret_cast<const std::byte*>(deep_xml.data()), deep_xml.size()});
        EXPECT_TRUE(!res.ok());
    }

    {
        afp::vm::VmSharedState st;
        st.dialect = afp::Dialect::ap2_legacy();
        afp::vm::Object arr;
        arr.is_array = true;
        const auto ref = st.objects.create(std::move(arr));
        st.global_scope.variables["arr"] = afp::vm::Value{ref};

        TestStrings ts;
        Bc bc(&ts);
        bc.push_str("arr"); bc.op(0x0Eu);
        bc.push_str("Infinity");
        bc.push_i32(1);
        bc.op(0x2Fu);
        bc.push_str("arr"); bc.op(0x0Eu);
        bc.push_str("99999999");
        bc.push_i32(2);
        bc.op(0x2Fu);
        bc.end();
        const auto raw = bc.finish();
        const auto prog = afp::format::decode_bytecode(raw, st.dialect, nullptr);
        EXPECT_TRUE(prog.ok());

        afp::vm::Interpreter interp(st);
        interp.execute(*prog.value, afp::vm::ClipHandle{1});
        const afp::vm::Object* o = st.objects.get(ref);
        EXPECT_TRUE(o != nullptr && o->elements.empty());

        afp::vm::VmSharedState abc_st;
        abc_st.dialect = afp::Dialect::ap2_modern();
        abc_st.dialect.vm_tier = afp::VmTier::Abc;
        afp::vm::Interpreter abc_interp(abc_st);
        abc_interp.execute(*prog.value, afp::vm::ClipHandle{1});
        EXPECT_TRUE(!abc_st.diagnostics.empty());
        EXPECT_TRUE(abc_st.diagnostics[0].kind == afp::vm::VmDiagnostic::Kind::UnimplementedOpcode);
    }
}

void test_review_rewind_replace_and_nested_masks() {
    TestStrings ts;
    TestBlock root;
    root.tag(0x84u, shape_def(1));
    root.tag(0x84u, shape_def(2));

    PlaceOpts p0;
    p0.char_id = 1;
    p0.name_ref = ts.add("actor");
    p0.transform = true;
    p0.a = 2.0f; p0.d = 2.0f; p0.tx = 10.0f; p0.ty = 0.0f;
    root.tag(0x7Fu, build_place(1, p0));
    root.end_frame();

    {
        std::vector<std::byte> mod;
        push_u32_le(mod, 0x1u | 0x4u | 0x400u);
        push_u16_le(mod, 1u);
        push_u16_le(mod, 0u);
        push_align4(mod);
        push_i32_le(mod, static_cast<std::int32_t>(50.0f * 20.0f));
        push_i32_le(mod, static_cast<std::int32_t>(20.0f * 20.0f));
        push_align4(mod);
        root.tag(0x7Fu, mod);
    }
    root.end_frame();

    PlaceOpts p2;
    p2.update = true;
    p2.has_char = true;
    p2.char_id = 2;
    root.tag(0x7Fu, build_place(1, p2));
    root.end_frame();

    root.tag(0x80u, remove_tag(0, 1));
    root.end_frame();

    const auto bytes = assemble_movie(ts, "rewind_replace", 60.0f, root.finish());
    const auto parsed = afp::format::parse_ap2(bytes, {}, afp::Dialect::ap2_modern());
    EXPECT_TRUE(parsed.ok());

    afp::stage::Stage stage(afp::Dialect::ap2_modern(), nullptr);
    EXPECT_TRUE(stage.load(*parsed.value));
    stage.goto_frame(stage.root(), 1, false);
    const auto actor_h = stage.find_path("actor");
    EXPECT_TRUE(actor_h.valid());

    EXPECT_NEAR(stage.get_transform(actor_h).a, 1.0f, 1e-3f);
    EXPECT_NEAR(stage.get_transform(actor_h).tx, 50.0f, 1e-3f);

    {
        TestStrings cs;
        TestBlock blink;
        blink.tag(0x84u, shape_def(1));
        PlaceOpts bp0;
        bp0.char_id = 1;
        bp0.name_ref = cs.add("blinker");
        blink.tag(0x7Fu, build_place(1, bp0));
        blink.end_frame();

        {
            std::vector<std::byte> fade_out;
            push_u32_le(fade_out, 0x1u | 0x8u | 0x2000u);
            push_u16_le(fade_out, 1u);
            push_u16_le(fade_out, 0u);
            push_align4(fade_out);
            push_u32_le(fade_out, 0xFFFFFF00u);
            push_align4(fade_out);
            blink.tag(0x7Fu, fade_out);
        }
        blink.end_frame();

        {
            std::vector<std::byte> restore;
            push_u32_le(restore, 0x1u | 0x8u);
            push_u16_le(restore, 1u);
            push_u16_le(restore, 0u);
            push_align4(restore);
            blink.tag(0x7Fu, restore);
        }
        blink.end_frame();

        {
            std::vector<std::byte> fade_tail;
            push_u32_le(fade_tail, 0x1u | 0x8u | 0x2000u);
            push_u16_le(fade_tail, 1u);
            push_u16_le(fade_tail, 0u);
            push_align4(fade_tail);
            push_u32_le(fade_tail, 0xFFFFFF00u);
            push_align4(fade_tail);
            blink.tag(0x7Fu, fade_tail);
        }
        blink.end_frame();

        const auto bbytes = assemble_movie(cs, "blink_reset", 60.0f, blink.finish());
        const auto bparsed = afp::format::parse_ap2(bbytes, {}, afp::Dialect::ap2_modern());
        EXPECT_TRUE(bparsed.ok());
        afp::stage::Stage bstage(afp::Dialect::ap2_modern(), nullptr);
        EXPECT_TRUE(bstage.load(*bparsed.value));
        const auto h0 = bstage.find_path("blinker");
        EXPECT_TRUE(h0.valid());
        EXPECT_NEAR(bstage.clip(h0)->color.mul.a, 1.0f, 1e-3f);
        bstage.step_ticks(1);
        EXPECT_NEAR(bstage.clip(h0)->color.mul.a, 0.0f, 1e-3f);
        bstage.step_ticks(1);
        EXPECT_NEAR(bstage.clip(h0)->color.mul.a, 1.0f, 1e-3f);
        bstage.step_ticks(1);
        EXPECT_NEAR(bstage.clip(h0)->color.mul.a, 0.0f, 1e-3f);
        bstage.step_ticks(1);
        const auto hw = bstage.find_path("blinker");
        EXPECT_TRUE(hw == h0);
        EXPECT_NEAR(bstage.clip(hw)->color.mul.a, 1.0f, 1e-3f);
    }

    {
        TestStrings rs;
        TestBlock rm_root;
        rm_root.tag(0x84u, shape_def(141));
        PlaceOpts po;
        po.char_id = 141;
        po.object_id = 7;
        po.name_ref = rs.add("flash");
        rm_root.tag(0x7Fu, build_place(26, po));
        rm_root.end_frame();
        rm_root.tag(0x80u, remove_tag(141, 26));
        rm_root.end_frame();
        rm_root.tag(0x80u, remove_tag(7, 26));
        rm_root.end_frame();
        rm_root.end_frame();

        const auto rbytes = assemble_movie(rs, "rm_obj_id", 60.0f, rm_root.finish());
        const auto rparsed = afp::format::parse_ap2(rbytes, {}, afp::Dialect::ap2_modern());
        EXPECT_TRUE(rparsed.ok());
        afp::stage::Stage rstage(afp::Dialect::ap2_modern(), nullptr);
        EXPECT_TRUE(rstage.load(*rparsed.value));
        EXPECT_TRUE(rstage.find_path("flash").valid());
        rstage.step_ticks(1);
        EXPECT_TRUE(rstage.find_path("flash").valid());
        rstage.step_ticks(1);
        EXPECT_TRUE(!rstage.find_path("flash").valid());

        rstage.goto_frame(rstage.root(), 1, false);
        EXPECT_TRUE(rstage.find_path("flash").valid());
        rstage.goto_frame(rstage.root(), 3, false);
        EXPECT_TRUE(!rstage.find_path("flash").valid());
        rstage.goto_frame(rstage.root(), 2, false);
        EXPECT_TRUE(!rstage.find_path("flash").valid());
    }

    stage.goto_frame(stage.root(), 3, false);
    EXPECT_TRUE(!stage.find_path("actor").valid());
    stage.goto_frame(stage.root(), 2, false);
    const auto rebuilt = stage.find_path("actor");
    EXPECT_TRUE(rebuilt.valid());
    EXPECT_TRUE(stage.clip(rebuilt)->character_id == 2u);

    stage.set_rect_mask(stage.root(), 0.0f, 100.0f, 0.0f, 100.0f);
    stage.set_rect_mask(rebuilt, 10.0f, 20.0f, 10.0f, 20.0f);
    stage.clip(rebuilt)->hsv_shift = afp::stage::HsvShift{0.0f, 0.0f, 0.0f, true};

    afp::render::DrawList dl;
    stage.emit_draw_list(dl);
    bool saw_hsv_mono = false;
    int rect_clip_restores_to_parent = 0;
    for (const auto& cmd : dl.commands()) {
        if (const auto* pf = std::get_if<afp::render::PushFilterCmd>(&cmd)) {
            if (pf->filter.kind == afp::render::FilterKind::HsvMono) saw_hsv_mono = true;
        } else if (const auto* rc = std::get_if<afp::render::SetRectClipCmd>(&cmd)) {
            if (rc->local_rect.has_value() && rc->local_rect->width == 100.0f) {
                ++rect_clip_restores_to_parent;
            }
        }
    }
    EXPECT_TRUE(saw_hsv_mono);

    EXPECT_TRUE(rect_clip_restores_to_parent >= 2);
}

void test_phase3_texture_decode() {
    using namespace afp::format;
    using Pixel = std::array<std::uint8_t, 4>;
    const auto decode = [](std::uint8_t id, std::initializer_list<std::uint8_t> bytes,
                           std::uint16_t w = 1, std::uint16_t h = 1,
                           afp::TextureFormatDialect dialect = afp::TextureFormatDialect::Standard,
                           Endian endian = Endian::Little) {
        return decode_texture_rgba8(std::as_bytes(std::span{bytes.begin(), bytes.size()}),
                                    w, h, id, dialect, endian);
    };
    const auto check = [&](const auto& result, std::size_t pixel, Pixel expected) {
        EXPECT_TRUE(result.ok());
        if (result.ok()) {
            const auto& data = *result.value;
            EXPECT_TRUE(pixel * 4 + 4 <= data.size());
            if (pixel * 4 + 4 <= data.size()) {
                for (std::size_t i = 0; i < 4; ++i) EXPECT_TRUE(data[pixel * 4 + i] == expected[i]);
            }
        }
    };

    check(decode(0x01, {80}), 0, {255, 255, 255, 80});
    check(decode(0x01, {80}, 1, 1, afp::TextureFormatDialect::Mga), 0, {80, 80, 80, 255});
    check(decode(0x03, {80}), 0, {80, 80, 80, 80});
    check(decode(0x05, {80}), 0, {80, 80, 80, 255});
    check(decode(0x0B, {0xE0, 0x07}), 0, {0, 255, 0, 255});
    check(decode(0x0D, {0x38, 0x12}), 0, {17, 34, 51, 136});
    check(decode(0x0E, {2, 3, 4}), 0, {2, 3, 4, 255});
    check(decode(0x10, {2, 3, 4, 5}), 0, {2, 3, 4, 5});
    check(decode(0x13, {0x00, 0xFC}), 0, {255, 0, 0, 255});
    check(decode(0x14, {5, 2, 3, 4}), 0, {2, 3, 4, 255});
    check(decode(0x15, {5, 2, 3, 4}), 0, {2, 3, 4, 5});
    check(decode(0x1B, {30, 60}), 0, {30, 30, 30, 60});
    check(decode(0x1E, {30, 60}), 0, {60, 60, 60, 30});
    check(decode(0x1F, {0x12, 0x83}), 0, {51, 17, 34, 136});
    check(decode(0x1F, {0xE0, 0x07}, 1, 1, afp::TextureFormatDialect::Ddr), 0, {0, 255, 0, 255});
    check(decode(0x20, {4, 3, 2, 5}), 0, {2, 3, 4, 5});
    check(decode(0x22, {0x12, 0x38}), 0, {17, 34, 51, 136});
    check(decode(0x23, {0x07, 0xE0}), 0, {0, 255, 0, 255});
    check(decode(0x24, {0xF8, 0x01}), 0, {255, 0, 0, 255});

    const auto bc1 = decode(0x16, {0, 0, 0, 0xF8, 0x0D, 0, 0, 0}, 2, 1);
    check(bc1, 0, {255, 0, 0, 255});
    check(bc1, 1, {0, 0, 0, 0});
    check(decode(0x16, {0xF8, 0, 0, 0, 0, 0, 0, 0}, 1, 1,
                 afp::TextureFormatDialect::Standard, Endian::Big), 0, {255, 0, 0, 255});

    const auto bc2 = decode(0x18, {0xE3, 0, 0, 0, 0, 0, 0, 0, 0x1F, 0, 0, 0, 0, 0, 0, 0}, 2, 1);
    check(bc2, 0, {0, 0, 255, 51});
    check(bc2, 1, {0, 0, 255, 238});

    const auto bc3 = decode(0x1A, {0, 200, 0x3E, 0, 0, 0, 0, 0, 0, 0xF8, 0, 0, 0, 0, 0, 0}, 2, 1);
    check(bc3, 0, {255, 0, 0, 0});
    check(bc3, 1, {255, 0, 0, 255});
    check(decode(0x1A, {210, 0, 2, 0, 0, 0, 0, 0, 0, 0xF8, 0, 0, 0, 0, 0, 0}), 0, {255, 0, 0, 180});
    EXPECT_TRUE(!decode(0x1A, {0, 0}).ok());
    const auto edge = decode(0x16, {0, 0xF8, 0, 0, 0, 0, 0, 0,
                                    0xE0, 7, 0, 0, 0, 0, 0, 0}, 5, 3);
    check(edge, 13, {255, 0, 0, 255});
    check(edge, 14, {0, 255, 0, 255});
    EXPECT_TRUE(!decode(0x20, {}, 65535, 65535).ok());
    EXPECT_TRUE(!decode(0x18, {}, 65535, 65535).ok());
    EXPECT_TRUE(!decode(0x16, {}, 0, 1).ok());
    EXPECT_TRUE(!decode(0x21, {0, 0}).ok());

    const auto uv = remap_ge2d_uv({0.25f, 0.75f}, {0.125f, 0.25f, 0.5f, 0.25f}, 0x40, afp::Dialect::pes_compat());
    EXPECT_NEAR(uv.x, 0.25f, 1e-5f);
    EXPECT_NEAR(uv.y, 0.4375f, 1e-5f);
    const afp::Rect region{0.125f, 0.25f, 0.5f, 0.25f};
    const auto modern = remap_ge2d_uv({0.25f, 0.75f}, region, 0x43, afp::Dialect::ap2_modern());
    EXPECT_NEAR(modern.x, 0.25f, 1e-5f);
    EXPECT_NEAR(modern.y, 0.4375f, 1e-5f);
    const auto atlas = remap_ge2d_uv({0.25f, 0.75f}, region, 0x03, afp::Dialect::ap2_modern());
    EXPECT_NEAR(atlas.x, 0.25f, 1e-5f);
    EXPECT_NEAR(atlas.y, 0.75f, 1e-5f);
}

void test_phase3_vector_tessellation() {
    using namespace afp::format;
    Ap2Movie movie;
    Ap2PlaceObjectTag place;
    place.src_tag_id = std::uint16_t{1};
    place.depth = 1;
    Ap2VectorMaskContour concave;
    concave.vertex_flags = 0x2;
    concave.anchors = {{4, 4}, {0, 4}, {0, 0}, {1, 0}, {1, 3}, {4, 3}};
    place.vector_mask.push_back(concave);
    Ap2VectorMaskContour curved;
    curved.slot = 1;
    curved.vertex_flags = 0x10;
    curved.anchors = {{0, 0}, {4, 0}, {4, 4}, {0, 4}};
    curved.tangent_in = {{0, 0}, {3, -3}, {4, 4}, {0, 4}};
    curved.tangent_out = {{1, -3}, {4, 0}, {4, 4}, {0, 4}};
    place.vector_mask.push_back(curved);
    Ap2VectorMaskContour fan;
    fan.slot = 2;
    fan.vertex_flags = 4;
    fan.anchors = {{0, 0}, {0, 4}, {4, 4}, {4, 0}};
    place.vector_mask.push_back(fan);
    fan.slot = 3;
    fan.vertex_flags = 0xC;
    place.vector_mask.push_back(fan);
    curved.slot = 4;
    curved.anchors = {{0, 0}, {4, 0}};
    curved.tangent_in = {{0, 3}, {4, -3}};
    curved.tangent_out = {{0, -3}, {4, 3}};
    place.vector_mask.push_back(curved);
    fan.slot = 5;
    fan.anchors = {{0, 0}, {4, 4}, {0, 3}, {4, 0}, {6, 2}};
    place.vector_mask.push_back(fan);
    fan.slot = 6;
    fan.anchors.resize(65536);
    place.vector_mask.push_back(fan);
    movie.root.tags = {{0x84, 0, 0, Ap2ShapeTag{0, 1, "mask"}}, {0x7F, 0, 0, place}};
    movie.root.frames = {{0, 2}};
    afp::stage::Stage stage;
    EXPECT_TRUE(stage.load(movie));
    afp::render::DrawList list;
    stage.emit_draw_list(list);
    unsigned seen = 0;
    for (const auto& cmd : list.commands()) {
        const auto* mesh = std::get_if<afp::render::DrawVectorMaskCmd>(&cmd);
        if (!mesh) continue;
        ++seen;
        if (mesh->slot_index == 0) {
            const auto& v = mesh->vertices;
            const auto& idx = mesh->indices;
            EXPECT_TRUE(idx.size() == 12);
            float area = 0;
            for (std::size_t i = 0; i < idx.size(); i += 3) {
                const auto a = v[idx[i]], b = v[idx[i + 1]], c = v[idx[i + 2]];
                const auto signed_area = ((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)) / 2;
                EXPECT_TRUE(signed_area > 0);
                area += signed_area;
            }
            EXPECT_NEAR(area, 7.0f, 1e-5f);
        } else if (mesh->slot_index == 1) {
            EXPECT_TRUE(mesh->vertices.size() > 4);
            EXPECT_TRUE(mesh->indices.size() == (mesh->vertices.size() - 2) * 3);
            bool bulge = false;
            for (const auto& vertex : mesh->vertices) bulge = bulge || vertex.y < -1.0f;
            EXPECT_TRUE(bulge);
        } else if (mesh->slot_index == 4) {
            EXPECT_TRUE(mesh->vertices.size() > 2 && !mesh->indices.empty());
        } else {
            EXPECT_TRUE(mesh->indices == (std::vector<std::uint16_t>{0, 1, 2, 0, 2, 3}));
            EXPECT_NEAR(mesh->vertices[1].x, mesh->slot_index == 2 ? 4.0f : 0.0f, 1e-5f);
        }
    }
    EXPECT_TRUE(seen == 5);
}

void test_phase3_projection() {
    using namespace afp::format;
    Ap2Movie movie;
    Ap2PlaceCameraTag camera;
    camera.center = std::array<float, 3>{10, 20, -6};
    camera.focal_length = 22.0f;
    Ap2PlaceObjectTag place;
    place.src_tag_id = std::uint16_t{1};
    place.depth = 1;
    place.flags1 = 0x4000000;
    place.tz = 4.0f;
    place.has_3x3_matrix = true;
    place.matrix_3x3[6] = 0.5f;
    Ap2PlaceCameraTag update;
    update.focal_length = 11.0f;
    movie.root.tags = {{0x84, 0, 0, Ap2ShapeTag{0, 1, "tilt"}}, {0x88, 0, 0, camera},
                       {0x7F, 0, 0, place}, {0x88, 0, 0, update}};
    movie.root.frames = {{0, 3}, {3, 1}};
    afp::stage::Stage stage;
    EXPECT_TRUE(stage.load(movie));
    const auto check = [&](float x, float y) {
        afp::render::DrawList list;
        stage.emit_draw_list(list);
        EXPECT_TRUE(list.size() == 1);
        if (list.size() != 1) return;
        const auto& shape = std::get<afp::render::DrawShapeCmd>(list.commands().front());
        EXPECT_TRUE(shape.use_3d);
        const auto& m = shape.transform_3d.m;
        const float d = m[3] * 2 + m[7] * 4 + m[15];
        EXPECT_NEAR(d, 11.0f, 1e-5f);
        EXPECT_NEAR((m[0] * 2 + m[4] * 4 + m[12]) / d, x, 1e-5f);
        EXPECT_NEAR((m[1] * 2 + m[5] * 4 + m[13]) / d, y, 1e-5f);
    };
    check(-6, -12);
    stage.next_frame(stage.root());
    check(2, 4);
    stage.goto_frame(stage.root(), 0, false);
    check(-6, -12);
}

struct CurveKnot {
    double x, y;
    double in_x, in_y;
    double out_x, out_y;
};

void check_curve_mesh(const afp::render::DrawVectorMaskCmd& mesh, std::span<const CurveKnot> knots,
                      std::span<const afp::Vec2> probes) {
    using Point = std::array<double, 2>;
    std::vector<Point> outline;
    for (std::size_t i = 0; i < knots.size(); ++i) {
        const auto& a = knots[i];
        const auto& b = knots[(i + 1) % knots.size()];
        for (int sample = 0; sample < 256; ++sample) {
            const double t = sample / 256.0;
            std::array<Point, 4> chain{{{a.x, a.y}, {a.x + a.out_x, a.y + a.out_y},
                                         {b.x + b.in_x, b.y + b.in_y}, {b.x, b.y}}};
            for (std::size_t remaining = 3; remaining > 0; --remaining) {
                for (std::size_t k = 0; k < remaining; ++k) {
                    chain[k][0] = std::lerp(chain[k][0], chain[k + 1][0], t);
                    chain[k][1] = std::lerp(chain[k][1], chain[k + 1][1], t);
                }
            }
            outline.push_back(chain[0]);
        }
    }
    double shoelace = 0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const auto [ax, ay] = outline[i];
        const auto [bx, by] = outline[(i + 1) % outline.size()];
        shoelace += ax * by - ay * bx;
    }
    const auto triangle_cross = [](afp::Vec2 a, afp::Vec2 b, afp::Vec2 p) {
        return double(b.x - a.x) * (p.y - a.y) - double(b.y - a.y) * (p.x - a.x);
    };
    double mesh_area = 0;
    std::vector<bool> covered(probes.size());
    EXPECT_TRUE(!mesh.indices.empty() && mesh.indices.size() % 3 == 0);
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const auto a = mesh.indices[i], b = mesh.indices[i+1], c = mesh.indices[i+2];
        if (std::max({a, b, c}) >= mesh.vertices.size()) { EXPECT_TRUE(false); return; }
        const auto p = mesh.vertices[a], q = mesh.vertices[b], r = mesh.vertices[c];
        const double signed_area = triangle_cross(p, q, r);
        mesh_area += std::abs(signed_area) * 0.5;
        if (signed_area == 0) continue;
        const double sign = signed_area > 0 ? 1 : -1;
        for (std::size_t k = 0; k < probes.size(); ++k) {
            covered[k] = covered[k] || (sign * triangle_cross(p, q, probes[k]) >= 0 &&
                sign * triangle_cross(q, r, probes[k]) >= 0 &&
                sign * triangle_cross(r, p, probes[k]) >= 0);
        }
    }
    const double reference = std::abs(shoelace) * 0.5;
    EXPECT_NEAR(mesh_area / reference, 1.0, 0.01);
    for (std::size_t k = 0; k < probes.size(); ++k) {
        const auto [px, py] = probes[k];
        bool inside = false;
        for (std::size_t i = 0; i < outline.size(); ++i) {
            const auto [ax, ay] = outline[i];
            const auto [bx, by] = outline[(i + 1) % outline.size()];
            if ((ay > py) != (by > py) && px < ax + (py - ay) * (bx - ax) / (by - ay)) inside = !inside;
        }
        EXPECT_TRUE(inside == covered[k]);
    }
}

void test_regressions_bezier_filter_and_terminal_child() {
    using namespace afp;
    using namespace afp::format;
    using namespace afp::render;

    constexpr std::array rounded{
        CurveKnot{180, 2, 99, 0, -99, 0}, CurveKnot{1, 180, 0, -99, 0, 99},
        CurveKnot{180, 359, -99, 0, 99, 0}, CurveKnot{359, 180, 0, 99, 0, -99},
    };
    constexpr std::array concave{
        CurveKnot{32, 0, 0, 0, 0, 0}, CurveKnot{32, 32, 0, 0, 0, 0},
        CurveKnot{23, 32, 0, 0, 0, 0}, CurveKnot{23, 10, 0, 0, 0, 0},
        CurveKnot{9, 10, 0, 0, 0, 0}, CurveKnot{9, 32, 0, 0, 0, 0},
        CurveKnot{0, 32, 0, 0, 0, 0}, CurveKnot{0, 0, 0, 0, 0, 0},
    };
    for (const auto& [flags, knots] : {
             std::pair{0x9118u, std::span<const CurveKnot>{rounded}},
             std::pair{0x9138u, std::span<const CurveKnot>{rounded}},
             std::pair{0x913Cu, std::span<const CurveKnot>{concave}},
         }) {
        std::vector<std::byte> vmp;
        push_u32_le(vmp, 1u);
        push_u16_le(vmp, static_cast<std::uint16_t>(flags));
        push_u16_le(vmp, static_cast<std::uint16_t>(knots.size()));
        for (const auto& [x, y, in_x, in_y, out_x, out_y] : knots) {
            for (const double v : {x, y, in_x, in_y, out_x, out_y})
                push_i16_le(vmp, static_cast<std::int16_t>(v * 20));
        }

        TestStrings ts;
        TestBlock root;
        root.tag(0x84u, shape_def(1));
        PlaceOpts po;
        po.char_id = 1;
        po.vector_mask_payload = vmp;
        root.tag(0x7Fu, build_place(1, po));
        root.end_frame();
        const auto raw = assemble_movie(ts, "bez", 60.0f, root.finish());
        const auto parsed = parse_ap2(raw, {}, Dialect::ap2_modern());
        EXPECT_TRUE(parsed.ok());
        if (parsed.ok()) {
            stage::Stage st(Dialect::ap2_modern());
            EXPECT_TRUE(st.load(*parsed.value));
            DrawList dl;
            st.emit_draw_list(dl);
            constexpr std::array probes{
                Vec2{180, 180}, Vec2{4, 4}, Vec2{95, 72},
                Vec2{28, 26}, Vec2{16, 24}, Vec2{6, 22}, Vec2{18, 6},
            };
            std::size_t meshes = 0;
            for (const auto& cmd : dl.commands()) {
                if (const auto* mesh = std::get_if<DrawVectorMaskCmd>(&cmd)) {
                    check_curve_mesh(*mesh, knots, probes);
                    ++meshes;
                }
            }
            EXPECT_TRUE(meshes == 1u);
        }
    }

    {
        Ap2Movie mv;
        Ap2PlaceObjectTag place;
        place.src_tag_id = std::uint16_t{1};
        place.depth = 1;
        place.hsl_shift = Ap2HslShift{110, -10, 0, false};
        Ap2FilterRecord flt;
        flt.raw_type = 6u;
        flt.effective_type = 100u;
        flt.is_hybrid_color_matrix_hsv = true;
        flt.spec.kind = FilterKind::Hsv;
        flt.spec.hsv_hue = 110.0f;
        flt.spec.hsv_saturation = -10.0f;
        flt.spec.hsv_value = 0.0f;
        place.filters.push_back(flt);
        mv.root.tags = {{0x84u, 0, 0, Ap2ShapeTag{0, 1, "s1"}}, {0x7Fu, 0, 0, place}};
        mv.root.frames = {{0, 2}};
        stage::Stage st(Dialect::ap2_modern());
        EXPECT_TRUE(st.load(mv));
        DrawList dl;
        st.emit_draw_list(dl);
        int hsv_count = 0, cm_count = 0;
        float emitted_hue = 0.0f;
        for (const auto& cmd : dl.commands()) {
            if (const auto* pf = std::get_if<PushFilterCmd>(&cmd)) {
                if (pf->filter.kind == FilterKind::Hsv) {
                    ++hsv_count;
                    emitted_hue = pf->filter.hsv_hue;
                } else if (pf->filter.kind == FilterKind::ColorMatrix) {
                    ++cm_count;
                }
            }
        }
        EXPECT_TRUE(hsv_count == 1 && cm_count == 0);
        EXPECT_NEAR(emitted_hue, 110.0f, 1e-4f);
    }

    {
        auto child_blk = std::make_shared<Ap2ContainerBlock>();
        Ap2PlaceObjectTag late;
        late.src_tag_id = std::uint16_t{1};
        late.depth = 1;
        child_blk->tags = {{0x7Fu, 0, 0, late}};
        child_blk->frames = {{0, 0}, {0, 1}, {1, 0}};

        Ap2Movie mv;
        Ap2PlaceObjectTag pchild;
        pchild.src_tag_id = std::uint16_t{2};
        pchild.depth = 1;
        mv.root.tags = {
            {0x84u, 0, 0, Ap2ShapeTag{0, 1, "late_label"}},
            {0x79u, 0, 0, Ap2DefineSpriteTag{0, 2, child_blk}},
            {0x7Fu, 0, 0, pchild},
        };
        mv.root.frames = {{0, 3}, {3, 0}, {3, 0}};

        stage::Stage st(Dialect::ap2_modern());
        st.set_loop_root(false);
        EXPECT_TRUE(st.load(mv));
        st.step_ticks(10);
        EXPECT_TRUE(st.is_finished());
        DrawList dl;
        st.emit_draw_list(dl);
        int shapes = 0;
        for (const auto& cmd : dl.commands()) {
            if (std::holds_alternative<DrawShapeCmd>(cmd)) ++shapes;
        }
        EXPECT_TRUE(shapes == 1);
    }
}

[[nodiscard]] std::vector<std::byte> triangle_mask_payload() {
    std::vector<std::byte> payload;
    push_u32_le(payload, 1u);
    push_u16_le(payload, 0u);
    push_i16_le(payload, 3);
    push_i16_le(payload, 0); push_i16_le(payload, 0);
    push_i16_le(payload, 200); push_i16_le(payload, 0);
    push_i16_le(payload, 200); push_i16_le(payload, 200);
    return payload;
}

[[nodiscard]] std::vector<std::byte> build_scopes_movie(TestStrings& ts) {
    TestBlock nested;
    nested.tag(0x84u, shape_def(10));
    PlaceOpts inner;
    inner.char_id = 10;
    inner.name_ref = ts.add("inner");
    inner.hsl = std::array<int, 3>{30, 0, 0};
    nested.tag(0x7Fu, build_place(1, inner));
    nested.end_frame();
    nested.end_frame();

    TestBlock root;
    for (std::uint16_t id : {std::uint16_t{5}, std::uint16_t{6}, std::uint16_t{7}, std::uint16_t{8}, std::uint16_t{10}}) {
        root.tag(0x84u, shape_def(id));
    }
    root.tag(0x79u, sprite_def(20, nested.finish()));
    PlaceOpts masker_a;
    masker_a.char_id = 5; masker_a.name_ref = ts.add("ma");
    masker_a.transform = true; masker_a.tx = 3.0f; masker_a.ty = 5.0f;
    masker_a.clip_depth = std::uint16_t{8};
    root.tag(0x7Fu, build_place(5, masker_a));
    PlaceOpts masker_b;
    masker_b.char_id = 5; masker_b.name_ref = ts.add("mb");
    masker_b.clip_depth = std::uint16_t{9};
    root.tag(0x7Fu, build_place(6, masker_b));
    PlaceOpts masked;
    masked.char_id = 6; masked.name_ref = ts.add("masked"); masked.blend = std::uint8_t{8};
    root.tag(0x7Fu, build_place(7, masked));
    PlaceOpts deep;
    deep.char_id = 8; deep.name_ref = ts.add("deep");
    root.tag(0x7Fu, build_place(8, deep));
    PlaceOpts edge;
    edge.char_id = 7; edge.name_ref = ts.add("edge");
    edge.hsl = std::array<int, 3>{90, 20, -10};
    root.tag(0x7Fu, build_place(9, edge));
    PlaceOpts outer;
    outer.char_id = 20; outer.name_ref = ts.add("outer"); outer.blend = std::uint8_t{8};
    root.tag(0x7Fu, build_place(11, outer));
    root.end_frame();
    root.tag(0x80u, remove_tag(0, 7));
    root.end_frame();
    PlaceOpts again;
    again.char_id = 6; again.name_ref = ts.add("masked"); again.blend = std::uint8_t{8};
    again.vector_mask_payload = triangle_mask_payload();
    root.tag(0x7Fu, build_place(7, again));
    root.end_frame();
    root.end_frame();
    return assemble_movie(ts, "scopes", 60.0f, root.finish());
}

void expect_valid_draw_list(const afp::render::DrawList& list) {
    const auto report = afp::render::DrawListValidator::validate(list);
    if (!report.ok || !report.issues.empty()) std::cerr << report.to_string() << "\n";
    EXPECT_TRUE(report.ok);
    EXPECT_TRUE(report.issues.empty());
}

bool has_issue(const afp::render::DrawListValidationReport& report,
               afp::render::DrawListValidationCode code, std::size_t index) {
    for (const auto& issue : report.issues) {
        if (issue.code == code && issue.command_index == index) return true;
    }
    return false;
}

[[nodiscard]] afp::render::DrawVectorMaskCmd vector_mask_cmd(std::uint32_t slot, bool colored) {
    afp::render::DrawVectorMaskCmd cmd;
    cmd.slot_index = slot;
    cmd.colored = colored;
    return cmd;
}

void expect_issue(const afp::render::DrawList& list,
                  afp::render::DrawListValidationCode code, std::size_t index) {
    const auto report = afp::render::DrawListValidator::validate(list);
    if (!has_issue(report, code, index)) std::cerr << report.to_string() << "\n";
    EXPECT_TRUE(has_issue(report, code, index));
    EXPECT_TRUE(!report.ok);
    EXPECT_TRUE(report.command_count == list.size());
}

void test_stage_telemetry() {
    using afp::stage::Stage;
    using afp::stage::StageTelemetry;
    static_assert(std::is_trivially_copyable_v<StageTelemetry> && std::is_standard_layout_v<StageTelemetry>);
    const afp::Dialect dialect = afp::Dialect::ap2_modern();

    TestStrings ts;

    TestBlock box;
    box.tag(0x84u, shape_def(6));
    PlaceOpts leaf;
    leaf.char_id = 6;
    leaf.name_ref = ts.add("leaf");
    box.tag(0x7Fu, build_place(1, leaf));
    for (int i = 0; i < 6; ++i) box.end_frame();

    TestBlock root;
    root.tag(0x84u, shape_def(5));
    root.tag(0x79u, sprite_def(10, box.finish()));

    PlaceOpts hero;
    hero.char_id = 5;
    hero.object_id = 0x11;
    hero.name_ref = ts.add("hero");
    std::vector<std::byte> mask;
    push_u32_le(mask, 3u);
    push_u16_le(mask, 0u); push_i16_le(mask, 3);
    push_i16_le(mask, 0); push_i16_le(mask, 0);
    push_i16_le(mask, 80); push_i16_le(mask, 0);
    push_i16_le(mask, 0); push_i16_le(mask, 80);
    push_u16_le(mask, 0u); push_i16_le(mask, 3);
    push_i16_le(mask, 0); push_i16_le(mask, 0);
    push_i16_le(mask, 20); push_i16_le(mask, 0);
    push_i16_le(mask, 40); push_i16_le(mask, 0);
    hero.vector_mask_payload = mask;
    auto hero_tag = build_place(1, hero);
    hero_tag[1] = static_cast<std::byte>(std::to_integer<std::uint8_t>(hero_tag[1]) | 0x80u);
    root.tag(0x7Fu, hero_tag);
    PlaceOpts box_place;
    box_place.char_id = 10;
    box_place.object_id = 0x12;
    box_place.name_ref = ts.add("box");
    root.tag(0x7Fu, build_place(2, box_place));
    root.tag(0x85u, {std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}});
    root.end_frame();
    root.tag(0x80u, remove_tag(0x99, 1));
    root.end_frame();
    root.tag(0x80u, remove_tag(0, 7));
    root.end_frame();
    root.tag(0x80u, remove_tag(0x11, 1));
    root.end_frame();
    root.tag(0x80u, remove_tag(0, 2));
    root.end_frame();
    root.end_frame();

    const auto bytes = assemble_movie(ts, "tele", 60.0f, root.finish());
    Stage stage(dialect);
    EXPECT_TRUE(stage.load(bytes));
    const auto root_h = stage.root();
    EXPECT_TRUE(stage.find_path("hero").valid() && stage.find_path("box").valid());
    EXPECT_TRUE(stage.find_path("box/leaf").valid());

    {
        const StageTelemetry& t = stage.telemetry();
        EXPECT_TRUE(t.step_count == 0u && t.ticks_dropped == 0u && t.root_wrap_count == 0u);
        EXPECT_TRUE(t.instances_created == 4u && t.instances_removed == 0u);
        EXPECT_TRUE(t.active_instances == 4u && t.peak_active_instances == 4u);
        EXPECT_TRUE(t.unhandled_flag_count == 1u);
        EXPECT_TRUE(t.empty_mask_contours == 1u);
        EXPECT_TRUE(t.unhandled_tag_count == 1u);
        EXPECT_TRUE(t.goto_count == 0u && t.rewind_count == 0u && t.deep_goto_count == 0u);
        EXPECT_TRUE(t.remove_tag_count == 0u && t.remove_depth_miss_count == 0u &&
                    t.remove_id_mismatch_count == 0u);
        EXPECT_TRUE(t.draw_items_emitted == 0u && t.vector_masks_emitted == 0u &&
                    t.dropped_draw_items == 0u);
    }

    afp::render::DrawList dl;
    stage.emit_draw_list(dl);
    EXPECT_TRUE(stage.telemetry().draw_items_emitted == 2u);
    EXPECT_TRUE(stage.telemetry().vector_masks_emitted == 1u);
    stage.emit_draw_list(dl);
    EXPECT_TRUE(stage.telemetry().draw_items_emitted == 4u);
    EXPECT_TRUE(stage.telemetry().vector_masks_emitted == 2u);
#if !defined(_ITERATOR_DEBUG_LEVEL) || _ITERATOR_DEBUG_LEVEL == 0

    allocation_count = 0;
    count_allocations = true;
    stage.emit_draw_list(dl);
    count_allocations = false;
    EXPECT_TRUE(allocation_count == 0);
#endif
    EXPECT_TRUE(stage.telemetry().step_count == 0u);

    stage.step_ticks(1);
    stage.step_ticks(1);
    stage.step_ticks(1);
    stage.step_ticks(1);
    {
        const StageTelemetry& t = stage.telemetry();
        EXPECT_TRUE(t.step_count == 4u && stage.tick_count() == 4u);
        EXPECT_TRUE(t.remove_tag_count == 4u);
        EXPECT_TRUE(t.remove_id_mismatch_count == 1u && t.remove_depth_miss_count == 1u);
        EXPECT_TRUE(t.instances_created == 4u && t.instances_removed == 3u);
        EXPECT_TRUE(t.active_instances == 1u && t.peak_active_instances == 4u);
        EXPECT_TRUE(!stage.find_path("hero").valid() && !stage.find_path("box").valid());
    }

    stage.goto_frame(root_h, 0, true);
    {
        const StageTelemetry& t = stage.telemetry();
        EXPECT_TRUE(t.rewind_count == 1u && t.goto_count == 1u);
        EXPECT_TRUE(t.instances_created == 7u && t.instances_removed == 3u && t.active_instances == 4u);
        EXPECT_TRUE(stage.find_path("hero").valid() && stage.find_path("box/leaf").valid());

        EXPECT_TRUE(t.unhandled_flag_count == 2u && t.empty_mask_contours == 2u);
        EXPECT_TRUE(t.unhandled_tag_count == 1u);
        EXPECT_TRUE(t.step_count == 4u);
    }
    const auto box_h = stage.find_path("box");
    const auto hero_h = stage.find_path("hero");

    stage.deep_goto_frame(root_h, 2, true);
    {
        const StageTelemetry& t = stage.telemetry();
        EXPECT_TRUE(t.deep_goto_count == 2u);
        EXPECT_TRUE(t.goto_count == 3u && t.rewind_count == 1u);
        EXPECT_TRUE(stage.current_frame(root_h) == 2 && stage.current_frame(box_h) == 2);
        EXPECT_TRUE(t.remove_tag_count == 6u && t.remove_id_mismatch_count == 2u &&
                    t.remove_depth_miss_count == 2u);
        EXPECT_TRUE(t.instances_created == 7u && t.instances_removed == 3u && t.active_instances == 4u);
    }

    stage.goto_frame(root_h, 1, true);
    {
        const StageTelemetry& t = stage.telemetry();
        EXPECT_TRUE(t.rewind_count == 2u && t.goto_count == 4u && t.deep_goto_count == 2u);
        EXPECT_TRUE(t.instances_created == 7u && t.instances_removed == 3u && t.active_instances == 4u);
        EXPECT_TRUE(stage.find_path("hero") == hero_h && stage.find_path("box") == box_h);
        EXPECT_TRUE(t.unhandled_flag_count == 3u && t.empty_mask_contours == 3u);
    }

    EXPECT_TRUE(stage.reset());
    EXPECT_TRUE(stage.telemetry().instances_created == 4u && stage.telemetry().instances_removed == 0u);
    const auto result = stage.step_ex(0.125f, 3);
    EXPECT_TRUE(result.ticks_advanced == 3 && result.ticks_dropped == 4);
    EXPECT_TRUE(stage.telemetry().step_count == 3u && stage.telemetry().ticks_dropped == 4u);
    stage.step_ticks(4);
    {
        const StageTelemetry& t = stage.telemetry();
        EXPECT_TRUE(t.step_count == 7u && t.ticks_dropped == 4u);
        EXPECT_TRUE(t.root_wrap_count == 1u && stage.loop_count(root_h) == 1);
        EXPECT_TRUE(t.rewind_count == 1u && t.goto_count == 1u && t.deep_goto_count == 0u);

        EXPECT_TRUE(t.instances_created == 7u && t.instances_removed == 3u && t.active_instances == 4u);
        EXPECT_TRUE(t.peak_active_instances == 4u);
        EXPECT_TRUE(t.remove_tag_count == 5u && t.remove_id_mismatch_count == 2u &&
                    t.remove_depth_miss_count == 1u);
        EXPECT_TRUE(t.unhandled_flag_count == 2u && t.empty_mask_contours == 2u && t.unhandled_tag_count == 1u);
    }

    stage.reset_telemetry();
    {
        const StageTelemetry& t = stage.telemetry();
        EXPECT_TRUE(t.step_count == 0u && t.ticks_dropped == 0u && t.root_wrap_count == 0u);
        EXPECT_TRUE(t.goto_count == 0u && t.rewind_count == 0u && t.deep_goto_count == 0u);
        EXPECT_TRUE(t.remove_tag_count == 0u && t.remove_id_mismatch_count == 0u &&
                    t.remove_depth_miss_count == 0u);
        EXPECT_TRUE(t.unhandled_tag_count == 0u && t.unhandled_flag_count == 0u &&
                    t.empty_mask_contours == 0u);
        EXPECT_TRUE(t.draw_items_emitted == 0u && t.vector_masks_emitted == 0u && t.dropped_draw_items == 0u);
        EXPECT_TRUE(t.active_instances == 4u);
        EXPECT_TRUE(t.instances_created == 4u && t.instances_removed == 0u && t.peak_active_instances == 4u);
    }
    EXPECT_TRUE(stage.reset());

    for (const bool with_center : {false, true}) {
        TestStrings ts3;
        TestBlock r3;
        r3.tag(0x84u, shape_def(1));
        std::vector<std::byte> camera;
        if (with_center) {
            push_u16_le(camera, 3u);
            push_u16_le(camera, 0u);
            push_i32_le(camera, 0); push_i32_le(camera, 0); push_i32_le(camera, -40);
        } else {
            push_u16_le(camera, 2u);
            push_u16_le(camera, 0u);
        }
        push_i32_le(camera, 20);
        r3.tag(0x88u, camera);
        PlaceOpts solid;
        solid.char_id = 1;
        auto solid_tag = build_place(1, solid);

        solid_tag[3] = static_cast<std::byte>(std::to_integer<std::uint8_t>(solid_tag[3]) | 0x04u);
        r3.tag(0x7Fu, solid_tag);
        r3.end_frame();
        Stage projected(dialect);
        EXPECT_TRUE(projected.load(assemble_movie(ts3, "proj", 60.0f, r3.finish())));
        afp::render::DrawList out;
        projected.emit_draw_list(out);
        EXPECT_TRUE(projected.telemetry().dropped_draw_items == (with_center ? 0u : 1u));
        EXPECT_TRUE(projected.telemetry().draw_items_emitted == (with_center ? 1u : 0u));
        EXPECT_TRUE(out.size() == (with_center ? 1u : 0u));
    }
}

void test_vm_diagnostic_context() {
    using afp::vm::VmDiagnostic;
    const afp::Dialect legacy = afp::Dialect::ap2_legacy();

    {
        TestStrings ts;
        TestBlock kid;
        kid.end_frame();
        Bc action(&ts);
        action.push_i32(0);
        action.push_str("ghost_fn");
        action.op(0x1Eu);
        action.push_i32(1);
        action.push_str("aep_set_frame_control");
        action.op(0x1Eu);
        action.end();
        kid.tag(0x7Au, action.finish());
        kid.end_frame();
        kid.end_frame();
        TestBlock root;
        root.tag(0x79u, sprite_def(10, kid.finish()));
        PlaceOpts place;
        place.char_id = 10;
        place.name_ref = ts.add("kid");
        root.tag(0x7Fu, build_place(1, place));
        root.end_frame();
        for (int i = 0; i < 3; ++i) root.end_frame();
        const auto bytes = assemble_movie(ts, "diag", 60.0f, root.finish());

        TestHost host;
        afp::stage::Stage stage(legacy, &host);
        EXPECT_TRUE(stage.load(bytes));
        const auto kid_h = stage.find_path("kid");
        EXPECT_TRUE(kid_h.valid());
        EXPECT_TRUE(stage.vm_state().diagnostics.empty());
        stage.step_ticks(1);
        const auto& diags = stage.vm_state().diagnostics;
        EXPECT_TRUE(diags.size() == 2u);
        if (diags.size() == 2u) {
            EXPECT_TRUE(diags[0].kind == VmDiagnostic::Kind::ResolveFailed && diags[0].opcode == 0x1Eu);
            EXPECT_TRUE(diags[0].target == kid_h && diags[0].frame == 1 && diags[0].tick == 1u);
            EXPECT_TRUE(diags[0].function == "ghost_fn" && diags[0].builtin_id == 0u);
            EXPECT_TRUE(diags[1].kind == VmDiagnostic::Kind::TypeError && diags[1].opcode == 0x1Eu);
            EXPECT_TRUE(diags[1].target == kid_h && diags[1].frame == 1 && diags[1].tick == 1u);
            EXPECT_TRUE(diags[1].function == "aep_set_frame_control" && diags[1].builtin_id == 0x832u);
        }
        EXPECT_TRUE(host.logs.size() == 2u);
        stage.clear_diagnostics();
        EXPECT_TRUE(stage.vm_state().diagnostics.empty());
        stage.step_ticks(1);
        EXPECT_TRUE(stage.vm_state().diagnostics.empty());
    }

    {
        TestStrings ts;
        TestBlock root;
        root.end_frame();
        Bc loop(&ts);
        loop.goto_frame2(0x03u, 1u);
        loop.end();
        root.tag(0x7Au, loop.finish());
        root.end_frame();
        const auto bytes = assemble_movie(ts, "guard", 60.0f, root.finish());
        afp::stage::Stage stage(legacy);
        EXPECT_TRUE(stage.load(bytes));
        const auto root_h = stage.root();
        stage.step_ticks(1);
        EXPECT_TRUE(stage.telemetry().goto_count == 16u);
        const auto& diags = stage.vm_state().diagnostics;
        EXPECT_TRUE(diags.size() == 1u);
        if (!diags.empty()) {
            EXPECT_TRUE(diags[0].kind == VmDiagnostic::Kind::Guard && diags[0].opcode == 0x47u);
            EXPECT_TRUE(diags[0].target == root_h && diags[0].frame == 1 && diags[0].tick == 1u);
            EXPECT_TRUE(diags[0].function.empty() && diags[0].builtin_id == 0u);
        }
        EXPECT_TRUE(stage.current_frame(root_h) == 1);
    }

    {
        TestStrings ts;
        Bc bc(&ts);
        bc.push_i32(0);
        bc.push_str("ghost_fn");
        bc.op(0x1Eu);
        bc.end();
        const auto decoded = afp::format::decode_bytecode(bc.finish(), legacy, test_resolver(ts));
        EXPECT_TRUE(decoded.ok());
        if (decoded.ok()) {
            afp::vm::StageConfig config;
            config.dialect = legacy;
            afp::vm::VirtualMachine vm(config);
            (void)vm.step_frame();
            (void)vm.execute(*decoded.value);
            EXPECT_TRUE(vm.diagnostics().size() == 1u);
            if (!vm.diagnostics().empty()) {
                const auto& d = vm.diagnostics()[0];
                EXPECT_TRUE(d.kind == VmDiagnostic::Kind::ResolveFailed);
                EXPECT_TRUE(!d.target.valid() && d.frame == -1 && d.tick == 1u);
                EXPECT_TRUE(d.function == "ghost_fn" && d.builtin_id == 0u);
            }
            vm.clear_diagnostics();
            EXPECT_TRUE(vm.diagnostics().empty());
            (void)vm.reset();
            EXPECT_TRUE(vm.shared_state().tick == 0u);
        }
    }

    {
        TestStrings ts;
        TestBlock root;
        Bc flood(&ts);
        for (int i = 0; i < 4100; ++i) flood.op(0x07u);
        flood.end();
        root.tag(0x7Au, flood.finish());
        root.end_frame();
        const auto bytes = assemble_movie(ts, "flood", 60.0f, root.finish());
        afp::stage::Stage stage(afp::Dialect::ap2_modern());
        EXPECT_TRUE(stage.load(bytes));
        const auto& state = stage.vm_state();
        EXPECT_TRUE(state.diagnostics.size() == afp::vm::VmSharedState::kMaxDiagnostics);
        EXPECT_TRUE(state.diagnostics_dropped == 4u);
        if (!state.diagnostics.empty()) {
            const auto& d = state.diagnostics.front();
            EXPECT_TRUE(d.kind == VmDiagnostic::Kind::UnknownOpcode && d.opcode == 0x07u);
            EXPECT_TRUE(d.target == stage.root() && d.frame == 0 && d.tick == 0u);
        }
        stage.clear_diagnostics();
        EXPECT_TRUE(state.diagnostics.empty() && state.diagnostics_dropped == 0u);
        const auto root_h = stage.root();
        stage.goto_frame(root_h, 0, true);
        EXPECT_TRUE(state.diagnostics.size() == afp::vm::VmSharedState::kMaxDiagnostics);
        EXPECT_TRUE(state.diagnostics_dropped == 4u);
    }
}

void test_draw_list_validator() {
    using namespace afp::render;
    using afp::Color4;
    using afp::Mat2x3;
    using afp::Rect;
    using afp::Vec2;
    using Code = DrawListValidationCode;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const std::array<Vec2, 3> triangle{{{0, 0}, {10, 0}, {0, 10}}};
    const std::array<std::uint16_t, 3> indices{0, 1, 2};

    expect_valid_draw_list(DrawList{});
    {
        DrawList list;
        FilterSpec hue;
        hue.kind = FilterKind::Hsv;
        hue.hsv_hue = 30.0f;
        DrawShapeCmd shape;
        shape.transform = Mat2x3{2.0f, 0.5f, -0.25f, 3.0f, 5.0f, -7.0f};
        shape.color.add = Color4{0.1f, 0.0f, -0.5f, 1.0f};
        list.push_blend_layer(PushBlendLayerCmd{BlendMode::Additive, 8});
        list.push_mask(PushMaskCmd{});
        list.draw_vector_mask(vector_mask_cmd(1, false), triangle, indices);
        list.activate_mask();
        list.push_filter(hue);
        list.set_rect_clip(SetRectClipCmd{Rect{0.0f, 0.0f, 100.0f, 100.0f}});
        list.draw_shape(shape);
        list.set_rect_clip(SetRectClipCmd{std::nullopt, Mat2x3::identity()});
        list.pop_filter();
        list.deactivate_mask();
        list.pop_mask();
        list.pop_blend_layer();
        expect_valid_draw_list(list);
        const auto report = DrawListValidator::validate(list);
        EXPECT_TRUE(report.ok && report.error_count == 0u && report.warning_count == 0u);
        EXPECT_TRUE(report.draw_shapes == 1u && report.vector_masks == 1u && report.mask_scopes == 1u);
        EXPECT_TRUE(report.blend_layers == 1u && report.filters == 1u && report.rect_clips == 2u);
        EXPECT_TRUE(report.to_string().find("ok") != std::string::npos);
    }
    {

        DrawList list;
        list.set_rect_clip(SetRectClipCmd{Rect{0.0f, 0.0f, -1.0f, -1.0f}});
        list.set_rect_clip(SetRectClipCmd{std::nullopt, Mat2x3::identity()});
        expect_valid_draw_list(list);
    }

    {
        TestStrings ts;
        const auto bytes = build_scopes_movie(ts);
        afp::stage::Stage stage(afp::Dialect::ap2_modern());
        EXPECT_TRUE(stage.load(bytes));
        const auto deep = stage.find_path("deep");
        EXPECT_TRUE(deep.valid());
        stage.set_rect_mask(deep, 1.0f, 9.0f, 2.0f, 8.0f);
        DrawList list;
        for (int tick = 0; tick <= 8; ++tick) {
            stage.emit_draw_list(list);
            expect_valid_draw_list(list);
            const auto report = DrawListValidator::validate(list);
            EXPECT_TRUE(report.mask_scopes >= 1u && report.blend_layers >= 1u && report.filters >= 1u);
            if (tick == 0) {

                EXPECT_TRUE(report.mask_scopes == 3u && report.rect_clips == 2u);
            }

            if (tick % 4 >= 2) EXPECT_TRUE(report.vector_masks >= 1u);
            else EXPECT_TRUE(report.vector_masks == 0u);
            (void)stage.step_ticks(1);
        }
    }

    {
        DrawList list;
        DrawShapeCmd shape;
        shape.transform.a = nan;
        list.draw_shape(shape);
        expect_issue(list, Code::NonFiniteTransform, 0);
    }
    {
        DrawList list;
        DrawShapeCmd shape;
        shape.color.add.r = inf;
        list.draw_shape(shape);
        expect_issue(list, Code::NonFiniteColor, 0);
    }
    {
        DrawList list;
        DrawShapeCmd shape;
        shape.src_uv.width = nan;
        list.draw_shape(shape);
        expect_issue(list, Code::NonFiniteUv, 0);
    }
    {
        DrawList list;
        DrawShapeCmd shape;
        shape.dst_local.x = -inf;
        list.draw_shape(shape);
        expect_issue(list, Code::NonFiniteRect, 0);
    }
    {
        DrawList list;
        DrawShapeCmd shape;
        shape.use_3d = true;
        shape.transform_3d.m[15] = nan;
        list.push_mask(PushMaskCmd{});
        list.draw_shape(shape);
        expect_issue(list, Code::NonFiniteTransform3D, 1);
    }
    {
        DrawList list;
        PushBlendLayerCmd layer;
        layer.color.mul.g = nan;
        list.push_blend_layer(layer);
        list.pop_blend_layer();
        expect_issue(list, Code::NonFiniteColor, 0);
    }
    {
        DrawList list;
        FilterSpec blur;
        blur.kind = FilterKind::Blur;
        blur.blur_x = inf;
        list.push_filter(blur);
        expect_issue(list, Code::NonFiniteFilter, 0);
    }
    {
        DrawList list;
        SetRectClipCmd clip;
        clip.local_rect = Rect{0.0f, nan, 10.0f, 10.0f};
        list.set_rect_clip(clip);
        list.set_rect_clip(SetRectClipCmd{std::nullopt, Mat2x3::identity()});
        expect_issue(list, Code::NonFiniteRect, 0);
    }
    {
        const std::array<Vec2, 3> bad{{{0, 0}, {nan, 0}, {0, 10}}};
        DrawList list;
        list.draw_vector_mask(DrawVectorMaskCmd{}, bad, indices);
        expect_issue(list, Code::NonFiniteVertex, 0);
    }

    {
        DrawList list;
        list.activate_mask();
        expect_issue(list, Code::MaskActivateWithoutPush, 0);
    }
    {
        DrawList list;
        list.push_mask(PushMaskCmd{});
        list.push_mask(PushMaskCmd{});
        expect_issue(list, Code::MaskPushInvalidState, 1);
    }
    {
        DrawList list;
        list.push_mask(PushMaskCmd{});
        list.activate_mask();
        list.activate_mask();
        expect_issue(list, Code::MaskActivateNotWriting, 2);
    }
    {
        DrawList list;
        list.deactivate_mask();
        expect_issue(list, Code::MaskDeactivateNotActive, 0);
    }
    {
        DrawList list;
        list.pop_mask();
        expect_issue(list, Code::MaskPopNotInactive, 0);
    }
    {
        DrawList list;
        list.push_mask(PushMaskCmd{});
        expect_issue(list, Code::MaskUnclosed, 0);
    }
    {
        DrawList list;
        list.push_mask(PushMaskCmd{});
        list.activate_mask();
        list.deactivate_mask();
        expect_issue(list, Code::MaskUnclosed, 0);

        DrawList nested;
        nested.push_mask(PushMaskCmd{});
        nested.activate_mask();
        nested.push_blend_layer(PushBlendLayerCmd{BlendMode::Multiply, 3});
        const auto report = DrawListValidator::validate(nested);
        EXPECT_TRUE(has_issue(report, Code::MaskUnclosed, 0u));
        EXPECT_TRUE(has_issue(report, Code::BlendLayerUnclosed, 2u));
        EXPECT_TRUE(report.error_count == 2u);
    }
    {
        DrawList list;
        list.push_mask(PushMaskCmd{});
        list.push_mask(PushMaskCmd{});
        list.activate_mask();
        list.deactivate_mask();
        list.pop_mask();
        expect_issue(list, Code::MaskPushInvalidState, 1);

        EXPECT_TRUE(DrawListValidator::validate(list).error_count == 1u);
    }
    {
        DrawList list;
        list.pop_blend_layer();
        expect_issue(list, Code::BlendPopWithoutPush, 0);
    }
    {
        DrawList list;
        list.push_blend_layer(PushBlendLayerCmd{});
        expect_issue(list, Code::BlendLayerUnclosed, 0);
    }
    {
        DrawList list;
        list.pop_filter();
        expect_issue(list, Code::FilterPopWithoutPush, 0);
    }
    {
        DrawList list;
        list.push_filter(FilterSpec{});
        expect_issue(list, Code::FilterLayerUnclosed, 0);
    }
    {

        DrawList list;
        for (int i = 0; i < 255; ++i) {
            list.push_mask(PushMaskCmd{});
            list.activate_mask();
        }
        list.push_mask(PushMaskCmd{});
        DrawListValidationOptions options;
        options.max_issues = 4;
        const auto report = DrawListValidator::validate(list, options);
        EXPECT_TRUE(!report.ok && has_issue(report, Code::MaskNestingTooDeep, 510u));
        EXPECT_TRUE(report.mask_scopes == 256u && report.error_count == 256u);
        EXPECT_TRUE(report.issues.size() == 4u && report.truncated);
    }

    {
        const std::array<Vec2, 2> two{{{0, 0}, {10, 0}}};
        DrawList list;
        list.draw_vector_mask(DrawVectorMaskCmd{}, two, indices);
        expect_issue(list, Code::VectorMaskIndexOutOfRange, 0);
    }
    {
        const std::array<std::uint16_t, 2> partial{0, 1};
        DrawList list;
        list.draw_vector_mask(DrawVectorMaskCmd{}, triangle, partial);
        expect_issue(list, Code::VectorMaskIndexCountNotTriangle, 0);
    }
    {
        DrawList list;
        DrawShapeCmd shape;
        shape.text_span = TextSpan{100u, 4u};
        list.draw_shape(shape);
        expect_issue(list, Code::TextSpanOutOfRange, 0);
    }

    {
        DrawList list;
        list.draw_vector_mask(DrawVectorMaskCmd{});
        list.set_rect_clip(SetRectClipCmd{Rect{}});
        const auto report = DrawListValidator::validate(list);
        EXPECT_TRUE(report.ok && report.error_count == 0u && report.warning_count == 2u);
        EXPECT_TRUE(has_issue(report, Code::VectorMaskNoGeometry, 0u));
        EXPECT_TRUE(has_issue(report, Code::RectClipLeftActive, 1u));
    }
    EXPECT_TRUE(std::string_view(DrawListValidator::code_name(Code::NonFiniteVertex)) == "NonFiniteVertex");
}

void test_draw_list_canonicalizer() {
    using namespace afp::render;
    using afp::Mat2x3;
    using afp::Vec2;
    using Options = CanonicalizeOptions;
    using DiffKind = DrawListDiffKind;
    using Canonicalizer = DrawListCanonicalizer;

    EXPECT_TRUE(std::signbit(-0.0f) && !std::signbit(Canonicalizer::canonicalize(-0.0f)));
    EXPECT_TRUE(Canonicalizer::canonicalize(0.0f) == 0.0f);
    EXPECT_TRUE(Canonicalizer::canonicalize(-2.5f) == -2.5f);
    EXPECT_TRUE(std::isnan(Canonicalizer::canonicalize(std::numeric_limits<float>::quiet_NaN())));

    const auto single = [](float tx) {
        DrawList list;
        DrawShapeCmd shape;
        shape.transform.a = -0.0f;
        shape.transform.tx = tx;
        list.draw_shape(shape);
        return list;
    };
    const auto a = single(-0.0f);
    const auto b = single(0.0f);

    const auto zeros = Canonicalizer::diff(a, b);
    EXPECT_TRUE(zeros.equal && zeros.entries.empty() && zeros.difference_count == 0u);
    EXPECT_TRUE(Canonicalizer::hash(a) == Canonicalizer::hash(b));
    Options raw;
    raw.normalize_negative_zero = false;
    const auto signed_zeros = Canonicalizer::diff(a, b, raw);
    EXPECT_TRUE(!signed_zeros.equal && signed_zeros.difference_count == 1u && signed_zeros.entries.size() == 1u);
    if (!signed_zeros.entries.empty()) {
        EXPECT_TRUE(signed_zeros.entries[0].kind == DiffKind::Field && signed_zeros.entries[0].index_a == 0u);
        EXPECT_TRUE(std::string_view(signed_zeros.entries[0].field) == "transform");
        EXPECT_TRUE(signed_zeros.entries[0].detail.find("tx") != std::string::npos);
    }
    EXPECT_TRUE(Canonicalizer::hash(a, raw) != Canonicalizer::hash(b, raw));
    EXPECT_TRUE(!signed_zeros.to_string().empty());

    const auto c = single(1.0f);
    const auto d = single(1.0005f);
    EXPECT_TRUE(!Canonicalizer::diff(c, d).equal);
    Options loose;
    loose.epsilon = 1e-3f;
    Options tight;
    tight.epsilon = 1e-4f;
    EXPECT_TRUE(Canonicalizer::diff(c, d, loose).equal);
    EXPECT_TRUE(!Canonicalizer::diff(c, d, tight).equal);
    EXPECT_TRUE(Canonicalizer::diff(c, c, loose).equal);

    const auto nan_list = single(std::numeric_limits<float>::quiet_NaN());
    EXPECT_TRUE(Canonicalizer::diff(nan_list, single(std::numeric_limits<float>::quiet_NaN())).equal);
    EXPECT_TRUE(!Canonicalizer::diff(nan_list, single(1.0f)).equal);
    EXPECT_TRUE(!Canonicalizer::diff(nan_list, single(1.0f), loose).equal);
    EXPECT_TRUE(Canonicalizer::hash(nan_list) == Canonicalizer::hash(single(std::numeric_limits<float>::quiet_NaN())));
    EXPECT_TRUE(Canonicalizer::hash(nan_list) != Canonicalizer::hash(single(1.0f)));

    const auto negative_nan = single(-std::numeric_limits<float>::quiet_NaN());
    EXPECT_TRUE(Canonicalizer::diff(negative_nan, nan_list).equal);
    EXPECT_TRUE(Canonicalizer::hash(negative_nan) == Canonicalizer::hash(nan_list));
    {

        DrawList longer = d;
        longer.push_mask(PushMaskCmd{});
        const auto r = Canonicalizer::diff(c, longer, loose);
        EXPECT_TRUE(!r.equal && r.difference_count == 1u && r.entries.size() == 1u);
        if (!r.entries.empty()) {
            EXPECT_TRUE(r.entries[0].kind == DiffKind::CommandCount);
            EXPECT_TRUE(std::string_view(r.entries[0].field) == "commands");
        }
    }

    constexpr std::uint64_t kFnvOffsetBasis = 0xcbf29ce484222325ull;
    EXPECT_TRUE(Canonicalizer::hash(DrawList{}) == kFnvOffsetBasis);
    const DrawList copy = a;
    EXPECT_TRUE(Canonicalizer::hash(copy) == Canonicalizer::hash(a));
    EXPECT_TRUE(Canonicalizer::hash(a) == Canonicalizer::hash(a));
    EXPECT_TRUE(Canonicalizer::hash(a) != Canonicalizer::hash(c));
    EXPECT_TRUE(Canonicalizer::diff(copy, a).equal);

    {
        DrawList p, q;
        p.draw_shape(DrawShapeCmd{});
        q.draw_shape(DrawShapeCmd{});
        q.push_mask(PushMaskCmd{});
        const auto r = Canonicalizer::diff(p, q);
        EXPECT_TRUE(!r.equal && r.difference_count == 1u && r.entries.size() == 1u);
        EXPECT_TRUE(r.command_count_a == 1u && r.command_count_b == 2u);
    }
    {
        DrawList p, q;
        p.draw_shape(DrawShapeCmd{});
        q.push_mask(PushMaskCmd{});
        const auto r = Canonicalizer::diff(p, q);
        EXPECT_TRUE(!r.equal && r.entries.size() == 1u);
        if (!r.entries.empty()) EXPECT_TRUE(r.entries[0].kind == DiffKind::CommandKind);
    }
    {
        DrawList m1, m2;
        DrawShapeCmd first, second;
        first.transform = Mat2x3{1, 2, 3, 4, 5, 6};
        second.transform = Mat2x3{7, 8, 9, 10, 11, 12};
        m1.draw_shape(first);
        m2.draw_shape(second);
        const auto r = Canonicalizer::diff(m1, m2);
        EXPECT_TRUE(!r.equal && r.difference_count == 6u && r.entries.size() == 6u && !r.truncated);
        Options capped;
        capped.max_diff_entries = 2;
        const auto capped_report = Canonicalizer::diff(m1, m2, capped);
        EXPECT_TRUE(capped_report.difference_count == 6u && capped_report.entries.size() == 2u && capped_report.truncated);
        EXPECT_TRUE(!capped_report.to_string().empty());
    }

    const std::array<Vec2, 4> square{{{0, 0}, {10, 0}, {10, 10}, {0, 10}}};
    const std::array<std::uint16_t, 6> fan{0, 1, 2, 0, 2, 3};
    const std::array<std::uint16_t, 6> split{0, 1, 3, 1, 2, 3};
    const std::array<std::uint16_t, 6> reversed{0, 2, 1, 0, 3, 2};
    DrawList fan_list, split_list, reversed_list;
    fan_list.draw_vector_mask(vector_mask_cmd(2, true), square, fan);
    split_list.draw_vector_mask(vector_mask_cmd(2, true), square, split);
    reversed_list.draw_vector_mask(vector_mask_cmd(2, true), square, reversed);
    const auto exact = Canonicalizer::diff(fan_list, split_list);
    EXPECT_TRUE(!exact.equal && !exact.entries.empty());
    if (!exact.entries.empty()) {
        EXPECT_TRUE(exact.entries[0].kind == DiffKind::VectorMaskGeometry);
        EXPECT_TRUE(std::string_view(exact.entries[0].field) == "indices");
    }
    Options invariants;
    invariants.vector_masks = VectorMaskComparison::Invariants;
    EXPECT_TRUE(Canonicalizer::diff(fan_list, split_list, invariants).equal);

    EXPECT_TRUE(!Canonicalizer::diff(fan_list, reversed_list, invariants).equal);
    {

        const std::array<std::uint16_t, 12> mixed{0, 1, 2, 0, 2, 3, 0, 1, 3, 0, 3, 1};
        DrawList mixed_list;
        mixed_list.draw_vector_mask(vector_mask_cmd(2, true), square, mixed);
        Options tolerant = invariants;
        tolerant.epsilon = 1e-9f;
        const auto w = Canonicalizer::diff(fan_list, mixed_list, tolerant);
        EXPECT_TRUE(!w.equal && w.difference_count == 1u);
        bool winding_reported = false;
        for (const auto& entry : w.entries) {
            if (entry.detail.find("winding_consistent") != std::string::npos) winding_reported = true;
        }
        EXPECT_TRUE(winding_reported);

        std::array<Vec2, 4> moved{{}};
        std::array<Vec2, 4> tall{{}};
        for (std::size_t k = 0; k < square.size(); ++k) {
            moved[k] = Vec2{square[k].x + 5.0f, square[k].y + 3.0f};
            tall[k] = Vec2{square[k].x, square[k].y * 2.0f};
        }
        DrawList moved_list, tall_list;
        moved_list.draw_vector_mask(vector_mask_cmd(2, true), moved, fan);
        tall_list.draw_vector_mask(vector_mask_cmd(2, true), tall, fan);
        EXPECT_TRUE(!Canonicalizer::diff(fan_list, moved_list, tolerant).equal);
        EXPECT_TRUE(!Canonicalizer::diff(fan_list, tall_list, tolerant).equal);
        EXPECT_TRUE(Canonicalizer::diff(fan_list, fan_list, tolerant).equal);
        {

            const std::array<std::uint16_t, 12> offset{0, 1, 2, 0, 2, 3, 1, 2, 3, 0, 3, 1};
            DrawList offset_list;
            offset_list.draw_vector_mask(vector_mask_cmd(2, true), square, offset);
            const auto g = Canonicalizer::diff(mixed_list, offset_list, tolerant);
            EXPECT_TRUE(!g.equal && g.difference_count == 2u);

            const std::array<Vec2, 4> rotated{{{10, 0}, {10, 10}, {0, 10}, {0, 0}}};
            DrawList rotated_list;
            rotated_list.draw_vector_mask(vector_mask_cmd(2, true), rotated, fan);
            EXPECT_TRUE(Canonicalizer::diff(fan_list, rotated_list, tolerant).equal);

            const std::array<Vec2, 4> corner{{{0, 10}, {0, 0}, {10, 0}, {10, 10}}};
            DrawList corner_list;
            corner_list.draw_vector_mask(vector_mask_cmd(2, true), corner, fan);
            EXPECT_TRUE(Canonicalizer::diff(fan_list, corner_list, tolerant).equal);

            const std::array<std::uint16_t, 6> broken{0, 1, 2, 0, 2, 9};
            DrawList broken_list;
            broken_list.draw_vector_mask(vector_mask_cmd(2, true), square, broken);
            EXPECT_TRUE(!Canonicalizer::diff(fan_list, broken_list, tolerant).equal);
        }
    }
    EXPECT_TRUE(Canonicalizer::hash(fan_list) != Canonicalizer::hash(split_list));

    auto table1 = std::make_shared<afp::SymbolTable>();
    auto table2 = std::make_shared<afp::SymbolTable>();
    const auto x1 = table1->intern("x");
    const auto y1 = table1->intern("y");
    const auto y2 = table2->intern("y");
    const auto x2 = table2->intern("x");
    EXPECT_TRUE(x1 != x2 && y1 != y2);
    DrawList l1, l2, l3;
    l1.set_symbols(table1);
    l2.set_symbols(table2);
    l3.set_symbols(table1);
    DrawShapeCmd d1;
    d1.shape_ref_id = x1;
    d1.texture_name_id = y1;
    l1.draw_shape(d1);
    DrawShapeCmd d2;
    d2.shape_ref_id = x2;
    d2.texture_name_id = y2;
    l2.draw_shape(d2);
    DrawShapeCmd d3;
    d3.shape_ref_id = y1;
    d3.texture_name_id = y1;
    l3.draw_shape(d3);

    EXPECT_TRUE(Canonicalizer::diff(l1, l2).equal);
    EXPECT_TRUE(Canonicalizer::hash(l1) == Canonicalizer::hash(l2));
    const auto names = Canonicalizer::diff(l1, l3);
    EXPECT_TRUE(!names.equal && names.entries.size() == 1u);
    if (!names.entries.empty()) {
        EXPECT_TRUE(names.entries[0].kind == DiffKind::SymbolName);
        EXPECT_TRUE(std::string_view(names.entries[0].field) == "shape_reference");
    }
    Options by_id;
    by_id.compare_symbol_ids = true;
    EXPECT_TRUE(!Canonicalizer::diff(l1, l2, by_id).equal);

    {
        DrawList t1, t2, t3;
        DrawShapeCmd s1;
        s1.text_span = t1.append_text("alpha");
        t1.draw_shape(s1);
        t1.draw_shape(DrawShapeCmd{});
        DrawShapeCmd s2;
        s2.text_span = t2.append_text("alpha");
        t2.draw_shape(s2);
        t2.draw_shape(DrawShapeCmd{});
        DrawShapeCmd s3;
        s3.text_span = t3.append_text("beta");
        t3.draw_shape(s3);
        t3.draw_shape(DrawShapeCmd{});
        EXPECT_TRUE(Canonicalizer::diff(t1, t2).equal && Canonicalizer::hash(t1) == Canonicalizer::hash(t2));
        const auto r = Canonicalizer::diff(t1, t3);
        EXPECT_TRUE(!r.equal && r.entries.size() == 1u);
        if (!r.entries.empty()) {
            EXPECT_TRUE(r.entries[0].kind == DiffKind::Text);
            EXPECT_TRUE(std::string_view(r.entries[0].field) == "text");
        }
    }
    {

        DrawList p1, p2;
        DrawShapeCmd first;
        first.texture_id = 7;
        p1.draw_shape(first);
        DrawShapeCmd second;
        second.texture_id = 9;
        p2.draw_shape(second);
        EXPECT_TRUE(Canonicalizer::diff(p1, p2).equal);
        EXPECT_TRUE(Canonicalizer::hash(p1) == Canonicalizer::hash(p2));
        Options handles;
        handles.compare_texture_ids = true;
        const auto r = Canonicalizer::diff(p1, p2, handles);
        EXPECT_TRUE(!r.equal && r.entries.size() == 1u);
        if (!r.entries.empty()) EXPECT_TRUE(std::string_view(r.entries[0].field) == "texture_id");
    }

    constexpr Options kGolden = Options::golden();
    EXPECT_TRUE(kGolden.quantization_step == 1e-4f);
    EXPECT_TRUE(kGolden.vector_masks == VectorMaskComparison::Invariants);
    const auto q1 = single(1.00001f);
    const auto q2 = single(1.00002f);
    const auto q3 = single(1.001f);
    EXPECT_TRUE(Canonicalizer::hash(q1) != Canonicalizer::hash(q2));
    EXPECT_TRUE(Canonicalizer::hash(q1, kGolden) == Canonicalizer::hash(q2, kGolden));
    EXPECT_TRUE(Canonicalizer::hash(q1, kGolden) != Canonicalizer::hash(q3, kGolden));
    EXPECT_TRUE(Canonicalizer::hash(fan_list, kGolden) == Canonicalizer::hash(split_list, kGolden));
    EXPECT_TRUE(Options::exact().epsilon == 0.0f && Options::exact().quantization_step == 0.0f);

    {
        TestStrings ts;
        const auto bytes = build_scopes_movie(ts);
        afp::stage::Stage first(afp::Dialect::ap2_modern());
        afp::stage::Stage second(afp::Dialect::ap2_modern());
        EXPECT_TRUE(first.load(bytes) && second.load(bytes));
        DrawList left, right;
        for (int tick = 0; tick < 8; ++tick) {
            first.emit_draw_list(left);
            second.emit_draw_list(right);
            const auto r = Canonicalizer::diff(left, right);
            if (!r.equal) std::cerr << r.to_string() << "\n";
            EXPECT_TRUE(r.equal && r.entries.empty());
            EXPECT_TRUE(Canonicalizer::hash(left) == Canonicalizer::hash(right));
            expect_valid_draw_list(left);
            (void)first.step_ticks(1);
            (void)second.step_ticks(1);
        }
        EXPECT_TRUE(left.size() > 4u);
    }
}

}

void test_wire_placement_metamorphisms() {
    using namespace afp;
    using namespace afp::render;
    TestStrings ts;
    TestBlock root;
    root.tag(0x84u, shape_def(1));
    root.tag(0x84u, shape_def(2));
    PlaceOpts initial;
    initial.char_id = 1;
    initial.object_id = 180;
    initial.transform = true;
    initial.a = 2;
    initial.tx = -15;
    initial.mul_rgba = 0xFF000080u;
    initial.blend = std::uint8_t{8};
    initial.hsl = std::array{30, 0, 0};
    auto& blur = initial.filter_block;
    push_u16_le(blur, 1); push_u16_le(blur, 20);
    push_u32_le(blur, 8);
    push_u32_le(blur, 1);
    push_i32_le(blur, 65536); push_i32_le(blur, 131072);
    root.tag(0x7Fu, build_place(1, initial));
    auto masked = initial;
    masked.name_ref = ts.add("retained");
    masked.vector_mask_payload = triangle_mask_payload();
    root.tag(0x7Fu, build_place(2, masked));
    auto projected = build_place(3, initial);
    projected[3] |= std::byte{4};
    root.tag(0x7Fu, projected);
    root.tag(0x7Fu, build_place(4, initial));
    std::vector<std::byte> camera;
    push_u16_le(camera, 1); push_u16_le(camera, 9);
    push_i32_le(camera, -20); push_i32_le(camera, 40); push_i32_le(camera, 60);
    root.tag(0x88u, camera);
    root.end_frame();

    PlaceOpts patch;
    patch.update = true;
    patch.has_char = false;
    patch.object_id = 271;
    auto omitted = build_place(1, patch);
    omitted[0] |= std::byte{0x0C};
    root.tag(0x7Fu, omitted);
    PlaceOpts same;
    same.char_id = 1;
    same.object_id = 272;
    root.tag(0x7Fu, build_place(2, same));
    PlaceOpts replacement;
    replacement.update = true;
    replacement.char_id = 2;
    replacement.object_id = 0;
    root.tag(0x7Fu, build_place(3, replacement));
    push_u16_le(patch.filter_block, 0);
    push_u16_le(patch.filter_block, 4);
    root.tag(0x7Fu, build_place(4, patch));
    camera.clear();
    push_u16_le(camera, 2); push_u16_le(camera, 10); push_i32_le(camera, 80);
    root.tag(0x88u, camera);
    root.end_frame();

    root.tag(0x80u, remove_tag(271, 1));
    root.end_frame();
    const auto wire = assemble_movie(ts, "wire_placement", 32, root.finish());
    const auto canonical = [](const stage::Stage& stage) {
        DrawList list;
        stage.emit_draw_list(list);
        return DrawListCanonicalizer::hash(list, CanonicalizeOptions{});
    };
    stage::Stage forward, rewind, chunked, seconds;
    for (auto* stage : {&forward, &rewind, &chunked, &seconds}) {
        stage->set_loop_root(false);
        if (!stage->load(wire)) {
            EXPECT_TRUE(false);
            return;
        }
    }
    forward.step_ticks(1);
    const auto& at_one = forward.clip(forward.root())->children;
    EXPECT_TRUE(at_one.at(1)->placement_object_id == 271);
    EXPECT_TRUE(at_one.at(1)->transform.a == 1 && at_one.at(1)->transform.tx == 0);
    EXPECT_TRUE(at_one.at(1)->color.mul.r == 1 && at_one.at(1)->color.mul.a == 1);
    EXPECT_TRUE(at_one.at(2)->filters.size() == 1 && at_one.at(2)->vector_mask.size() == 1);
    EXPECT_TRUE(at_one.at(3)->raw_blend == 0 && at_one.at(3)->hsv_shift.hue == 0);
    EXPECT_TRUE(!at_one.at(3)->enable_3d);
    EXPECT_TRUE(at_one.at(4)->filters.empty());

    rewind.step_ticks(2);
    rewind.goto_frame(rewind.root(), 1, false);
    const auto& expected_camera = forward.clip(forward.root())->camera;
    const auto& actual_camera = rewind.clip(rewind.root())->camera;
    EXPECT_TRUE(actual_camera.camera_id == expected_camera.camera_id);
    EXPECT_TRUE(actual_camera.center == expected_camera.center);
    EXPECT_TRUE(actual_camera.focal_length == expected_camera.focal_length);
    const auto& replayed = rewind.clip(rewind.root())->children;
    for (const auto& [depth, expected] : at_one) {
        const auto& actual = replayed.at(depth);
        EXPECT_TRUE(expected->placement_object_id == actual->placement_object_id);
        EXPECT_TRUE(expected->character_id == actual->character_id && expected->name == actual->name);
        EXPECT_TRUE(expected->raw_blend == actual->raw_blend);
        EXPECT_TRUE(expected->has_placement_hsl == actual->has_placement_hsl);
        EXPECT_TRUE(expected->rect_mask_lrtb == actual->rect_mask_lrtb);
        EXPECT_TRUE(expected->filters.size() == actual->filters.size());
        EXPECT_TRUE(expected->enable_3d == actual->enable_3d);
        EXPECT_TRUE(expected->frame_control == actual->frame_control);
    }
    const auto at_one_hash = canonical(forward);
    EXPECT_TRUE(at_one_hash == canonical(rewind));
    EXPECT_TRUE(rewind.reset());
    rewind.step_ticks(1);
    EXPECT_TRUE(at_one_hash == canonical(rewind));

    forward.step_ticks(1);
    chunked.step_ticks(2);
    (void)seconds.step_ex(2.0f / 32);
    EXPECT_TRUE(forward.tick_count() == chunked.tick_count() && forward.tick_count() == seconds.tick_count());
    const auto terminal = canonical(forward);
    EXPECT_TRUE(terminal == canonical(chunked) && terminal == canonical(seconds));
    EXPECT_TRUE(!forward.clip(forward.root())->children.contains(1));
    forward.step_ticks(20);
    EXPECT_TRUE(forward.is_finished() && canonical(forward) == terminal);
}

void test_wire_projected_basis_columns() {
    using namespace afp;
    using namespace afp::render;
    TestStrings strings;
    TestBlock root;
    root.tag(0x84u, shape_def(1));
    std::vector<std::byte> camera;
    push_u16_le(camera, 3);
    push_u16_le(camera, 0);
    push_i32_le(camera, 0);
    push_i32_le(camera, 0);
    push_i32_le(camera, -160);
    push_i32_le(camera, 160);
    root.tag(0x88u, camera);
    for (const bool with_planar_fields : {false, true}) {
        PlaceOpts place;
        place.char_id = 1;
        place.transform = with_planar_fields;
        auto encoded = build_place(with_planar_fields ? 2 : 1, place);
        encoded[3] |= std::byte{0x14};

        for (int coefficient : std::array{1024, -512, 512, 256, 1536, -256, 128, 384, 1024})
            push_i32_le(encoded, coefficient);
        root.tag(0x7Fu, encoded);
    }
    root.end_frame();
    stage::Stage stage;
    if (!stage.load(assemble_movie(strings, "basis_columns", 30, root.finish()))) {
        EXPECT_TRUE(false);
        return;
    }
    DrawList list;
    stage.emit_draw_list(list);
    EXPECT_TRUE(list.size() == 2);
    for (const auto& command : list.commands()) {
        const auto* draw = std::get_if<DrawShapeCmd>(&command);
        EXPECT_TRUE(draw && draw->use_3d);
        if (!draw) continue;
        const auto& m = draw->transform_3d.m;
        EXPECT_NEAR(m[3], 0.5f, 1e-6f);
        EXPECT_NEAR(m[7], -0.25f, 1e-6f);
        const auto w = 2 * m[3] + 4 * m[7] + m[15];
        EXPECT_NEAR((2 * m[0] + 4 * m[4] + m[12]) / w, 3.0f, 1e-6f);
        EXPECT_NEAR((2 * m[1] + 4 * m[5] + m[13]) / w, 5.0f, 1e-6f);
    }
}

void test_wire_hsv_mode_scope() {
    using namespace afp;
    using namespace afp::render;
    TestStrings strings;
    TestBlock child;
    child.tag(0x84u, shape_def(1));
    PlaceOpts leaf;
    leaf.char_id = 1;
    leaf.hsl = std::array{40, 5, 7};
    leaf.mono = true;
    child.tag(0x7Fu, build_place(1, leaf));
    child.end_frame();
    TestBlock root;
    root.tag(0x84u, shape_def(1));
    root.tag(0x79u, sprite_def(2, child.finish()));
    root.tag(0x7Fu, build_place(1, leaf));
    PlaceOpts parent;
    parent.char_id = 2;
    parent.hsl = std::array{20, 1, 2};
    root.tag(0x7Fu, build_place(2, parent));
    root.tag(0x7Fu, build_place(3, leaf));
    root.end_frame();
    stage::Stage stage;
    if (!stage.load(assemble_movie(strings, "hsv_mode_scope", 30, root.finish()))) {
        EXPECT_TRUE(false);
        return;
    }
    DrawList list;
    stage.emit_draw_list(list);
    std::vector<const FilterSpec*> stack;
    std::vector<FilterKind> modes;
    for (const auto& command : list.commands()) {
        if (const auto* push = std::get_if<PushFilterCmd>(&command)) stack.push_back(&push->filter);
        if (std::holds_alternative<PopFilterCmd>(command) && !stack.empty()) stack.pop_back();
        if (std::holds_alternative<DrawShapeCmd>(command) && !stack.empty()) {
            modes.push_back(stack.back()->kind);
            EXPECT_NEAR(stack.back()->hsv_hue, 40, 1e-6f);
            EXPECT_NEAR(stack.back()->hsv_saturation, 5, 1e-6f);
            EXPECT_NEAR(stack.back()->hsv_value, 7, 1e-6f);
        }
    }
    EXPECT_TRUE((modes == std::vector{FilterKind::Hsv, FilterKind::HsvMono, FilterKind::Hsv}));
}

void test_wire_symbolic_timeline_label() {
    using namespace afp;
    using namespace afp::render;
    TestStrings strings;
    TestBlock child;
    child.labels.emplace_back(std::uint16_t{1}, strings.add("hide"));
    child.tag(0x84u, shape_def(1));
    PlaceOpts leaf;
    leaf.char_id = 1;
    child.tag(0x7Fu, build_place(1, leaf));
    child.end_frame();
    child.tag(0x80u, remove_tag(0, 1));
    child.end_frame();
    Bc jump(&strings);
    jump.push_builtin(0x400u, 0xc4u);
    jump.push_this();
    jump.push_i32(2);
    jump.push_builtin(0x300u, 0x90u);
    jump.op(0x0Eu);
    jump.push_builtin(0x400u, 0x42u);
    jump.op(0x32u);
    jump.op(0x0Du);
    jump.end();
    child.tag(0x7Au, jump.finish());
    child.end_frame();
    TestBlock root;
    root.tag(0x79u, sprite_def(2, child.finish()));
    PlaceOpts placed;
    placed.char_id = 2;
    placed.name_ref = strings.add("animated_child");
    root.tag(0x7Fu, build_place(1, placed));
    for (int i = 0; i < 5; ++i) root.end_frame();
    stage::Stage stage;
    if (!stage.load(assemble_movie(strings, "symbolic_label", 30, root.finish()))) {
        EXPECT_TRUE(false);
        return;
    }
    auto handle = stage.find_path("animated_child");
    EXPECT_TRUE(handle.valid());
    (void)stage.step_ticks(1);
    EXPECT_TRUE(stage.current_frame(handle) == 1);
    (void)stage.step_ticks(1);
    EXPECT_TRUE(stage.current_frame(handle) == 1);
    DrawList list;
    stage.emit_draw_list(list);
    EXPECT_TRUE(list.empty());
}

void test_wire_deep_goto_and_terminal_shell() {
    using namespace afp;
    TestStrings ts;
    TestBlock grandchild;
    for (int i = 0; i < 3; ++i) grandchild.end_frame();
    TestBlock child;
    child.tag(0x79u, sprite_def(2, grandchild.finish()));
    PlaceOpts place;
    place.char_id = 2;
    place.name_ref = ts.add("leaf");
    child.tag(0x7Fu, build_place(1, place));
    child.end_frame();
    place.char_id = 1;
    place.name_ref = ts.add("branch");
    TestBlock root;
    root.tag(0x79u, sprite_def(1, child.finish()));
    root.tag(0x7Fu, build_place(1, place));
    root.end_frame();
    const auto wire = assemble_movie(ts, "wire_shell", 32, root.finish());
    stage::Stage shell;
    shell.set_loop_root(false);
    if (!shell.load(wire)) { EXPECT_TRUE(false); return; }
    const auto leaf = shell.find_path("branch/leaf");
    shell.step_ticks(2);
    EXPECT_TRUE(!shell.is_finished() && shell.current_frame(leaf) == 2);
    shell.goto_frame(leaf, 2, true);
    shell.deep_goto_frame(shell.root(), 0, false);
    EXPECT_TRUE(shell.current_frame(leaf) == 0 && shell.clip(leaf) && !shell.clip(leaf)->playing);

    root.end_frame();
    root.end_frame();
    stage::Stage multi;
    multi.set_loop_root(false);
    if (!multi.load(assemble_movie(ts, "wire_terminal", 32, root.finish()))) { EXPECT_TRUE(false); return; }
    const auto terminal_leaf = multi.find_path("branch/leaf");
    multi.step_ticks(2);
    EXPECT_TRUE(multi.current_frame(terminal_leaf) == 2);
    multi.step_ticks(12);
    EXPECT_TRUE(multi.current_frame(terminal_leaf) == 2 && multi.is_finished());
}

void test_wire_silent_seek() {
    using namespace afp;
    struct SoundHost : TestHost {
        int sounds = 0;
        void on_sound(std::string_view) override { ++sounds; }
    } host;
    TestStrings ts;
    Bc initializer(&ts);
    initializer.push_str("init"); initializer.op(0x14u); initializer.end();
    Bc action(&ts);
    action.push_str("frame"); action.op(0x14u); action.end();
    TestBlock child;
    child.tag(0x7Au, action.finish());
    child.end_frame();
    child.end_frame();
    TestBlock root;
    root.tag(0x79u, sprite_def(1, child.finish()));
    root.end_frame();
    root.tag(0x81u, {});
    root.end_frame();
    PlaceOpts place;
    place.char_id = 1;
    place.name_ref = ts.add("child");
    root.tag(0x7Fu, build_place(1, place));
    root.tag(0x81u, {});
    root.tag(0x7Au, action.finish());
    root.end_frame();
    root.end_frame();
    const auto wire = assemble_movie(ts, "wire_silent", 32, root.finish(), 1, initializer.finish());
    const auto dialect = Dialect::ap2_legacy();
    stage::Stage stage(dialect, &host);
    if (!stage.load(wire)) { EXPECT_TRUE(false); return; }
    const auto root_handle = stage.root();
    stage.stop(root_handle);
    stage.seek_frame_silent(root_handle, 2);
    EXPECT_TRUE(!stage.clip(root_handle)->playing && stage.current_frame(root_handle) == 2);
    const auto child_handle = stage.find_path("child");
    EXPECT_TRUE(child_handle.valid());
    EXPECT_TRUE(host.traces.empty() && host.sounds == 0);
    stage.seek_frame_silent(root_handle, 2);
    EXPECT_TRUE(host.traces.empty() && host.sounds == 0);
    EXPECT_TRUE(stage.find_path("child") == child_handle);
    stage.seek_frame_silent(root_handle, 0);
    EXPECT_TRUE(host.traces.empty() && host.sounds == 0 && !stage.find_path("child").valid());

    stage.goto_frame(root_handle, 2, false);
    EXPECT_TRUE(host.traces == (std::vector<std::string>{"init", "frame", "frame"}));
    EXPECT_TRUE(host.sounds == 1);
}

void test_wire_bounded_wrap_population() {
    using namespace afp;
    TestStrings ts;
    TestBlock child;
    child.tag(0x84u, shape_def(2));
    child.end_frame();
    child.end_frame();
    for (std::uint16_t depth = 1; depth <= 6; ++depth) {
        PlaceOpts place;
        place.char_id = 2;
        child.tag(0x7Fu, build_place(depth, place));
    }
    child.end_frame();
    PlaceOpts place;
    place.char_id = 1;
    place.name_ref = ts.add("independent");
    TestBlock root;
    root.tag(0x79u, sprite_def(1, child.finish()));
    root.tag(0x7Fu, build_place(1, place));
    root.end_frame();
    root.end_frame();
    stage::Stage stage;
    if (!stage.load(assemble_movie(ts, "wire_wrap_population", 32, root.finish()))) { EXPECT_TRUE(false); return; }
    const auto independent = stage.find_path("independent");
    constexpr std::array expected{8u, 2u, 2u, 8u, 2u, 2u, 8u};
    for (const auto count : expected) {
        const auto step = stage.step_ticks(2);
        const auto& telemetry = stage.telemetry();
        EXPECT_TRUE(step.root_wrapped && telemetry.active_instances == count);
        EXPECT_TRUE(telemetry.instances_created - telemetry.instances_removed == count);
        EXPECT_TRUE(stage.find_path("independent") == independent);
    }
}

void test_wire_vm_receivers_and_object_order() {
    using namespace afp;
    TestStrings ts;
    TestBlock root;
    root.end_frame();
    Bc action(&ts);

    action.push_i32(1);
    action.push_undef();
    action.push_i32(2); action.push_str("gotoAndStop"); action.op(0x1Eu); action.op(0x0Du);
    action.push_str("result");
    action.push_i32(17); action.push_str("number");
    action.push_str("value"); action.push_str("text");
    action.push_i32(2); action.op(0x24u);
    action.op(0x0Fu); action.end();
    root.tag(0x7Au, action.finish());
    root.end_frame();
    const auto dialect = Dialect::ap2_legacy();
    stage::Stage stage(dialect);
    if (!stage.load(assemble_movie(ts, "wire_receiver", 32, root.finish()))) { EXPECT_TRUE(false); return; }
    stage.step_ticks(1);
    EXPECT_TRUE(stage.current_frame(stage.root()) == 1);
    EXPECT_TRUE(stage.clip(stage.root())->playing);
    const auto* result = stage.find_clip_variable(stage.root(), "result");
    const auto* object = result && result->is_object() ? stage.vm_state().objects.get(result->as_object()) : nullptr;
    EXPECT_TRUE(object && object->members.at("number").to_number() == 17);
    EXPECT_TRUE(object && object->members.at("text").to_string() == "value");
}

std::vector<std::byte> wire_matrix_filter(std::uint16_t size, std::uint8_t subtype = 0) {
    std::vector<std::byte> data;
    push_u16_le(data, 1);
    push_u16_le(data, static_cast<std::uint16_t>(8 + size));
    push_u32_le(data, 8);
    push_u8(data, 6); push_u8(data, 0); push_u8(data, subtype); push_u8(data, 0);
    for (int i = 0; i < 20; ++i) push_i32_le(data, i % 6 == 0 ? 65536 : 0);
    if (size >= 88) {
        push_i16_le(data, 60); push_i8(data, -20); push_i8(data, 12);
    }
    data.resize(8 + size);
    return data;
}

void test_wire_color_filters_and_colored_mask() {
    using namespace afp;
    using namespace afp::render;
    const auto dialect = Dialect::ap2_modern();
    for (std::uint16_t record_size : std::array<std::uint16_t, 3>{88, 90, 92}) {
        PlaceOpts place;
        place.filter_block = wire_matrix_filter(record_size, 101);
        TestStrings ts;
        TestBlock root;
        root.tag(0x7Fu, build_place(1, place));
        root.end_frame();
        const auto parsed = format::parse_ap2(assemble_movie(ts, "wire_hybrid", 32, root.finish()), {}, dialect);
        if (!parsed.ok()) { EXPECT_TRUE(false); continue; }
        const auto& filters = std::get<format::Ap2PlaceObjectTag>(parsed.value->root.tags.front().payload).filters;
        EXPECT_TRUE(filters.size() == 1 && filters.front().spec.kind == FilterKind::HsvMono);
    }
    for (const bool shift_first : {false, true}) {
        TestStrings ts;
        TestBlock root;
        root.tag(0x84u, shape_def(1));
        PlaceOpts place;
        place.char_id = 1;
        PlaceOpts update;
        update.update = true;
        update.has_char = false;
        if (shift_first) {
            place.hsl = std::array{60, -20, 12};
            update.filter_block = wire_matrix_filter(88, 100);
        } else {
            place.filter_block = wire_matrix_filter(84);
            update.hsl = std::array{60, -20, 12};
        }
        root.tag(0x7Fu, build_place(1, place));
        root.end_frame();
        root.tag(0x7Fu, build_place(1, update));
        root.end_frame();
        stage::Stage stage(dialect);
        if (!stage.load(assemble_movie(ts, "wire_filter", 32, root.finish()))) { EXPECT_TRUE(false); return; }
        stage.step_ticks(1);
        DrawList list;
        stage.emit_draw_list(list);
        int hsv_count = 0;
        for (const auto& cmd : list.commands()) {
            if (const auto* filter = std::get_if<PushFilterCmd>(&cmd)) {
                EXPECT_TRUE(filter->filter.kind == FilterKind::Hsv);
                EXPECT_NEAR(filter->filter.hsv_hue, 60, 0.001f);
                ++hsv_count;
            }
        }
        EXPECT_TRUE(hsv_count == 1);
    }

    TestStrings ts;
    TestBlock child;
    child.tag(0x84u, shape_def(1));
    PlaceOpts place;
    place.char_id = 1;
    push_u32_le(place.colored_mask_payload, 7);
    const auto contour = triangle_mask_payload();
    place.colored_mask_payload.insert(place.colored_mask_payload.end(), contour.begin(), contour.end());
    push_u32_le(place.colored_mask_payload, 1);
    push_u32_le(place.colored_mask_payload, 0xFF0000FFu);
    push_u8(place.colored_mask_payload, 0);
    child.tag(0x7Fu, build_place(1, place));
    child.end_frame();
    TestBlock root;
    root.tag(0x79u, sprite_def(2, child.finish()));
    PlaceOpts parent;
    parent.char_id = 2;
    parent.mul_rgba = 0x7FFFFF00u;
    root.tag(0x7Fu, build_place(1, parent));
    root.end_frame();
    stage::Stage stage;
    if (!stage.load(assemble_movie(ts, "wire_color_mask", 32, root.finish()))) { EXPECT_TRUE(false); return; }
    DrawList list;
    stage.emit_draw_list(list);
    int colored = 0;
    for (const auto& cmd : list.commands()) {
        if (const auto* mask = std::get_if<DrawVectorMaskCmd>(&cmd); mask && mask->colored) {
            EXPECT_NEAR(mask->color.r, 127.0f / 255, 0.001f);
            EXPECT_TRUE(mask->color.a == 0);
            ++colored;
        }
    }
    EXPECT_TRUE(colored == 1);
}

void test_draw_list_pool_metamorphism() {
    using namespace afp;
    using namespace afp::render;
    const std::array<Vec2, 3> points{{{0, 0}, {2, 0}, {0, 3}}};
    const std::array<std::uint16_t, 3> indices{0, 1, 2};
    FilterSpec filter;
    filter.kind = FilterKind::LookupTable;
    filter.lut_data.assign(256, 127);
    const auto populate = [&](DrawList& list, std::size_t count) {
        for (std::size_t i = 0; i < count; ++i) {
            list.push_filter(filter);
            list.draw_vector_mask(DrawVectorMaskCmd{}, points, indices);
            list.pop_filter();
        }
    };
    DrawList expected;
    populate(expected, 2);
    const auto hash = DrawListCanonicalizer::hash(expected);
    DrawList reused;
    populate(reused, 19);
    reused.clear();
    for (int iteration = 0; iteration < 100; ++iteration) {
        count_allocations = true;
        allocation_count = 0;
        populate(reused, 2);
        count_allocations = false;
#if !defined(_ITERATOR_DEBUG_LEVEL) || _ITERATOR_DEBUG_LEVEL == 0
        EXPECT_TRUE(allocation_count == 0);
#endif
        EXPECT_TRUE(DrawListCanonicalizer::hash(reused) == hash);
        DrawList copied = reused;
        DrawList moved = std::move(copied);
        copied.clear();
        copied = moved;
        moved.clear();
        EXPECT_TRUE(DrawListCanonicalizer::hash(copied) == hash);
        copied.clear();
        populate(copied, 2);
        EXPECT_TRUE(DrawListCanonicalizer::hash(copied) == hash);
        reused.clear();
    }
}

void test_wire_signed_text_and_rotation() {
    using namespace afp;
    std::vector<std::byte> payload;
    for (std::uint16_t word : std::array<std::uint16_t, 6>{0, 1, 1, 1, 12, 32}) push_u16_le(payload, word);
    push_u32_le(payload, 3);
    push_u16_le(payload, 1); push_u16_le(payload, 0); push_u16_le(payload, 16);
    push_i16_le(payload, -40); push_i16_le(payload, -60); push_u16_le(payload, 0);
    push_u32_le(payload, 0xFFFFFFFFu);
    push_u16_le(payload, 0); push_i16_le(payload, -20);
    TestStrings ts;
    TestBlock root;
    root.tag(0x7Du, payload);
    PlaceOpts place;
    place.char_id = 1;
    place.transform = true;
    place.a = 2; place.d = 3;
    root.tag(0x7Fu, build_place(1, place));
    root.end_frame();
    const auto wire = assemble_movie(ts, "wire_text", 32, root.finish());
    const auto parsed = format::parse_ap2(wire, {}, Dialect::ap2_modern());
    if (!parsed.ok()) { EXPECT_TRUE(false); return; }
    const auto& line = std::get<format::Ap2DefineTextTag>(parsed.value->root.tags.front().payload).lines.front();
    EXPECT_TRUE(line.x == -2 && line.y == -3 && line.glyphs.front().advance_px == -1);
    stage::Stage stage;
    if (!stage.load(*parsed.value)) { EXPECT_TRUE(false); return; }
    const auto& clip = *stage.clip(stage.root())->children.at(1);
    EXPECT_TRUE(stage.set_clip_property(clip.handle, "_rotation", vm::Value{90.0}));
    EXPECT_NEAR(clip.transform.a, 0, 0.001f);
    EXPECT_NEAR(clip.transform.b, 2, 0.001f);
    EXPECT_NEAR(clip.transform.c, -3, 0.001f);
    EXPECT_NEAR(clip.transform.d, 0, 0.001f);
}

[[nodiscard]] std::vector<std::string> draw_trace(const afp::render::DrawList& list) {
    using namespace afp::render;
    const auto number = [](auto value) { return std::to_string(static_cast<unsigned>(value)); };
    std::vector<std::string> out;
    for (const auto& cmd : list.commands()) {
        if (const auto* draw = std::get_if<DrawShapeCmd>(&cmd)) {
            out.push_back("shape:" + std::to_string(draw->shape_id) + ":" + number(draw->raw_blend_id) +
                          "=" + number(draw->blend));
        } else if (const auto* layer = std::get_if<PushBlendLayerCmd>(&cmd)) {
            out.push_back("blend+" + number(layer->blend) + ":" + number(layer->raw_blend_id));
        } else if (std::holds_alternative<PopBlendLayerCmd>(cmd)) {
            out.push_back("blend-");
        } else if (const auto* mask = std::get_if<PushMaskCmd>(&cmd)) {
            out.push_back("mask+" + number(mask->clip_depth));
        } else if (std::holds_alternative<ActivateMaskCmd>(cmd)) {
            out.push_back("mask_on");
        } else if (std::holds_alternative<DeactivateMaskCmd>(cmd)) {
            out.push_back("mask_off");
        } else if (std::holds_alternative<PopMaskCmd>(cmd)) {
            out.push_back("mask-");
        } else if (const auto* vector = std::get_if<DrawVectorMaskCmd>(&cmd)) {
            out.push_back(vector->colored ? "vmask:colored" : "vmask:plain");
        } else {
            out.push_back("other");
        }
    }
    return out;
}

void expect_draw_trace(const afp::render::DrawList& list, const std::vector<std::string>& expected) {
    const auto actual = draw_trace(list);
    if (actual == expected) return;
    std::cerr << "draw trace mismatch\n  expected:";
    for (const auto& item : expected) std::cerr << ' ' << item;
    std::cerr << "\n  actual:";
    for (const auto& item : actual) std::cerr << ' ' << item;
    std::cerr << '\n';
    EXPECT_TRUE(false);
}

void test_wire_zero_alpha_primitives_are_culled() {
    using namespace afp;
    using namespace afp::render;

    constexpr std::uint32_t kTransparent = 0xFFFFFF00u;
    constexpr std::uint32_t kAddedAlpha = 0x00000040u;

    const auto container = [kAddedAlpha](bool additive_child) {
        TestBlock block;
        block.tag(0x84u, shape_def(4));
        PlaceOpts place;
        place.char_id = 4;
        if (additive_child) place.add_rgba = kAddedAlpha;
        block.tag(0x7Fu, build_place(1, place));
        block.end_frame();
        return block;
    };

    TestStrings ts;
    TestBlock root;
    for (std::uint16_t id : {std::uint16_t{1}, std::uint16_t{2}, std::uint16_t{3}, std::uint16_t{4},
                             std::uint16_t{5}, std::uint16_t{6}}) {
        root.tag(0x84u, shape_def(id));
    }
    root.tag(0x79u, sprite_def(20, container(false).finish()));
    root.tag(0x79u, sprite_def(21, container(false).finish()));
    root.tag(0x79u, sprite_def(22, container(true).finish()));
    PlaceOpts hidden;
    hidden.char_id = 1;
    hidden.mul_rgba = kTransparent;
    root.tag(0x7Fu, build_place(1, hidden));
    PlaceOpts lifted;
    lifted.char_id = 2;
    lifted.mul_rgba = kTransparent;
    lifted.add_rgba = kAddedAlpha;
    root.tag(0x7Fu, build_place(2, lifted));
    PlaceOpts blended;
    blended.char_id = 3;
    blended.mul_rgba = kTransparent;
    blended.blend = std::uint8_t{8};
    root.tag(0x7Fu, build_place(3, blended));
    PlaceOpts solid;
    solid.char_id = 5;
    root.tag(0x7Fu, build_place(4, solid));
    PlaceOpts glowing;
    glowing.char_id = 20;
    glowing.mul_rgba = kTransparent;
    glowing.add_rgba = kAddedAlpha;
    root.tag(0x7Fu, build_place(5, glowing));
    PlaceOpts masker;
    masker.char_id = 6;
    masker.mul_rgba = kTransparent;
    masker.clip_depth = std::uint16_t{7};
    root.tag(0x7Fu, build_place(6, masker));
    PlaceOpts masked;
    masked.char_id = 5;
    root.tag(0x7Fu, build_place(7, masked));
    PlaceOpts clipped;
    clipped.char_id = 21;
    clipped.mul_rgba = kTransparent;
    clipped.add_rgba = kAddedAlpha;
    clipped.vector_mask_payload = triangle_mask_payload();
    root.tag(0x7Fu, build_place(8, clipped));
    PlaceOpts vanishing;
    vanishing.char_id = 22;
    vanishing.mul_rgba = kTransparent;
    root.tag(0x7Fu, build_place(9, vanishing));
    root.end_frame();
    root.end_frame();

    stage::Stage stage(Dialect::ap2_modern());
    if (!stage.load(assemble_movie(ts, "wire_zero_alpha", 32, root.finish()))) {
        EXPECT_TRUE(false);
        return;
    }
    const std::vector<std::string> expected{
        "shape:2:0=0",
        "shape:5:0=0",
        "shape:4:0=0",
        "mask+7", "shape:6:0=0", "mask_on", "shape:5:0=0", "mask_off", "mask-",
        "mask+0", "vmask:plain", "mask_on", "shape:4:0=0", "mask_off", "mask-",
    };
    DrawList list;
    stage.emit_draw_list(list);
    expect_draw_trace(list, expected);
    expect_valid_draw_list(list);
    int additive_alpha = 0;
    for (const auto& cmd : list.commands()) {
        const auto* draw = std::get_if<DrawShapeCmd>(&cmd);
        if (draw == nullptr || (draw->shape_id != 2u && draw->shape_id != 4u)) continue;
        EXPECT_TRUE(draw->color.mul.a == 0.0f);
        EXPECT_NEAR(draw->color.add.a, 64.0f / 255.0f, 1e-5f);
        ++additive_alpha;
    }
    EXPECT_TRUE(additive_alpha == 3);

    EXPECT_TRUE(stage.telemetry().culled_zero_alpha_items == 3u);
    EXPECT_TRUE(stage.telemetry().draw_items_emitted == 6u);

    stage.set_interpolation_enabled(true);
    stage.step_ticks(1);
    stage.emit_interpolated_draw_list(list, 0.5f);
    expect_draw_trace(list, expected);
    EXPECT_TRUE(stage.telemetry().culled_zero_alpha_items == 6u);
    EXPECT_TRUE(stage.telemetry().draw_items_emitted == 12u);
}

void test_wire_unhandled_blend_keeps_previous() {
    using namespace afp;
    using namespace afp::render;

    struct Step {
        unsigned blend;
        bool transparent;
    };
    constexpr Step steps[]{{8, false}, {68, false}, {68, false}, {0, false}, {68, false}, {3, false},
                           {82, false}, {79, false}, {3, true},  {68, false}, {4, false}};
    TestStrings ts;
    TestBlock root;
    root.tag(0x84u, shape_def(1));
    std::uint16_t depth = 1;
    for (const auto& step : steps) {
        PlaceOpts place;
        place.char_id = 1;
        if (step.blend != 0u) place.blend = static_cast<std::uint8_t>(step.blend);
        if (step.transparent) place.mul_rgba = 0xFFFFFF00u;
        root.tag(0x7Fu, build_place(depth++, place));
    }
    root.end_frame();
    const auto wire = assemble_movie(ts, "wire_unhandled_blend", 32, root.finish());
    for (const auto& dialect : {Dialect::ap2_modern(), Dialect::swf_screen()}) {
        const bool additive4 = dialect.blend4_behavior == Blend4Behavior::Additive;
        const std::vector<std::string> expected{
            "blend+8:8", "shape:1:8=8", "blend-",
            "blend+8:68", "shape:1:68=8", "blend-",
            "blend+8:68", "shape:1:68=8", "blend-",
            "shape:1:0=0",
            "shape:1:68=0",
            "blend+3:3", "shape:1:3=3", "blend-",
            "blend+3:82", "shape:1:82=3", "blend-",
            "blend+8:79", "shape:1:79=8", "blend-",
            "blend+8:68", "shape:1:68=8", "blend-",
            additive4 ? "blend+8:4" : "blend+4:4", additive4 ? "shape:1:4=8" : "shape:1:4=4", "blend-",
        };
        stage::Stage stage(dialect);
        if (!stage.load(wire)) {
            EXPECT_TRUE(false);
            return;
        }
        DrawList list;
        stage.emit_draw_list(list);
        expect_draw_trace(list, expected);
        expect_valid_draw_list(list);
        EXPECT_TRUE(stage.telemetry().culled_zero_alpha_items == 1u);
    }

    TestStrings first_ts;
    TestBlock first_root;
    first_root.tag(0x84u, shape_def(1));
    PlaceOpts opening;
    opening.char_id = 1;
    opening.blend = std::uint8_t{82};
    first_root.tag(0x7Fu, build_place(1, opening));
    first_root.end_frame();
    stage::Stage first(Dialect::ap2_modern());
    if (!first.load(assemble_movie(first_ts, "wire_unhandled_first", 32, first_root.finish()))) {
        EXPECT_TRUE(false);
        return;
    }
    DrawList first_list;
    first.emit_draw_list(first_list);
    expect_draw_trace(first_list, {"shape:1:82=0"});

    TestBlock inherited;
    inherited.tag(0x84u, shape_def(1));
    PlaceOpts plain;
    plain.char_id = 1;
    PlaceOpts unhandled = plain;
    unhandled.blend = std::uint8_t{68};
    inherited.tag(0x7Fu, build_place(1, plain));
    inherited.tag(0x7Fu, build_place(2, unhandled));
    inherited.end_frame();
    TestBlock leading;
    leading.tag(0x84u, shape_def(1));
    leading.tag(0x7Fu, build_place(1, unhandled));
    leading.end_frame();
    TestStrings nested_ts;
    TestBlock nested_root;
    nested_root.tag(0x84u, shape_def(1));
    nested_root.tag(0x79u, sprite_def(10, inherited.finish()));
    nested_root.tag(0x79u, sprite_def(11, leading.finish()));
    nested_root.tag(0x7Fu, build_place(1, plain));
    PlaceOpts sprite;
    sprite.char_id = 10;
    sprite.blend = std::uint8_t{3};
    nested_root.tag(0x7Fu, build_place(2, sprite));
    nested_root.tag(0x7Fu, build_place(3, plain));
    sprite.char_id = 11;
    sprite.blend = std::uint8_t{8};
    nested_root.tag(0x7Fu, build_place(4, sprite));
    nested_root.tag(0x7Fu, build_place(5, unhandled));
    nested_root.end_frame();
    stage::Stage nested(Dialect::ap2_modern());
    if (!nested.load(assemble_movie(nested_ts, "wire_unhandled_nested", 32, nested_root.finish()))) {
        EXPECT_TRUE(false);
        return;
    }
    const std::vector<std::string> nested_expected{
        "shape:1:0=0",
        "blend+3:3", "blend+3:0", "shape:1:0=3", "blend-", "blend+3:68", "shape:1:68=3", "blend-", "blend-",
        "shape:1:0=0",
        "blend+8:8", "blend+0:68", "shape:1:68=0", "blend-", "blend-",
        "shape:1:68=0",
    };
    DrawList nested_list;

    for (int emission = 0; emission < 2; ++emission) {
        nested.emit_draw_list(nested_list);
        expect_draw_trace(nested_list, nested_expected);
        expect_valid_draw_list(nested_list);
    }
}

int main() {
    const auto run = [](const char* name, void (*fn)()) {
        std::cerr << "[run] " << name << "\n";
        fn();
    };
    run("math_dialect_draw_list", test_math_dialect_and_draw_list);
    run("lz_codecs", test_lz_codecs_roundtrip);
    run("bsi_strings", test_bsi_and_strings);
    run("pman_tdxt", test_pman_and_tdxt);
    run("ge2d", test_ge2d_le_be_and_flags);
    run("ifs_kbin", test_ifs_and_kbin_xml);
    run("bytecode_decoder", test_bytecode_decoder);
    run("ap2_place_tags", test_ap2_place_object_and_tags);
    run("vm_container_probe", test_vm_and_container_probe);
    run("value_compact", test_value_compact_and_coercion);
    run("vm_strict", test_vm_strict_nine_opcodes);
    run("vm_legacy_arith", test_vm_legacy_arithmetic_and_trace);
    run("vm_legacy_branch", test_vm_legacy_branch_and_objects);
    run("vm_if2_subtypes", test_vm_if2_all_subtypes);
    run("stage_timelines", test_stage_independent_timelines_and_quantizer);
    run("embedded_stage", test_embedded_stage);
    run("stage_goto", test_stage_goto_rewind_and_forward_skip);
    run("aeplib", test_aeplib_builtins_and_rect_mask);
    run("deep_goto_placement_frames", test_deep_goto_uses_placement_frames);
    run("depth_bias_regression", test_get_instance_at_depth_negative_bias);
    run("emit_draw_list", test_emit_draw_list_scopes);
    run("host_surface", test_host_surface_paths_and_properties);
    run("review_child_uaf_guard", test_review_child_script_removes_self_and_sibling);
    run("review_malformed_vm_bounds", test_review_malformed_inputs_and_vm_bounds);
    run("review_rewind_masks", test_review_rewind_replace_and_nested_masks);

    run("phase3_texture_decode", test_phase3_texture_decode);
    run("phase3_vector_tessellation", test_phase3_vector_tessellation);
    run("phase3_projection", test_phase3_projection);
    run("regressions_bezier_filter_terminal", test_regressions_bezier_filter_and_terminal_child);

    run("wire_placement_metamorphisms", test_wire_placement_metamorphisms);
    run("wire_projected_basis_columns", test_wire_projected_basis_columns);
    run("wire_hsv_mode_scope", test_wire_hsv_mode_scope);
    run("wire_symbolic_timeline_label", test_wire_symbolic_timeline_label);
    run("wire_shell_deep_goto", test_wire_deep_goto_and_terminal_shell);
    run("wire_silent_seek", test_wire_silent_seek);
    run("wire_bounded_wrap_population", test_wire_bounded_wrap_population);
    run("wire_vm_receivers_objects", test_wire_vm_receivers_and_object_order);
    run("wire_color_filters_mask", test_wire_color_filters_and_colored_mask);
    run("draw_list_pool_metamorphism", test_draw_list_pool_metamorphism);
    run("wire_signed_text_rotation", test_wire_signed_text_and_rotation);
    run("wire_zero_alpha_cull", test_wire_zero_alpha_primitives_are_culled);
    run("wire_unhandled_blend", test_wire_unhandled_blend_keeps_previous);
    run("stage_telemetry", test_stage_telemetry);
    run("vm_diagnostic_context", test_vm_diagnostic_context);
    run("draw_list_validator", test_draw_list_validator);
    run("draw_list_canonicalizer", test_draw_list_canonicalizer);

    if (g_failures > 0) {
        std::cerr << "FAILED: " << g_failures << " assertion(s) failed.\n";
        return 1;
    }
    std::cout << "OK: all libafp unit tests passed.\n";
    return 0;
}
