
#include "strobe/core/graph/graph.hpp"
#include "strobe/core/graph/graph_builder.hpp"

int main() {

  strobe::GraphBuilder<int, int> graphBuilder;

  auto a = graphBuilder.addNode(1);
  auto b = graphBuilder.addNode(2);

  auto ab = graphBuilder.addEdge(a,b);

  auto graph = graphBuilder.finish();

  graph.get(a);
  graph.get(b);

  graph.get(ab);
}
