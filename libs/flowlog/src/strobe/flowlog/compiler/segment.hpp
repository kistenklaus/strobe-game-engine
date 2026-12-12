#pragma once

#include "strobe/flowlog/compiler/ast/node.hpp"
#include "strobe/flowlog/compiler/oir.hpp"
#include <utility>
#include <vector>

namespace strobe::flowlog::compiler {
namespace detail {

class Segmentation {
public:
  OIR build(const ast::Node &root, span<const LocationDecl> locations) {
    m_oir.locations = locations;
    append_segments(*root.block());
    return std::move(m_oir);
  }

private:
  void append_segments(const ast::Block &block) {
    bool start_segment = true;
    for (const auto *node : block.nodes()) {
      if (node->kind() == ast::NodeKind::Block) {
        append_segments(*node->block());
        start_segment = true;
        continue;
      }
      if (start_segment) {
        m_oir.segments.emplace_back();
        start_segment = false;
      }
      m_oir.segments.back().operations.push_back(lower_operation(*node));
    }
  }

  static void append_body(const ast::Block &block,
                          std::vector<OIR::Operation> &operations) {
    for (const auto *node : block.nodes()) {
      if (node->kind() == ast::NodeKind::Block) {
        append_body(*node->block(), operations);
      } else {
        operations.push_back(lower_operation(*node));
      }
    }
  }

  static OIR::Operation lower_operation(const ast::Node &node) {
    switch (node.kind()) {
    case ast::NodeKind::Instruction:
      return {node.instruction()};
    case ast::NodeKind::Intrinsic:
      return {node.intrinsic()};
    case ast::NodeKind::Branch: {
      const auto &branch = *node.branch();
      OIR::Branch result{branch.condition(), {}, {}};
      append_body(*branch.then_block(), result.then_ops);
      if (const auto *else_block = branch.else_block()) {
        append_body(*else_block, result.else_ops);
      }
      return {std::move(result)};
    }
    case ast::NodeKind::Loop: {
      const auto &loop = *node.loop();
      OIR::Loop result{loop.condition(), {}};
      append_body(*loop.body(), result.body);
      return {std::move(result)};
    }
    case ast::NodeKind::Block:
      break;
    }
    std::unreachable();
  }

  OIR m_oir;
};

} // namespace detail

[[nodiscard]] inline OIR segment(const ast::Node &root,
                                 span<const LocationDecl> locations) {
  ZoneScopedN("flowlog::segment");
  return detail::Segmentation{}.build(root, locations);
}

} // namespace strobe::flowlog::compiler
