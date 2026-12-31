# FakeJS

FakeJS 是计划运行在 **fakeos 浏览器**里的标准 ECMAScript 引擎。源码写法参考 **fakecc 自身**：使用最基础的 C99 子集，保留普通的 `#include`，默认直接用 GCC 编译。

同一份源码再经脚本转换成 fakecc 的 package 方言，交给 fakecc 编译。这样日常开发、调试和性能对照都以 GCC 为基准，同时可以检查 fakecc 兼容性，并为 fakeos 目标准备编译路径。

> **当前状态：0.3.0 工程骨架。** GCC 可以直接构建。转换后的源码可以用支持当前方言的 fakecc 构建。JavaScript 执行、GC、JIT 和自举尚未实现。执行脚本会报告尚未实现，并以退出码 3 结束。

## 研发方向

```text
FakeJS 源码：C99 + #include
  ├── 默认：GCC 直接编译
  │     日常开发、调试、ASan/UBSan、正确性和性能基准
  └── tools/prep_fakecc.py
        预处理并加上 package main;
          └── fakecc 编译
                fakecc 兼容性、fakeos 目标、与 GCC 产物对比性能

以后：fakeos 浏览器嵌入 FakeJS
```

fakecc 自己也是这样组织的：`src/` 是带 `#include` 的 C99，由 GCC 编译；`v0/translate.py` 再把它转换成 `package main;` 源码，供 fakecc 自举。FakeJS 采用同样的方向。

fakeos 当前是基于 fakecc 的 x86-64 教学操作系统。它还没有浏览器实现，显示仍是 VGA 文本控制台。FakeJS 先按浏览器嵌入目标设计接口，不假设浏览器已经存在。

## 文档

- [设计理念与总体架构](docs/DESIGN.md)
- [分阶段实现方案与里程碑](docs/ROADMAP.md)
- [自举编译器规划](selfhost/README.md)

## 语言子集

- C99，使用标准头文件，例如 `stdio.h`、`stdlib.h`、`string.h`。
- 使用结构体和函数，不使用 C++ 标准库、异常、RTTI、模板、继承、构造函数或析构函数。
- fakecc 也支持简单的 `class`，但当前骨架不依赖它。纯 C99 同时能被 GCC 直接编译，也最接近 fakecc 自身的源码。
- 不使用 GCC 扩展作为必需语法。

## 执行后端

| 后端 | 名称 | 角色 |
|---|---|---|
| `INTERP` | `interp` | 可移植字节码解释器，宿主和 fakeos 的语义基线 |
| `FAKECC` | `fakecc` | 一等 C 代码生成后端，生成的 C 由 fakecc 编译，面向 fakeos |
| `TCC` | `tcc` | 可选的宿主后端 |
| `GCC` | `gcc` | 可选的宿主后端 |
| `LLVM` | `llvm` | 可选的宿主后端，默认关闭 |

这里的“用 GCC 编译 FakeJS 引擎”和“`GCC` 执行后端”不是一回事。前者是编译引擎自身的默认编译器；后者是引擎以后用来编译 JavaScript 生成代码的可选后端。

fakecc 目前是 AOT 编译器，还不是进程内 JIT。fakeos 里也没有已确认的 `dlopen`。FAKECC 后端的加载方式需要单独验证。

## 构建

默认使用 GCC，不经过转换脚本：

```bash
cmake -B build
cmake --build build
ctest --test-dir build --output-on-failure
./build/bin/fjs --help
./build/bin/fjs --list-backends
```

转换成 fakecc 方言并构建：

```bash
FAKECC=/path/to/fakecc FAKECC_RT=/path/to/fakecc/runtime tools/build_fakecc.sh build-fakecc
./build-fakecc/unit_tests
./build-fakecc/fjs --list-backends
```

`tools/prep_fakecc.py` 对每个 `.c` 运行 `gcc -E -P`，展开 `#include` 和 `#define`，再在前面加上 `package main;`。生成文件放在输出目录，不写回源码树。转换阶段使用 GCC 做预处理，这和 fakecc 自举翻译的做法相同；随后的编译和链接由 fakecc 完成。

需要能处理预处理结果的 fakecc。较旧的、拒绝 `.cpp` 的版本不一定是这里的限制，因为转换产物是 `.c`。

## 目录

```text
fakejs/
  CMakeLists.txt
  include/fakejs/fakejs.h
  src/fakejs_internal.h
  src/pal.c
  src/runtime.c
  src/main.c
  test/test_skeleton.c
  tools/prep_fakecc.py
  tools/build_fakecc.sh
  docs/
  selfhost/
```

## 许可证

[MIT License](LICENSE)，Copyright (c) 2026 esrrhs。
