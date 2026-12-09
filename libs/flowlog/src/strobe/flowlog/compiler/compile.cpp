#include "strobe/flowlog/compiler/compile.hpp"
#include "strobe/flowlog/compiler/codegen.hpp"
#include "strobe/flowlog/compiler/dependency_analysis.hpp"
#include "strobe/flowlog/compiler/fusion.hpp"
#include "strobe/flowlog/compiler/lifecycle.hpp"
#include "strobe/flowlog/compiler/mve.hpp"
#include "strobe/flowlog/compiler/parse.hpp"
#include "strobe/flowlog/compiler/segment.hpp"

namespace strobe::flowlog::compiler {

jit::Dylib compile(DSL dsl, std::uint32_t pipeline_depth) {
  ast::Arena arena;
  const ast::Node *root = parse(dsl, arena);
  const DIR dir = analyze_dependencies(segment(*root, dsl.locations));
  const TIR tir = fusion(lifecycle(dir));
  const SIR sir = mve(tir, pipeline_depth);
  return codegen(sir, plan_memory(sir)).compile();
}

} // namespace strobe::flowlog::compiler
