#include "strobe/jit/function.hpp"
#include "strobe/jit/module.hpp"
#include <chrono>
#include <fmt/printf.h>
#include <print>
#include <strobe/jit/jit.hpp>

#include <cassert>

int main() {
  using namespace strobe;
  jit::FnCapture inc1 = strobe::jit::capture([](void *argument) noexcept {
    auto *value = static_cast<int *>(argument);
    ++*value;
    fmt::println("iam an increment");
  });

  int value = 0;
  static constexpr size_t COUNT = 100;
  {
    auto start = std::chrono::high_resolution_clock::now();
    for (uint32_t i = 0; i < COUNT; ++i) {
      inc1(&value);
    }
    auto end = std::chrono::high_resolution_clock::now();
    std::println(
        "fnp took {}ms",
        std::chrono::duration_cast<std::chrono::duration<float, std::milli>>(
            end - start)
            .count());
  }

  jit::Module m;

  size_t allocation_size = 1024;
  size_t allocation_align = alignof(void *);
  jit::Pointer storage = m.storage(allocation_size, allocation_align);

  size_t value_offset = 0;

  m.def("task_0", [&](jit::BodyBuilder &body, jit::Pointer arg) {
    body.store<int>(storage, 0);
    for (uint32_t i = 0; i < COUNT; ++i) {
      {
        // auto arg = body.alloca(sizeof(void *), alignof(void *));
        // body.store(arg, storage + value_offset);
        body.call(inc1, storage);
      }
    }
    body.copy<int>(arg, storage);
  });


  jit::Dylib dylib = m.compile();
  assert(!dylib.bytes().empty());

  dylib.write("test.so");

  jit::LoadedDylib loaded = dylib.open();

  auto fnp = loaded.get("task_0");

  int out;
  {
    auto start = std::chrono::high_resolution_clock::now();
    fnp(&out);
    auto end = std::chrono::high_resolution_clock::now();
    std::println(
        "jit took {}ms",
        std::chrono::duration_cast<std::chrono::duration<float, std::milli>>(
            end - start)
            .count());
  }

  std::println("out = {}", out);
  std::println("value = {}", value);
}
