#include "strobe/flowlog/repr/task_model.hpp"
#include "strobe/core/containers/span.hpp"
#include "strobe/core/graph/algorithms/topological_sort.hpp"
#include "strobe/core/graph/graph_builder.hpp"
#include "strobe/flowlog/repr/intr/block.hpp"
#include <algorithm>
#include <tuple>
#include <utility>

namespace strobe::flowlog::repr::compiler {

namespace {

struct TaskDependency {
  NodeId source;
  NodeId target;
  span<intr::MemoryLocation *const> carried;
};

void add_dependency(Vector<TaskDependency> &edges, NodeId source,
                    NodeId target,
                    span<intr::MemoryLocation *const> carried = {}) {
  if (source != target || !carried.empty()) {
    edges.emplace_back(source, target, carried);
  }
}

Task build_phase_task(const Graph<OpNode> &ops) {
  Task task;
  task.ops.reserve(ops.nodeCount());
  for (uint32_t i = 0; i < ops.nodeCount(); ++i) {
    task.ops.emplace_back(i);
  }
  return task;
}

Graph<Task, CarriedLocations> build_submit_graph(Vector<Task> tasks,
                                                Vector<TaskDependency> edges) {
  const auto edge_key = [](const TaskDependency &edge) {
    return std::tuple{edge.source, edge.target, !edge.carried.empty()};
  };
  std::ranges::sort(edges, {}, edge_key);

  GraphBuilder<> same_submit;
  for (size_t i = 0; i < tasks.size(); ++i) {
    same_submit.addNode();
  }
  for (size_t i = 0; i < edges.size(); ++i) {
    const auto &edge = edges[i];
    if (edge.carried.empty() &&
        (i == 0 || edge_key(edge) != edge_key(edges[i - 1]))) {
      same_submit.addEdge(edge.source, edge.target);
    }
  }

  GraphBuilder<Task, CarriedLocations> builder;
  Vector<NodeId> remapped(tasks.size());
  for (NodeId task : graph::topological_sort(same_submit.finish())) {
    auto &entry = tasks[*task];
    // The operation graph numbers its nodes in topological order.
    std::ranges::sort(entry.ops);
    remapped[*task] = builder.addNode(std::move(entry));
  }
  for (size_t i = 0; i < edges.size();) {
    const auto &first = edges[i];
    const auto key = edge_key(first);
    CarriedLocations carried;
    do {
      carried.append(edges[i].carried);
      ++i;
    } while (i < edges.size() && edge_key(edges[i]) == key);

    std::ranges::sort(carried, {}, &intr::MemoryLocation::index);
    const auto duplicates = std::ranges::unique(carried);
    carried.resize(carried.size() - duplicates.size());
    builder.addEdge(remapped[*first.source], remapped[*first.target],
                    std::move(carried));
  }
  return builder.finish();
}

Graph<> reduce_task_dependencies(const Graph<Task, CarriedLocations> &graph) {
  GraphBuilder<> reduced;
  for (uint32_t i = 0; i < graph.nodeCount(); ++i) {
    reduced.addNode();
  }

  Vector<NodeId> successors;
  Vector<NodeId> covered_from(graph.nodeCount());
  Vector<NodeId> pending;
  for (uint32_t i = 0; i < graph.nodeCount(); ++i) {
    NodeId source{i};
    successors.clear();
    for (EdgeId edge : graph.outgoing(source)) {
      if (graph.get(edge).empty()) {
        successors.push_back(graph.dst(edge));
      }
    }
    // Task IDs are already in same-submit topological order.
    std::ranges::sort(successors);
    for (NodeId target : successors) {
      if (covered_from[*target] == source) {
        continue;
      }
      reduced.addEdge(source, target);
      if (target == successors.back()) {
        break;
      }
      pending.push_back(target);
      while (!pending.empty()) {
        NodeId node = pending.back();
        pending.pop_back();
        for (EdgeId edge : graph.outgoing(node)) {
          NodeId next = graph.dst(edge);
          if (graph.get(edge).empty() && covered_from[*next] != source &&
              next <= successors.back()) {
            covered_from[*next] = source;
            pending.push_back(next);
          }
        }
      }
    }
  }
  return reduced.finish();
}

} // namespace

TaskModel build_task_model(OpModel op_model) {
  const auto &ops = op_model.submit;
  size_t block_count = 0;
  for (uint32_t i = 0; i < ops.nodeCount(); ++i) {
    block_count = std::max(block_count, ops.get(NodeId{i}).block->index + 1);
  }

  Vector<Task> tasks;
  Vector<NodeId> block_ids(block_count);
  Vector<NodeId> task_of_op(ops.nodeCount());
  for (uint32_t i = 0; i < ops.nodeCount(); ++i) {
    const auto &op = ops.get(NodeId{i});
    NodeId &task = block_ids[op.block->index];
    if (!task) {
      task = NodeId{tasks.size()};
      tasks.emplace_back();
    }
    tasks[*task].ops.emplace_back(i);
    task_of_op[i] = task;
  }

  Vector<TaskDependency> edges;
  for (uint32_t i = 0; i < ops.edgeCount(); ++i) {
    EdgeId edge{i};
    add_dependency(edges, task_of_op[*ops.src(edge)],
                   task_of_op[*ops.dst(edge)], ops.get(edge));
  }
  auto init = build_phase_task(op_model.init);
  auto shutdown = build_phase_task(op_model.shutdown);
  return {
      .op_model = std::move(op_model),
      .init = std::move(init),
      .submit = build_submit_graph(std::move(tasks), std::move(edges)),
      .shutdown = std::move(shutdown),
  };
}

void coalesce_tasks(TaskModel &model) {
  const auto &submit = model.submit;
  const auto &ops = model.op_model.submit;
  const auto dependencies = reduce_task_dependencies(submit);
  Vector<Task> tasks;
  Vector<NodeId> merged_task(submit.nodeCount());
  for (uint32_t i = 0; i < submit.nodeCount(); ++i) {
    NodeId source{i};
    NodeId &merged = merged_task[i];
    if (!merged) {
      merged = NodeId{tasks.size()};
      tasks.emplace_back();
    }
    for (NodeId op : submit.get(source).ops) {
      tasks[*merged].ops.push_back(op);
    }

    NodeId successor;
    bool multiple_successors = false;
    for (EdgeId edge : dependencies.outgoing(source)) {
      NodeId target = dependencies.dst(edge);
      // A weak terminal task can follow its sole predecessor.
      if (dependencies.indeg(target) == 1 && dependencies.outdeg(target) == 0 &&
          std::ranges::all_of(submit.get(target).ops, [&](NodeId op) {
            return ops.get(op).block->weak;
          })) {
        merged_task[*target] = merged;
      } else {
        multiple_successors |= static_cast<bool>(successor);
        successor = target;
      }
    }
    if (!multiple_successors && successor &&
        dependencies.indeg(successor) == 1) {
      merged_task[*successor] = merged;
    }
  }

  Vector<TaskDependency> edges;
  for (uint32_t i = 0; i < submit.edgeCount(); ++i) {
    EdgeId edge{i};
    const auto &carried = submit.get(edge);
    if (!carried.empty()) {
      add_dependency(edges, merged_task[*submit.src(edge)],
                     merged_task[*submit.dst(edge)], carried);
    }
  }
  for (uint32_t i = 0; i < dependencies.edgeCount(); ++i) {
    EdgeId edge{i};
    add_dependency(edges, merged_task[*dependencies.src(edge)],
                   merged_task[*dependencies.dst(edge)]);
  }
  model.submit = build_submit_graph(std::move(tasks), std::move(edges));
}

} // namespace strobe::flowlog::repr::compiler
