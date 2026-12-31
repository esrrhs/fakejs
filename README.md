# FakeJS

[<img src="https://img.shields.io/github/license/esrrhs/fakejs">](LICENSE)

FakeJS 是一个用 **C++20** 编写的可嵌入标准 **ECMAScript** 引擎。它借鉴 [Fakelua](https://github.com/esrrhs/fakelua) 的多后端 JIT 架构：同一份 JavaScript 可以交给字节码解释器执行，也可以生成 C 代码，由 TCC、GCC 或进程内 LLVM JIT 编译执行。与 Fakelua 面向帧重置的 Arena 内存管理不同，FakeJS 使用原生追踪式垃圾回收，支持闭包环、Promise 和弱引用。最终目标是用标准 JavaScript 实现 FakeJS 自己的编译前端和大部分内建库，完成自举。

> **当前状态：初始工程骨架（0.1.0）。** 仓库可以构建，CLI 可以显示版本和后端信息。JavaScript 编译、执行、GC 和自举尚未实现，以下功能描述均为设计目标。执行脚本会返回“尚未实现”和非零退出码。

## 核心目标

- **标准兼容：** 以 ECMA-262 为准，分阶段运行官方 Test262 测试集。
- **多后端执行：** `INTERP`、`TCC`、`GCC`、`LLVM` 共享前端、运行时语义和 GC。
- **精确垃圾回收：** 分代、增量三色标记清除，配合写屏障和显式影子栈。
- **可嵌入：** 提供 C++ 库和命令行工具 `fjs`，语言核心与浏览器 DOM、Node.js 宿主 API 分离。
- **最终自举：** 用标准 JS 编写编译器，通过多代逐字节一致的固定点验证。

## 文档

- [设计理念与总体架构](docs/DESIGN.md)
- [分阶段实现方案与里程碑](docs/ROADMAP.md)
- [自举编译器规划](selfhost/README.md)

## 架构

```mermaid
flowchart TD
    A[JavaScript 源码] --> B[Lexer / Parser]
    B --> C[AST 与作用域分析]
    C --> D[寄存器字节码]
    D --> E[INTERP]
    D --> F[CFG / SSA 与优化]
    F --> G[C 代码生成]
    G --> H[TCC]
    G --> I[GCC：共享库与磁盘缓存]
    G --> J[LLVM：进程内 Clang / ORC]
    E --> K[共享运行时：Shape、内联缓存、异常、微任务]
    H --> K
    I --> K
    J --> K
    K --> L[精确追踪 GC]
```

| 后端 | CLI 名称 | 规划中的执行方式 |
|---|---|---|
| `INTERP` | `interp` | 直接执行寄存器字节码，作为默认后端和语义基准 |
| `TCC` | `tcc` | 进程内 TinyCC 编译生成的 C，编译延迟低 |
| `GCC` | `gcc` | 系统 GCC 高优化编译为共享库，支持磁盘缓存 |
| `LLVM` | `llvm` | 进程内 LLVM/Clang JIT，兼顾编译速度与优化 |

每个 Engine 实例在创建时选定后端，生命周期内保持不变。

## 快速开始

需要支持 C++20 的编译器和 CMake 3.16 或更高版本。当前骨架没有第三方依赖。

```bash
cmake -B build
cmake --build build
ctest --test-dir build --output-on-failure
./build/bin/fjs --help
./build/bin/fjs --list-backends
```

Windows 多配置生成器的可执行文件位于 `build/bin/Debug/` 或对应配置目录。

| CMake 选项 | 默认值 | 说明 |
|---|---|---|
| `FAKEJS_ENABLE_TCC` | ON | 启用 TCC 后端的构建选项；当前仅记录规划状态 |
| `FAKEJS_ENABLE_GCC` | ON | 启用 GCC 后端的构建选项；当前仅记录规划状态 |
| `FAKEJS_ENABLE_LLVM` | OFF | 启用可选 LLVM 后端的构建选项；当前不引入 LLVM 依赖 |
| `FAKEJS_BUILD_TESTS` | ON | 构建测试 |
| `FAKEJS_BUILD_SHARED` | OFF | 构建共享库 |
| `FAKEJS_ENABLE_SANITIZERS` | OFF | 启用 ASan 和 UBSan |

`--list-backends` 中，`planned` 表示构建选项已开启但后端尚未实现，`disabled` 表示该构建关闭了此后端。

C++ 嵌入接口位于 `include/fakejs/fakejs.h`：

```cpp
#include "fakejs/fakejs.h"

fakejs::EngineOptions options;
options.backend = fakejs::BackendType::Interp;
fakejs::Engine engine(options);
auto result = engine.eval("1 + 2");  // 当前返回 Status::NotImplemented
```

## 目录结构

```text
fakejs/
  CMakeLists.txt          顶层构建配置
  cmake/                  CMake 安装包模板
  include/fakejs/         公开 C++ API
  src/
    main.cpp              fjs 命令行入口
    runtime/fakejs.cpp    引擎 API 骨架
  test/                   单元测试与 CLI 测试
  docs/                   设计与实现路线
  selfhost/               自举编译器规划与未来实现
```

后续将增加 `src/compile/`、`src/interp/`、`src/jit/`、`src/gc/`、`src/native/`，以及 `fuzz/` 和 `benchmark/`。

## 里程碑

| 阶段 | 内容 |
|---|---|
| Phase 0 | 工程骨架、规范基线与 Test262 运行器 |
| Phase 1 | 核心语法、解释器与基础 GC |
| Phase 2 | 闭包、迭代器、类与分代 GC |
| Phase 3 | Promise、异步、ES modules 与标准库 |
| Phase 4 | 内联缓存、TCC/GCC/LLVM JIT 与增量 GC |
| Phase 5 | 完整兼容与编译器自举 |
| Phase 6 | 内建库自举、性能优化与嵌入 |

## 许可证

[MIT License](LICENSE)，Copyright (c) 2026 esrrhs。
