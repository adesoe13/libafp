#pragma once

#include <map>
#include <memory>
#include <set>
#include <unordered_set>

#include "libafp/format/ap2.hpp"
#include "libafp/symbol_table.hpp"

namespace afp::stage {

enum class CharacterKind : std::uint8_t {
    Unknown = 0, Shape, Sprite, Image, Text, EditText, Button, MorphShape, Font,
};

struct CharacterDef {
    CharacterKind kind = CharacterKind::Unknown;
    SymbolId shape_ref_id = 0;
    SymbolId texture_name_id = 0;
    std::string_view default_text;
    const format::Ap2ContainerBlock* timeline = nullptr;
};

struct ScriptPurityReport {
    std::set<std::string, std::less<>> variable_read_candidates;
    std::set<std::uint8_t> legacy_opcodes;
    std::set<std::uint8_t> unknown_opcodes;
    std::size_t dynamic_variable_reads = 0;
    std::size_t potential_host_calls = 0;
    bool has_undecoded_script = false;
    bool has_3d = false;
    bool has_camera = false;
    bool has_vector_mask = false;
    bool has_rect_mask = false;
    bool has_filter = false;

    [[nodiscard]] bool has_external_dependencies() const noexcept {
        return !variable_read_candidates.empty() || dynamic_variable_reads != 0 ||
               potential_host_calls != 0 || !unknown_opcodes.empty() || has_undecoded_script;
    }
};

class LoadedMovie final {
public:
    using Ptr = std::shared_ptr<const LoadedMovie>;

    [[nodiscard]] static Ptr create(format::Ap2Movie movie);
    [[nodiscard]] static Result<Ptr> parse(format::ByteSpan bytes, format::ByteSpan bsi = {},
                                           const Dialect& dialect = {});

    [[nodiscard]] const format::Ap2Movie& movie() const noexcept { return movie_; }
    [[nodiscard]] const SymbolTable& symbols() const noexcept { return symbols_; }
    [[nodiscard]] const auto& characters() const noexcept { return characters_; }
    [[nodiscard]] ScriptPurityReport analyze_script_purity() const;

private:
    friend class Stage;
    explicit LoadedMovie(format::Ap2Movie movie);
    void register_characters(const format::Ap2ContainerBlock& block,
                             std::unordered_set<const format::Ap2ContainerBlock*>& seen);

    format::Ap2Movie movie_;
    SymbolTable symbols_;
    std::map<std::uint16_t, CharacterDef> characters_;
    std::map<std::uint16_t, std::vector<const format::Ap2Initializer*>> initializers_;
};

}
