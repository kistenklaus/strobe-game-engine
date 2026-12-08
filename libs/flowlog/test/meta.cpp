#include "strobe/flowlog/meta/model.hpp"

#include <gtest/gtest.h>

namespace {

namespace meta = strobe::flowlog::meta;

struct Node : meta::Entity {};

TEST(FlowlogMeta, DerivesTypedRelation) {
  meta::Model model;
  auto next = model.def<Node, Node>();
  auto reachable = model.def<Node, Node>();
  model.given([&](meta::Any<Node> a, meta::Any<Node> b, meta::Any<Node> c) {
    reachable(a, b) |= next(a, b);
    reachable(a, c) |= reachable(a, b) && next(b, c);
  });

  auto *first = model.let<Node>();
  auto *second = model.let<Node>();
  auto *third = model.let<Node>();
  next(first, second) |= true;
  next(second, third) |= true;

  EXPECT_TRUE(*reachable(first, third));
  EXPECT_FALSE(*reachable(third, first));
}

} // namespace
