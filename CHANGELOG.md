# Changelog

All notable changes to `libafp` will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [0.1.0] - 2026-12-09

### Added

- Zero-dependency C++20 headless core (`libafp::core`) covering container/texture parsing, bytecode VM, timeline stage, shared `LoadedMovie`, deterministic stepping, history interpolation, and DrawList IR.
- Optional pure-C11 ABI wrapper (`libafp::c_api`).
- Optional SDL3 `SDL_GPU` rendering backend (`libafp::gpu_sdl`) and `afp_viewer` tool with offscreen batch regression support.
- `afp_inspect` CLI for container inspection, semantic auditing, and canary fingerprinting.
- CMake install/export support (`find_package(libafp CONFIG)` and `FetchContent`) and synthetic test suite.
