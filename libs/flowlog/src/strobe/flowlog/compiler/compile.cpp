#include "strobe/flowlog/compiler/compile.hpp"
#include "strobe/flowlog/compiler/barrier_placement.hpp"
#include "strobe/flowlog/compiler/codegen.hpp"
#include "strobe/flowlog/compiler/dependency_analysis.hpp"
#include "strobe/flowlog/compiler/device_dependency_analysis.hpp"
#include "strobe/flowlog/compiler/device_memory_plan.hpp"
#include "strobe/flowlog/compiler/fusion.hpp"
#include "strobe/flowlog/compiler/host_device_link_analysis.hpp"
#include "strobe/flowlog/compiler/lifecycle.hpp"
#include "strobe/flowlog/compiler/memory_plan.hpp"
#include "strobe/flowlog/compiler/mve.hpp"
#include "strobe/flowlog/compiler/parse.hpp"
#include "strobe/flowlog/compiler/segment.hpp"
#include "strobe/flowlog/flowlog.hpp"

namespace strobe::flowlog::compiler {

jit::Dylib compile(DSL dsl, const Options& options) {
  ast::Arena arena;
  const ast::Node *root = parse(dsl, arena);
  const OIR oir = segment(*root, dsl.locations);
  const DDIR ddir = analyze_device_dependencies(oir);
  const DIR dir = analyze_dependencies(oir, dsl);
  const LIR lir = lifecycle(dir);
  const TIR tir = fusion(lir);
  const CDIR cdir = analyze_host_device_links(tir, ddir);
  SIR sir = mve(tir, ddir, cdir, options.host_pipeline_depth,
                options.device_pipeline_depth);
  barrier_placement(sir, ddir);
  plan_device_memory(sir, ddir);
  const MemoryPlan mplan = plan_memory(sir);
  return codegen(sir, mplan).compile();
}

} // namespace strobe::flowlog::compiler
