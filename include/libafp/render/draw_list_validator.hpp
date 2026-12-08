#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "libafp/render/draw_list.hpp"

namespace afp::render {

enum class DrawListValidationSeverity : std::uint8_t {
    Info = 0,
    Warning = 1,
    Error = 2,
};

enum class DrawListValidationCode : std::uint16_t {

    MaskPushInvalidState = 1,
    MaskNestingTooDeep = 2,
    MaskActivateWithoutPush = 3,
    MaskActivateNotWriting = 4,
    MaskDeactivateNotActive = 5,
    MaskPopNotInactive = 6,
    MaskUnclosed = 7,

    BlendPopWithoutPush = 10,
    BlendLayerUnclosed = 11,
    FilterPopWithoutPush = 12,
    FilterLayerUnclosed = 13,

    RectClipLeftActive = 14,

    VectorMaskIndexOutOfRange = 20,
    VectorMaskIndexCountNotTriangle = 21,
    VectorMaskNoGeometry = 22,
    TextSpanOutOfRange = 23,

    NonFiniteTransform = 30,
    NonFiniteTransform3D = 31,
    NonFiniteColor = 32,
    NonFiniteVertex = 33,
    NonFiniteUv = 34,
    NonFiniteRect = 35,
    NonFiniteFilter = 36,
};

struct DrawListValidationIssue {
    DrawListValidationSeverity severity = DrawListValidationSeverity::Error;
    DrawListValidationCode code = DrawListValidationCode::MaskPushInvalidState;
    std::size_t command_index = 0;
    std::string message;
};

struct DrawListValidationReport {
    bool ok = true;
    std::size_t command_count = 0;
    std::size_t error_count = 0;
    std::size_t warning_count = 0;
    bool truncated = false;

    std::size_t draw_shapes = 0;
    std::size_t vector_masks = 0;
    std::size_t mask_scopes = 0;
    std::size_t blend_layers = 0;
    std::size_t filters = 0;
    std::size_t rect_clips = 0;
    std::vector<DrawListValidationIssue> issues;

    [[nodiscard]] bool has(DrawListValidationCode code) const noexcept;
    [[nodiscard]] std::string to_string() const;
};

struct DrawListValidationOptions {
    std::size_t max_issues = 256;
};

class DrawListValidator {
public:
    [[nodiscard]] static DrawListValidationReport validate(
        const DrawList& list, const DrawListValidationOptions& options = {});
    [[nodiscard]] static const char* code_name(DrawListValidationCode code) noexcept;
};

enum class VectorMaskComparison : std::uint8_t {

    Exact = 0,

    Invariants = 1,
};

struct CanonicalizeOptions {

    float epsilon = 0.0f;

    float quantization_step = 0.0f;

    bool normalize_negative_zero = true;

    bool compare_symbol_ids = false;

    bool compare_texture_ids = false;
    VectorMaskComparison vector_masks = VectorMaskComparison::Exact;
    std::size_t max_diff_entries = 32;

    [[nodiscard]] static consteval CanonicalizeOptions exact() noexcept { return {}; }

    [[nodiscard]] static consteval CanonicalizeOptions golden() noexcept {
        CanonicalizeOptions options;
        options.quantization_step = 1e-4f;
        options.vector_masks = VectorMaskComparison::Invariants;
        return options;
    }
};

enum class DrawListDiffKind : std::uint8_t {
    CommandCount = 0,
    CommandKind = 1,
    Field = 2,
    VectorMaskGeometry = 3,
    SymbolName = 4,
    Text = 5,
};

struct DrawListDiffEntry {
    DrawListDiffKind kind = DrawListDiffKind::Field;

    std::size_t index_a = 0;
    std::size_t index_b = 0;
    const char* field = "";
    std::string detail;
};

struct DrawListDiff {
    bool equal = true;
    std::size_t command_count_a = 0;
    std::size_t command_count_b = 0;
    std::size_t difference_count = 0;
    bool truncated = false;
    std::vector<DrawListDiffEntry> entries;

    [[nodiscard]] std::string to_string() const;
};

class DrawListCanonicalizer {
public:

    [[nodiscard]] static float canonicalize(float value) noexcept;

    [[nodiscard]] static DrawListDiff diff(
        const DrawList& a, const DrawList& b, const CanonicalizeOptions& options = {});

    [[nodiscard]] static std::uint64_t hash(const DrawList& list, const CanonicalizeOptions& options = {});
};

}
