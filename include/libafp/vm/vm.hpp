#pragma once

#include <cstdint>
#include <vector>

#include "libafp/host/host_interface.hpp"
#include "libafp/render/draw_list.hpp"
#include "libafp/types.hpp"
#include "libafp/vm/interpreter.hpp"
#include "libafp/vm/value.hpp"

namespace afp::vm {

struct StageConfig {
    float width = 1280.0f;
    float height = 720.0f;
    double frame_rate = 60.0;
    Dialect dialect;
};

enum class VmState : std::uint8_t {
    Idle = 0,
    Running,
    Halted,
    Faulted,
};

class VirtualMachine {
public:
    explicit VirtualMachine(StageConfig config = {}, host::HostInterface* host = nullptr);

    void reset();
    Error step_frame();
    void emit_draw_list(render::DrawList& out) const;

    [[nodiscard]] const StageConfig& config() const noexcept { return config_; }
    [[nodiscard]] VmState state() const noexcept { return state_; }
    [[nodiscard]] std::uint64_t frame_index() const noexcept { return frame_index_; }
    [[nodiscard]] std::size_t stack_depth() const noexcept { return stack_.size(); }

    void push(Value v);
    Result<Value> pop();

    Value execute(const format::BytecodeProgram& program, ClipHandle target = {});
    [[nodiscard]] const std::vector<VmDiagnostic>& diagnostics() const noexcept { return shared_.diagnostics; }

    void clear_diagnostics() noexcept { shared_.clear_diagnostics(); }
    [[nodiscard]] VmSharedState& shared_state() noexcept { return shared_; }

private:
    StageConfig config_;
    host::HostInterface* host_ = nullptr;
    VmState state_ = VmState::Idle;
    std::uint64_t frame_index_ = 0;
    std::vector<Value> stack_;
    VmSharedState shared_;
};

}
