#include "libafp/host/host_interface.hpp"

namespace afp::host {

std::optional<std::uint64_t> HostInterface::resolve_texture(std::string_view) {
    return std::nullopt;
}

std::optional<TextureOverride> HostInterface::texture_override(std::string_view) {
    return std::nullopt;
}

std::optional<TextureOverride> HostInterface::clip_texture_override(std::uint64_t) {
    return std::nullopt;
}

void HostInterface::on_sound(std::string_view) {}

void HostInterface::on_event(std::string_view, std::string_view) {}

void HostInterface::on_log(int, std::string_view) {}

bool HostInterface::call_builtin(std::uint16_t, std::uint64_t, const std::vector<vm::Value>&, vm::Value&) {
    return false;
}

}
