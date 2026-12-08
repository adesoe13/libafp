#pragma once

#include <cstdint>
#include <string>

namespace afp {

enum class VmTier : std::uint8_t {

    Ap2Strict = 0,

    Ap2Legacy = 1,

    Abc = 2,
};

enum class Blend4Behavior : std::uint8_t {
    Additive = 0,
    Screen = 1,
};

enum class Ge2dUvRemapBehavior : std::uint8_t {
    Noop = 0,
    RegionPercent = 1,
    PesRemap = RegionPercent,
};

enum class TextureFormatDialect : std::uint8_t {

    Standard = 0,

    Mga = 1,

    Ddr = 2,
};

enum class ColorMatrixMode : std::uint8_t {
    Rgb3x3 = 0,
    Rgba4x5 = 1,
};

struct Dialect {
    std::uint32_t format_revision = 0;
    std::uint32_t feature_flags = 0;
    std::string name = "ap2-modern";

    VmTier vm_tier = VmTier::Ap2Strict;
    Blend4Behavior blend4_behavior = Blend4Behavior::Additive;
    Ge2dUvRemapBehavior ge2d_uv_remap = Ge2dUvRemapBehavior::RegionPercent;
    TextureFormatDialect texture_format_dialect = TextureFormatDialect::Standard;

    bool enable_hsv_filters = true;

    bool allow_pes_extensions = true;

    bool allow_legacy_push_aliases = false;
    ColorMatrixMode color_matrix_mode = ColorMatrixMode::Rgb3x3;

    [[nodiscard]] static Dialect ap2_modern() {
        Dialect d;
        d.name = "ap2-modern";
        d.vm_tier = VmTier::Ap2Strict;
        d.blend4_behavior = Blend4Behavior::Additive;
        return d;
    }

    [[nodiscard]] static Dialect ap2_legacy() {
        Dialect d;
        d.name = "ap2-legacy";
        d.vm_tier = VmTier::Ap2Legacy;
        d.blend4_behavior = Blend4Behavior::Screen;
        d.ge2d_uv_remap = Ge2dUvRemapBehavior::Noop;
        d.texture_format_dialect = TextureFormatDialect::Standard;
        d.allow_legacy_push_aliases = true;
        return d;
    }

    [[nodiscard]] static Dialect swf_screen() {
        Dialect d = ap2_modern();
        d.name = "ap2-screen";
        d.blend4_behavior = Blend4Behavior::Screen;
        return d;
    }

    [[nodiscard]] static Dialect pes_compat() {
        Dialect d = ap2_modern();
        d.name = "ap2-pes";
        d.ge2d_uv_remap = Ge2dUvRemapBehavior::PesRemap;
        d.allow_pes_extensions = true;
        return d;
    }

    [[nodiscard]] static Dialect abc_modern() {
        Dialect d = ap2_modern();
        d.name = "abc-modern";
        d.vm_tier = VmTier::Abc;
        return d;
    }
};

}
