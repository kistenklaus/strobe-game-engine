#pragma once

#include <concepts>
namespace strobe::flow::meta {

class Clause {
public:
  void implies(meta::Clause clause);

  friend meta::Clause operator&&(const meta::Clause &lhs,
                                 const meta::Clause &rhs);
};

} // namespace strobe::flow::meta
