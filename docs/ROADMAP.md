# FakeJS 分阶段实现方案与里程碑

本路线图把 [设计文档](DESIGN.md) 拆成 Phase 0 到 Phase 6。所有比例都是后续验收目标，不代表当前完成度。Test262 统计使用 Phase 0 锁定的提交；某个阶段的通过率以该阶段预先列出的测试清单为分母，并同时报告全量累计通过率。

## 总览

| 阶段 | 目标 | 主要交付 |
|---|---|---|
| Phase 0 | 工程骨架、规范基线与测试基础设施 | 可构建项目、CI、Test262 运行器 |
| Phase 1 | 核心语法、解释器与基础 GC | 可运行的 JS 核心子集 |
| Phase 2 | 完整核心语义、分代 GC | 闭包、迭代器、集合、生成器等 |
| Phase 3 | 异步、模块与标准库 | Promise、ES modules、正则、TypedArray |
| Phase 4 | 内联缓存与多后端 JIT | TCC、GCC、LLVM 和增量 GC |
| Phase 5 | 完整兼容与编译器自举 | 全量 Test262、自举定点验证 |
| Phase 6 | 内建库自举与性能优化 | JS 内建库、发布形态、浏览器嵌入准备 |

## Phase 0：工程骨架与基线

**目标：** 建立无需第三方依赖即可构建的 C++20 工程，确定规范和测试口径。

**核心模块：** CMake 构建、公开头文件、`fjs` CLI、诊断与源码位置、Test262 获取脚本及运行器。

**实施内容：**

1. 提交当前骨架和设计文档（本次初始仓库已完成可构建骨架）。
2. 添加 Linux、macOS、Windows 基础 CI。
3. 锁定 ECMA-262 版本和 Test262 提交，编写支持 strict、negative、module、async 的运行器。
4. 为后续各阶段生成固定测试清单。测试清单在对应语言特性实现前确定，避免按已通过结果筛选。

**验收标准：**

- Debug、Release、ASan/UBSan 构建成功，CTest 全部通过。
- Test262 运行器能读取官方 harness 并对参考引擎运行一组样例；FakeJS 尚未实现的测试如实记为失败或未实现。
- Fuzz：建立 `fuzz_compile` 的空入口和种子语料，确保后续前端接入；此阶段不要求差分运行。
- Benchmark：确定同机 A/B 报告格式。
- Selfhost：确认自举编译器只使用标准 JS，并列出它自身依赖的语言特性清单。

**预计目录：**

```text
fakejs/
  CMakeLists.txt
  include/fakejs/fakejs.h
  src/main.cpp
  src/runtime/fakejs.cpp
  test/
  tools/test262/
  docs/
  selfhost/
```

## Phase 1：核心语法、解释器与基础 GC

**目标：** 运行不依赖复杂内建库的核心脚本，并让每次分配都处于精确 GC 管理之下。

**核心模块：**

- `src/compile/`：Lexer、Parser、AST、作用域分析、寄存器字节码生成和验证器。
- `src/runtime/`：JSValue、字符串、对象、原型、属性描述符、抽象类型转换。
- `src/gc/`：非移动停止世界标记清除、影子栈、HandleScope。
- `src/interp/`：寄存器字节码解释器。
- `src/native/`：Object、Function、Array、String、Number、Boolean、Error 的基础方法。

**语言范围：** 字面量、运算符、if、while、for、switch、函数、var/let/const、基础闭包、try/catch/finally/throw、严格模式、ASI。正则字面量和模板字符串的词法框架在此阶段建立；完整正则执行可以延后。

**验收标准：**

- Test262：Phase 1 清单通过率 ≥ 95%，其中已完成的抽象操作和基础语法子项达到 100%；剩余失败逐项记录。
- GC：开启每安全点 GC stress，运行全部 Phase 1 测试；环、闭包和异常路径无泄漏或悬空引用。ASan/UBSan 无错误。
- Fuzz：`fuzz_compile` 连续 30 分钟无崩溃；`fuzz_differential` 对已支持语法与 QuickJS 或 Node 对照无已知语义差异。
- Benchmark：记录解释器算术循环、属性访问、函数调用和分配的初始基线。
- Selfhost：开始用标准 JS 编写 `selfhost/src/lexer.mjs`，由参考引擎运行并与 C++ lexer 对照 token；此时尚不要求 FakeJS 执行整个 lexer。

**预计目录：**

```text
src/
  compile/
  interp/
  runtime/
  gc/
  native/
test/
  unit/
  js/
fuzz/
  fuzz_compile.cpp
  fuzz_differential.cpp
```

## Phase 2：闭包、迭代与分代 GC

**目标：** 补齐同步语言核心，完成分代 GC 和弱引用基础。

**核心模块：**

- 环境记录、TDZ、每轮循环绑定、直接/间接 eval、with、arguments。
- Class、继承、super、private fields。
- Symbol、BigInt、迭代器、解构、剩余与展开参数。
- Generator；Proxy 和 Reflect。
- Map、Set、WeakMap、WeakSet、WeakRef、FinalizationRegistry。
- 分代 GC、老到新生代记忆集、ephemeron 标记。

**验收标准：**

- Test262：Phase 1 清单 100%；Phase 2 清单 ≥ 95%。已纳入回归清单的测试零回退。
- GC：跨代写入、晋升、ephemeron 链、WeakRef 当前 Job 保留、FinalizationRegistry 延迟回调测试全部通过。
- Fuzz：两个 fuzz 目标各连续 1 小时；新增生成器覆盖闭包、class 和迭代器。
- Benchmark：报告 GC 时间、堆峰值、晋升率；与 Phase 1 相比，长期分配测试的稳定内存不随循环次数线性增长。
- Selfhost：完成 JS 版 parser 和 scope analysis；尽可能在 FakeJS INTERP 上执行 JS lexer，解析一个小型脚本。

**预计目录：**

```text
src/
  compile/
  interp/
  runtime/
    object.cpp
    shape.cpp
    environment.cpp
    iterator.cpp
  gc/
    heap.cpp
    roots.cpp
    weak.cpp
  native/
selfhost/src/
  lexer.mjs
  parser.mjs
  semantic.mjs
```

## Phase 3：异步、模块与标准库

**目标：** 完成异步执行模型和主要内建对象，使引擎能够运行实际的模块化脚本。

**核心模块：**

- Job 队列、Promise、async/await、async generator、Promise rejection 钩子。
- ES modules：解析、链接、循环依赖、live binding、动态 import、顶层 await。
- RegExp：按锁定规范支持 Unicode、命名捕获等特性。
- TypedArray、ArrayBuffer、DataView、SharedArrayBuffer 基础。
- JSON、Math、Date，以及 String、Array、Object 的其余标准方法。

**验收标准：**

- Test262：前两阶段回归清单 100%；Phase 3 清单 ≥ 95%。微任务顺序专项测试 100%。
- GC：挂起的 async 函数、生成器和未完成 Promise 在 GC stress 下保持正确；完成后可回收。
- Fuzz：差分测试覆盖 Promise 调度顺序、JSON 和正则；所有已发现的差异加入回归语料。
- Benchmark：加入 Promise、模块加载、JSON、正则和 TypedArray 基准，启用同机 A/B 10% 回退门禁（复测确认）。
- Selfhost：完成 JS 版字节码生成器；FakeJS INTERP 能加载并执行 JS 自举编译器为简单脚本生成的字节码。

**预计目录：**

```text
src/
  runtime/
    jobs.cpp
    promise.cpp
    module.cpp
    coroutine.cpp
  regexp/
  native/
    typed_array.cpp
    json.cpp
    date.cpp
selfhost/src/
  bc_gen.mjs
  driver.mjs
  main.mjs
```

## Phase 4：内联缓存、多后端 JIT 与增量 GC

**目标：** 在保持语义一致的前提下提供四种执行后端，并降低 GC 停顿。

**核心模块：**

- Shape 转移、字典模式、元素存储分类、共享 FeedbackVector。
- 统一 Backend 接口和 C ABI；按 INTERP 结果实现 TCC，再实现 GCC 和 LLVM。
- CFG/SSA、类型特化、GCC 磁盘缓存。
- 增量三色标记、插入写屏障、增量清除。
- 统一状态码异常传播和源码栈追踪。

**实施顺序：** 先让 TCC 消费最直接的 C 代码，验证影子栈和异常；GCC 复用同一 C 生成器；LLVM 先通过进程内 Clang 编译同一 C，再考虑直接 LLVM IR。

**验收标准：**

- Test262：每个已启用 JIT 后端运行全部已通过的回归测试，结果必须与 INTERP 100% 一致。
- GC：四个后端均通过 GC stress；增量标记期间修改对象图、弱引用和 IC 的测试通过。
- Fuzz：差分测试同时运行四个后端和参考引擎；缓存损坏、缓存失效测试通过。
- Benchmark：报告冷启动、编译时间、缓存命中和稳定执行。选取的数值循环与属性访问基准中，GCC 和 LLVM 稳定执行快于 INTERP；TCC 编译时间低于 GCC。
- 后端边界：一个 Isolate 内固定后端；禁用后端或编译失败时明确报错。
- Selfhost：完成 JS 版 C 代码生成器，自举编译器生成的 C 可由 TCC、GCC、LLVM 执行。

**预计目录：**

```text
src/
  compile/
    cfg.cpp
    ssa.cpp
    c_gen.cpp
  jit/
    backend.h
    tcc_jit.cpp
    gcc_jit.cpp
    gcc_cache.cpp
    llvm_jit.cpp
  runtime/
    inline_cache.cpp
  gc/
    incremental.cpp
benchmark/
```

## Phase 5：完整兼容与编译器自举

**目标：** 达到锁定版本的标准 ECMAScript 兼容，并完成编译前端自举。

**核心模块：**

- 补齐剩余语言特性、Annex B 和边界语义。
- 自举编译器覆盖完整语法和语义。
- `selfhost/clean_room_check.sh`、独立 Selfhost CI、自举发行包。

**验收标准：**

- Test262：锁定版本的 ECMA-262 测试 100% 通过。若测试本身依赖未提供的宿主能力，只能使用事先公开记录的宿主排除项；语言实现缺失不算有效排除。所有后端结果一致。
- Fuzz：长时间运行（每个目标至少 8 小时）无崩溃，无未解释的差分失败。
- Benchmark：完成四后端与 QuickJS、V8 的对照报告；自举编译器的编译耗时和内存建立基线。
- Selfhost：
  - JS 编译器与 C++ 种子对完整语料的接受/拒绝结果一致，生成的规范化字节码和 C 逐字节一致。
  - P1 → P2 → P3 定点验证逐字节一致。
  - 洁净室中不依赖 Node、不回退 C++ 前端，由自举编译器驱动完整回归测试。
  - INTERP、TCC、GCC、LLVM 均能执行自举产物。

**预计目录：**

```text
selfhost/
  README.md
  src/
    lexer.mjs
    parser.mjs
    semantic.mjs
    bc_gen.mjs
    codegen.mjs
    driver.mjs
    main.mjs
  package.sh
  clean_room_check.sh
  e2e_check.sh
.github/workflows/
  build.yml
  fuzz.yml
  benchmark.yml
  selfhost.yml
```

## Phase 6：内建库自举、优化与嵌入

**目标：** 将高层内建库迁移到标准 JS，优化峰值性能，并准备作为浏览器或其他宿主的嵌入引擎。

**核心模块：**

- `selfhost/builtins/`：Array、String、Promise、Map/Set 等高层方法。
- 可选 auto 分层模式：INTERP 与单一 JIT 后端之间的 OSR 和反优化。
- Intl（ECMA-402），可作为可选模块接入 Unicode/ICU 数据。
- 可选堆压缩；只有在所有后端都验证了可更新根之后才启用。
- WASM 解释器构建、调试接口和宿主嵌入 API 稳定化。

**验收标准：**

- Test262：ECMA-262 保持 100%；启用 Intl 时单独达到锁定版本的 Intl 测试 100%。
- Fuzz：覆盖 auto 模式、反优化、自举内建库和压缩 GC（若启用）。
- Benchmark：自举内建库相对迁移前的同机性能回退不超过 10%，否则继续优化或保留对应 C++ 快路径并记录原因。
- Selfhost：内建库的预编译产物纳入定点验证；洁净室发行包可独立完成自举。
- 嵌入：提供一个最小宿主示例，演示注册原生函数、Persistent 句柄、模块加载和微任务调度。

**预计目录：**

```text
fakejs/
  include/fakejs/
  src/
  selfhost/
    src/
    builtins/
  test/
  fuzz/
  benchmark/
  tools/
  web/
  examples/
  docs/
```

## 每个阶段的共同完成条件

- 文档与实际支持范围同步，README 明确列出已实现和未实现能力。
- 所有新增测试进入 CI；修复的 bug 带回归测试。
- 不以放宽测试、增加跳过或降低性能红线的方式通过门禁。
- 公开 API 发生不兼容变化时记录变更。
