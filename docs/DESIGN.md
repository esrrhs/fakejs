# FakeJS 设计理念与总体架构

本文描述 FakeJS 的目标设计。当前仓库是可构建的工程骨架，文中的编译器、执行后端、GC 和自举编译器均为后续实现计划。分阶段安排见 [ROADMAP.md](ROADMAP.md)。

## 1. 设计理念与 Fakelua 传承/差异

### 1.1 定位与原则

FakeJS 是用 C++20 编写的可嵌入标准 ECMAScript 引擎。它借鉴 [Fakelua](https://github.com/esrrhs/fakelua) 的多后端 JIT 和自举编译器，同时实现 JavaScript 所需的追踪式垃圾回收。长期目标是让该引擎能够嵌入浏览器或其他宿主，并让编译前端和大部分内建库用标准 JavaScript 自身编写。

1. **标准优先。** 语言语义以 ECMA-262 为准。Fakelua 为了游戏服务器性能选择了 Lua 子集；FakeJS 实现完整标准，不引入改变可观察行为的私有语法。
2. **一份语义，多种后端。** 慢路径和抽象操作集中在共享运行时。解释器是可执行的语义基准，所有 JIT 都通过同一运行时处理未命中、类型转换和异常。
3. **GC 与编译器一起设计。** 从第一版字节码开始登记所有根。任何后端都不能假设宿主编译器会保守扫描原生栈。
4. **正确性先于特化。** 先做非移动的停止世界 GC 和解释器，再逐步加入分代、增量标记、内联缓存和优化 JIT。
5. **为核心运行时保留清晰边界。** ECMAScript 语言与 DOM、Node.js 文件系统、网络等宿主 API 分离。宿主通过嵌入接口提供这些能力。
6. **最终自举。** 自举指 JS 编写的编译器能在 FakeJS 上编译自身。GC、内存分配、JIT 加载器和最小语义原语长期保留在 C++ 中，与 Fakelua 的边界一致。

参考版本：FakeJS 使用 C++20；当前 Fakelua 主分支使用 C++23。两者不要求共享构建依赖，FakeJS 初期零第三方依赖即可构建。

### 1.2 Fakelua 与 FakeJS 对照

| 方面 | Fakelua | FakeJS |
|---|---|---|
| 语言目标 | 面向高性能宿主的 Lua 子集 | 标准 ECMAScript（ECMA-262），后期实现 ECMA-402 Intl |
| 类型与转换 | 限制隐式转换；严格匹配函数参数个数 | undefined、null、Boolean、Number、String、Symbol、BigInt、Object；按规范执行 ToPrimitive、ToNumber、ToString 等转换；缺少的实参补 undefined |
| 对象模型 | Lua table，配合表结构特化 | 单原型链对象、属性描述符、getter/setter、Proxy；用 Hidden Class 优化 |
| 变量与闭包 | Lua 局部变量与 upvalue | var 函数作用域、let/const/class 块作用域与 TDZ、闭包环境记录 |
| 函数调用 | 由宿主和脚本控制的 Lua 调用 | this 取决于调用方式；箭头函数继承 this；new 调用区分构造语义 |
| 并发与挂起 | Lua 语法子集内的控制流 | 单线程 agent、运行至完成的 Job、Promise 微任务、生成器、async/await |
| 内存 | Arena 指针碰撞分配，按帧或请求重置 | 精确追踪 GC：分代、增量三色标记清除 |
| 前端 | 从 AST 分别生成字节码和 C | 统一经过寄存器字节码，所有后端以同一字节码为输入 |
| 执行后端 | INTERP、TCC、GCC、LLVM，另有浏览器 WASM | INTERP、TCC、GCC、LLVM；WASM 作为后续可选扩展 |
| 自举 | Lua 编写的 selfhost 编译器 | 标准 JS 编写的 selfhost 编译器，以及 JS 实现的内建库 |

### 1.3 需要精确实现的 JS 语义

**值与类型转换。** Number 是 IEEE 754 binary64，区分 `+0` 和 `-0`，实现 SameValue、SameValueZero、严格相等和抽象相等。`+` 按规范顺序对左右操作数执行 ToPrimitive（无 hint），再决定字符串拼接还是数值相加；BigInt 与 Number 的混合算术运算抛出 TypeError。对象可以在 valueOf、toString 或 Symbol.toPrimitive 中执行用户代码，因此这些转换都可能抛异常、修改对象或触发分配。所有优化必须保持从左到右的求值顺序和可观察副作用。

**字符串。** JS 字符串是 UTF-16 码元序列，可以包含孤立代理项。CLI 输入输出边界负责 UTF-8 转换。内部先实现扁平字符串，再加入驻留的属性键（Atom）、Latin-1 存储和 Rope。驻留表对不常用字符串使用弱引用，避免无限增长。

**原型与属性描述符。** 每个对象有一个原型（对象或 null）。普通对象实现 [[Get]]、[[Set]]、[[HasProperty]]、[[Delete]]、[[DefineOwnProperty]]、[[OwnPropertyKeys]]、[[GetPrototypeOf]]、[[SetPrototypeOf]] 等内部方法。数据属性有 writable、enumerable、configurable；访问器属性有 get、set、enumerable、configurable。属性枚举顺序为：升序的数组索引、其他字符串键按创建顺序、Symbol 键按创建顺序。严格模式下对只读属性赋值或删除不可配置属性会抛 TypeError，非严格模式可能返回失败或 false。包装对象、Array 的 length 与索引联动、Proxy 和exotic objects 分别实现。

**词法环境。** 作用域分析把未逃逸的局部变量分配到寄存器，把被捕获的变量放入堆上的 Environment。

- `var` 和函数声明提升到函数、脚本或模块作用域；`var` 进入作用域时初始化为 undefined。
- `let`、`const`、`class` 在初始化前处于暂时性死区（TDZ）；读取或赋值未初始化绑定抛 ReferenceError。声明在进入作用域时创建绑定，执行到声明语句时才初始化。
- 对 const 重新赋值抛 TypeError。
- `for (let ...)` / `for...of` 的每次迭代为闭包创建独立绑定；更新循环变量时先复制上一轮环境。
- 闭包持有定义时的 Environment。箭头函数不创建自己的 this、arguments 和 new.target。
- 直接 eval 必须能访问调用点的词法环境；间接 eval 在全局环境执行。含直接 eval 的作用域禁用会破坏该可见性的变量优化。
- `with`（仅非严格模式）、arguments 对象、全局对象环境记录按规范处理。模块和 class 默认处于严格模式。

**事件循环。** Engine 对应一个隔离区（Isolate），同一时刻只由一个线程使用。每个 Job 运行至完成。Promise 的 resolve/then 将反应加入 FIFO 微任务队列；宿主脚本结束后清空微任务，再把控制权交给宿主任务。setTimeout 等计时器由宿主提供。生成器和 async 函数把帧保存到堆上的协程对象，挂起时该对象成为帧槽的持有者。未处理的 Promise rejection 通过宿主钩子报告。跨 Isolate 不共享堆对象；Worker、Atomics 和 SharedArrayBuffer 留到后期。

## 2. 多后端 JIT 架构

### 2.1 统一前端

Fakelua 从同一 AST 分别生成 C 和字节码。FakeJS 让所有后端消费同一份寄存器字节码，以减少各后端重复实现语义的机会。

```text
JS 源码（UTF-16）
  -> Lexer -> Parser（Script / Module / strictness）
  -> AST -> 早期错误检查与作用域分析
  -> 寄存器字节码 + 常量表 + 源码位置 + 异常表
       -> INTERP 直接执行
       -> CFG / SSA -> 优化 -> C11 子集 -> TCC / GCC / LLVM(Clang)
                                  -> 后期：LLVM IR 直接生成
```

**Lexer。** 手写词法器，记录每个 token 的起止码元偏移和前导换行。解析器控制词法目标：

- **正则字面量消歧：** `/` 和 `/=` 可能是除法，也可能开始正则。解析器预期表达式时请求正则 token，预期运算符时按除法处理。对右括号、右花括号等不能只靠前一个 token 判断的情况，由解析上下文决定，必要时保存词法状态并回溯。
- **自动分号插入（ASI）：** 当前 token 非法、缺少分号、遇到 `}` 或需要换行限制的产生式时，按 ECMA-262 判断是否插入分号。`return`、`throw`、`break`、`continue`、`yield`、后缀 `++/--` 和箭头函数参数遵循各自的换行规则。`for` 头部的空初始化等不允许插入的情形单独处理。整个源文件在执行前必须完成语法检查，语法错误不能先执行前面的语句。
- **模板字符串：** 解析器在模板起始、表达式结束的 `}` 和模板结束之间切换词法状态，用栈处理嵌套模板。标签模板保留原始文本，并对部分非法转义使用规范允许的未定义 cooked 值。
- **严格模式：** Script 检查指令序言；函数体可独立引入严格模式；Module 和 ClassBody 始终严格。解析函数时要处理参数与函数体严格性冲突等早期错误。

**Parser 与语义分析。** 递归下降负责声明和语句，Pratt 解析负责表达式。对象/块、箭头函数、解构、覆盖语法（cover grammar）需要有限回溯或将覆盖语法节点在后续上下文中重解释。设置解析深度上限，深嵌套返回可控错误。

静态语义包括：重复声明检查、严格模式保留字、break/continue 标签、super 和 private name 的合法位置、模块 import/export。负向测试要区分早期 SyntaxError 和运行时错误。

**寄存器字节码。** 每条指令为定长 32 位基本格式，较大索引使用扩展指令。指令集初始分组：

- 常量、移动、局部寄存器读写；
- 环境创建、闭包创建、环境变量读写、TDZ 检查；
- 算术、比较、类型转换；
- 属性读取、写入、定义、删除、数组元素访问；
- 条件跳转、调用、构造、返回；
- 迭代器创建与关闭；
- throw、异常处理、生成器挂起与恢复。

每个函数的 CodeObject 包含字节码、寄存器数量、常量池、内联缓存槽、异常处理表、字节码到源码的映射。序列化格式使用确定的小端编码和版本号，加载时校验魔数、长度、跳转边界、寄存器索引、常量索引和异常表，再交给执行器。JS 自举编译器输出的字节码也必须经过同一验证器。

**CFG/SSA。** 从字节码划分基本块，构建支配树和 SSA。优化包括常量折叠、公共子表达式、死代码消除、逃逸分析和类型特化。SSA 只用于优化后端；TCC 初期可以直接从字节码发射 C，以保持低编译延迟。每个 SSA 安全点携带 FrameState，记录对应的字节码 PC 和逻辑寄存器，便于生成根信息和后续反优化。

### 2.2 后端接口

公开 API 的 `BackendType` 为 `Interp`、`Tcc`、`Gcc`、`Llvm`，文档中分别称 INTERP、TCC、GCC、LLVM。

```cpp
class Backend {
 public:
  virtual ~Backend() = default;
  virtual BackendType type() const = 0;
  virtual CompileResult compile(Isolate&, const CodeObject&) = 0;
};

// 所有原生后端共享的 C ABI（概念示意）
typedef FjsStatus (*FjsEntry)(FjsContext* ctx,
                              FjsValue this_value,
                              FjsValue closure,
                              uint32_t argc,
                              const FjsValue* argv,
                              FjsValue* out);
```

调用方在调用期间把 this、closure 和实参数组登记为根；返回槽 `out` 也必须是已登记的根槽。被调用函数进入时立即把参数复制到自己的帧。

| 后端 | 实现 | 目标 |
|---|---|---|
| INTERP | 循环分派寄存器字节码；GCC/Clang 可选用 computed goto，其他平台用 switch | 最快冷启动、无外部编译器、语义基准、调试 |
| TCC | 内嵌 TinyCC，在进程内存中编译生成的 C | 很低的编译延迟，适合开发和新加载脚本 |
| GCC | 调用系统 GCC（macOS 可用 clang），以 `-O2`/`-O3` 生成共享库，dlopen / LoadLibrary 加载 | 长时间运行脚本的峰值吞吐 |
| LLVM | 进程内 Clang 编译同一 C，或后期直接生成 LLVM IR，经 LLVM ORC LLJIT 执行 | 无外部进程的高优化编译，便于类型特化与内联 |

生成的 C 使用保守的 C11 子集，并在 TCC 上验证。不要依赖 GCC 语句表达式、LLVM stackmap 或编译器私有内建函数；可选的优化提示用宏隔离。TCC 通过厂商内置源码或可选依赖接入，LLVM 是可选依赖，关闭后仍能构建解释器。

**缓存。** 借鉴 Fakelua 的 GCC 文件系统缓存：

- 进程内缓存键为 CodeObject 身份、后端和优化级别。
- 磁盘缓存键为 SHA-256：规范化字节码或生成 C、后端类型、编译器版本、编译参数、目标平台、运行时 ABI 版本、字节码格式版本。
- 缓存只保存与 Isolate 无关的代码。常量池、IC 表和堆地址在加载时绑定到当前 Isolate，不把进程地址写入磁盘。
- 使用私有缓存目录、临时文件加原子重命名、校验和与容量淘汰。损坏条目视为未命中并重建。
- 动态库属于可执行内容，只加载本地生成或宿主明确信任的缓存。

**代码生命周期。** CodeObject 被闭包、活动帧或挂起协程引用时保持存活。卸载代码前确认没有活动帧指向它。后期接入代码回收；初期可保留到 Isolate 销毁。

### 2.3 NaN-boxing JSValue

JSValue 固定为 8 字节，C 和 C++ 使用同一个 `uint64_t` 表示。初始目标平台为 64 位、用户态堆指针不超过 48 位的系统。

- 所有非 NaN 的 double 直接保存其 IEEE 754 位模式。
- 使用正的 quiet NaN 空间中的如下区域：
  - 前缀：`(bits & 0xFFF8000000000000) == 0x7FF8000000000000`。
  - 第 50–48 位为 3 位标签，低 48 位为负载。
  - 标签 0：规范 NaN（负载必须为 0）；标签 1：undefined；标签 2：null；标签 3：Boolean；标签 4：堆对象指针；标签 5–7 保留。
- 写入任意 Number 类型的 NaN 时统一存成规范 NaN。从未信任的序列化数据读入值时，拒绝保留标签和非法负载。
- 分配器检查指针高位；若平台指针超出 48 位，构建时改用压缩堆偏移或 16 字节带标签表示，并通过独立 ABI 标识区分缓存。32 位平台不在初期支持范围内。
- C 中用 memcpy 在 double 和 uint64_t 之间转换，避免违反严格别名规则。String、Symbol、BigInt 都是堆对象。

### 2.4 Hidden Class / Shape

对象布局：

```text
JSObject
  header: GC 位、对象种类、分代年龄
  shape -> Shape
  inline slots[0..3]
  external slots -> 槽数组
  elements -> 数组元素存储

Shape
  prototype（或 null）
  parent Shape
  最近一次添加的属性键与描述符
  属性数量与槽偏移索引
  transitions -> 后继 Shape
  dictionary（字典模式时）
```

- 相同原型、相同属性添加顺序和相同描述符属性的对象共享 Shape。读取属性时比较 Shape，命中后直接按偏移读取。
- 修改原型、删除属性、改变属性种类或描述符会产生新 Shape 或转入字典模式。
- 当一个 Shape 的转移过多、对象属性数量过大或频繁删除时，转为字典模式，限制 Shape 树膨胀。
- Shape 是 GC 管理的对象。转移边和缓存不能让无用 Shape 无限存活；实现时让对象强引用自己的 Shape，转移表采用弱边，并在 GC 中清理失效转移。
- 数组元素单独存储，区分 packed Smi/数值、packed 通用值、含 hole 的数组和字典数组。hole 与 undefined 不同：读取 hole 可能继续查原型链。
- Array 的 length、原型上的索引属性在改变时使相关快速路径失效。

### 2.5 共享内联缓存

每个属性访问或调用点有一个稳定的 IC 槽编号，由字节码生成器分配。每个 Isolate 为每个 CodeObject 分配运行时 FeedbackVector，所有后端通过运行时 ABI 读取这张表。

IC 状态：未初始化 → 单态（1 项）→ 多态（最多 4 项）→ 超多态（调用通用查找，或使用 Isolate 级共享查找表）。

- **自有属性：** 记录接收者 Shape 和槽偏移。
- **原型属性：** 记录接收者 Shape、持有者以及原型链有效性令牌。修改原型链、添加或删除相关原型属性、改变描述符时使令牌失效。
- **写入：** 记录更新已有可写数据槽，或从旧 Shape 转移到新 Shape。
- **访问器：** 记录 getter/setter 路径，调用时仍传入正确的 receiver。
- **调用：** 记录可调用对象或构造器的反馈，供优化后端守卫和内联。

解释器和 TCC 直接使用 IC 表。GCC 生成的 C 内联展开单态比较。LLVM 可根据反馈把常见 Shape 写成守卫，并生成未装箱的数值运算。IC  miss 统一进入运行时，由运行时更新反馈。

IC 中的 Shape 和持有者是 GC 引用。初期把反馈向量作为 CodeObject 的可追踪字段；后期改成弱 IC，在回收后清空失效项。无论哪种方式，生成代码都不能把某个 Isolate 的 Shape 地址固化到可缓存的机器码中。弱 IC 清理必须在标记结束后进行。

### 2.6 跨后端调用边界

Fakelua 后期限制了不同后端之间的闭包调用，因为不同帧表示、upvalue 和异常展开方式混用容易出错。FakeJS 从设计上避免这种情况：

1. **一个 Isolate 固定一种执行模式。** 创建 Engine 时选择后端，之后不能切换。默认 INTERP。显式选择 TCC、GCC 或 LLVM 时，该 Isolate 内所有 JS 函数（包括 eval、动态 import 和新模块）都由同一后端编译。
2. **不静默回退。** 所选后端被构建禁用或编译失败时返回错误。只有宿主明确选择下述 auto 模式，才允许同一 Isolate 内分层执行。
3. **闭包与代码分离。** 闭包保存 CodeObject 和 Environment，不保存裸函数指针。调用统一经过闭包的调度入口。
4. **原生函数受控进入。** C++ 内建函数和宿主函数使用统一 ABI。Array.prototype.map 等原生函数回调 JS 时，仍调度到当前 Isolate 的后端。
5. **Isolate 之间只传数据。** 不同 Isolate 仅通过结构化克隆或字节消息传递数据，不传递闭包和堆引用。
6. **后期可选 auto 模式。** auto 模式在 INTERP 中收集反馈，热点函数交给一个预先选定的 JIT 后端。它只允许 INTERP 与这一个 JIT 后端协作，不允许 TCC、GCC、LLVM 相互混调。OSR 只在预先定义的循环入口进入；守卫失败时，按 FrameState 重建解释器帧并反优化。共享帧头、共享异常表和共享 GC 根使这条受控路径可验证。auto 模式在固定后端全部稳定后再实现。

### 2.7 异常与栈追踪

Fakelua 发现 TCC 生成的代码缺少 DWARF 展开信息，C++ 异常穿过这些帧会导致进程终止。FakeJS 因此统一使用返回状态码：

- 运行时函数返回 `FJS_OK`、`FJS_THROW` 或 `FJS_TERMINATE`。待处理异常值保存在 Isolate 的 pending exception 根槽中，JS 可以抛出任意值。
- 生成代码在每次可能抛异常的操作后检查状态，跳转到当前函数的 catch/finally，或弹出影子帧并返回调用者。
- C++ 运行时入口捕获自身的 C++ 异常，转换成状态码，绝不让 C++ 异常或 longjmp 穿过生成代码。
- 栈溢出在函数入口通过深度和栈余量检查转为 RangeError。宿主终止执行时，finally 不阻止终止，所有帧仍须正确注销。
- 错误对象在创建时捕获逻辑栈：函数名、文件名、行列。每条可能抛错的指令前更新帧中的 PC，通过 CodeObject 的源码映射还原。各后端对同一脚本产生一致的 JS 栈。

## 3. 垃圾回收（GC）

### 3.1 为什么必须有追踪式 GC

Fakelua 面向每帧或每次请求结束即可重置内存的业务脚本，因此使用 Arena。标准 JavaScript 没有这种生命周期边界：对象可以跨越任意多次事件循环继续存活，而脚本又会大量创建短命对象。如果沿用只分配、不逐个回收的 Arena，浏览器或长期运行的服务会持续增长。

引用计数也不能单独解决问题：

- 闭包与环境、对象之间容易形成环。例如对象方法闭包捕获该对象，或两个闭包共享同一个 Environment。
- 原型链和构造函数相互引用：构造函数的 prototype 指向原型对象，原型对象的 constructor 通常指回构造函数。这些对象相互引用，引用计数无法在它们整体不可达时回收。
- Promise 及其 reaction、未完成的异步函数环境、定时器回调会延长对象生命周期。
- Map 和 Set 的遍历要求删除和新增符合规范；容器内部需要追踪键值。
- WeakMap、WeakSet、WeakRef 和 FinalizationRegistry 的语义依赖可达性，必须由追踪式 GC 定义。

因此 GC 是 FakeJS 的核心运行时组成部分。

### 3.2 架构与演进

| 步骤 | 收集器 | 目的 |
|---|---|---|
| A | 精确、非移动、停止世界的标记清除 | 尽早验证根、追踪函数和弱引用 |
| B | 新生代 + 老年代 | 快速回收短命对象 |
| C | 增量三色标记 + 增量清除 | 降低单次停顿 |
| D | 可选的部分压缩/整理 | 减少碎片 |

后续目标统一定义为 **分代 + 增量三色标记清除，初期非移动**。直到所有后端的根都能在安全点被完整枚举之前，不移动对象。

**堆布局。** 新生代使用分块的 bump allocation。初期新生代也采用非移动标记清除，以统一对象地址；后续若引入复制式新生代，则与压缩一起作为移动式 GC 升级。老年代按大小分级使用空闲链表。大对象（大字符串、ArrayBuffer 后备存储）进入大对象空间。外部内存也计入 GC 触发阈值。

**分代。** 新对象分配在新生代。Minor GC 从全局根、影子栈、挂起协程以及老年代到新生代的记忆集开始扫描。对象存活若干次（初始阈值 2 次）后晋升；非移动阶段可通过对象头中的代际位完成逻辑晋升，不改变地址。Major GC 扫描整个堆。

**三色标记。** 白色表示尚未发现，灰色表示已发现但尚未扫描字段，黑色表示已扫描。标记使用显式工作列表，避免 C++ 递归遍历深对象图。每个对象种类提供精确的 trace 函数，枚举其强引用字段。清除时释放未标记的白色对象，并先释放 ArrayBuffer 等外部资源。

**写屏障。** 所有堆字段写入都经过统一的 `fjs_store` / `fjs_store_slot`，包括解释器、C 运行时、生成的 C 和 LLVM 代码。禁止生成代码直接覆盖含引用的堆槽。

```c
void fjs_store(FjsContext *ctx, FjsObject *owner, uint32_t index, FjsValue value) {
    FjsValue *slot = fjs_slot_address(owner, index);
    if (owner->generation == FJS_OLD && fjs_is_young(value))
        fjs_remember(ctx, owner);              /* 分代：老年代 -> 新生代 */
    if (ctx->marking && fjs_is_cell(value))
        fjs_shade_gray(ctx, value);            /* 增量：插入屏障 */
    *slot = value;
}
```

- 分代记忆集用卡表记录老年代页，并去重 owner。Minor GC 结束后，仍指向新生代的 owner 保留在记忆集中。
- 增量标记采用 Dijkstra 插入屏障：写入任何可达对象引用时，把新值标为灰色。实现上可以仅对黑色 owner 执行，但无条件标灰更简单。它维持强三色不变式：黑色对象不指向白色对象。
- 增量标记期间新分配的对象初始化为黑色，或视为当前周期存活，避免回收刚创建但尚未连接的对象。
- 增量开始时短暂暂停并扫描根；之后按分配量或安全点预算分片标记。最终暂停时重新扫描全部可变根。根槽更新频繁，因此根本身不加写屏障，靠最终重扫保证正确。
- 如果增量标记期间发生 Minor GC，必须让 Minor GC 与当前标记状态一致。初期在 Major GC 标记期间推迟 Minor GC；后续再实现两者协调。
- 标记完成后处理弱引用，再进入清除。屏障函数本身不触发 GC、不执行 JS。

### 3.3 与多后端 JIT 协同：精确根扫描

TCC、GCC 和 LLVM 对局部变量的分配方式不同，编译器可能把 JSValue 放进寄存器，或不保留调试信息。FakeJS 不扫描原生 C 栈，也不依赖 LLVM StackMap，而是要求所有后端维护同一条影子栈。

```c
typedef struct FjsFrame {
    struct FjsFrame *prev;
    FjsValue *slots;          /* 连续的 JSValue 寄存器数组 */
    uint32_t slot_count;
    uint32_t pc;
    const FjsCode *code;      /* 对应的可追踪 CodeObject */
    FjsValue closure;
} FjsFrame;

FjsStatus fjs_fn_0(FjsContext *ctx, FjsValue this_value,
                   FjsValue closure, uint32_t argc,
                   const FjsValue *argv, FjsValue *out) {
    FjsValue slots[4];
    FjsFrame frame;
    slots[0] = this_value;
    slots[1] = closure;
    slots[2] = FJS_UNDEFINED;
    slots[3] = FJS_UNDEFINED;

    frame.prev = ctx->frames;
    frame.slots = slots;
    frame.slot_count = 4;
    frame.pc = 0;
    frame.code = ctx->current_code; /* 示意：实际由闭包取得 */
    frame.closure = closure;
    ctx->frames = &frame;

    /* 分配结果必须立即写入已登记的槽。 */
    if (fjs_new_object(ctx, &slots[2]) != FJS_OK)
        goto done;
    slots[3] = slots[2];
    *out = slots[3];

    ctx->frames = frame.prev;
    return FJS_OK;

done:
    ctx->frames = frame.prev;
    return FJS_THROW;
}
```

上例是 ABI 示意。分配失败示意为跳转到 done；实际实现需要保存并返回原始终止状态。挂起的协程会把帧内容复制到堆对象后再注销原生栈上的影子帧。

**根集合包括：**

1. Isolate 的 Realm 内建物、全局对象、驻留强引用；
2. 所有活动影子帧，以及帧引用的 CodeObject 和闭包；
3. 挂起的生成器、async 函数和 Promise 微任务队列；
4. pending exception、宿主 Persistent 句柄；
5. 正在编译或加载、尚未发布的 CodeObject；
6. Minor GC 使用的分代记忆集。

**编译与编写规则：**

- 函数入口初始化全部槽后再链接帧。未使用的槽保存 undefined，GC 不会把任意整数误认为指针。
- 每次返回、抛出和终止都按后进先出顺序注销帧。生成 C 只使用一个或多个明确的退出块完成注销。
- 禁止把可能分配的运行时调用作为另一个调用的嵌套实参。C 不规定实参求值顺序，例如 `f(ctx, alloc_a(), alloc_b())` 中先算出的临时值可能未登记。代码生成器把每个中间结果单独写入影子槽。
- 运行时分配函数通过输出根槽返回对象；分配之前，所有仍需使用的输入都已在根中。
- 调用者的实参数组必须位于调用者的影子槽内。嵌套调用保持调用者帧有效。
- C++ 运行时内部使用 RAII 的 HandleScope 和 Local，底层登记到同一根链。跨回调保存的宿主引用使用 Persistent 句柄。原始 C++ 对象指针只能在不会触发 GC 的短区间内使用。
- CodeObject 的常量池由 GC 追踪。帧中的 `code` 指针必须对应可追踪的堆对象；示意代码中的裸指针在实现时改为可追踪的 CodeObject 引用。
- 初期在整个函数存活期间扫描所有槽，并在值死亡后将其清为 undefined，避免无谓延长生命周期。优化后再为每个安全点生成存活位图；位图也是普通数据，TCC 同样可以生成。
- LLVM 可以把未逃逸且不跨安全点的值保存在原生寄存器中。任何跨越安全点仍存活的堆引用，必须在安全点之前写回影子槽。若未来移动对象，安全点之后必须从影子槽重新读取，且所有根都要可更新。
- 生成代码的调试构建可在安全点校验帧链；GC stress 模式下每次安全点都执行 GC，从而尽早暴露漏登记的根。

**安全点插入策略：**

- 每次可能分配堆对象的操作，包括字符串拼接、闭包创建、装箱、属性扩容；
- 函数入口和可能执行用户代码的调用、转换、getter/setter；
- 循环回边，用于长循环中的增量 GC、中断和终止检查；
- 生成器恢复、async 恢复，以及 Job 边界。

安全点之前，编译器同步当前 PC 和所有活跃引用。循环回边先检查一个轻量的 GC/中断标志，未置位时不进入慢路径。分配慢路径根据堆预算触发 GC。

不在以下区间执行 GC：对象刚分配但字段尚未初始化、Shape 转移过程中、写屏障内部、迭代器内部只持有裸指针的区间。需要多步完成的分配先把每个新对象登记到根，再进行下一次分配。宿主可以进入短暂的 NoGCScope；调试模式下若在其中触发 GC 则断言失败。

内存达到硬上限时，先执行完整 GC；仍不足则抛出可控的内存错误并终止当前执行。预留少量应急内存用于构造错误，避免递归分配失败。

### 3.4 弱引用与终结

**WeakMap。** WeakMap 具有 ephemeron 语义：

- WeakMap 本身不可达时，其条目不再追踪。
- WeakMap 可达且键可达时，对应的值可达。
- 值指回键本身，不会因此让键和值继续存活。
- 一个条目的值可能使另一个条目的键变为可达，因此要迭代处理到不动点。

算法：强标记暂时结束后，遍历可达 WeakMap。对于尚未处理、且键已被标记的条目，标记其值并继续普通强标记；重复直到没有新对象被标记。可以使用按键索引的待处理表减少重复全表扫描。最后删除键不可达的条目。跨代时，老年代 WeakMap 中指向新生代键或值的条目要纳入 Minor GC 的 ephemeron 处理，不能把弱键简单变成强根。

**WeakSet。** 只弱引用成员；成员不可达时删除条目。

**WeakRef。** `deref()` 对已清除目标返回 undefined。按照 ECMAScript，创建 WeakRef 或成功 deref 后，目标至少要保留到当前 Job 结束，由 Isolate 的 KeepDuringJob 列表保存，Job 结束时清空。

**FinalizationRegistry。** GC 发现已注册目标不可达后，把对应的 held value 放入待清理队列。注册表在目标存活期间必须保留 held value；unregister token 用于移除注册。清理回调作为后续宿主任务执行，不在标记或清除期间运行 JS。规范不保证清理回调一定执行，也不保证执行时间。

弱引用相关操作在增量标记终止阶段统一结算。JS 后续版本允许部分 Symbol 作为弱键；只有非全局注册的 Symbol 可以用于这些弱集合，具体范围以锁定的规范版本为准。

## 4. 标准 ECMAScript 兼容与工程红线

### 4.1 规范与 Test262

- 在 Phase 0 锁定一个 ECMA-262 版本和对应的 Test262 Git 提交，记录在测试清单中。升级规范或测试集单独提交，并报告通过率变化。
- 运行器支持 Test262 的 strict/non-strict、module、negative、async（`$DONE`）和 `includes` harness 文件。
- 提供 Test262 所需的宿主钩子，例如 `createRealm`、`detachArrayBuffer`、`gc`（按需）和 `print`；这些钩子只在测试宿主中启用。
- 统计口径：每个测试变体分别计数，明确区分通过、失败、跳过和超时。每个阶段给出两类比例：该阶段选定子集的通过率，以及全部锁定测试的累计通过率。
- 已通过的测试进入回归清单，任何后端都不得回退。跳过项必须带原因，不能通过扩大跳过范围提高通过率。
- 最终目标是在锁定版本上，核心 ECMA-262 测试全部通过；Intl（ECMA-402）单独统计。Annex B 的浏览器兼容语法也要纳入最终范围。

### 4.2 质量门禁

- **Sanitizers：** Linux 上用 ASan + UBSan 运行单元测试、GC stress 和 Test262 子集。生成的 C 在 GCC 下也应能以相同 sanitizer 编译；TCC 不支持同等插桩时，仍让其调用的 C++ 运行时接受检查。
- **fuzz_compile：** 对任意字节输入执行词法、语法和字节码验证。只允许成功或返回诊断，不允许崩溃、越界、泄漏或无限解析。
- **fuzz_differential：** 生成有界、确定性的 JS 程序，比较 FakeJS 各后端与固定版本的 Node/V8 或 QuickJS。比较返回值、错误类型和可观察输出。避开随机数、当前时间和实现相关的错误消息，或将其规范化。
- **GC 专项测试：** 环回收、闭包环境、异常路径注销帧、挂起协程、跨代引用、增量写屏障、ephemeron 链、弱引用 Job 内保留。调试 GC 结束后运行堆验证器。
- **基准：** 每次性能比较在同一台机器上交替运行修改前后版本，记录 CPU、编译器、后端、预热次数、中位数和波动。分别报告启动/编译时间与稳定执行吞吐，并单独报告 GC 总时间和最大停顿。
- **性能红线：** 基线稳定后，同机 A/B 中位数回退超过 10% 时先复测；复测仍超过阈值且不是测量噪声，则阻止合入。阈值变更必须单独说明。另与 QuickJS 和 V8 对照，形成趋势报告；初期不要求全面超过 V8。
- **跨平台：** Linux、macOS、Windows 构建和测试。新增语言特性必须同时补解释器测试和各可用 JIT 后端测试。

## 5. 自举（Self-Hosting）架构与路线

### 5.1 定义

FakeJS 的自举是指：用标准 JavaScript 编写的编译器运行在 FakeJS 自身上，能够把 FakeJS 编译器的源代码再次编译为可执行产物，并达到固定点。C++ 宿主继续提供 GC、堆、执行后端和最小运行时原语。自举编译器不依赖 Node.js API、DOM 或 FakeJS 私有语法。

Fakelua 的 `selfhost/src/` 包含 lexer、parser、semantic、bc_gen、codegen 和 driver，C++ 版本作为引导种子和差分基准保留。FakeJS 沿用这一分层。

### 5.2 Stage 0：C++ 宿主引擎

实现 C++ Runtime、GC、INTERP 和各 JIT 后端，以及运行自举编译器所需的核心 ES 语义。C++ 前端始终保留为引导种子和差分参考。自举编译器优先使用经典稳定语法（函数、对象、数组、Map、String、ES modules），减少对后期语言特性的依赖，但输出必须覆盖完整语言。

### 5.3 Stage 1：编译器前端自举

用标准 JS 在 `selfhost/src/` 编写 lexer、parser、作用域分析、字节码生成器和 C 代码生成器。C++ 版 FakeJS 编译并执行这份 JS 编译器，得到第一代自举编译器。

验证顺序与 Fakelua 一致：先逐 token 比较，再比较 AST 和接受/拒绝结果，然后比较字节码和 C 产物。不同前端可以产生不同但语义等价的代码；一旦确定规范化输出格式，就要求 C++ 种子与 JS 编译器在同一输入上输出逐字节一致的字节码和 C。JS 编译器生成的产物必须通过字节码验证器，或经过与 C++ 相同的 C ABI 生成约束。

### 5.4 Stage 2：双阶段定点验证与洁净室

定义 S 为 JS 自举编译器的完整源码，B 为字节码加载与执行宿主：

1. C++ 种子编译 S，得到产物 P1。
2. 在 FakeJS 运行时上执行 P1，编译同一份 S，得到 P2。
3. 执行 P2，再次编译 S，得到 P3。
4. 比较 P1、P2、P3 的规范化字节码、生成的 C 和模块清单，要求逐字节一致。

比较范围包含常量、函数表、源码映射等确定性元数据，不包含运行时间和绝对路径。产物序列化不写入时间戳；模块按规范化相对路径排序。

如果 C++ 种子与 P1 的实现存在差异，P1 和 P2 也可能不同；此时不能宣布通过，必须先消除差异。不能只检查 P2 与 P3，而忽略与种子的语义对照。

独立的 `Selfhost` CI 流水线：

- 静态构建 C++ 种子和运行时；
- 把运行时、P1 和所需源码复制到仓库之外的空目录；
- 在无网络、不调用 Node 或其他 JS 引擎的环境中完成 P1 → P2 → P3；
- 强制使用自举产物驱动测试，禁止回退到 C++ 前端；加入计数器，若调用了种子前端则失败；
- 在 INTERP、TCC、GCC、LLVM 上分别执行定点流程或验证同一产物的运行结果；
- 保存差异产物和哈希清单，失败时上传便于比较。

后期可以提供类似 Fakelua 的单文件自举发行包，内嵌运行时 SDK。

### 5.5 Stage 3：内建库自举

参考 V8 Torque 和 SpiderMonkey 的 self-hosted JS，将 `Array.prototype.*`、Promise、Map/Set 等逐步迁移到 `selfhost/builtins/`。

- C++ 保留对象创建、属性内部方法、原始类型转换、GC 和少量 intrinsic。自举内建库通过不暴露给用户全局对象的私有 intrinsic 调用这些原语。
- 内建函数必须符合标准的 length、name、属性描述符、this 行为和不可构造性（若规范如此规定）。
- 用户修改内建原型后，规范要求可见的用户回调仍必须发生；规范要求使用内部操作的地方不能误调用被用户覆写的方法。
- 迁移顺序：Array 的迭代类方法 → String 的部分高层方法 → Promise → Map/Set 的高层方法。底层 Map/Set 存储和 Promise 状态仍可由 C++ intrinsic 提供。
- 每次迁移一个函数，运行对应 Test262 和差分测试。交给多后端 JIT 优化后，性能不得突破既定红线。
- 启动时加载预编译的内建库字节码，避免每次启动重新解析全部内建库；预编译产物同样参与定点验证。
