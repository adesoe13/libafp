#include "libafp/stage/loaded_movie.hpp"

#include <limits>
#include <stdexcept>
#include <unordered_set>

namespace afp {

SymbolId SymbolTable::intern(std::string_view name) {
    if (name.empty()) return 0;
    if (const auto id = find(name)) return id;
    if (names_.size() == std::numeric_limits<SymbolId>::max()) {
        throw std::length_error("symbol table exhausted");
    }
    const auto id = static_cast<SymbolId>(names_.size() + 1);
    const auto it = ids_.emplace(std::string(name), id).first;
    try {
        names_.push_back(it->first);
    } catch (...) {
        ids_.erase(it);
        throw;
    }
    return id;
}

SymbolId SymbolTable::find(std::string_view name) const {
    const auto it = ids_.find(name);
    return it == ids_.end() ? 0 : it->second;
}

std::string_view SymbolTable::resolve(SymbolId id) const noexcept {
    return id != 0 && id <= names_.size() ? names_[id - 1] : std::string_view{};
}

}

namespace afp::stage {
namespace {

struct ScriptAudit {
    ScriptPurityReport report;
    std::unordered_set<const format::Ap2ContainerBlock*> blocks;
    std::unordered_set<const format::BytecodeProgram*> programs;

    void scan(const format::BytecodeProgram& program) {
        if (!programs.insert(&program).second) return;
        if (!program.is_ap2_bytecode || !program.warnings.empty()) report.has_undecoded_script = true;
        const format::BytecodeInstruction* previous = nullptr;
        std::set<std::size_t> branch_targets;
        for (const auto& inst : program.instructions) {
            const auto opcode = format::lookup_opcode(inst.opcode);
            if (!opcode.is_known) report.unknown_opcodes.insert(inst.opcode);
            else if (!opcode.is_modern_core) report.legacy_opcodes.insert(inst.opcode);
            if ((inst.opcode == 0x44u || inst.opcode == 0x46u || inst.opcode == 0x49u) &&
                inst.branch_target >= 0) branch_targets.insert(static_cast<std::size_t>(inst.branch_target));
            for (const auto& pushed : inst.push_items) {
                if ((pushed.kind == format::PushItemKind::BuiltinSymbol && pushed.builtin_symbol_id == 0x833u) ||
                    pushed.resolved_string == "aep_set_rect_mask") report.has_rect_mask = true;
            }
        }
        for (const auto& inst : program.instructions) {
            const auto* item = previous && previous->opcode == 0x43u && !previous->push_items.empty()
                ? &previous->push_items.back() : nullptr;
            if (inst.opcode == 0x0Eu || inst.opcode == 0x4Du) {
                if (item && item->kind == format::PushItemKind::StringIndex && !item->resolved_string.empty()) {
                    const auto& name = item->resolved_string;
                    if (name != "this" && name != "_root" && name != "_parent" && name != "_global")
                        report.variable_read_candidates.insert(name);
                    if (branch_targets.contains(inst.offset)) ++report.dynamic_variable_reads;
                } else {
                    ++report.dynamic_variable_reads;
                }
            }
            if (inst.opcode == 0x1Eu || inst.opcode == 0x32u || inst.opcode == 0x14u ||
                inst.opcode == 0x45u || inst.opcode == 0x05u) {
                ++report.potential_host_calls;
            }
            if (inst.fn_body) scan(*inst.fn_body);
            if (inst.with_program) scan(*inst.with_program);
            previous = &inst;
        }
    }

    void scan(const format::Ap2ContainerBlock& block) {
        if (!blocks.insert(&block).second) return;
        for (const auto& tag : block.tags) {
            if (const auto* sprite = std::get_if<format::Ap2DefineSpriteTag>(&tag.payload)) {
                if (sprite->block) scan(*sprite->block);
            } else if (const auto* action = std::get_if<format::Ap2DoActionTag>(&tag.payload)) {
                scan(action->bytecode);
            } else if (const auto* place = std::get_if<format::Ap2PlaceObjectTag>(&tag.payload)) {
                report.has_3d |= place->enable_3d || place->has_3x3_matrix;
                report.has_vector_mask |= !place->vector_mask.empty() || place->colored_vector_mask.has_value();
                report.has_filter |= !place->filters.empty() || place->hsl_shift.has_value();
                for (const auto& event : place->events) {
                    if (event.bytecode) scan(*event.bytecode);
                    else report.has_undecoded_script = true;
                }
            } else if (const auto* button = std::get_if<format::Ap2DefineButtonTag>(&tag.payload)) {
                report.has_undecoded_script |= button->bytecode_count != 0;
            } else if (std::holds_alternative<format::Ap2PlaceCameraTag>(tag.payload)) {
                report.has_camera = true;
            } else if (tag.tag_id == 0x81u) {
                ++report.potential_host_calls;
            }
        }
    }
};

}

LoadedMovie::Ptr LoadedMovie::create(format::Ap2Movie movie) {
    return Ptr(new LoadedMovie(std::move(movie)));
}

Result<LoadedMovie::Ptr> LoadedMovie::parse(format::ByteSpan bytes, format::ByteSpan bsi, const Dialect& dialect) {
    auto parsed = format::parse_ap2(bytes, bsi, dialect);
    if (!parsed.ok()) return Result<Ptr>::failure(parsed.error.code, std::move(parsed.error.message));
    return Result<Ptr>::success(create(std::move(*parsed.value)));
}

LoadedMovie::LoadedMovie(format::Ap2Movie movie) : movie_(std::move(movie)) {
    std::unordered_set<const format::Ap2ContainerBlock*> seen;
    register_characters(movie_.root, seen);
    for (const auto& init : movie_.initializers) initializers_[init.tag_id].push_back(&init);
}

void LoadedMovie::register_characters(const format::Ap2ContainerBlock& block,
                                      std::unordered_set<const format::Ap2ContainerBlock*>& seen) {
    if (!seen.insert(&block).second) return;
    for (const auto& tag : block.tags) {
        if (const auto* sp = std::get_if<format::Ap2DefineSpriteTag>(&tag.payload)) {
            characters_.try_emplace(sp->sprite_id, CharacterDef{
                .kind = CharacterKind::Sprite, .default_text = {}, .timeline = sp->block.get()});
            if (sp->block) register_characters(*sp->block, seen);
        } else if (const auto* shp = std::get_if<format::Ap2ShapeTag>(&tag.payload)) {
            const auto id = shp->shape_reference.empty()
                ? symbols_.intern(movie_.header.exported_name + "_shape" + std::to_string(shp->shape_id))
                : symbols_.intern(shp->shape_reference);
            characters_.try_emplace(shp->shape_id, CharacterDef{
                .kind = CharacterKind::Shape, .shape_ref_id = id, .texture_name_id = id, .default_text = {}});
        } else if (const auto* img = std::get_if<format::Ap2ImageTag>(&tag.payload)) {
            characters_.try_emplace(img->image_id, CharacterDef{
                .kind = CharacterKind::Image, .texture_name_id = symbols_.intern(img->name), .default_text = {}});
        } else if (const auto* et = std::get_if<format::Ap2DefineEditTextTag>(&tag.payload)) {
            characters_.try_emplace(et->edit_text_id, CharacterDef{
                .kind = CharacterKind::EditText,
                .default_text = et->default_text ? std::string_view(*et->default_text) : std::string_view{}});
        } else if (const auto* txt = std::get_if<format::Ap2DefineTextTag>(&tag.payload)) {
            characters_.try_emplace(txt->text_id, CharacterDef{.kind = CharacterKind::Text, .default_text = {}});
        } else if (const auto* btn = std::get_if<format::Ap2DefineButtonTag>(&tag.payload)) {
            characters_.try_emplace(btn->button_id, CharacterDef{.kind = CharacterKind::Button, .default_text = {}});
        } else if (const auto* ms = std::get_if<format::Ap2DefineMorphShapeTag>(&tag.payload)) {
            characters_.try_emplace(ms->shape_id, CharacterDef{.kind = CharacterKind::MorphShape, .default_text = {}});
        } else if (const auto* font = std::get_if<format::Ap2DefineFontTag>(&tag.payload)) {
            characters_.try_emplace(font->font_id, CharacterDef{.kind = CharacterKind::Font, .default_text = {}});
        }
    }
}

ScriptPurityReport LoadedMovie::analyze_script_purity() const {
    ScriptAudit audit;
    audit.scan(movie_.root);
    for (const auto& init : movie_.initializers) {
        if (init.bytecode) audit.scan(*init.bytecode);
        else audit.report.has_undecoded_script = true;
    }
    return std::move(audit.report);
}

}
