# FakeJS 自举编译器

本目录用于存放以标准 JavaScript 编写的 FakeJS 编译器。**当前只有规划，尚无自举编译器实现。** 完整设计见 [docs/DESIGN.md](../docs/DESIGN.md) 的“自举架构与路线”。

## 自举的含义

C++ 版 FakeJS 是引导种子。它编译本目录中的 JS 编译器；生成的编译器再在 FakeJS 运行时上编译自身。GC、堆内存、执行后端和最小语言原语继续由 C++ 运行时提供。

自举代码只使用标准 ECMAScript，不使用 Node.js、DOM 或 FakeJS 私有语法。文件读写、编译输出和工具链调用通过宿主注入的驱动接口完成。

## 规划目录

```text
selfhost/
  README.md
  src/
    lexer.mjs          词法分析，支持正则消歧、模板字符串和换行信息
    parser.mjs         Script / Module 解析与 AST
    semantic.mjs       早期错误检查、作用域、闭包与 TDZ 分析
    bc_gen.mjs         寄存器字节码生成与确定性序列化
    codegen.mjs        生成供 TCC、GCC、LLVM 使用的 C 代码
    driver.mjs         命令行、模块收集与宿主接口
    main.mjs           编译器入口
  builtins/            用 JS 实现的标准内建库（后期）
  package.sh           生成可搬迁的自举发行包
  clean_room_check.sh  在隔离目录中验证多代固定点
  e2e_check.sh         串联打包、洁净室验证和端到端测试
```

## 阶段

1. **Stage 0：** C++ 实现宿主引擎、GC 和多后端 JIT。
2. **Stage 1：** 用标准 JS 实现编译前端，由 C++ 版 FakeJS 运行。依次完成词法、语法、字节码和 C 代码生成，每一步与 C++ 种子做差分对照。
3. **Stage 2：** C++ 种子将 JS 编译器源码编译为 P1；P1 编译同一源码得到 P2；P2 再编译得到 P3。比较三代产物的字节码、C 代码和模块清单，要求逐字节一致。
4. **Stage 3：** 逐步把 Array、Promise、Map/Set 等高层内建库迁移为 JS，交由各执行后端优化。

## 验证约束

- 借鉴 Fakelua 的 `selfhost/`：保留 C++ 种子作为引导和差分基准。
- 输出按规范化路径排序，不包含时间戳或本机绝对路径。
- 自举生成的字节码必须通过运行时验证器。
- 洁净室验证在仓库外的空目录进行，不调用 Node 或其他 JavaScript 引擎。
- 自举模式下禁止回退到 C++ 编译前端；检测到回退即判定失败。
- 独立的 Selfhost CI 在所有可用后端上验证自举产物。
