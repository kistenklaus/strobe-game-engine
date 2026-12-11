#include "strobe/flowlog/compiler/compile.hpp"
#include "strobe/flowlog/compiler/codegen.hpp"
#include "strobe/flowlog/compiler/dependency_analysis.hpp"
#include "strobe/flowlog/compiler/fusion.hpp"
#include "strobe/flowlog/compiler/lifecycle.hpp"
#include "strobe/flowlog/compiler/memory_plan.hpp"
#include "strobe/flowlog/compiler/mve.hpp"
#include "strobe/flowlog/compiler/parse.hpp"
#include "strobe/flowlog/compiler/segment.hpp"

namespace strobe::flowlog::compiler {

jit::Dylib compile(DSL dsl, std::uint32_t pipeline_depth) {
  ast::Arena arena;
  const ast::Node *root = parse(dsl, arena);
  const OIR oir = segment(*root, dsl.locations);
  const DIR dir = analyze_dependencies(oir);
  const LIR lir = lifecycle(dir);
  const TIR tir = fusion(lir);
  const SIR sir = mve(tir, pipeline_depth);
  const MemoryPlan mplan = plan_memory(sir);
  return codegen(sir, mplan).compile();
}

} // namespace strobe::flowlog::compiler
