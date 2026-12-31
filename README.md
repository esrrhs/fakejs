# FakeJS

FakeJS 是计划运行在 **fakeos 浏览器**里的标准 ECMAScript 引擎。引擎本身用 **fakecc** 实现：fakecc 支持完整 C99，以及一套简化的 class 方言，但不支持标准 C++ 的大部分特性。

它借鉴 [Fakelua](https://github.com/esrrhs/fakelua) 的多后端思路，并增加 JavaScript 必需的追踪式垃圾回收。最终目标是用标准 JavaScript 自举编译前端，并且自举编译器生成的 C 也能交给 fakecc 编译。

> **当前状态：0.2.0 工程骨架。** 可以在宿主上用 g++/clang++ 构建，也可以用支持 class 方言的 fakecc 构建。JavaScript 执行、GC、JIT 和自举尚未实现。执行脚本会报告尚未实现，并以退出码 3 结束。

## 研发方向

```text
fakeos
  └── 浏览器（尚未实现）
        └── FakeJS 引擎
              ├── 用 fakecc 的 C99 + 简化 class 方言编写
              ├── INTERP：字节码解释器
              └── FAKECC：由 fakecc 编译生成代码的一等后端
```

fakeos 当前是基于 fakecc 的 x86-64 教学操作系统，已有用户态、`brk`/`mmap`/`mprotect` 和系统内 `/bin/fakecc`。仓库文档明确写着 GUI 和浏览器尚未被验证，也还没有浏览器实现。FakeJS 先按这个目标设计嵌入接口，不假设浏览器已经存在。

## 文档

- [设计理念与总体架构](docs/DESIGN.md)
- [分阶段实现方案与里程碑](docs/ROADMAP.md)
- [自举编译器规划](selfhost/README.md)

## 语言子集

引擎源码遵守 fakecc 当前 master 的规则：

- 文件以 `package` 开头，不用 `#include` 和 `#define`。
- 可以使用 `class`、`public:` / `private:`、内联方法。方法里访问字段要写 `this->field`。
- 不使用继承、模板、构造函数、析构函数、运算符重载、引用、命名空间、异常、RTTI、`bool`、`nullptr`、`auto` 和标准库容器。
- 布尔值用 `int`，空指针用 `0`。
- 动态数组和哈希表以后自己实现，不依赖 STL。

宿主编译器不认识 `package`。CMake 会先运行 `tools/fcc_host_prep.py`，去掉 `package` / `import` 行并补上宿主声明，再用 `-fno-exceptions -fno-rtti` 编译。`include/fakejs/fakejs.h` 是给宿主嵌入用的 C ABI 头文件，本身不是 fakecc 输入。

## 执行后端

| 后端 | 名称 | 角色 |
|---|---|---|
| `INTERP` | `interp` | 可移植字节码解释器，宿主和 fakeos 的语义基线，不依赖外部编译器 |
| `FAKECC` | `fakecc` | 一等 C 代码生成后端。生成 fakecc 方言的 C，由 fakecc 编译。fakeos 内的原生执行路径 |
| `TCC` | `tcc` | 可选的宿主后端，用于开发和对拍 |
| `GCC` | `gcc` | 可选的宿主后端，用于高优化基准 |
| `LLVM` | `llvm` | 可选的宿主后端，默认关闭 |

fakecc 目前是 AOT 编译器，可以生成可执行文件、`-c` 目标文件和 `-shared` 共享库。它还不是进程内 JIT。fakeos 里也没有已确认的 `dlopen`。因此 FAKECC 后端的加载方式要单独设计，不能直接照搬宿主上的动态库 JIT。

## 构建

宿主构建需要 CMake 3.16+、支持 C++17 的编译器和 Python 3：

```bash
cmake -B build
cmake --build build
ctest --test-dir build --output-on-failure
./build/bin/fjs --help
./build/bin/fjs --list-backends
```

用 fakecc 构建：

```bash
FAKECC=/path/to/fakecc FAKECC_RT=/path/to/fakecc/runtime tools/build_fakecc.sh build-fakecc
./build-fakecc/fjs --list-backends
./build-fakecc/unit_tests
```

需要能编译 `.cpp` class 方言的 fakecc。较旧的 fakecc 会拒绝 `.cpp`，并提示 C++ is not supported。

## 目录

```text
fakejs/
  CMakeLists.txt
  include/fakejs/fakejs.h   宿主 C ABI
  src/pal.cpp               平台抽象
  src/runtime.cpp           引擎骨架
  src/main.cpp              fjs 命令行
  test/test_skeleton.cpp
  tools/fcc_host_prep.py    把 package 源码转成宿主 C++
  tools/build_fakecc.sh     用 fakecc 构建
  docs/
  selfhost/
```

## 许可证

[MIT License](LICENSE)，Copyright (c) 2026 esrrhs。
