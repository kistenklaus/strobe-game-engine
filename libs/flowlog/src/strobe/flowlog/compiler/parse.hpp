#pragma once

#include "strobe/flowlog/compiler/ast/pools.hpp"
#include "strobe/flowlog/compiler/dsl.hpp"
#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>

namespace strobe::flowlog::compiler {
namespace detail {

class Parser {
public:
  Parser(span<const Token> tokens, ast::Arena &arena) noexcept
      : m_tokens(tokens), m_arena(arena) {}

  ast::Node *parse_root() {
    auto *body = parse_body();
    if (!at_end()) {
      const char *name = at(TokenKind::End) ? "End" : "Otherwise";
      throw std::invalid_argument(std::string("Unexpected Flowlog ") + name +
                                  " at token " + std::to_string(m_next));
    }
    return m_arena.make_node(body);
  }

private:
  bool at_end() const noexcept { return m_next == m_tokens.size(); }

  bool at(TokenKind kind) const noexcept {
    return !at_end() && m_tokens[m_next].kind() == kind;
  }

  ast::Block *parse_body() {
    Vector<ast::Node *> nodes;
    while (!at_end() && !at(TokenKind::End) && !at(TokenKind::Otherwise)) {
      nodes.push_back(parse_statement());
    }
    return m_arena.make_block(std::move(nodes));
  }

  ast::Node *parse_statement() {
    const std::size_t opener = m_next;
    const Token &token = m_tokens[m_next++];
    switch (token.kind()) {
    case TokenKind::Instruction:
      return m_arena.make_node(token.instruction());
    case TokenKind::Intrinsic:
      return m_arena.make_node(token.intrinsic());
    case TokenKind::Begin: {
      auto *body = parse_body();
      consume_end(opener);
      return m_arena.make_node(body);
    }
    case TokenKind::When: {
      auto *then_block = parse_body();
      ast::Block *else_block = nullptr;
      if (at(TokenKind::Otherwise)) {
        ++m_next;
        else_block = parse_body();
      }
      consume_end(opener);
      return m_arena.make_node(
          m_arena.make_branch(token.condition(), then_block, else_block));
    }
    case TokenKind::Loop: {
      auto *body = parse_body();
      consume_end(opener);
      return m_arena.make_node(m_arena.make_loop(token.condition(), body));
    }
    case TokenKind::Fork:
      return m_arena.make_node(m_arena.make_block(Vector<ast::Node *>{}));
    case TokenKind::End:
    case TokenKind::Otherwise:
      break;
    }
    throw std::invalid_argument("Unexpected Flowlog token at index " +
                                std::to_string(opener));
  }

  void consume_end(std::size_t opener) {
    if (!at(TokenKind::End)) {
      throw std::invalid_argument(
          "Expected Flowlog End at token " + std::to_string(m_next) +
          " for opener at token " + std::to_string(opener));
    }
    ++m_next;
  }

  span<const Token> m_tokens;
  ast::Arena &m_arena;
  std::size_t m_next = 0;
};

} // namespace detail

// The arena owns the nodes. Instructions, intrinsics, and locations borrow the
// DSL.
[[nodiscard]] inline ast::Node *parse(const DSL &dsl, ast::Arena &arena) {
  ZoneScopedN("flowlog::parse");
  return detail::Parser(dsl.tokens, arena).parse_root();
}

} // namespace strobe::flowlog::compiler
