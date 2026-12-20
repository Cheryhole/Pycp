# Pycp 优化路线图（原 features.md 审计报告）

状态说明：`Open` 未开始 / `Fixed` 已实现待完整回归 / `Verified` 已运行测试验证。
功能索引见仓库根目录 [features.md](../features.md)，文档总索引见 [README.md](README.md)。

| 项 | 状态 | 验证方式 |
| --- | --- | --- |
| 1. Map view 删除悬空指针与方法语义 | Verified | `tests/cases/map_view.pycp` 断言 |
| 2. `foreach_ref()` 强引用覆盖 | Verified | `tests/cases/gc_selftest.cpp` 动态属性环 / view 缓存环 |
| 3. Map view `clear`/方法删除语义 | Verified | `tests/cases/map_view.pycp` |
| 4. VM 未处理异常值栈清理 | Verified | `tests/cases/exception_safety.pycp` 实参求值中途抛异常 |
| 5. Map view 属性读取所有权 | Verified | `tests/cases/map_view.pycp`、代码审查 |
| 6. `Finalize()` 重入保护 | Verified | `tests/cases/gc_selftest.cpp` |
| 7. 模块编译 AST RAII | Verified | 构建通过，`bytecode_selftest.cpp` |
| 8. 属性钩子临时对象 RAII | Verified | 构建通过，`OwnedObject` 统一包装 |
| 9. Decimal/Float 规范统一 | Verified | `tests/cases/numeric_semantics.pycp` 断言 |
| 10. 测试断言化 | Verified | `tests/run.sh` |
| 11. GitHub Actions CI | Fixed | `.github/workflows/ci.yml` |
| 12. features.md 功能索引 | Verified | 本文件与 `features.md` 分工 |

---

我已定位到你的仓库：[`Cheryhole/Pycp`](https://github.com/Cheryhole/Pycp?utm_source=chatgpt.com)，当前检查的是 `main` 分支。

截至本次检查，最新提交是 `e8b2eb1`（2026 年 12 月 20 日），提交说明显示，你已经集中处理了上一轮提出的多个问题，包括 `MakeArgs` 异常安全、GC 重入保护、Map view 动态转发、Parser buffer RAII、字节码验证、Decimal/Float 比较语义，以及 AOT 与 VM 的行为一致性。

这次我会以仓库里的**实际代码**为准，不仅依据提交说明判断完成情况；检查范围也会扩展到运行时、编译器、AOT、模块加载、标准库、测试和文档。整个过程只读取，不会修改仓库。

初步核对后，可以确认上一轮最重要的几个缺口已经有了对应的代码修复：

- **VM 调用参数释放**：现在使用 `Extension::OwnedArgsGuard` 管理 `MakeArgs()` 的结果，异常退出时也能释放。
- **GC 重入**：新增 `Collecting / Finalizing` 阶段状态和 `PhaseGuard`，常规析构过程中再次调用 `Collect()` 会被拦截。
- **Map view 生命周期**：`NewView()` 对 owner 增加引用，视图析构时释放；新增了视图逃逸和 owner 生命周期测试。
- **Parser 错误清理**：增加了多种 Bison 语义值的 `%destructor`，覆盖了不少错误恢复时的 owning 值。

但“有修复代码”不等于“所有边界都已证明正确”。我正在继续检查这些改动的调用约定、异常路径和测试覆盖，尤其是 Map view 缓存的借用生命周期、Finalize 的重入路径，以及模块解析器状态是否真正复位。

我检查了 `Cheryhole/Pycp` 的 `main` 分支、最新提交、完整文件树，以及运行时、GC、VM、Map、Parser、字节码、ABI、AOT、模块加载、测试和文档等核心部分。

只读检查

单线程前提

仍有待修复问题

**检查基线**

- 仓库：[Cheryhole/Pycp](https://github.com/Cheryhole/Pycp?utm_source=chatgpt.com)
- 分支：`main`
- 最新提交：[`e8b2eb1`](https://github.com/Cheryhole/Pycp/commit/e8b2eb1beb5316eb96056bda744043abc4cec11d?utm_source=chatgpt.com)
- 提交时间：2026-12-20 11:54（新加坡时间）

先说结论：**这次提交的整改质量不错，上一轮的一些关键问题确实已经修复，但源码仍存在值得优先处理的生命周期、所有权和 GC 引用图问题。** 尤其是 Map view 的删除路径和 GC 的引用遍历，我认为不应该继续搁置。

下面区分已确认的问题、需要明确的语义，以及优化建议。此次是静态审查，没有在 GitHub 远程环境中执行构建或测试，因此不会把这些结论描述为动态复现结果。

# **一、需要优先修复的问题**

## **1. Map view 删除属性可能返回悬空指针**

P1 · 内存安全

相关代码：

- [`PycpMap.cpp`：Map::remove_item](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpMap.cpp?utm_source=chatgpt.com#L263-L274)
- [`PycpClass.cpp`：Instance::**get_attribute**](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpClass.cpp?utm_source=chatgpt.com#L460-L510)
- [`PycpClass.cpp`：Instance::**delete_attribute**](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpClass.cpp?utm_source=chatgpt.com#L925-L950)

当前实现：

```
Object* v = owner_->__get_attribute__(name);
if (v == nullptr) return nullptr;
owner_->__delete_attribute__(name);
return v;
```

问题在于：`Instance::__get_attribute__()` 对不同属性的返回所有权并不一致。

- 动态成员通常返回 Owned。
- 实例字段直接返回 `it->second`，属于 Borrowed。
- 绑定方法返回新创建的 BoundMethod，属于 Owned。
- 魔术方法可能返回 Borrowed。

而 `Map::remove_item()` 将这些情况统一当作 Owned。

**对于实例字段，这可能造成真实的 use-after-free：**

1. Map view 获取字段指针，但没有增加引用计数。
2. 删除属性时，owner 释放该字段持有的引用。
3. 如果这是最后一个引用，字段对象就会被销毁。
4. `remove_item()` 却把已经释放的指针返回给调用者。

例如：

```
class Box {
    func __initialize__(self) {
        self.payload = "hello"
    }
}

let b = Box()
let view = b.__map__()

let removed = view.remove("payload")
io.print(removed)
```

这里的字符串不是永久小整数，存在被删除后继续访问已释放对象的风险。

现有 `map_view.pycp` 测试删除的是 `a = 1`，小整数池中的对象不会像普通字符串一样被释放，因此没有覆盖这个问题。

**建议：**

- 统一属性读取的 Owned/Borrowed 契约。
- 删除前确保取得一个独立的强引用。
- 使用 RAII 管理临时返回值，保证删除操作抛异常时也能正确释放。
- 增加字符串、List、普通实例等非永久对象的删除测试。

这项我建议优先处理。

## **2. GC 的引用遍历没有覆盖所有强引用**

P1 · GC 正确性

这是本轮发现的另一个重要问题。

GC 使用 `foreach_ref()` 统计对象之间的内部引用，然后根据：

\\[ external(o)=refcount(o)-internal(o) \\]

判断对象是否仍有外部引用。

因此，**每个对象的&#x20;**`foreach_ref()`**&#x20;必须完整枚举它实际持有的所有强引用。**

但目前多个派生类重写 `foreach_ref()` 时，没有调用 `Object::foreach_ref()`，也遗漏了各自的一些强引用。

例如：

| 类型               | 当前遍历内容                 | 遗漏内容                     |
| ---------------- | ---------------------- | ------------------------ |
| Class            | `methods_`             | `parent_`、`members_`     |
| Instance         | `cls_`、`fields_`       | `members_`               |
| List             | 方法缓存、`items_`          | `members_`               |
| FixedList        | 方法缓存、`items_`          | `members_`               |
| Map              | 方法缓存、`owner_`、`items_` | `members_`、`view_cache_` |
| Module           | `namespace_`           | 需确认并覆盖独立的 `members_` 引用  |
| BytecodeFunction | `defaults_`            | 基类动态成员引用                 |

可对照：

- [Object::foreach_ref](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpObject.cpp?utm_source=chatgpt.com#L326-L331)
- [Class::foreach_ref](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpClass.cpp?utm_source=chatgpt.com#L366-L370)
- [Instance::foreach_ref](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpClass.cpp?utm_source=chatgpt.com#L980-L985)
- [List::foreach_ref](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpList.cpp?utm_source=chatgpt.com#L584-L590)
- [FixedList::foreach_ref](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpFixedList.cpp?utm_source=chatgpt.com#L368-L373)
- [Map::foreach_ref](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpMap.cpp?utm_source=chatgpt.com#L650-L658)
- [BytecodeFunction::foreach_ref](https://github.com/Cheryhole/Pycp/blob/main/src/vm/PycpBytecodeVM.cpp?utm_source=chatgpt.com#L1599-L1603)

这里尤其要关注两个问题。

**第一，动态属性可能导致循环引用无法回收。**

例如一个 Instance 的动态属性引用自身：

```
obj->__set_attribute__("self", obj);
```

对象的引用计数增加了，但 `Instance::foreach_ref()` 没有遍历 `members_`，GC 就无法正确识别这个内部引用。

结果是它可能被误判为拥有外部引用，从而永远无法作为不可达环回收。

**第二，Map view 缓存也是强引用。**

`view_cache_` 中的对象会在缓存失效或 Map 析构时执行 `Decref()`，说明它确实拥有这些对象的引用。

但 `Map::foreach_ref()` 没有遍历 `view_cache_`。

这会让 GC 的内部引用统计失真，可能造成循环引用无法回收或回收延迟。

**建议：**

建立一个统一的规则：

```
void Derived::foreach_ref(
    const std::function<void(Object*)>& visit
) {
    Object::foreach_ref(visit);

    // 再遍历当前类型自己的强引用成员
}
```

然后逐个类型补齐专属字段：

- Class：`parent_`、`methods_`。
- Instance：`cls_`、`fields_`。
- Map：`owner_`、`items_`、`view_cache_`、方法缓存。
- List / FixedList：元素和方法缓存。
- Module：模块命名空间及其他实际持有的成员。
- BytecodeFunction：默认参数及基类成员。

注意：只能遍历真正拥有引用的字段，不能把 Borrowed 指针错误地当成内部强引用。

这应该作为一次独立的 GC 引用图审计，而不是只补几个测试。

## **3. Map view 的 clear() 与方法成员存在语义冲突**

P1 · 功能正确性

相关代码：

- [Map::clear_items](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpMap.cpp?utm_source=chatgpt.com#L282-L294)
- [Instance::member_pairs](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpClass.cpp?utm_source=chatgpt.com#L889-L918)

当前 `member_pairs()` 会把实例的字段、动态成员和公开方法一起加入 Map view。

但是 `clear_items()` 会：

1. 调用 `keys()` 获取所有成员名。
2. 遍历所有键。
3. 对每个键调用 `owner_->__delete_attribute__()`。

问题是：**方法名虽然出现在 view 中，但它并不是实例可删除的数据属性。**

例如：

```
class Box {
    func __initialize__(self) {
        self.value = 1
    }

    func hello(self) {
        return "hello"
    }
}

let b = Box()
let view = b.__map__()

view.clear()
```

`hello` 会出现在 view 的键集合中，但 `Instance::__delete_attribute__()` 并不能像删除普通字段一样删除类方法。

因此，`clear()` 可能在删除部分字段后遇到方法名并抛出异常。

此外，`clear_items()` 使用裸 `FixedList* ks`，删除过程中抛异常时，`Decref(ks)` 也不会执行。

**建议明确语义：**

- Map view 可以读取方法，但方法是否允许删除？
- `clear()` 是清空实例数据字段，还是尝试清空所有可见成员？
- `remove()` 对方法名应返回什么结果？

我建议将数据属性和方法成员区分开来：

- 只读视图可以展示方法。
- 修改、删除、清空只操作允许修改的实例数据属性。
- 对不允许删除的成员给出明确异常。

## **4. VM 在未处理异常退出时，值栈缺少统一清理**

P1 · 异常安全

相关代码：

[PycpBytecodeVM.cpp：VM::execute](https://github.com/Cheryhole/Pycp/blob/main/src/vm/PycpBytecodeVM.cpp?utm_source=chatgpt.com#L530-L590)

以及 [异常传播路径](https://github.com/Cheryhole/Pycp/blob/main/src/vm/PycpBytecodeVM.cpp?utm_source=chatgpt.com#L1405-L1460)。

当前已经有：

- `OwnedArg`
- `RefVec`
- `OwnedArgsGuard`

这些改进是正确的。

但是 `execute()` 中的值栈仍然是：

```
std::vector<Object*> stack;
```

正常执行时，`RETURN`、`RETURN_NONE` 会释放剩余栈对象。

帧内捕获异常时，也会根据 Handler 保存的栈深度释放多余元素。

但是当异常没有被当前帧捕获时，代码会向外层抛出；最外层 catch 只补充异常信息和回溯，没有统一清理 `stack` 中剩余的对象引用。

`std::vector<Object*>` 自身析构只释放指针数组，不会对元素执行 `Decref()`。

因此，**未处理异常离开 VM 帧时，栈上尚未弹出的对象可能泄漏。**

另外，正常返回路径才显式调用 `Env::ReleaseFrame()`。异常退出时，`Environment` 析构虽然会释放局部变量，但如果闭包仍持有这个环境，未被捕获的局部槽位可能继续保留。

**建议：**

- 给 VM 值栈增加 RAII 清理守卫。
- 给 Frame 增加统一退出清理逻辑。
- 正常返回、帧内异常捕获、跨帧异常传播使用同一套所有权规则。
- 测试函数调用实参求值到一半时发生异常的情况，例如第一个实参已经入栈，第二个实参调用抛异常。
- 使用 LeakSanitizer 验证。

值得强调：上一轮的 `CALL` 非空 `call_args` 手动释放问题，当前已经使用 `OwnedArgsGuard` 修复，不再是待整改项。

# **二、其他仍有提升空间的地方**

## **5. Map view 的属性读取所有权不统一**

相关代码：

- [Map::**get_item**](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpMap.cpp?utm_source=chatgpt.com#L382-L405)
- [Map::copy_shallow](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpMap.cpp?utm_source=chatgpt.com#L445-L475)
- [Map::**string**](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpMap.cpp?utm_source=chatgpt.com#L547-L595)

当前 Map view 有几种不同的属性读取方式：

- `entries()` 对成员读取使用引用缓存。
- `lookup()` 对成员读取使用引用缓存。
- `__get_item__()` 直接调用 `owner_->__get_attribute__()`。
- `copy_shallow()` 也直接调用 `owner_->__get_attribute__()`。
- `__string__()` 同样直接调用 `owner_->__get_attribute__()`。

问题是不同对象类型的 `__get_attribute__()` 返回值所有权不一致。

例如 Instance 的方法访问会创建 Owned 的 BoundMethod，而普通字段可能是 Borrowed。

`copy_shallow()` 和 `__string__()` 对方法对象使用额外的 `Incref/Decref`，但对于已经是 Owned 的 BoundMethod，这种处理可能留下多余引用，造成泄漏。

**建议：**

建立唯一的属性读取接口，明确区分：

```
// 返回 Borrowed
Object* GetAttrBorrowed(...);

// 返回 Owned
Object* GetAttrOwned(...);
```

实际命名可以按你的 ABI 习惯调整。

然后让 Map view 的 `lookup()`、`__get_item__()`、`remove_item()`、`copy_shallow()` 和 `__string__()` 使用统一的所有权约定。

这比在每个函数里猜测返回值是否 Owned 更可靠。

## **6. Finalize 的重入保护还不完整**

相关代码：

[PycpManager.cpp：Finalize](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpManager.cpp?utm_source=chatgpt.com#L65-L110)

当前：

```
GC::PhaseGuard finalizing(GC::Phase::Finalizing);
(void)finalizing;
```

`PhaseGuard` 只有在 GC 当前处于 Idle 时才能进入新阶段。

但 `Finalize()` 并没有检查：

```
finalizing.entered()
```

如果在 GC 正在清扫时，某个析构或回调意外触发 `Finalize()`：

- `GC::Collect()` 会因为重入保护而直接返回。
- `PhaseGuard(Finalizing)` 也可能无法进入。
- 但后续代码仍然继续执行 `NativeExt_Finalize()` 等资源卸载操作。

这可能造成 GC 尚未结束，动态库就被卸载的风险。

虽然这是重入场景，不是正常运行路径，但既然当前已经专门加入了 GC 阶段保护，就应该把这个边界处理完整。

建议在 `Finalize()` 开始时确认当前阶段允许最终清理；如果不允许，应明确拒绝或延迟执行，而不是继续清理。

## **7. 模块编译过程的 AST 所有权仍可以改进**

相关代码：

[PycpModuleLoader.cpp](https://github.com/Cheryhole/Pycp/blob/main/src/loader/PycpModuleLoader.cpp?utm_source=chatgpt.com#L45-L120)

例如：

```
Node* ast = parsef(path);

auto* program = static_cast<Program*>(ast);
BC::Module module = Codegen::Compile(program);

delete ast;
return module;
```

如果 `Codegen::Compile()` 抛异常，`delete ast` 不会执行。

`compile_string()` 和 `compile_statement()` 也存在类似结构。

建议直接改成：

```
std::unique_ptr<Node> ast(parsef(path));

if (!ast) {
    throw Pycp::Exception("");
}

auto* program = static_cast<Program*>(ast.get());

BC::Module module = Codegen::Compile(program);
module.source_path = path;

return module;
```

这样即使编译阶段发生异常，AST 也能自动释放。

## **8. 自定义属性钩子的临时对象需要 RAII**

相关代码：

[Instance::**get_attribute**](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpClass.cpp?utm_source=chatgpt.com#L460-L510)

[Instance::**delete_attribute**](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpClass.cpp?utm_source=chatgpt.com#L925-L950)

例如：

```
Object* name_s = String::FromString(name);
Object* r = Extension::Invoke(hook, this, { name_s });
Decref(name_s);
```

如果 `Extension::Invoke()` 抛异常，`name_s` 就不会被释放。

删除属性钩子中也有类似写法。

这不是正常路径的问题，而是异常路径的资源管理问题。

建议统一使用 `OwnedArg` 或通用 `OwnedObject` RAII 包装器，避免在整个项目里反复出现相同模式。

# **三、数值语义还有一个没有完全明确的地方**

## **9. Decimal / Float 混合比较规则仍然存在文档不一致**

相关代码：

- [PycpDecimal.cpp](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpDecimal.cpp?utm_source=chatgpt.com#L90-L96)
- [Decimal::compare_double](https://github.com/Cheryhole/Pycp/blob/main/src/object/PycpDecimal.cpp?utm_source=chatgpt.com#L231-L250)
- [numeric_semantics.pycp](https://github.com/Cheryhole/Pycp/blob/main/tests/cases/numeric_semantics.pycp?utm_source=chatgpt.com#L85-L98)

目前代码使用：

```
std::snprintf(buf, sizeof(buf), "%.17g", d);
```

17 位有效数字可以保证 double 往返，但不保证是最短十进制表示。

而 `numeric_semantics.pycp` 中的注释仍将其描述为：

> 按 double 的最短往返十进制表示精确比较

这两个描述不一致。

我建议先确定 Pycp 的语言规范：

| 方案   | 比较方式                 | 特点              |
| ---- | -------------------- | --------------- |
| 方案 A | 按 double 的最短往返十进制表示  | 直观，十进制语义比较容易理解  |
| 方案 B | 按 double 的精确二进制数值比较  | 数值精度最明确，但需要精确转换 |
| 当前实现 | 按 `%.17g` 转换出的十进制数比较 | 可以往返，但不是最短表示    |

这不是简单改一个注释就能彻底解决的问题，因为它会影响：

- Decimal 与 Float 相等。
- 跨类型哈希合同。
- Map 数值键行为。
- 未来与 Python Decimal 语义的兼容程度。

另外，当前 `numeric_semantics.pycp` 主要打印结果，没有对这些边界作真正断言。建议补齐。

# **四、测试体系本身需要加强**

这是我认为当前项目非常值得投入的一项工作。

## **10. 很多新测试只是打印结果，没有断言结果**

相关文件：

- [tests/run.sh](https://github.com/Cheryhole/Pycp/blob/main/tests/run.sh?utm_source=chatgpt.com)
- [numeric_semantics.pycp](https://github.com/Cheryhole/Pycp/blob/main/tests/cases/numeric_semantics.pycp?utm_source=chatgpt.com)
- [map_view.pycp](https://github.com/Cheryhole/Pycp/blob/main/tests/cases/map_view.pycp?utm_source=chatgpt.com)
- [string_nul.pycp](https://github.com/Cheryhole/Pycp/blob/main/tests/cases/string_nul.pycp?utm_source=chatgpt.com)
- [integer_parse.pycp](https://github.com/Cheryhole/Pycp/blob/main/tests/cases/integer_parse.pycp?utm_source=chatgpt.com)
- [gc_lifecycle.pycp](https://github.com/Cheryhole/Pycp/blob/main/tests/cases/gc_lifecycle.pycp?utm_source=chatgpt.com)
- [exception_safety.pycp](https://github.com/Cheryhole/Pycp/blob/main/tests/cases/exception_safety.pycp?utm_source=chatgpt.com)

当前 `run_vm()` 的核心判断是：

- 进程退出码为 0。
- 输出中存在指定的 `PASS` 字符串。

但是多个新测试文件只是打印计算结果，最后无条件打印 `PASS`，并没有检查前面的结果是否符合预期。

例如，数值溢出测试中，如果某个运算没有正确抛出异常，代码会打印 `NOT caught`，但只要最终打印了 `NUMERIC SEMANTICS PASS`，测试脚本仍可能认为它通过。

目前 `equality_semantics.pycp` 已经有 `check()` 断言辅助函数，这个方向是对的。

**建议把其他测试也改成断言式测试。**

例如：

```
func check(cond: Boolean, message: String) {
    if (cond == False) {
        throw RuntimeError("TEST FAILED: " + message)
    }
}

check(9007199254740993 > 9007199254740992.0,
      "integer float precision")

check(pycp.Decimal("1.0") == pycp.Decimal("1.00"),
      "decimal equality")

io.print("NUMERIC SEMANTICS PASS")
```

具体异常类型可以按项目现有测试约定调整。

## **11. 目前没有看到 GitHub Actions 自动测试工作流**

我检查了当前仓库文件树：

- 没有 `.github/workflows` 工作流文件。
- 当前提交没有对应的 GitHub Actions 工作流运行记录。

这意味着当前提交虽然增加了测试，但无法从 GitHub Actions 结果确认这些测试已经自动运行。

建议建立 CI，至少包括：

1. Linux Debug 构建。
2. Linux Release 构建。
3. `tests/run.sh`。
4. AOT Debug 等价性测试。
5. AddressSanitizer / UndefinedBehaviorSanitizer。
6. LeakSanitizer（平台支持时）。

单线程运行模型完全不影响这些 CI 工作。

# **五、文档结构出现了回退**

## **12. features.md 已经不再是功能索引**

这是一个比较明显的文档问题。

最新提交修改了 `features.md`。

原先它是一个简短的功能索引，指向 `docs/README.md`。现在它被替换成了《Pycp 单线程优化与下一步工作计划》。

当前文件还保留着已经过时的内容，例如：

- 仍然把 `invoke_call()` 的 `call_args` 手动释放列为待修复 P0。
- 但最新源码已经使用 `OwnedArgsGuard` 修复了这个问题。
- 仍然保留此前构建环境缺少 Bison/Flex 的阶段性说明。

也就是说，**文档与最新源码的状态已经不一致**。

建议：

- 将当前优化计划移动到 `docs/roadmap.md` 或 `docs/engineering-plan.md`。
- 恢复 `features.md` 的功能索引职责。
- 为整改项增加 `Open / Fixed / Verified` 状态。
- 只有真正运行测试并通过的项目才能标记为 `Verified`。

# **六、已经完成得比较好的部分**

并不是所有模块都有问题。以下几项本次确认有实质性进展。

| 模块                  | 当前判断                                                       |
| ------------------- | ---------------------------------------------------------- |
| VM CALL 参数所有权       | `OwnedArgsGuard` 已补上                                       |
| GC 重入               | 已有 `PhaseGuard`，但引用图遍历仍不完整                                 |
| Map view owner 生命周期 | `NewView()` 已持有 owner 强引用                                  |
| Parser              | 已有 `ParseContextGuard`、`ScanBufferGuard` 和大量 `%destructor` |
| Bytecode            | SectionReader、Opcode、索引、LEB128 和模块结构验证明显加强                 |
| Numeric             | 已集中数值比较与哈希辅助逻辑                                             |
| Equality            | 已加入递归比较保护、NaN 优先和统一比较入口                                    |
| AOT                 | 新增 Debug/Release 诊断模式和等价性测试目标                              |
| Exception           | 增加内置异常继承关系和用户异常继承支持                                        |

尤其是 Parser：本次看到的 `parse()` 已经使用上下文守卫和扫描缓冲区守卫，并在解析错误后释放部分 AST。上一轮对连续解析状态恢复的担忧已经有明显改善，不应再简单认定为未修复。

# **七、下一步建议的执行顺序**

我建议不要继续大范围增加语言特性，先把运行时底层的几个关键问题收敛。

**第一阶段：先修复正确性和生命周期问题**

最高优先级

- 修复 `Map::remove_item()` 返回悬空指针的问题。
- 完整审计所有 `foreach_ref()`，补齐强引用和基类成员。
- 修复 Map view 对方法成员的删除、清空语义。
- 给 VM 执行栈增加异常退出清理守卫。\

  **第二阶段：统一所有权约定**

高优先级

- 统一属性读取的 Owned/Borrowed 契约。
- 修复 Map view 方法读取、复制和字符串化的引用管理。
- 修复自定义属性钩子的异常路径泄漏。
- 为模块编译 AST 使用 RAII。
- 完善 Finalize 的重入处理。\

  **第三阶段：明确语言规范**
- 确定 Decimal/Float 混合比较规则。
- 确保相等值具有一致哈希。
- 更新 `features.md` 和数值语义文档。\

  **第四阶段：测试与性能验证**
- 将打印式测试改为断言式测试。
- 增加 Map view 非永久对象删除测试。
- 增加动态属性循环引用 GC 测试。
- 增加 VM 异常退出时的泄漏测试。
- 建立 GitHub Actions。
- 使用 ASan、UBSan、LSan 验证。
- 建立独立 Benchmark。

## **八、还可以继续做的性能优化**

在正确性问题修复之后，我认为有几个方向值得研究：

| 模块       | 优化方向                               | 预期价值             |
| -------- | ---------------------------------- | ---------------- |
| Map view | 减少反复创建 `member_pairs()` 和临时 vector | 减少分配和属性查找开销      |
| GC       | 使用迭代式标记，避免深对象图递归过深                 | 提高极深对象图的稳定性      |
| GC       | 完善引用遍历后，再评估减少热路径哈希查询               | 降低 `Decref()` 开销 |
| VM       | 减少临时 `FixedList` 和参数打包             | 降低函数调用成本         |
| String   | 评估拼接缓冲区和连续构造策略                     | 改善大量字符串拼接        |
| Bytecode | 优化指令分派和常量访问                        | 改善 VM 执行速度       |
| AOT      | 评估更多直接调用和内联优化                      | 降低运行时调用开销        |

这里需要特别说明：`Decref()` 中的 `g_tracked.count()` 虽然有哈希查询成本，但它目前承担了悬空指针防护作用。不能为了速度直接删除，应该先设计一个不会解引用已释放对象的安全替代方案。

# **最终判断**

我对当前 Pycp 的判断是：

**语言功能已经比较丰富，VM、AOT、对象模型和字节码体系也有了比较完整的结构；目前最需要投入的不是继续扩展语法，而是提高底层对象生命周期、GC 引用图和异常安全的可信度。**

尤其建议把下面三个问题放在最前面：

1. `Map::remove_item()` 的悬空指针风险。
2. 多个对象类型的 `foreach_ref()` 没有覆盖完整强引用。
3. VM 未处理异常退出时的值栈清理。

这三项处理好之后，再进行 Sanitizer 和完整回归测试，才能更有把握地判断当前运行时是否稳定。

本次没有对仓库进行任何写入、提交、分支操作或文件修改。

**下一步我建议直接针对这三个高优先级问题，整理一份逐文件、逐函数的修复方案和验收测试清单。**