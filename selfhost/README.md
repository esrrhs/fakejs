# FakeJS 自举编译器

本目录用于存放以标准 JavaScript 编写的 FakeJS 编译器。当前只有规划，还没有自举编译器实现。

## 完整链路

```text
fakecc
  编译 FakeJS 引擎源码（C99 + 简化 class）
    -> FakeJS 在宿主或 fakeos 上运行
      -> 执行 selfhost/ 中的 JS 编译器
        -> JS 编译器编译自身，检查固定点
        -> JS 编译器输出 fakecc 方言 C
          -> 再交给 fakecc 编译
```

引擎本身由 fakecc 编译，这是 Stage 0。自举指的是编译 JS 的前端以后用标准 JS 编写，并且它生成的 C 仍然属于 fakecc 能编译的子集。

## 规划目录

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
  builtins/
  clean_room_check.sh
```

## 阶段

1. **Stage 0：** fakecc 编译 C++ 方言写成的 FakeJS。宿主通过转换脚本使用同一份源码。
2. **Stage 1：** JS 编译器由 FakeJS 执行，生成字节码和 fakecc 方言 C。
3. **Stage 2：** 用生成的编译器再次编译自身，比较多代产物。
4. **Stage 3：** 将部分内建库迁移到 JS。

## 生成 C 的约束

自举编译器输出的 C 必须满足：

- 文件以 `package` 开头；
- 不使用 `#include` 和 `#define`；
- 不使用继承、模板、异常、STL 和 fakecc 不支持的其他 C++ 特性；
- 若使用 class，方法通过 `this->` 访问字段。

## 验证

- 与 Stage 0 前端比较接受或拒绝的结果。
- 比较规范化后的字节码和 C。
- 多代自举产物逐字节一致。
- 验证过程不调用 Node 或其他 JS 引擎，也不回退到 Stage 0 前端。
