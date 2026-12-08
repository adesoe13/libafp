#include <cstdint>
#include <cstdio>
#include <string>

#include "libafp/libafp.hpp"

static_assert(afp::kVersionMajor == 0);
static_assert(afp::kVersionMinor == 1);
static_assert(afp::kVersionPatch == 0);
static_assert(afp::kVersionString == "0.1.0");

int main() {

    const std::uint8_t ifs_magic[4] = {0x6Cu, 0xADu, 0x8Fu, 0x89u};
    const auto probe = afp::format::probe_container(
        afp::format::ByteSpan{reinterpret_cast<const std::byte*>(ifs_magic), 4});
    if (probe.kind != afp::format::ContainerKind::IfsArchive) {
        std::fprintf(stderr, "consumer_cpp: IFS probe failed\n");
        return 1;
    }

    afp::stage::Stage stage(afp::Dialect::ap2_modern(), nullptr);
    if (stage.root().valid() || stage.loaded()) {
        std::fprintf(stderr, "consumer_cpp: unloaded stage state invalid\n");
        return 1;
    }
    stage.set_loop_root(false);
    const afp::stage::StepResult step = stage.step_ticks(3);
    if (step.ticks_advanced != 0 || step.ticks_dropped != 0 || step.root_finished ||
        stage.is_finished() || stage.reset()) {
        std::fprintf(stderr, "consumer_cpp: deterministic control mismatch\n");
        return 1;
    }

    std::printf("consumer_cpp OK (libafp %s)\n", std::string(afp::kVersionString).c_str());
    return 0;
}
