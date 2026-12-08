#include "batch.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <charconv>
#include <cmath>
#include <iostream>
#include <limits>

namespace {

using afp::gpu_sdl::PackageAssetBinder;
using afp::gpu_sdl::RenderOptions;
using afp::gpu_sdl::SdlGpuRenderer;
using afp_viewer::advance;
using afp_viewer::fail;
using afp_viewer::logical_bounds;
using afp_viewer::render_options;
using afp_viewer::save_bmp;

struct Options {
    std::string_view input;
    std::string_view clip;
    std::string_view bmp;
    unsigned frame = 0;
    unsigned width = 0, height = 0;
    bool headless = false, list = false;
};

void usage() {
    std::cout << "Usage: afp_viewer <path.ifs|path.txp2|path.ap2> [--clip <name>] [--list-clips]\n"
                 "                  [--headless] [--frame <N>] [--dump-bmp <out.bmp>] [--width W] [--height H]\n"
                 "       afp_viewer --batch <manifest.json> [--out <result.json>] [--compare <baseline.json>]\n"
                 "                  [--only <c00,c07>] [--dump-dir <dir>] [--width W] [--height H]\n"
                 "Frames are zero-based. Space pauses, Left/Right step, R resets, Tab switches clips, Esc quits.\n"
                 "--batch renders every canary frame of an afp_inspect --fingerprint manifest offscreen on\n"
                 "one SDL_GPU device and records pixel / DrawList IR hashes plus RenderStats. --compare\n"
                 "exits 1 on pixel or IR hash drift, worse dropped_* counters, aborted or failing frames,\n"
                 "or frames the baseline does not cover; 2 = usage or IO error, 3 = a frame failed to render.\n";
}

bool parse_options(int argc, char** argv, Options& out) {
    if (argc < 2 || std::string_view(argv[1]).starts_with("--")) return false;
    out.input = argv[1];
    for (int i = 2; i < argc; ++i) {
        const std::string_view name = argv[i];
        if (name == "--headless") {
            out.headless = true;
        } else if (name == "--list-clips") {
            out.list = true;
        } else {
            if (++i >= argc) return false;
            const std::string_view value = argv[i];
            if (name == "--clip") out.clip = value;
            else if (name == "--dump-bmp") out.bmp = value;
            else {
                auto* destination = name == "--width" ? &out.width : name == "--height" ? &out.height :
                                    name == "--frame" ? &out.frame : nullptr;
                if (!destination) return false;
                const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), *destination);
                if (ec != std::errc{} || ptr != value.data() + value.size()) return false;
                if (name != "--frame" && (*destination == 0 || *destination > 16384)) return false;
            }
        }
    }
    return true;
}

int batch_main(int argc, char** argv) {
    afp_viewer::BatchOptions options;
    const std::string_view manifest = argc > 2 ? std::string_view(argv[2]) : std::string_view{};
    if (manifest.empty() || manifest.starts_with("--")) {
        usage();
        return afp_viewer::kExitUsage;
    }
    options.manifest_path = std::string(manifest);
    for (int i = 3; i < argc; ++i) {
        const std::string_view name = argv[i];
        if (++i >= argc) {
            usage();
            return afp_viewer::kExitUsage;
        }
        const std::string_view value = argv[i];
        unsigned* const dimension = name == "--width" ? &options.width : name == "--height" ? &options.height : nullptr;
        if (dimension) {
            const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), *dimension);
            if (ec != std::errc{} || ptr != value.data() + value.size() || *dimension == 0 || *dimension > 16384) {
                std::cerr << "afp_viewer: invalid " << name << " value\n";
                return afp_viewer::kExitUsage;
            }
        } else if (name == "--out") {
            options.out_path = value;
        } else if (name == "--compare") {
            options.compare_path = value;
        } else if (name == "--only") {
            options.only = value;
        } else if (name == "--dump-dir") {
            options.dump_dir = value;
        } else {
            std::cerr << "afp_viewer: unexpected argument: " << name << "\n";
            usage();
            return afp_viewer::kExitUsage;
        }
    }
    return afp_viewer::run_batch(options);
}

int display(PackageAssetBinder& package, SdlGpuRenderer& renderer, unsigned width, unsigned height) {
    const std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
        SDL_CreateWindow("AFP Viewer", static_cast<int>(width), static_cast<int>(height),
                         SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY), SDL_DestroyWindow);
    if (!window || !SDL_ClaimWindowForGPUDevice(renderer.device(), window.get())) return fail(SDL_GetError());
    struct ReleaseWindow {
        SDL_GPUDevice* device;
        SDL_Window* window;
        ~ReleaseWindow() { SDL_ReleaseWindowFromGPUDevice(device, window); }
    } claim{renderer.device(), window.get()};

    const auto& clips = package.clips();
    std::size_t clip = package.selected_clip();
    bool paused = false, running = true;
    afp::render::DrawList list;
    auto last = SDL_GetTicksNS();
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) running = false;
            if (event.type != SDL_EVENT_KEY_DOWN || event.key.repeat) continue;
            switch (event.key.key) {
                case SDLK_ESCAPE: running = false; break;
                case SDLK_SPACE: paused = !paused; break;
                case SDLK_RIGHT:
                    paused = true;
                    advance(package, 1);
                    break;
                case SDLK_LEFT: {
                    paused = true;
                    const auto tick = package.stage().tick_count();
                    if (tick > 0) {
                        if (!package.stage().reset()) return fail("could not reset clip");
                        advance(package, tick - 1);
                    }
                    break;
                }
                case SDLK_TAB:
                    clip = (clip + 1) % clips.size();
                    if (auto err = package.select_clip(clips[clip]); !err.ok()) return fail(err.message);
                    break;
                case SDLK_R:
                    if (!package.stage().reset()) return fail("could not reset clip");
                    break;
                default: break;
            }
        }
        if (!running) break;
        const auto now = SDL_GetTicksNS();
        if (!paused) package.stage().step(static_cast<float>(now - last) / 1.0e9f);
        last = now;
        package.stage().emit_draw_list(list);
        if (auto err = renderer.render_to_window(list, window.get(), render_options(package)); !err.ok()) {
            return fail(err.message);
        }
        SDL_Delay(1);
    }
    return 0;
}

}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        usage();
        return 0;
    }
    if (argc >= 2 && std::string_view(argv[1]) == "--batch") return batch_main(argc, argv);
    Options options;
    if (!parse_options(argc, argv, options)) {
        usage();
        return 2;
    }
    if (options.headless || options.list) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    if (!SDL_Init(SDL_INIT_VIDEO)) return fail(SDL_GetError());
    struct QuitSdl { ~QuitSdl() { SDL_Quit(); } } quit;
    const auto created = SdlGpuRenderer::create();
    if (!created.ok()) return fail(created.error.message);
    auto& renderer = **created.value;
    PackageAssetBinder package(renderer);
    if (auto err = package.load(std::filesystem::path(std::u8string(options.input.begin(), options.input.end()))); !err.ok()) return fail(err.message);
    if (options.list) {
        for (const auto& name : package.clips()) std::cout << name << '\n';
        return 0;
    }
    if (!options.clip.empty()) {
        if (auto err = package.select_clip(options.clip); !err.ok()) return fail(err.message);
    }
    const auto bounds = logical_bounds(package);
    const auto w = options.width ? options.width : static_cast<unsigned>(bounds.width);
    const auto h = options.height ? options.height : static_cast<unsigned>(bounds.height);
    advance(package, options.frame);
    if (options.headless || !options.bmp.empty()) {
        afp::render::DrawList list;
        package.stage().emit_draw_list(list);
        auto rgba = renderer.render_to_rgba8(list, w, h, render_options(package));
        if (!rgba.ok()) return fail(rgba.error.message);
        if (!options.bmp.empty() && !save_bmp(options.bmp.data(), w, h, *rgba.value)) return fail(SDL_GetError());
        std::size_t alpha_pixels = 0;
        for (std::size_t i = 3; i < rgba.value->size(); i += 4) alpha_pixels += (*rgba.value)[i] != 0 ? 1u : 0u;
        std::cout << w << 'x' << h << ", frame " << options.frame << ", " << alpha_pixels
                  << " non-transparent pixels\n";
    }
    return options.headless ? 0 : display(package, renderer, w, h);
}
