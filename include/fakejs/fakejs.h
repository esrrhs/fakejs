#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(_WIN32) && defined(FAKEJS_BUILD_SHARED_EXPORTS)
#define FAKEJS_API __declspec(dllexport)
#elif defined(_WIN32) && defined(FAKEJS_USE_SHARED)
#define FAKEJS_API __declspec(dllimport)
#elif defined(__GNUC__)
#define FAKEJS_API __attribute__((visibility("default")))
#else
#define FAKEJS_API
#endif

namespace fakejs {

enum class BackendType { Interp, Tcc, Gcc, Llvm };

struct FAKEJS_API BackendInfo {
  BackendType type;
  std::string_view name;
  std::string_view description;
  bool enabled;      // Enabled in this build.
  bool implemented;  // Can execute JavaScript in this version.
};

struct EngineOptions {
  BackendType backend = BackendType::Interp;
  std::size_t heap_limit_bytes = 256u * 1024u * 1024u;
  bool gc_stress = false;
};

enum class Status { Ok, NotImplemented, InvalidArgument, UnsupportedBackend };

struct FAKEJS_API ScriptResult {
  Status status = Status::NotImplemented;
  std::string output;  // Plain-text diagnostic representation of the result.
  std::string error;
  bool ok() const noexcept { return status == Status::Ok; }
};

FAKEJS_API std::string_view version() noexcept;
FAKEJS_API std::string_view backend_name(BackendType backend) noexcept;
FAKEJS_API std::optional<BackendType> parse_backend(std::string_view name) noexcept;
FAKEJS_API std::vector<BackendInfo> backends();

// One engine is confined to the thread that created it.
class FAKEJS_API Engine {
 public:
  explicit Engine(EngineOptions options = {});
  ~Engine();
  Engine(Engine&&) noexcept;
  Engine& operator=(Engine&&) noexcept;
  Engine(const Engine&) = delete;
  Engine& operator=(const Engine&) = delete;

  BackendType backend() const noexcept;
  // Evaluate a whole script. The backend is fixed for the lifetime of the engine.
  ScriptResult eval(std::string_view source, std::string_view filename = "<input>");
  // Request a full garbage collection. Returns NotImplemented in this skeleton.
  Status collect_garbage();
  // Drain pending Promise jobs.
  ScriptResult run_microtasks();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace fakejs
