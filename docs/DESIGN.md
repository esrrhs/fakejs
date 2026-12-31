# FakeJS 设计理念与总体架构

本文按新的目标重写：FakeJS 以后运行在 fakeos 的浏览器里，引擎用 fakecc 实现。当前仓库仍是骨架，编译器、GC、浏览器嵌入和自举都还没有实现。阶段安排见 [ROADMAP.md](ROADMAP.md)。

## 1. 目标与已核实的约束

### 1.1 目标

FakeJS 是标准 ECMAScript 引擎。它要能被 fakeos 中的浏览器嵌入，因此实现语言选择 fakecc，而不是依赖标准 C++ 标准库的宿主工程。

垂直关系是：

```text
fakeos 浏览器
  -> FakeJS（fakecc 方言实现）
       -> INTERP
       -> FAKECC 后端（生成 fakecc 能编译的 C）
       -> 可选宿主后端 TCC / GCC / LLVM
  -> 追踪式 GC
  -> 标准 JS 自举编译器
```

### 1.2 fakecc 实际支持什么

依据 fakecc master `1b83654d` 的 README，以及用 2026-12-31 构建的 fakecc 做的编译试验：

支持：

- 完整 C99，包括结构体、联合、枚举、函数指针、指定初始化。
- Go 风格 package。每个源文件必须以 `package` 声明开头。没有 `#include` 和 `#define`。
- `.cpp` / `.cc` / `.cxx` / `.C` 上的简化 class：
  - `class` 按聚合结构体布局，对象默认零初始化；
  - `public:` / `private:`；
  - 内联方法变成普通函数，并隐式传入 `this`；
  - 只含 `public: virtual ... = 0;` 的 class 可以作为结构化 interface。
- 命令行包括 `-c`、`-shared`、`-O0`、`-O1`。宿主上可以生成 ELF 可执行文件、可重定位目标文件和共享库。
- 默认链接自带 runtime，不依赖系统 libc。可用 `FAKECC_RT` 指定 runtime 目录。

不支持，已用当前 fakecc 验证会被拒绝：

- 继承、模板、构造函数、析构函数、运算符重载；
- 引用、命名空间、异常、`new`；
- `bool`、`nullptr`、`auto`、函数重载；
- 预处理器指令，因此不能包含标准 C++ 头文件和 STL。

另外，方法体内直接写字段名 `n` 会报未声明变量，写成 `this->n` 可以通过。官方 `class_methods.cpp` 和 `class_interface.cpp` 已用该 fakecc 编译并得到预期退出码 80 和 42。

PATH 里 `/home/box/.local/bin/fakecc` 是 2026-12-18 的旧版本，编译 `.cpp` 时直接报 `C++ is not supported (fakecc is a C compiler)`。构建 FakeJS 必须使用已经支持 class 方言的 fakecc。

### 1.3 fakeos 实际状态

依据 fakeos master `394a7612`（2026-12-31）：

- fakeos 是用 fakecc 构建的 x86-64 教学操作系统。
- 已有用户态、VFS、`brk` 堆、匿名 `mmap`、`munmap`、`mprotect`，以及 `clock_gettime`。
- 用户态 libc 是 `package user`，提供 syscall 包装、内存和字符串例程，以及基于 `brk` 的 `malloc`/`free`。
- 系统内可以运行 `/bin/fakecc` 编译并执行 C 程序。
- 内核启用了 NX。匿名映射如果同时要求可写和可执行，会被严格 W^X 拒绝。
- 显示目前是 UART 和 VGA 80x25 文本控制台。`docs/daily-cli.md` 写明 GUI、浏览器、桌面和网络健壮性都还没有被现有冒烟测试证明。
- 仓库中没有浏览器实现，也没有检索到用户态 `dlopen`。

因此 FakeJS 的 fakeos 浏览器目标是后续集成目标，不是已经存在的运行环境。JIT 代码页应按“先可写、写入后再改成可执行”设计，并且不能假设 fakeos 已经能动态加载共享库。

## 2. 与 Fakelua 的关系

| 方面 | Fakelua | FakeJS |
|---|---|---|
| 实现语言 | C++ | fakecc 的 C99 + 简化 class |
| 语言目标 | Lua 子集 | 标准 ECMAScript |
| 内存 | Arena，按帧重置 | 精确追踪 GC |
| 主要运行环境 | 宿主、浏览器 WASM | 宿主开发，最终进入 fakeos 浏览器 |
| 原生代码后端 | TCC / GCC / LLVM | 以 fakecc 为一等后端，TCC / GCC / LLVM 仅作宿主可选后端 |
| 自举 | Lua 编写的编译器 | 标准 JS 编写的编译器，产物还要能被 fakecc 编译 |

保留的共同点：多后端共享语义、解释器作为基准、编译缓存、禁止不受控的跨后端混调、自举固定点验证。

JS 语义仍按 ECMA-262 实现：动态类型和隐式转换、原型链和属性描述符、`var` / `let` / `const` 与 TDZ、闭包环境、Promise 微任务。这些不因为实现语言变成 fakecc 而改变。

## 3. 代码组织与宿主构建

fakecc 源码放在 `src/` 和 `test/`，以 `package fakejs;` 开头。

宿主 g++/clang++ 不能解析 `package`。`tools/fcc_host_prep.py` 删除 `package` 和 `import` 行，并在文件前加入宿主所需声明。CMake 编译转换后的文件，并加上 `-fno-exceptions -fno-rtti`。

`tools/build_fakecc.sh` 直接把原始 `.cpp` 交给 fakecc。

平台差异放在 `src/pal.cpp`：

- `fjs_pal_alloc` / `fjs_pal_free`
- `fjs_pal_log`
- `fjs_pal_monotonic_ns`
- `fjs_pal_alloc_exec` / `fjs_pal_protect_exec`

当前宿主实现通过声明使用 `malloc`、`free` 和 `printf`。时钟和可执行内存仍是占位。fakeos 版本以后改为调用 guest 的分配器和系统调用，不假设 glibc 或 `mmap` 的宿主细节。

## 4. 多后端

所有后端消费同一份寄存器字节码。

```text
JS 源码
  -> Lexer / Parser
  -> AST 与作用域分析
  -> 寄存器字节码
       -> INTERP
       -> 生成 fakecc 方言 C -> FAKECC
       -> 生成宿主 C -> TCC / GCC / LLVM
```

前端仍需处理 ASI、正则字面量与除法的消歧、模板字符串和严格模式。

### 4.1 INTERP

寄存器字节码解释器。它是宿主和 fakeos 上的默认后端，也是语义基准。没有编译器、没有可执行内存时，浏览器仍然可以运行页面脚本。

### 4.2 FAKECC

FAKECC 是 fakeos 内的一等原生后端。

1. 从字节码生成 fakecc 方言的 C：带 `package`，不用头文件和宏，不用标准 C++ 特性。
2. 调用 fakecc 编译。宿主上可以生成目标文件或共享库；fakeos 内已有 `/bin/fakecc`，可以生成可执行文件。
3. 加载并执行生成代码。

加载是尚未解决的部分。fakecc 能在宿主上输出 `.so`，但 fakeos 没有已确认的动态加载器。可选路径：

- 先做 AOT：把生成代码编译成独立程序或由浏览器预先链接的模块；
- 以后如果 fakeos 提供加载接口，再做进程内加载；
- 若自行映射代码，先申请可写页，写入机器码，再 `mprotect` 成可执行，避免同时可写可执行。

在加载路径确定之前，FAKECC 后端可以先完成代码生成，并用 fakecc 编译后的独立产物做正确性验证。

### 4.3 宿主可选后端

TCC、GCC、LLVM 只用于宿主开发、差分测试和峰值性能对照。它们生成的 C 可以面向宿主编译器，但仍通过同一运行时 ABI 调用 FakeJS。fakeos 浏览器不依赖这三个后端。

### 4.4 值表示与对象优化

`JSValue` 使用 64 位 NaN-boxing。对象使用 Shape 记录属性布局，属性访问使用内联缓存。Shape 和 IC 由所有后端共享，缓存在运行时反馈向量中，不把某个堆地址写进可缓存的机器码。

### 4.5 后端边界

一个 Engine 对应一个标签页隔离区，创建时选定后端，之后不切换。默认 INTERP。选定的后端不可用时返回错误，不静默换后端。

闭包保存代码对象和环境，不保存裸函数指针。不同标签页不共享堆对象。

异常不用 C++ 异常穿越生成代码。运行时返回状态码，待处理异常保存在隔离区的根槽中。fakecc 没有 C++ 异常，这个约定同时适合 fakecc 生成的代码。

## 5. GC

JavaScript 需要追踪式 GC，因为闭包、对象和 Promise 会形成环，而且 WeakMap、WeakSet、WeakRef 的语义依赖可达性。

目标收集器是分代、增量、三色标记清除，初期不移动对象。

- 先实现精确的停止世界标记清除；
- 再加入新生代和老年代，以及老年代到新生代的记忆集；
- 再加入增量标记和插入写屏障；
- 压缩整理只在所有后端都能更新根之后考虑。

### 5.1 根

不扫描原生栈，也不依赖 LLVM StackMap 或 C++ 析构展开。所有后端维护显式影子栈：

- 每个 JS 调用帧登记一段连续的 `JSValue` 槽；
- 分配结果立即写入已经登记的槽；
- 返回、抛出和中断时按后进先出注销帧；
- 宿主通过句柄保存跨调用引用。

这套规则只依赖普通内存读写，因此 fakecc 编译的引擎和 fakecc 编译的生成代码都可以遵守。

安全点放在可能分配的操作、可能调用用户代码的位置、循环回边和任务边界。写屏障统一经过运行时写入函数。

### 5.2 弱引用

WeakMap 按 ephemeron 处理：表可达且键可达时，值才可达，并迭代到不动点。WeakRef 的目标至少保留到当前 Job 结束。FinalizationRegistry 的清理回调不在 GC 过程中运行。

### 5.3 分配器

GC 堆建立在 PAL 之上。宿主可以用 `malloc` 或匿名映射。fakeos 可以用 `brk` 堆或匿名 `mmap`。堆上限、外部内存和可执行代码内存分开统计。

## 6. fakeos 浏览器嵌入

公开嵌入接口是 C ABI，见 `include/fakejs/fakejs.h`。浏览器不需要理解 fakecc 的 class。

计划中的接口分组：

- 创建和销毁 Engine。一个标签页一个 Engine。
- `fjs_eval` 执行脚本。
- `fjs_run_microtasks` 清空 Promise 微任务。
- `fjs_step_event_loop` 由浏览器推进一个宿主任务。
- `fjs_interrupt` 设置中断标志，脚本在下一个安全点停止，避免失控页面卡住浏览器。
- 宿主对象回调：浏览器注册 `window`、`document`、DOM 节点和 `console` 的属性与方法。回调使用 C 函数指针，不使用 C++ 虚函数以外的复杂机制。fakecc 的纯虚 interface 可以作为引擎内部的可选抽象，但不作为跨语言 ABI。

当前骨架已经提供创建、销毁、`eval`、GC、微任务、事件循环步进和中断的占位函数。宿主对象注册还没有加入。

## 7. 标准兼容与质量门禁

- 以锁定版本的 ECMA-262 为准，分阶段运行 Test262。
- 统计通过、失败、跳过和超时，已通过项不得回退。
- `fuzz_compile` 检查任意输入不会使前端崩溃。
- `fuzz_differential` 比较 INTERP、FAKECC 和参考引擎。宿主上再加入 TCC、GCC、LLVM。
- 性能比较在同一台机器上做修改前后对照。稳定后，复测确认的中位数回退超过 10% 时阻止合入。
- 宿主构建使用 ASan 和 UBSan。fakecc 构建至少运行同一套单元测试。

## 8. 自举

自举分成实现引擎的工具链，和用 JS 编写编译器两层。

1. **Stage 0：** fakecc 编译 FakeJS 引擎。同一份 fakecc 方言源码既能在宿主上构建，也能在 fakeos 中构建。
2. **Stage 1：** 用标准 JS 编写 `selfhost/` 编译器，由 Stage 0 的 FakeJS 执行。它输出字节码，以及 fakecc 方言的 C。
3. **Stage 2：** 自举编译器编译自身，比较多代产物是否逐字节一致。
4. **Stage 3：** 把部分标准内建库改成 JS 实现。

Stage 1 生成的 C 必须能被 fakecc 接受：有 `package`，没有预处理指令，不使用 fakecc 不支持的 C++ 特性。这样自举链路是：

```text
fakecc 编译 fakejs
  -> fakejs 运行 JS 编写的编译器
    -> 该编译器编译自身
    -> 该编译器生成的 C 再交给 fakecc
```
