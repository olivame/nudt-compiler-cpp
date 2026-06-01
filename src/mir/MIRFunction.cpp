#include "mir/MIR.h"

#include <stdexcept>
#include <utility>

#include "utils/Log.h"

namespace mir {

MachineFunction::MachineFunction(std::string name)
    : name_(std::move(name)) {}

MachineBasicBlock& MachineFunction::CreateBlock(const std::string& name) {
  blocks_.push_back(std::make_unique<MachineBasicBlock>(name));
  return *blocks_.back();
}

int MachineFunction::CreateVReg(RegClass reg_class) {
  int id = static_cast<int>(vregs_.size());
  vregs_.push_back(VRegInfo{id, reg_class});
  return id;
}

const VRegInfo& MachineFunction::GetVRegInfo(int id) const {
  if (id < 0 || id >= static_cast<int>(vregs_.size())) {
    throw std::runtime_error(FormatError("mir", "非法虚拟寄存器编号"));
  }
  return vregs_[id];
}

int MachineFunction::CreateFrameIndex(int size) {
  int index = static_cast<int>(frame_slots_.size());
  frame_slots_.push_back(FrameSlot{index, size, 0});
  return index;
}

FrameSlot& MachineFunction::GetFrameSlot(int index) {
  if (index < 0 || index >= static_cast<int>(frame_slots_.size())) {
    throw std::runtime_error(FormatError("mir", "非法 FrameIndex"));
  }
  return frame_slots_[index];
}

const FrameSlot& MachineFunction::GetFrameSlot(int index) const {
  if (index < 0 || index >= static_cast<int>(frame_slots_.size())) {
    throw std::runtime_error(FormatError("mir", "非法 FrameIndex"));
  }
  return frame_slots_[index];
}

}  // namespace mir
