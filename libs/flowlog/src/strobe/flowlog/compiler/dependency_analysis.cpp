#include "strobe/flowlog/compiler/dependency_analysis.hpp"
#include "strobe/core/containers/hash_map.hpp"
#include "strobe/core/containers/vector.hpp"
#include "strobe/core/graph/graph_builder.hpp"
#include <cstddef>
#include <cstdint>
#include <utility>
#include <variant>
#include <vector>

namespace strobe::flowlog::compiler {
namespace {

using Access = ast::Access;
using Kind = DIR::DependencyKind;
using Storage = frontend::Storage;
using Builder = GraphBuilder<DIR::Operation, DIR::Dependency>;

struct Flow {
  bool reads = false;
  bool serializes = false;
  bool reads_input = false;
  bool defines = false;
  bool passes_input = true;
};

struct Effect {
  Flow first;
  Flow repeat;
  bool accesses = false; // A repeating access other than a discard.
  bool discards_at_start = false;
  bool discards_at_end = false;
};

using Effects = HashMap<std::uint32_t, Effect>;

Flow from_access(Access access) {
  const bool reads = (access & Access::Read) != 0u;
  const bool writes = (access & (Access::Constructs | Access::Write)) != 0u;
  const bool ends = (access & (Access::Destructs | Access::Discards)) != 0u;
  return {reads, writes || ends, reads, writes && !ends, !writes && !ends};
}

Flow sequence(Flow a, Flow b) {
  return {a.reads || b.reads, a.serializes || b.serializes,
          a.reads_input || (a.passes_input && b.reads_input),
          b.defines || (b.passes_input && a.defines),
          a.passes_input && b.passes_input};
}

Flow alternative(Flow a, Flow b) {
  return {a.reads || b.reads, a.serializes || b.serializes,
          a.reads_input || b.reads_input, a.defines || b.defines,
          a.passes_input || b.passes_input};
}

Effect sequence(Effect a, Effect b) {
  return {sequence(a.first, b.first), sequence(a.repeat, b.repeat),
          a.accesses || b.accesses,
          a.discards_at_start || (!a.accesses && b.discards_at_start),
          b.discards_at_end || (!b.accesses && a.discards_at_end)};
}

void append(Effects &before, const Effects &after) {
  for (const auto &[index, effect] : after) {
    auto &previous = before[index];
    previous = sequence(previous, effect);
  }
}

Effects lower_and_summarize(OIR::Operation &op, DSL &dsl);

Effects lower_and_summarize_body(std::vector<OIR::Operation> &body, DSL &dsl) {
  Effects result;
  for (auto &op : body) {
    append(result, lower_and_summarize(op, dsl));
  }
  return result;
}

Effects summarize_instruction(const ast::Instruction &operation) {
  HashMap<std::uint32_t, Access> accesses;
  bool constructs_static = false;
  for (const auto &arg : operation.arguments()) {
    if (arg.kind() == ast::ReferenceKind::Location) {
      const auto &loc = *arg.location();
      accesses[loc.index()] |= arg.access();
      constructs_static |= (arg.access() & Access::Constructs) != 0u &&
                           loc.storage() == Storage::Static;
    }
  }

  Effects result;
  for (const auto &[index, access] : accesses) {
    const auto first = from_access(access);
    // Explicit static constructors supply the initial value and run once per
    // resource. A later submit can see the value left by a repeating writer.
    const bool discards =
        !constructs_static && (access & Access::Discards) != 0u;
    result.insert(index,
                  Effect{first, constructs_static ? Flow{} : first,
                         !constructs_static && !discards, discards, discards});
  }
  return result;
}

Effect alternative(Effect a, Effect b) {
  return {alternative(a.first, b.first), alternative(a.repeat, b.repeat),
          a.accesses || b.accesses, a.discards_at_start && b.discards_at_start,
          a.discards_at_end && b.discards_at_end};
}

Effects lower_and_summarize(OIR::Operation &op, DSL &dsl) {
  if (const auto *instruction =
          std::get_if<const ast::Instruction *>(&op.value)) {
    return summarize_instruction(**instruction);
  }
  if (const auto *intrinsic = std::get_if<const ast::Intrinsic *>(&op.value)) {
    auto *result = (*intrinsic)->host_result();
    if (!result) {
      return Effects{};
    }
    if (!result->constructor()) {
      const auto phase = (*intrinsic)->kind() == ast::IntrinsicKind::LifetimeOf
                             ? ast::DeferredPhase::InitEligible
                             : ast::DeferredPhase::AtRecordingSite;
      result->constructor(dsl.make_instruction(*result, phase));
    }
    const auto *definition = result->constructor();
    op.value = definition;
    return summarize_instruction(*definition);
  }

  Effects body;
  const ast::Location *condition;
  if (auto *branch = std::get_if<OIR::Branch>(&op.value)) {
    condition = branch->condition;
    body = lower_and_summarize_body(branch->then_ops, dsl);
    const auto otherwise = lower_and_summarize_body(branch->else_ops, dsl);
    for (auto [index, effect] : body) {
      const auto it = otherwise.find(index);
      effect =
          alternative(effect, it == otherwise.end() ? Effect{} : (*it).second);
    }
    for (const auto &[index, effect] : otherwise) {
      body.try_emplace(index, alternative(Effect{}, effect));
    }
  } else {
    auto &loop = std::get<OIR::Loop>(op.value);
    condition = loop.condition;
    body = lower_and_summarize_body(loop.body, dsl);
    // The test can fail on the first iteration, preserving the incoming value.
    for (auto [index, effect] : body) {
      effect = alternative(Effect{}, effect);
    }
  }

  Effects result;
  const auto read = from_access(Access::Read);
  result.insert(condition->index(), Effect{read, read, true});
  append(result, body);
  return result;
}

struct Use {
  NodeId node;
  Effect effect;
};

struct Frontier {
  NodeId writer;
  Vector<NodeId> readers;
};

// Every earlier access is ordered through the last writer or its later readers.
template <typename AddEdge>
void add_hazards(const Frontier &frontier, Flow flow, const AddEdge &add) {
  if (flow.serializes && !frontier.readers.empty()) {
    for (const auto reader : frontier.readers) {
      add(reader);
    }
  } else if ((flow.reads || flow.serializes) && frontier.writer) {
    add(frontier.writer);
  }
}

void update_frontier(Frontier &frontier, NodeId node, Flow flow) {
  if (flow.serializes) {
    frontier.writer = node;
    frontier.readers.clear();
  } else if (flow.reads) {
    frontier.readers.push_back(node);
  }
}

void update_definitions(Vector<NodeId> &definitions, NodeId node, Flow flow) {
  if (!flow.passes_input) {
    definitions.clear();
  }
  if (flow.defines) {
    definitions.push_back(node);
  }
}

void add_same_submit_edges(Builder &graph, const ast::Location &loc,
                           span<const Use> uses) {
  Frontier frontier;
  Vector<NodeId> definitions;
  for (const auto &use : uses) {
    const auto flow = use.effect.first;
    add_hazards(frontier, flow, [&](NodeId source) {
      graph.addEdge(source, use.node, DIR::Dependency{&loc, Kind::Ordering});
    });
    if (flow.reads_input) {
      for (const auto definition : definitions) {
        graph.addEdge(definition, use.node, DIR::Dependency{&loc, Kind::Value});
      }
    }
    update_frontier(frontier, use.node, flow);
    update_definitions(definitions, use.node, flow);
  }
}

void add_inter_submit_edges(Vector<DIR::InterSubmitDependency> &edges,
                            const ast::Location &loc, span<const Use> uses) {
  if (loc.storage() == Storage::Auto) {
    return;
  }
  Frontier previous;
  Vector<NodeId> definitions;
  for (const auto &use : uses) {
    update_frontier(previous, use.node, use.effect.repeat);
    update_definitions(definitions, use.node, use.effect.repeat);
  }

  for (const auto &use : uses) {
    const auto flow = use.effect.repeat;
    add_hazards(previous, flow, [&](NodeId source) {
      edges.push_back(
          DIR::InterSubmitDependency{source, use.node, {&loc, Kind::Ordering}});
    });
    if (flow.serializes) {
      break;
    }
  }

  for (const auto &use : uses) {
    const auto flow = use.effect.repeat;
    if (flow.reads_input) {
      for (const auto definition : definitions) {
        edges.push_back(DIR::InterSubmitDependency{
            definition, use.node, {&loc, Kind::Value}});
      }
    }
    if (!flow.passes_input) {
      break;
    }
  }
}

} // namespace

DIR analyze_dependencies(OIR oir, DSL &dsl) {
  ZoneScopedN("flowlog::analyze_dependencies");
  Builder graph;
  Vector<Vector<Use>> accesses(oir.locations.size(), Vector<Use>{});
  for (std::uint32_t segment = 0; segment < oir.segments.size(); ++segment) {
    auto &ops = oir.segments[segment].operations;
    for (std::uint32_t index = 0; index < ops.size(); ++index) {
      const auto node = graph.addNode(DIR::Operation{segment, index});
      for (const auto &[location, effect] : lower_and_summarize(ops[index], dsl)) {
        accesses[location].push_back(Use{node, effect});
      }
    }
  }

  Vector<DIR::InterSubmitDependency> inter_submit;
  Vector<bool> discarded_at_boundary(accesses.size(), false);
  for (std::size_t index = 0; index < accesses.size(); ++index) {
    const auto &loc = *oir.locations[index].location;
    add_same_submit_edges(graph, loc, accesses[index]);
    Effect frame;
    for (const auto &use : accesses[index]) {
      frame = sequence(frame, use.effect);
    }
    const bool discarded = loc.storage() == Storage::Static &&
                           (frame.discards_at_start || frame.discards_at_end);
    discarded_at_boundary[index] = discarded;
    if (!discarded) {
      add_inter_submit_edges(inter_submit, loc, accesses[index]);
    }
  }
  return {std::move(oir), graph.finish(), std::move(inter_submit),
          std::move(discarded_at_boundary)};
}

} // namespace strobe::flowlog::compiler
