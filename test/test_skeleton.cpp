#include "fakejs/fakejs.h"

#include <iostream>
#include <stdexcept>
#include <utility>

namespace {
int failures = 0;
void check(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
  }
}
}  // namespace

int main() {
  check(fakejs::version() == "0.1.0", "version");
  const auto list = fakejs::backends();
  check(list.size() == 4, "four backends");
  for (const auto& info : list) {
    check(fakejs::parse_backend(info.name) == info.type, "parse backend");
    bool threw = false;
    try {
      fakejs::EngineOptions options;
      options.backend = info.type;
      fakejs::Engine engine(options);
      check(engine.backend() == info.type, "selected backend");
      check(engine.eval("1").status == fakejs::Status::NotImplemented, "eval stub");
    } catch (const std::invalid_argument&) {
      threw = true;
    }
    check(threw == !info.enabled, "disabled backend rejected");
  }
  check(!fakejs::parse_backend("invalid"), "invalid backend");
  fakejs::Engine original;
  fakejs::Engine moved(std::move(original));
  check(moved.backend() == fakejs::BackendType::Interp, "move and default");
  check(moved.collect_garbage() == fakejs::Status::NotImplemented, "gc stub");
  check(moved.run_microtasks().status == fakejs::Status::NotImplemented, "jobs stub");
  bool zero_rejected = false;
  try {
    fakejs::EngineOptions options;
    options.heap_limit_bytes = 0;
    fakejs::Engine engine(options);
  } catch (const std::invalid_argument&) {
    zero_rejected = true;
  }
  check(zero_rejected, "zero heap limit");
  return failures == 0 ? 0 : 1;
}
