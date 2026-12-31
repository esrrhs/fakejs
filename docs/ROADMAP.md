# FakeJS 分阶段实现方案与里程碑

目标是：用参考 fakecc 自身的基础 C99 子集编写 FakeJS，默认由 GCC 编译并作为基准；同一份源码经脚本转换后由 fakecc 编译，最终服务于 fakeos 浏览器。

## Phase 0：双编译器骨架

**已完成：**

- 源码改为带 `#include` 的 C99，GCC 直接编译。
- 删除把 package 源码转换成宿主代码的 `tools/fcc_host_prep.py`。
- 新增 `tools/prep_fakecc.py`，预处理后加上 `package main;`。
- `tools/build_fakecc.sh` 转换并调用 fakecc，构建 `fjs` 和单元测试。

**仍需完成：**

- 固定用于兼容性检查的 fakecc 版本。
- 锁定 ECMA-262 和 Test262 版本。
- 建立 GCC 构建与 fakecc 构建的对照记录格式。

**验收：** 默认 CMake 使用 GCC 直接通过测试；转换后的 fakecc 构建通过同一套单元测试。

## Phase 1：解释器与基础 GC

实现核心语法、字节码解释器和精确影子栈 GC。

**验收：**

- Phase 1 Test262 清单通过率达到 95% 以上。
- GCC 构建和 fakecc 构建运行同一批脚本，结果一致。
- GC stress 下没有漏根。

## Phase 2：语言核心与分代 GC

补齐闭包、类、迭代器、生成器和弱引用，加入分代 GC。

**验收：** 前一阶段回归全部通过；新增源码仍是 GCC 可直接编译的 C99，并且转换后能被 fakecc 编译。

## Phase 3：异步、模块与嵌入接口

实现 Promise、微任务、模块和浏览器嵌入接口。

**验收：**

- 微任务顺序测试通过。
- 中断能在安全点停止长循环。
- 宿主测试程序能模拟一个标签页的创建、执行和销毁。
- 不要求 fakeos 已经有浏览器。

## Phase 4：FAKECC 执行后端

从字节码生成 C，由 fakecc 编译。先验证生成代码和 INTERP 一致，再确定 fakeos 上的加载方式。

**验收：**

- 生成 C 能被 fakecc 编译。
- INTERP 与 FAKECC 产物的回归结果一致。
- 不把宿主共享库能力直接当成 fakeos 已有能力。

## Phase 5：宿主可选执行后端与性能对照

在宿主上接入 TCC、GCC、LLVM 执行后端。

同时比较：

- GCC 编译出的 FakeJS；
- fakecc 编译出的 FakeJS。

**验收：** 各执行后端结果一致；报告中分开记录引擎编译器和 JavaScript 执行后端。

## Phase 6：自举与浏览器集成

**验收：**

- JS 编译器能在 FakeJS 上编译自身并达到固定点。
- 它生成的 C 能被 fakecc 编译。
- fakeos 浏览器具备条件后，按标签页嵌入 Engine。

## 共同约束

- 源码保持 GCC 默认可编译。
- fakecc 构建只通过转换脚本生成方言源码。
- 不把尚未实现的浏览器、JIT 或自举写成已经可用。
