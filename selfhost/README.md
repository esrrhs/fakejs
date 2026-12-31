# FakeJS 自举编译器

本目录用于存放以标准 JavaScript 编写的 FakeJS 编译器。当前只有规划，还没有实现。

## 和引擎构建的关系

FakeJS 引擎源码是 GCC 可直接编译的 C99。fakecc 构建先转换这些源码。自举编译器是另一层：它用标准 JavaScript 编写，负责编译 JavaScript。

```text
C99 源码
  ├── GCC 编译 -> FakeJS（开发与性能基准）
  └── 转换脚本 -> fakecc 编译 -> FakeJS
        -> 运行 selfhost/ 中的 JS 编译器
          -> JS 编译器编译自身
          -> 输出的 C 再交给 fakecc 编译
```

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

1. **Stage 0：** GCC 编译 FakeJS；同一份源码转换后由 fakecc 编译。
2. **Stage 1：** JS 编译器由 FakeJS 执行，生成字节码和 C。
3. **Stage 2：** JS 编译器编译自身，比较多代产物。
4. **Stage 3：** 部分内建库迁移到 JS。

## 生成 C

自举编译器输出的 C 必须最终能被 fakecc 编译。它可以：

- 直接输出 fakecc 方言，文件以 `package` 开头，不含预处理指令；或
- 输出与引擎相同的 C99，再交给 `tools/prep_fakecc.py` 转换。

## 验证

- 与 Stage 0 前端比较接受或拒绝的结果。
- 多代自举产物逐字节一致。
- 验证过程不调用其他 JS 引擎，也不回退到 Stage 0 前端。
- GCC 构建和 fakecc 构建都能运行自举产物。
