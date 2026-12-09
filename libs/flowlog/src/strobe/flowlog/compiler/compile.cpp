#include "strobe/flowlog/compiler/compile.hpp"
#include "strobe/flowlog/compiler/dependency_analysis.hpp"
#include "strobe/flowlog/compiler/fusion.hpp"
#include "strobe/flowlog/compiler/lifecycle.hpp"
#include "strobe/flowlog/compiler/mve.hpp"
#include "strobe/flowlog/compiler/parse.hpp"
#include "strobe/flowlog/compiler/segment.hpp"
#include <stdexcept>

namespace strobe::flowlog::compiler {

jit::Dylib compile(DSL dsl) {
  ast::Arena arena;
  const ast::Node *root = parse(dsl, arena);
  const DIR dir = analyze_dependencies(segment(*root, dsl.locations));
  const TIR tir = fusion(lifecycle(dir));
  [[maybe_unused]] SIR sir = mve(tir);

  throw std::logic_error("Flowlog DSL compilation is not implemented");
}

} // namespace strobe::flowlog::compiler
