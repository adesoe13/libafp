#pragma once

#include <filesystem>
#include <string_view>

#include "libafp/gpu_sdl/renderer.hpp"
#include "libafp/stage/stage.hpp"

namespace afp::gpu_sdl {

class PackageAssetBinder {
public:
    explicit PackageAssetBinder(SdlGpuRenderer& renderer, Dialect dialect = {});
    ~PackageAssetBinder();

    PackageAssetBinder(const PackageAssetBinder&) = delete;
    PackageAssetBinder& operator=(const PackageAssetBinder&) = delete;

    [[nodiscard]] Error load(const std::filesystem::path& path);
    [[nodiscard]] Error load(format::ByteSpan bytes, std::string_view fallback_name);
    [[nodiscard]] Error select_clip(std::string_view name);
    [[nodiscard]] const std::vector<std::string>& clips() const noexcept { return names_; }
    [[nodiscard]] std::size_t selected_clip() const noexcept { return selected_; }
    [[nodiscard]] stage::Stage& stage() noexcept { return *stage_; }
    [[nodiscard]] const format::Ap2Header& header() const noexcept { return header_; }

private:
    SdlGpuRenderer& renderer_;
    Dialect dialect_;
    std::vector<std::string> names_;
    std::vector<stage::LoadedMovie::Ptr> movies_;
    std::vector<std::uint64_t> textures_;
    std::unique_ptr<stage::Stage> stage_;
    format::Ap2Header header_;
    std::size_t selected_ = 0;
};

}
