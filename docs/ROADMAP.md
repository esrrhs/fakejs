# FakeJS 分阶段实现方案与里程碑

本路线图服务于这个目标：用 fakecc 实现 FakeJS，并最终让它运行在 fakeos 浏览器中。当前只完成了可分别用宿主编译器和 fakecc 构建的骨架。

## Phase 0：骨架与工具链

**目标：** 固定 fakecc 方言，并让宿主构建和 fakecc 构建使用同一份源码。

**已完成：**

- 源码改为 `package fakejs;`，不使用 STL、异常和标准 C++ 头文件。
- 宿主构建通过 `tools/fcc_host_prep.py` 转换后编译。
- `tools/build_fakecc.sh` 用 fakecc 构建 `fjs` 和单元测试。
- 后端列表加入 `fakecc`。
- PAL 和 C ABI 占位已经建立。

**仍需完成：**

- 在 CI 中固定一个支持 class 方言的 fakecc 版本。
- 锁定 ECMA-262 版本和 Test262 提交。

**验收：** 宿主 CTest 通过；支持 class 的 fakecc 能构建并运行同一套单元测试。

## Phase 1：解释器与基础 GC

**目标：** 在 INTERP 上运行核心 JS，并建立精确影子栈。

**模块：** Lexer、Parser、字节码、对象、原型、属性描述符、停止世界标记清除。

**验收：**

- Phase 1 的 Test262 清单通过率达到 95% 以上。
- GC stress 下没有漏根。
- 宿主构建和 fakecc 构建运行同一批脚本，结果一致。
- `fuzz_compile` 连续运行无崩溃。

## Phase 2：语言核心与分代 GC

**目标：** 补齐闭包、类、迭代器、生成器、Proxy 和弱引用，并加入分代 GC。

**验收：**

- 前一阶段回归测试全部通过。
- ephemeron、跨代引用和异常路径测试通过。
- fakejs 仍能被 fakecc 编译，不引入 STL 或异常。

## Phase 3：异步、模块与嵌入接口

**目标：** 实现 Promise、微任务、ES modules 和主要内建库，并补齐浏览器嵌入接口。

**模块：** Job 队列、宿主对象回调、事件循环步进、中断检查。

**验收：**

- 微任务顺序测试通过。
- 中断标志能在安全点停止长循环。
- 用一个宿主测试程序模拟标签页：创建 Engine、注册回调、执行脚本、运行微任务、销毁 Engine。
- 此时不要求 fakeos 已经有浏览器。

## Phase 4：FAKECC 后端

**目标：** 从字节码生成 fakecc 方言 C，并用 fakecc 编译执行。

**顺序：**

1. 生成代码并通过 fakecc 编译。
2. 在宿主上运行生成产物，与 INTERP 对照。
3. 确定 fakeos 上的加载方式。优先验证 AOT 产物；进程内加载取决于 fakeos 是否提供加载能力。
4. 若映射代码页，遵守 W^X：先写后执行。

**验收：**

- 生成的 C 能被支持 class 方言的 fakecc 编译。
- 已支持的 Test262 回归在 INTERP 和 FAKECC 产物上结果一致。
- 文档记录 fakeos 加载路径的实测结果，不把宿主 `.so` 能力直接当成 fakeos 能力。

## Phase 5：宿主可选后端与性能

**目标：** 在宿主上接入 TCC、GCC、LLVM，用于对拍和性能对照。

**验收：**

- 宿主后端与 INTERP、FAKECC 的回归结果一致。
- 报告启动时间、编译时间和稳定执行时间。
- fakeos 构建不依赖这些后端。

## Phase 6：自举与浏览器集成

**目标：** 完成 JS 编译器自举，并在 fakeos 浏览器可用后接入。

**验收：**

- fakecc 编译出的 FakeJS 能运行 JS 编写的编译器。
- 自举编译器的多代字节码和生成 C 逐字节一致。
- 生成 C 能被 fakecc 编译。
- 洁净室验证不回退到其他 JS 引擎。
- fakeos 浏览器具备嵌入条件后，按标签页创建 Engine，并验证中断和微任务调度。浏览器本身属于 fakeos 的后续工作。

## 共同约束

- 新增引擎代码继续使用 fakecc 方言。
- 不把尚未实现的浏览器、动态加载或 JIT 写成已经可用。
- 每次扩大语言子集时，同时用宿主编译器和 fakecc 构建。
