#include "libafp/vm/vm.hpp"

#include <utility>

namespace afp::vm {

VirtualMachine::VirtualMachine(StageConfig config, host::HostInterface* host)
    : config_(std::move(config)), host_(host), state_(VmState::Idle), frame_index_(0) {
    shared_.dialect = config_.dialect;
    shared_.host = host_;
}

void VirtualMachine::reset() {
    state_ = VmState::Idle;
    frame_index_ = 0;
    stack_.clear();
    shared_.tick = 0;
    shared_.clear_diagnostics();
}

Error VirtualMachine::step_frame() {
    if (state_ == VmState::Faulted) {
        return Error{ErrorCode::VmFault, "cannot step a faulted virtual machine"};
    }
    state_ = VmState::Running;
    ++frame_index_;
    shared_.tick = frame_index_;
    return Error{};
}

void VirtualMachine::emit_draw_list(render::DrawList& out) const {
    out.clear();
}

void VirtualMachine::push(Value v) {
    stack_.push_back(std::move(v));
}

Result<Value> VirtualMachine::pop() {
    if (stack_.empty()) {
        state_ = VmState::Faulted;
        return Result<Value>::failure(ErrorCode::VmFault, "VM stack underflow");
    }
    Value top = std::move(stack_.back());
    stack_.pop_back();
    return Result<Value>::success(std::move(top));
}

Value VirtualMachine::execute(const format::BytecodeProgram& program, ClipHandle target) {
    Interpreter interp(shared_);
    return interp.execute(program, target);
}

}
