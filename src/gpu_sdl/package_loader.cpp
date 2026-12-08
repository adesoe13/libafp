#include "libafp/gpu_sdl/package_loader.hpp"

#include <algorithm>
#include <fstream>
#include <limits>

#include "libafp/libafp.hpp"

namespace afp::gpu_sdl {
namespace {

using namespace afp::format;

struct PendingPackage {
    SdlGpuRenderer& renderer;
    std::vector<std::string> names;
    std::vector<stage::LoadedMovie::Ptr> movies;
    std::vector<std::uint64_t> textures;
    std::vector<std::pair<std::string, TextureRegion>> regions;
    std::vector<std::pair<std::string, Ge2dShape>> shapes;

    explicit PendingPackage(SdlGpuRenderer& gpu) : renderer(gpu) {}
    ~PendingPackage() {
        for (auto id : textures) renderer.release_texture(id);
    }

    Result<std::uint64_t> upload(std::uint16_t width, std::uint16_t height,
                                 std::span<const std::uint8_t> pixels, SamplerSettings sampler) {
        auto result = renderer.upload_texture(width, height, pixels, sampler);
        if (result.ok()) textures.push_back(*result.value);
        return result;
    }

    Error add_movie(ByteSpan data, ByteSpan bsi, std::string name, const Dialect& dialect) {
        auto parsed = stage::LoadedMovie::parse(data, bsi, dialect);
        if (!parsed.ok()) return {parsed.error.code, name + ": " + parsed.error.message};
        if (name.empty()) name = (*parsed.value)->movie().header.exported_name;
        if (name.empty()) name = "root";
        names.push_back(std::move(name));
        movies.push_back(std::move(*parsed.value));
        return {};
    }
};

TextureRegion make_region(std::uint64_t id, float width, float height,
                          std::array<float, 4> uv, Vec2 size) {
    return {id, {uv[0] / width, uv[2] / height, (uv[1] - uv[0]) / width, (uv[3] - uv[2]) / height}, size};
}

std::array<float, 4> half_pixels(const std::array<std::int32_t, 4>& rect) {
    return {static_cast<float>(rect[0]) / 2, static_cast<float>(rect[1]) / 2,
            static_cast<float>(rect[2]) / 2, static_cast<float>(rect[3]) / 2};
}

Error load_canvas(PendingPackage& package, ByteSpan bytes, const IfsArchive& archive,
                  const IfsTextureCanvasMetadata& canvas, TextureFormatDialect dialect) {
    const auto& table = texture_format_table();
    const auto format = std::find_if(table.begin(), table.end(),
                                     [&](const auto& f) { return f.name == canvas.format; });
    if (format == table.end()) return {ErrorCode::UnsupportedFormat, "unknown IFS texture format " + canvas.format};
    auto [width, height] = canvas.size;
    if (!width || !height) {
        for (const auto& image : canvas.images) {
            const auto& rect = image.has_imgrect ? image.imgrect_2x : image.uvrect_2x;
            width = std::max(width, rect[1] / 2 + rect[1] % 2);
            height = std::max(height, rect[3] / 2 + rect[3] % 2);
        }
    }
    if (width <= 0 || height <= 0 || width > 16384 || height > 16384) {
        return {ErrorCode::CorruptData, "invalid IFS texture canvas size"};
    }
    const auto w = static_cast<std::uint16_t>(width), h = static_cast<std::uint16_t>(height);
    const auto decode = [&](ByteSpan source, std::uint16_t tw, std::uint16_t th) {

        const auto wire = lookup_texture_format(format->id, dialect);
        const auto active = wire && wire->name == format->name ? dialect : TextureFormatDialect::Standard;
        return decode_texture_rgba8(source, tw, th, format->id, active);
    };
    std::vector<std::uint8_t> pixels;
    if (const auto* whole = canvas.path.empty() ? nullptr : archive.find_entry(canvas.path)) {
        auto raw = extract_ifs_entry(bytes, *whole);
        if (!raw.ok()) return raw.error;
        auto decoded = decode(*raw.value, w, h);
        if (!decoded.ok()) return decoded.error;
        pixels = std::move(*decoded.value);
    } else {

        pixels.resize(static_cast<std::size_t>(w) * h * 4);
        for (const auto& image : canvas.images) {
            const auto* entry = archive.find_entry(image.path);
            if (!entry) return {ErrorCode::CorruptData, "missing IFS texture member " + image.path};
            const auto& rect = image.has_imgrect ? image.imgrect_2x : image.uvrect_2x;
            const auto l = rect[0] / 2, r = rect[1] / 2, t = rect[2] / 2, b = rect[3] / 2;
            if (l < 0 || t < 0 || r <= l || b <= t || r > width || b > height) {
                return {ErrorCode::CorruptData, "invalid IFS image rectangle for " + image.name};
            }
            auto raw = extract_ifs_entry(bytes, *entry);
            if (!raw.ok()) return raw.error;
            const auto iw = static_cast<std::uint16_t>(r - l), ih = static_cast<std::uint16_t>(b - t);
            auto decoded = decode(*raw.value, iw, ih);
            if (!decoded.ok()) return {decoded.error.code, image.name + ": " + decoded.error.message};
            const auto pitch = static_cast<std::size_t>(iw) * 4;
            for (std::size_t y = 0; y < ih; ++y) {
                const auto offset = ((static_cast<std::size_t>(t) + y) * w + static_cast<std::size_t>(l)) * 4;
                std::copy_n(decoded.value->data() + y * pitch, pitch, pixels.data() + offset);
            }
        }
    }
    const auto id = package.upload(w, h, pixels, {canvas.filter == "nearest" || canvas.filter.starts_with("nearest_"),
                                                 canvas.wrap_s == "repeat", canvas.wrap_t == "repeat"});
    if (!id.ok()) return id.error;
    for (const auto& image : canvas.images) {
        const auto rect = half_pixels(image.has_uvrect ? image.uvrect_2x : image.imgrect_2x);
        const Vec2 size{rect[1] - rect[0], rect[3] - rect[2]};
        package.regions.emplace_back(image.name,
            make_region(*id.value, static_cast<float>(w), static_cast<float>(h), rect, size));
    }
    return {};
}

std::string basename(const std::string& path) {
    return path.substr(path.find_last_of('/') + 1);
}

Error load_ifs(PendingPackage& package, ByteSpan bytes, const Dialect& dialect) {
    const auto parsed = parse_ifs(bytes);
    if (!parsed.ok()) return parsed.error;
    const auto& archive = *parsed.value;
    if (archive.texture_list) {
        for (const auto& canvas : archive.texture_list->canvases) {
            if (auto err = load_canvas(package, bytes, archive, canvas, dialect.texture_format_dialect); !err.ok()) return err;
        }
    }
    for (const auto& entry : archive.entries) {
        if (entry.super_ref || entry.path.ends_with(".xml") || entry.path.ends_with("/magic")) continue;
        const auto path = "/" + entry.path;
        const auto geo = path.find("/geo/");
        const auto afp = path.find("/afp/");
        if (geo != std::string::npos) {
            const auto data = extract_ifs_entry(bytes, entry);
            if (!data.ok()) return data.error;
            auto shape = parse_ge2d(*data.value);
            if (!shape.ok()) return {shape.error.code, entry.path + ": " + shape.error.message};
            package.shapes.emplace_back(path.substr(geo + 5), std::move(*shape.value));
        } else if (afp != std::string::npos && !path.substr(afp + 5).starts_with("bsi/")) {
            const auto data = extract_ifs_entry(bytes, entry);
            if (!data.ok()) return data.error;
            const auto name = path.substr(afp + 5);
            const auto bsi_entry = archive.find_entry(path.substr(1, afp + 4) + "bsi/" + name);
            std::vector<std::byte> bsi;
            if (bsi_entry) {
                auto extracted = extract_ifs_entry(bytes, *bsi_entry);
                if (!extracted.ok()) return extracted.error;
                bsi = std::move(*extracted.value);
            }
            if (auto err = package.add_movie(*data.value, bsi, name, dialect); !err.ok()) return err;
        }
    }
    return {};
}

ByteSpan blob(ByteSpan bytes, const Txp2BlobEntry& entry) {
    if (entry.data_offset > bytes.size() || entry.data_length > bytes.size() - entry.data_offset) return {};
    return bytes.subspan(entry.data_offset, entry.data_length);
}

std::string pman_name(const std::optional<PmanTable>& map, std::size_t index, std::string fallback = {}) {
    if (map && index < map->ordered_names.size() && !map->ordered_names[index].empty()) {
        return map->ordered_names[index];
    }
    return fallback;
}

Error load_txp2(PendingPackage& package, ByteSpan bytes, const Dialect& dialect) {
    auto parsed = parse_txp2(bytes);
    if (!parsed.ok()) return parsed.error;
    const auto& archive = *parsed.value;
    std::vector<TextureRegion> atlases;
    for (std::size_t i = 0; i < archive.textures.size(); ++i) {
        auto raw = extract_txp2_texture(bytes, archive, i);
        if (!raw.ok()) return raw.error;
        const auto header = parse_tdxt(*raw.value, dialect.texture_format_dialect);
        if (!header.ok()) return header.error;
        const auto& h = *header.value;
        auto rgba = decode_tdxt_rgba8(*raw.value, h, dialect.texture_format_dialect);
        if (!rgba.ok()) return rgba.error;
        auto id = package.upload(h.width, h.height, *rgba.value, {});
        if (!id.ok()) return id.error;
        atlases.push_back({*id.value, {0, 0, 1, 1}, {static_cast<float>(h.width), static_cast<float>(h.height)}});
        const auto name = pman_name(archive.texture_map, i, archive.textures[i].name);
        if (!name.empty()) package.regions.emplace_back(name, atlases.back());
    }
    for (std::size_t i = 0; i < archive.regions.size(); ++i) {
        const auto& region = archive.regions[i];
        if (region.texture_no >= atlases.size()) return {ErrorCode::CorruptData, "TXP2 region texture index out of range"};
        const auto& atlas = atlases[region.texture_no];
        const auto name = pman_name(archive.region_map, i);
        if (name.empty()) continue;
        const auto uv = half_pixels({region.left, region.right, region.top, region.bottom});
        package.regions.emplace_back(name, make_region(atlas.texture_id, atlas.size.x, atlas.size.y, uv,
                                                       {uv[1] - uv[0], uv[3] - uv[2]}));
    }
    for (std::size_t i = 0; i < archive.ge2d_shapes.size(); ++i) {
        const auto& entry = archive.ge2d_shapes[i];
        auto shape = parse_ge2d(blob(bytes, entry), archive.text_obfuscated);
        if (!shape.ok()) return shape.error;
        package.shapes.emplace_back(pman_name(archive.ge2d_map, i, entry.name), std::move(*shape.value));
    }
    for (std::size_t i = 0; i < archive.ap2_clips.size(); ++i) {
        const auto& entry = archive.ap2_clips[i];
        const auto bsi = i < archive.bsi_headers.size() ? blob(bytes, archive.bsi_headers[i]) : ByteSpan{};
        if (auto err = package.add_movie(blob(bytes, entry), bsi, pman_name(archive.ap2_map, i, entry.name), dialect);
            !err.ok()) return err;
    }
    return {};
}

Dialect movie_dialect(Dialect dialect, const Ap2Header& header) {
    if (header.container_version == 11) dialect.ge2d_uv_remap = Ge2dUvRemapBehavior::PesRemap;
    return dialect;
}

}

PackageAssetBinder::PackageAssetBinder(SdlGpuRenderer& renderer, Dialect dialect)
    : renderer_(renderer), dialect_(std::move(dialect)) {}

PackageAssetBinder::~PackageAssetBinder() {
    if (stage_) renderer_.clear_bindings();
    for (auto id : textures_) renderer_.release_texture(id);
}

Error PackageAssetBinder::load(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) return {ErrorCode::InvalidArgument, "cannot open " + path.string()};
    const auto length = input.tellg();
    if (length <= 0 || static_cast<std::uintmax_t>(length) > std::numeric_limits<std::size_t>::max()) {
        return {ErrorCode::InvalidArgument, "invalid package size"};
    }
    std::vector<std::byte> data(static_cast<std::size_t>(length));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(data.data()), length)) return {ErrorCode::UnexpectedEof, "cannot read package"};
    return load(data, basename(path.stem().generic_string()));
}

Error PackageAssetBinder::load(format::ByteSpan bytes, std::string_view fallback_name) {
    PendingPackage pending(renderer_);
    Error err;
    switch (format::probe_container(bytes).kind) {
        case format::ContainerKind::IfsArchive: err = load_ifs(pending, bytes, dialect_); break;
        case format::ContainerKind::Txp2Texture: err = load_txp2(pending, bytes, dialect_); break;
        case format::ContainerKind::Ap2Stream: err = pending.add_movie(bytes, {}, {}, dialect_); break;
        default: return {ErrorCode::UnsupportedFormat, "expected IFS, TXP2, or AP2 content"};
    }
    if (!err.ok()) return err;
    if (pending.movies.empty()) return {ErrorCode::CorruptData, "package contains no AP2 clips"};
    if (pending.names.front() == "root" && !fallback_name.empty() && pending.movies.size() == 1) {
        pending.names.front() = fallback_name;
    }
    const auto& header = pending.movies.front()->movie().header;
    auto next = std::make_unique<stage::Stage>(movie_dialect(dialect_, header));
    if (!next->load(pending.movies.front())) return {ErrorCode::VmFault, "could not load initial clip"};
    renderer_.clear_bindings();
    for (auto& [name, region] : pending.regions) renderer_.bind_region(std::move(name), region);
    for (auto& [name, shape] : pending.shapes) renderer_.bind_shape(std::move(name), std::move(shape));
    textures_.swap(pending.textures);
    header_ = header;
    movies_ = std::move(pending.movies);
    names_ = std::move(pending.names);
    selected_ = 0;
    stage_ = std::move(next);
    return {};
}

Error PackageAssetBinder::select_clip(std::string_view name) {
    auto match = std::find(names_.begin(), names_.end(), name);
    auto index = static_cast<std::size_t>(match - names_.begin());
    if (index == movies_.size()) {
        const auto movie = std::find_if(movies_.begin(), movies_.end(),
                                         [&](const auto& m) { return m->movie().header.exported_name == name; });
        index = static_cast<std::size_t>(movie - movies_.begin());
    }
    if (index == movies_.size()) return {ErrorCode::InvalidArgument, "unknown clip " + std::string(name)};
    const auto& header = movies_[index]->movie().header;
    auto next = std::make_unique<stage::Stage>(movie_dialect(dialect_, header));
    if (!next->load(movies_[index])) return {ErrorCode::VmFault, "could not load clip " + std::string(name)};
    header_ = header;
    selected_ = index;
    stage_ = std::move(next);
    return {};
}

}
