#include "strobe/flowlog/compiler/host_device_link_analysis.hpp"
#include "strobe/core/containers/hash_map.hpp"
#include <algorithm>
#include <stdexcept>
#include <variant>

namespace strobe::flowlog::compiler {
namespace {

using Intrinsic = ast::Intrinsic;
using Kind = ast::IntrinsicKind;
using HostOperations = HashMap<const ast::Instruction *, CDIR::HostOperation>;

void index_host_operations(span<const LIR::Operation> operations, NodeId task,
                           HostOperations &index) {
  for (const auto &op : operations) {
    if (const auto *inst = std::get_if<const ast::Instruction *>(&op.value)) {
      index.try_emplace(*inst, CDIR::HostOperation{task, &op});
    } else if (const auto *branch = std::get_if<LIR::Branch>(&op.value)) {
      index_host_operations(branch->then_ops, task, index);
      index_host_operations(branch->else_ops, task, index);
    } else if (const auto *loop = std::get_if<LIR::Loop>(&op.value)) {
      index_host_operations(loop->body, task, index);
    }
  }
}

CDIR::HostOperation
resolve_host_operation(const DDIR::RecordedIntrinsic &record,
                       const ast::Location *serial,
                       const HostOperations &index) {
  const auto *inst =
      record.next ? std::get_if<const ast::Instruction *>(&record.next->value)
                  : nullptr;
  if (!inst || !(*inst)->fn() ||
      std::ranges::none_of(
          (*inst)->arguments(), [&](const ast::Reference &arg) {
            return arg.kind() == ast::ReferenceKind::Location &&
                   arg.location() == serial &&
                   (arg.access() & ast::Access::Write) != 0u;
          })) {
    throw std::runtime_error("Flowlog queue submit or fence wait must precede "
                             "its captured host call");
  }
  const auto operation = index.find(*inst);
  if (operation == index.end()) {
    throw std::runtime_error("Flowlog queue submit or fence wait host call "
                             "must execute during submit");
  }
  return (*operation).second;
}

} // namespace

CDIR analyze_host_device_links(const TIR &tir, const DDIR &ddir) {
  ZoneScopedN("flowlog::analyze_host_device_links");
  CDIR cdir;
  if (ddir.intrinsics.empty()) {
    return cdir;
  }

  HostOperations index;
  for (std::uint32_t i = 0; i < tir.submit.nodeCount(); ++i) {
    const NodeId task{i};
    index_host_operations(tir.submit.get(task).operations, task, index);
  }

  cdir.submits.reserve(ddir.submissions.size());
  for (const auto &submission : ddir.submissions) {
    const auto &begin = ddir.order.get(submission.begin);
    const auto &record =
        ddir.intrinsics[std::get<DDIR::IntrinsicId>(begin.origin)];
    cdir.submits.push_back(
        resolve_host_operation(record, submission.info.serial, index));
  }

  for (DDIR::IntrinsicId id = 0; id < ddir.intrinsics.size(); ++id) {
    const auto &record = ddir.intrinsics[id];
    switch (record.intrinsic->kind()) {
    case Kind::FenceWait:
      cdir.fence_waits.push_back(
          {resolve_host_operation(
               record, record.intrinsic->get<Intrinsic::FenceWait>().serial,
               index),
           id});
      break;
    case Kind::BindBuffer:
    case Kind::BindBufferDescriptor:
    case Kind::BindTimepoint:
      cdir.bindings.push_back(id);
      break;
    default:
      break;
    }
  }
  return cdir;
}

} // namespace strobe::flowlog::compiler
