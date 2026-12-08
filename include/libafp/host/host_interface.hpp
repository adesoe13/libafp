#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "libafp/vm/value.hpp"

namespace afp::host {

struct TextureOverride {
    std::uint64_t texture_id = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 1.0f;
    float v1 = 1.0f;
};

class HostInterface {
public:
    virtual ~HostInterface() = default;

    [[nodiscard]] virtual std::optional<std::uint64_t> resolve_texture(std::string_view logical_name);

    [[nodiscard]] virtual std::optional<TextureOverride> texture_override(std::string_view logical_name);

    [[nodiscard]] virtual std::optional<TextureOverride> clip_texture_override(std::uint64_t clip_handle);

    virtual void on_sound(std::string_view sound_name);

    virtual void on_event(std::string_view event_name, std::string_view payload);

    virtual void on_log(int level, std::string_view message);

    virtual bool call_builtin(
        std::uint16_t builtin_id,
        std::uint64_t target_clip,
        const std::vector<vm::Value>& args,
        vm::Value& result);
};

}
