# libafp

`libafp` is an independent, clean-room C++20/C11 library and tooling project for parsing, stepping, and optionally rendering AFP/AP2 animation containers for research and interoperability purposes. This repository contains no copyrighted assets, binaries, or code from Konami or Konami Arcade Games (© Konami Arcade Games); all code is 100% vibe coded, with no guarantees of correctness, security, or stability.

## Build & Quick Start

Reference toolchains: MSVC (VS2022) + CMake + Ninja on Windows, or GCC/Clang + Ninja on Linux/macOS.

```sh
# Configure, build, and test (Windows MSVC)
cmake --preset win-msvc-debug
cmake --build --preset win-msvc-debug
ctest --preset win-msvc-debug --output-on-failure

# Configure, build, and test (Linux / macOS)
cmake --preset unix-debug
cmake --build --preset unix-debug
ctest --preset unix-debug --output-on-failure
```

Optional build flags:

- `LIBAFP_BUILD_C_API=ON` — builds the pure-C11 ABI wrapper (`libafp::c_api`).
- `LIBAFP_BUILD_GPU_SDL=ON` — builds the optional SDL3 `SDL_GPU` rendering backend (`libafp::gpu_sdl`).
- `LIBAFP_BUILD_VIEWER=ON` — builds the standalone `afp_viewer` tool (requires `LIBAFP_BUILD_GPU_SDL=ON`).
- `LIBAFP_BUILD_CLI=ON` — builds `afp_inspect` (defaults to `ON` at top level).
- `LIBAFP_BUILD_TESTS=ON` — builds synthetic unit and integration tests (defaults to `ON` at top level).

## Embedding

- **C++20 (`libafp::core`)**: parse a container once into a shared read-only `afp::stage::LoadedMovie`, attach it to one or more `afp::stage::Stage` instances, advance via `step_ticks(n)` or `step_ex(dt, max_catchup_steps)`, and emit platform-agnostic `DrawList` commands (with optional interpolation via `emit_interpolated_draw_list`).
- **C11 (`libafp::c_api`)**: include `libafp/c_api.h` for opaque `AfpMovie`, `AfpIfs`, and `AfpStage` handles with deterministic stepping and host callbacks.

## CLI Tools

- `afp_inspect`: read-only container inspection, dynamic semantic audit (`--audit`, `--strict`), and deterministic canary fingerprinting (`--fingerprint`).
- `afp_viewer`: optional SDL3 GPU viewer and offscreen batch regression runner (`--batch`, `--compare`).
