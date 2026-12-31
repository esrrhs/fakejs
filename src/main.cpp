#include "fakejs/fakejs.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

void print_help(std::ostream& out) {
  out << "FakeJS " << fakejs::version() << " - C++20 ECMAScript engine (project skeleton)\n\n"
      << "Usage:\n"
      << "  fjs --help\n"
      << "  fjs --version\n"
      << "  fjs --list-backends\n"
      << "  fjs [--backend interp|tcc|gcc|llvm] -e <source>\n"
      << "  fjs [--backend interp|tcc|gcc|llvm] <file>\n\n"
      << "The default backend is interp. JavaScript execution is not implemented yet.\n";
}

void print_backends() {
  for (const auto& info : fakejs::backends()) {
    const char* state = !info.enabled ? "disabled"
                        : info.implemented ? "available"
                                           : "planned";
    std::cout << info.name << "\t" << state << "\t" << info.description << '\n';
  }
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 1) {
    std::cout << "FakeJS " << fakejs::version() << '\n';
    print_backends();
    return 0;
  }

  fakejs::EngineOptions options;
  int i = 1;
  std::string_view arg = argv[i];
  if (arg == "--help" || arg == "-h") {
    if (argc != 2) {
      print_help(std::cerr);
      return 2;
    }
    print_help(std::cout);
    return 0;
  }
  if (arg == "--version") {
    if (argc != 2) return 2;
    std::cout << "FakeJS " << fakejs::version() << '\n';
    return 0;
  }
  if (arg == "--list-backends") {
    if (argc != 2) return 2;
    print_backends();
    return 0;
  }

  if (arg == "--backend") {
    if (argc < 3) {
      std::cerr << "fjs: --backend requires a value\n";
      return 2;
    }
    const auto selected = fakejs::parse_backend(argv[2]);
    if (!selected) {
      std::cerr << "fjs: unknown backend: " << argv[2] << '\n';
      return 2;
    }
    options.backend = *selected;
    i += 2;
  }

  if (i >= argc) {
    std::cerr << "fjs: missing script\n";
    return 2;
  }

  const std::string_view input = argv[i];
  const bool expression = input == "-e";
  if ((expression && argc != i + 2) || (!expression && argc != i + 1) ||
      (!expression && !input.empty() && input.front() == '-')) {
    print_help(std::cerr);
    return 2;
  }

  try {
    fakejs::Engine engine(options);
    const auto result = expression ? engine.eval(argv[i + 1], "<command>")
                                   : engine.eval({}, input);
    if (!result.ok()) {
      std::cerr << "fjs: " << result.error << '\n';
      return result.status == fakejs::Status::NotImplemented ? 3 : 1;
    }
    if (!result.output.empty()) std::cout << result.output << '\n';
    return 0;
  } catch (const std::exception& e) {
    std::cerr << "fjs: " << e.what() << '\n';
    return 2;
  }
}
