#pragma once

#include "cmd_barrier_model.hpp"
#include "cmd_model.hpp"
#include "op_model.hpp"
#include <strobe/flowlog/meta/model.hpp>

struct Swapchain : strobe::flowlog::meta::Entity {
  explicit Swapchain(std::string_view name) noexcept : name(name) {}
  std::string name;
};

struct SwapchainSignal : strobe::flowlog::meta::Entity {
  explicit SwapchainSignal(std::string_view name) noexcept : name(name) {}
  std::string name;
};

class SwapchainModel {

public:
  explicit SwapchainModel(strobe::flowlog::meta::Model *model, OpModel &op,
                          CmdModel &cmd)
      : acquire(model->def<Operation, Swapchain, SwapchainSignal>()) {}

  strobe::flowlog::meta::Relation<Operation, Swapchain, SwapchainSignal>
      acquire;
};
