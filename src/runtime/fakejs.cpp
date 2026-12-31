#include "fakejs/fakejs.h"

#include <stdexcept>

#ifndef FAKEJS_ENABLE_TCC
#define FAKEJS_ENABLE_TCC 0
#endif
#ifndef FAKEJS_ENABLE_GCC
#define FAKEJS_ENABLE_GCC 0
#endif
#ifndef FAKEJS_ENABLE_LLVM
#define FAKEJS_ENABLE_LLVM 0
#endif

namespace fakejs {

std::string_view version() noexcept { return "0.1.0"; }

std::string_view backend_name(BackendType backend) noexcept {
  switch (backend) {
    case BackendType::Interp: return "interp";
    case BackendType::Tcc: return "tcc";
    case BackendType::Gcc: return "gcc";
    case BackendType::Llvm: return "llvm";
  }
  return "unknown";
}

std::optional<BackendType> parse_backend(std::string_view name) noexcept {
  if (name == "interp") return BackendType::Interp;
  if (name == "tcc") return BackendType::Tcc;
  if (name == "gcc") return BackendType::Gcc;
  if (name == "llvm") return BackendType::Llvm;
  return std::nullopt;
}

std::vector<BackendInfo> backends() {
  return {
      {BackendType::Interp, "interp", "register bytecode interpreter", true, false},
      {BackendType::Tcc, "tcc", "in-process TCC C JIT", FAKEJS_ENABLE_TCC != 0, false},
      {BackendType::Gcc, "gcc", "optimized GCC shared-library C JIT", FAKEJS_ENABLE_GCC != 0, false},
      {BackendType::Llvm, "llvm", "in-process LLVM/Clang JIT", FAKEJS_ENABLE_LLVM != 0, false},
  };
}

struct Engine::Impl {
  explicit Impl(EngineOptions value) : options(value) {}
  EngineOptions options;
};

Engine::Engine(EngineOptions options) : impl_(std::make_unique<Impl>(options)) {
  for (const auto& info : backends()) {
    if (info.type == options.backend) {
      if (!info.enabled) {
        throw std::invalid_argument("backend is disabled in this build: " +
                                    std::string(info.name));
      }
      if (options.heap_limit_bytes == 0) {
        throw std::invalid_argument("heap limit must be greater than zero");
      }
      return;
    }
  }
  throw std::invalid_argument("unknown backend");
}

Engine::~Engine() = default;
Engine::Engine(Engine&&) noexcept = default;
Engine& Engine::operator=(Engine&&) noexcept = default;

BackendType Engine::backend() const noexcept {
  return impl_->options.backend;
}

ScriptResult Engine::eval(std::string_view, std::string_view filename) {
  ScriptResult result;
  result.error = std::string(filename) +
                 ": JavaScript execution is not implemented yet (backend: " +
                 std::string(backend_name(backend())) + ")";
  return result;
}

Status Engine::collect_garbage() { return Status::NotImplemented; }

ScriptResult Engine::run_microtasks() {
  ScriptResult result;
  result.error = "microtask execution is not implemented yet";
  return result;
}

}  // namespace fakejs
