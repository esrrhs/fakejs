# FakeJS 设计理念与总体架构

FakeJS 以后要运行在 fakeos 的浏览器里。引擎源码参考 fakecc 自身：用最基础的 C99 子集编写，默认由 GCC 直接编译；同一份源码经脚本转换后，再由 fakecc 编译。

当前仓库仍是骨架。JavaScript 执行、GC、浏览器嵌入和自举都还没有实现。阶段安排见 [ROADMAP.md](ROADMAP.md)。

## 1. 源码与双编译器

### 1.1 参考 fakecc 自身

fakecc 的 `src/` 是普通 C99，使用 `#include` 和 `#define`，默认由 GCC 编译。它自己的语言方言没有预处理器，所以自举时用 `v0/translate.py` 调用 `gcc -E`，把 `src/` 转成带 `package main;` 的 `v0/*.c`，再交给 fakecc 编译。

FakeJS 采用同一方向：

1. 仓库里的源码是 GCC 能直接编译的 C99。
2. GCC 构建是默认路径，也是正确性和性能的基准。
3. `tools/prep_fakecc.py` 把这份源码转换成 fakecc 方言。
4. `tools/build_fakecc.sh` 用 fakecc 编译转换结果。

上一版把 `package` 方言当作源码，再转换成宿主 C++。现在反过来：源码保持 GCC 可直接编译，转换只发生在 fakecc 构建路径上。

### 1.2 子集

- C99 结构体、枚举、函数和指针。
- 标准头文件。
- 不使用 STL、异常、RTTI、模板、继承、构造函数和析构函数。
- fakecc 的简单 `class` 可以作为以后的可选写法，但不是当前基础。纯 C99 已经同时满足 GCC 直接编译和 fakecc 转换编译。
- 方法若以后使用 class，访问字段写 `this->field`。

### 1.3 转换

`tools/prep_fakecc.py`：

1. 用 `gcc -E -P -std=c99` 预处理一个源文件，展开头文件和宏。
2. 在结果前加上 `package main;` 和生成说明。
3. 写到构建目录。

多个转换后的文件由 fakecc 一次编译链接。单独 `-c` 一个文件时，它看不到同 package 其他文件的符号。

转换使用 GCC 作为预处理器，因为 fakecc 方言没有预处理器。这不改变“引擎由 fakecc 编译”的目标。

### 1.4 GCC 作为基准

- 日常开发、IDE、GDB、ASan 和 UBSan 使用 GCC 构建。
- 正确性以 GCC 构建的 FakeJS 为基准，再比较 fakecc 构建的 FakeJS。
- 性能比较同一份源码分别由 GCC 和 fakecc 编译出的引擎，类似 fakecc 自身相对 GCC 的性能对照。
- 比较时固定优化级别、机器和测试输入，并分别记录编译引擎的编译器，以及引擎内部选择的 JavaScript 执行后端。

## 2. 已核实的环境约束

fakecc master 支持 C99。`.cpp` 上另有简化 class，但不支持继承、模板、构造、析构、异常和 STL，也不支持 `#include`。因此 FakeJS 源码不写成 package 方言，而是写成 GCC 源码再转换。

fakeos 是用 fakecc 构建的 x86-64 系统，已有用户态、`brk`、匿名 `mmap`、`mprotect`，以及系统内 `/bin/fakecc`。内核启用 NX，同时可写和可执行的匿名映射会被拒绝。显示目前是 VGA 文本控制台。GUI 和浏览器尚未被验证，仓库中没有浏览器实现，也没有已确认的用户态 `dlopen`。

## 3. 与 Fakelua 的关系

FakeJS 借鉴 Fakelua 的多后端和自举验证，但实现语言按 fakecc 的 C99 源码方式组织，并且必须实现 JavaScript 的追踪式 GC。

JS 语义仍以 ECMA-262 为准：动态类型、隐式转换、原型链、属性描述符、`var` / `let` / `const`、闭包和 Promise 微任务。

## 4. 多后端

所有后端消费同一份寄存器字节码。

```text
JS 源码
  -> Lexer / Parser
  -> 寄存器字节码
       -> INTERP
       -> 生成 C -> FAKECC
       -> 可选宿主后端 TCC / GCC / LLVM
```

`INTERP` 是宿主和 fakeos 上的默认可移植后端，不依赖外部编译器。

`FAKECC` 是 fakeos 内的一等原生后端。它生成 fakecc 能编译的 C。fakecc 当前是 AOT 编译器。fakeos 没有已确认的动态加载器，所以加载方式可以先走 AOT 产物，再根据 fakeos 实际能力决定是否进程内加载。若自行映射代码页，先可写、写入后再改成可执行。

TCC、GCC、LLVM 只作为宿主上的可选执行后端，用于对拍和性能对照。它们和“用哪个编译器编译 FakeJS 引擎”分开。

一个 Engine 对应一个标签页，创建时选定执行后端，之后不切换。异常通过状态码返回，不依赖 C++ 异常。

值表示使用 64 位 NaN-boxing。对象使用 Shape 和内联缓存，由各执行后端共享。

## 5. GC

JavaScript 需要追踪式 GC。目标是分代、增量、三色标记清除，初期不移动对象。

根使用显式影子栈和句柄，不扫描原生栈，也不依赖 C++ 析构或 LLVM StackMap。GCC 编译的引擎和 fakecc 编译的引擎使用同一套根规则。

分配经过平台层：宿主可用 C 库分配器，fakeos 可用 `brk` 或匿名 `mmap`。

WeakMap 按 ephemeron 处理。WeakRef 的目标至少保留到当前 Job 结束。终结回调不在 GC 过程中运行。

## 6. fakeos 浏览器嵌入

公开接口是 C ABI，见 `include/fakejs/fakejs.h`。

计划包括：

- 每个标签页一个 Engine；
- `fjs_eval`；
- `fjs_run_microtasks` 和 `fjs_step_event_loop`；
- `fjs_interrupt`，在安全点停止失控脚本；
- 浏览器注册 `window`、`document`、DOM 节点和 `console` 的回调。

当前骨架已有创建、销毁、求值、GC、微任务、事件循环步进和中断的占位。宿主对象注册尚未加入。浏览器本身仍是 fakeos 的后续工作。

## 7. 标准兼容

- 锁定 ECMA-262 版本和 Test262 提交，分阶段统计通过率。
- `fuzz_compile` 检查前端不会因任意输入崩溃。
- `fuzz_differential` 比较 GCC 构建和 fakecc 构建，以及各执行后端和参考引擎。
- 性能门禁在同一台机器上比较，并区分 GCC 与 fakecc 编译出的引擎。

## 8. 自举

1. **Stage 0：** GCC 编译 C99 写成的 FakeJS，作为开发基准。同一份源码转换后由 fakecc 编译，得到可在 fakeos 方向使用的引擎。
2. **Stage 1：** 用标准 JS 编写编译器，由 Stage 0 的 FakeJS 执行。它输出字节码，以及可供 fakecc 编译的 C。
3. **Stage 2：** JS 编译器编译自身，多代产物逐字节一致。
4. **Stage 3：** 部分内建库改为 JS 实现。

自举编译器若输出 C，应输出 fakecc 方言，或者输出与引擎源码相同的 C99，再走同一个转换脚本。无论哪种，最终都要能被 fakecc 编译。
