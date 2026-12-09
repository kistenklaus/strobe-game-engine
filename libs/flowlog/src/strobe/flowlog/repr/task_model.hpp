#pragma once

#include "strobe/core/graph/graph.hpp"
#include "strobe/flowlog/repr/op_model.hpp"

namespace strobe::flowlog::repr::compiler {

struct Task {
  // Node IDs are in topological order within the corresponding phase graph.
  Vector<NodeId> ops;
};

struct TaskModel {
  OpModel op_model;
  Task init;
  // Same-submit edges go forward in NodeId order.
  Graph<Task, CarriedLocations> submit;
  Task shutdown;
};

TaskModel build_task_model(OpModel op_model);
void coalesce_tasks(TaskModel &model);

} // namespace strobe::flowlog::compile er
