

template <typename Fn>
[[gnu::used]]
static auto trunk() {
  Fn{}();
}

// type erased!
struct AnyJitFn {};

template <typename Fn> AnyJitFn jit(Fn fn) {
  auto x = trunk<Fn>;
}

[[gnu::used]]
static int bar() {
  return 42;
};

int main() {

  AnyJitFn fn = jit([]() { bar(); });

  // what i want to do:
  // 1. Somehow get the LLVM-IR of function bar!
  // 2. Compile into a module which contains the function bar!
  // 3. Call function bar defined in the module.
}
