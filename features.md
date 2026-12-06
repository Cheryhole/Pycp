# Features / Ideas

个人想法与待办列表。自由记录，无需格式。

## Todo

- [ ] 实现 Pythonic 的 f-string 功能
	`f"a = {a}, b = {obj1.b1()}"`
- [ ] 实现 `[ i for i in ...]`
	语法糖，实际为 `
	l = []
	for i in ...{
		l.append(i)
	}
	`
- [ ] 实现 `[ i for i in ... if ...]`
	语法糖，实际为 `
	l = []
	for i in ...{
		if ... {
			l.append(i)
		}
	}

- 支持 Type Hints
- [ ] 弱重载（按参数类型分派的同名函数/方法）—— 拟用 `functools.override` 风格装饰器
	目标：同名函数/方法可有多个「按参数类型」的实现；调用时按实参运行时类型（含子类）自动选中，用户无需在函数体内手写类型判断。
	示例（拟）：
		import pycp
		import functools

		@functools.override
		func f(x, y) { ... }              // 兜底 / 默认实现

		@f.bind(pycp.Integer, functools.AnyType)
		func f_int_any(x, y) { ... }

		@f.bind(pycp.List, None)
		func f_list_n(x, y) { ... }

		// 可以指定参数名称的类型
		@f.bind(x = pycp.String, y = pycp.String)
		func f_st2(x, y) { ... }

- 支持异常处理
好，方案定型为：try / catch / throw 三个软关键字 + try 调用点前缀（纯标记）+ try? / try! 糖。下面给你可以直接动工的实现规格。

> **实现状态（2026-12-06）：已落地，与本文构想存在以下差异**
>
> - 关键字为**硬关键字**（与 `let` 一致）：`try` / `catch` / `throw` 不可再作标识符。
> - 新增 `else` 子句（try 体正常结束时执行），**未实现 `finally`**；需要清理时写 `catch { cleanup(); throw }`。
> - 异常模型沿用既有 C++ `Pycp::Exception` 体系（未引入统一 `PycpThrow`）：`catch` 按 `error_name()` 名字匹配，`as e` 绑定 `ExceptionInstance`（`type` / `message` / `file` / `line`）。
> - `catch` 支持单类型名、`(A | B)` 联合与裸兜底；裸 `catch` 必须是最后一个子句。
> - `try` 前缀的操作数限定为 postfix 链（标识符/括号表达式 + `.` `[]` `()`），故 `try {` 恒为块形式。
> - 异常构造器集中在子模块 `pycp.exceptions`（`pycp.exceptions.ValueError` 等），旧的 `pycp.ValueError` 已移除；支持 `import pycp.exceptions` 与 `from pycp.exceptions import ValueError`（点号模块名为通用能力）。
> - 未捕获异常输出 Python 风格回溯：VM 逐帧含行号，AOT 为函数级（无行号）。详见 `docs/exceptions.md`。
一、最终语法规格
pycp
// 1. 块形式
try {
    let f = io.open("data.txt")
    risky(f)
} catch FileNotFoundError as e {
    io.print("missing: " + e.message)
} catch (ValueError | IndexError) as e {     // 联合匹配，可选
    io.print("data bad")
} catch {                                     // 裸 catch = 捕获一切
    io.print("unknown")
} else {
    cleanup()                                 // 可选；无异常时执行
}

// 2. throw
throw ValueError("bad input")     // 实例；传类则自动实例化（无参构造）
throw                             // 裸 throw：仅 catch 块内，重抛当前异常

// 3. 调用点前缀（可选、零语义、零运行时效果）
let data = try io.read(path)      // 纯标注：解析为透明节点，直接求值 operand
risky()                           // 不加也完全合法

// 4. 糖
let data = try? io.read(path)     // ≡ 捕获一切异常 → 整个表达式为 None
let cfg  = try! config.load()     // ≡ 异常 → 打印完整 traceback 后终止进程
词法/语法歧义处理（全部用软关键字 + 前瞻解决，不破坏现有标识符）：
场景 	判定 
try 后紧跟 {	块形式
try 后紧跟 ? / !	糖形式，再解析表达式
try 后是其他 token	前缀形式，operand 解析为 postfix 链（调用/属性/下标）
throw 后紧跟换行 / } / 关键字	裸 throw（重抛）
标识符 try/catch/throw	软关键字只在语句开头/期望位置识别，其他位置仍是普通标识符
finally 建议同样按软关键字处理；如果你坚持只有三个关键字，第一版可以先不做 finally，用 catch { cleanup(); throw } 手工模拟。
二、AST 节点
只加四个节点：
plain
TryStmt       { body, clauses: [(type|null, asName|null, body)], finallyBody|null }
ThrowStmt     { expr|null }              // null = 重抛
TryPrefixExpr { operand }                // try 前缀：透明，求值即 operand
TrySugarExpr  { kind: Q | Fatal, operand }
try? expr 与 try! expr 不要去糖成 TryStmt（会丢失"表达式上下文"的简洁性），VM 和 AOT 各自直接实现，各只有十几行。
三、VM 实现细节（利用你已有的架构红利）
3.1 统一抛出通道：一个 C++ 类型
cpp
class PycpThrow {
public:
    // 内部错误：懒构造 Pycp 侧实例（见性能节第 4 条）
    PycpThrow(Class* cls, const char* msg);
    // 用户 throw：直接持有实例
    PycpThrow(Handle<Exception> inst);
    Handle<Exception> instance;
    std::vector<TraceEntry> traceback;   // 懒格式化，见 3.3
    // flight 注册（GC 安全，见第五节）
};
所有内部错误抛出点从"抛各自 C++ 类型"改为抛 PycpThrow；内置异常类对象集中放在运行期全局 BuiltinClasses（g_builtins.TypeError 等），启动时初始化。从此内部错误与用户 throw 走完全同一条 unwind 路径，catch 不需要区分来源。
3.2 try/catch/finally 的执行核心（AST-walker 直接映射 C++）
AST-walker 解释器没有 PC，不需要 CPython 3.11 那种异常表——每个 TryStmt 的执行函数就是原生 try/catch，这正好契合你们的 RAII 资源模型：
cpp
Value execTry(TryStmt* n) {
    bool handled = false;
    try {
        execBlock(n->body);
        handled = true;                       // 正常结束
    } catch (PycpThrow& e) {
        if (auto* c = match(n->clauses, e.instance)) {
            pushCurrentException(e.instance); // 支撑裸 throw 与 __context__
            try {
                if (c->asName) bind(c->asName, e.instance);
                execBlock(c->body);
                handled = true;
            } catch (...) {                   // catch 块内二次抛出
                chainContext(currentException()); // e 成为新异常的 __context__
                popCurrentException();
                runFinally(n);                // finally 抛错则覆盖，语义同 Python
                throw;
            }
            popCurrentException();
        } else {
            try { runFinally(n); } catch (...) { chainContext(e.instance); }
            throw;                            // 未匹配：跑完 finally 继续传播
        }
    }
    runFinally(n);                            // 正常 / 已处理路径
    return None;
}
要点：
finally 只写一份执行逻辑，三条出口（正常、已处理、继续传播）都复用；
传播路径上 finally 里再抛 → 原异常成为新异常的 __context__（PEP 3134 语义，链式输出 During handling of the above exception...）；
match()：沿单继承链向上比较类指针，O(链长≈4)；联合类型 A | B 在解析期拆成有序子句即可；
pushCurrentException / popCurrentException 是一个 VM 状态栈（std::vector<Handle<Exception>>），裸 throw 取栈顶，出块自动弹出——异常安全靠 RAII guard 包。
3.3 traceback：VM 帧栈 RAII 守卫
解释器本来就有 Environment/调用栈（recursion 基准里的开销来源）。给每次函数调用的执行入口加一个守卫：
cpp
struct FrameGuard {
    Frame* f; PycpThrow* flying = nullptr;
    ~FrameGuard() {
        if (auto e = std::uncaught_exceptions())   // C++17
            g_vm.frames.appendTracebackToFlying(f); // {func, file, line}
        g_vm.frames.pop();
    }
};
抛出时才追加条目，零抛出时零成本；
条目只存结构化数据：{const char* func, const char* file, int line}（名字/文件做 intern，复用 AOT 常量池的思路），16 字节一条；格式化字符串推迟到打印时；
递归保护顺手加上：解释器栈深度限制（如默认 1000，可 -X recursionlimit= 调），这同时保护 C++  unwinding 不爆原生栈——做异常机制前就该有，现在必须补。
3.4 try? / try! 的 VM 实现
cpp
Value execTrySugar(TrySugarExpr* n) {
    try {
        return eval(n->operand);
    } catch (PycpThrow&) {
        if (n->kind == Q) return None;
        // Fatal：打印 traceback（触发懒格式化）→ 置解释器退出标志
        printFatalTraceback(currentFlight());
        g_vm.exit = 1;
        return None;  // 交给主循环收尸
    }
}
保存/恢复 currentException 栈的 RAII guard 别忘了，保证 try? 吞掉异常后外围状态干净。
四、AOT 生成细节
你们的约束是"C++ 异常不过 extern "C""，但生成代码本身是 C++——文档里 PycpCapi.hpp 的 RAII Handle 本来就会把错误码 rethrow 成 C++ 异常。所以：
cpp
// pycp:  try { risky(x) } catch TypeError as e { g(e) } finally { h() }
// gen:
try {
    Pycp::Capi::Handle r(Pycp::Call(risky, x));   // 出错即抛 PycpThrow
} catch (PycpThrow& _e) {
    if (Pycp::IsInstance(_e.instance, g_mod.TypeError)) {
        auto e = _e.instance;
        Pycp::Call(g, e);
    } else {
        h();          // finally
        throw;
    }
}
h();                  // 正常/已处理路径的 finally
TryStmt → 原生 try/catch，匹配生成一串 IsInstance（给内置类预分配整数 tag，生成 instance->cls->tag == N || IsAncestor(...) 的短链）；
throw expr → throw PycpThrow(instance)；
try? expr → 运行时头文件（非 CAPI）提供一个模板 helper，生成代码保持零样板：
cpp
Handle data = Pycp::TryOrNone([&]{ return eval_operand(); });   // 内部 try/catch → None
Handle cfg  = Pycp::TryOrFatal([&]{ return eval_operand(); });  // 内部 catch → print + abort
CAPI 边界不变：extern "C" 处仍只走 Pycp_Result 错误码，异常在生成代码侧转成 C++ 异常、回到 CAPI 前转回。
五、GC 安全（必须做，一处都不能少）
飞行中的异常是 mark-sweep 的唯一危险点：C++ 异常对象不受 GC 管理，若实例只被它引用，标记阶段扫不到就会回收正在传播的异常。
方案：PycpThrow 构造/析构时维护一个全局 flight 注册表（RAII，异常对象被拷贝/移动也要处理，建议构造时注册、~PycpThrow 注销），GC 的 mark 根集合里加一项：扫描注册表中所有 instance + 它们 traceback 里的字符串。条目极少（通常 1 个），成本可忽略。
六、性能优化清单（按收益排序）
全程表驱动 unwinding，禁止 setjmp/longjmp。进入 try/catch 在现代 ABI 上 happy path 零成本；这同时是 VM 和 AOT 的策略。
热点路径保持"永不抛"原则并写进规范：Add/Sub/Mul/Div 的 exact-Integer fast path、__next__ 内联路径、属性访问快路径——这些代码路径里不允许出现可能抛出的调用，异常只留在慢速回退分支。这是你们 performance.md 既有成果的延伸。
StopIteration（迭代协议）用进程级单例：for 循环每次结束都要抛一次 StopIteration，若每次新分配实例就是给 mark-sweep 白送垃圾。预分配一个不可变单例（空 traceback、message 固定），catch 它也不需要任何字段。Java HotSpot 的 preallocated exceptions、Lua 的哨兵值都是同类思路。这是异常机制落地后最大的真实热点。
内部错误懒实例化：PycpThrow(Class*, msg) 不构造 Pycp 侧对象，仅在首次被读取（catch 的 as e 绑定 / 打印）时 materialize。大量"抛出即被某个外层 catch 掉"的错误不再产生堆分配。
traceback 三重惰性：① 只在抛出时收集结构化条目；② 字符串格式化推迟到打印；③ 提供 -X no-traceback 开关（服务端/基准场景直接关掉收集，守卫里一个 bool 检查）。
匹配用整数 tag：给内置类分配单调递增 tag（uint32），类对象缓存"祖先 tag 有序数组"；catch 匹配 = 二分或线性扫 4~5 个整数。比指针链遍历还快，且 AOT 生成代码里可常量折叠。
try 前缀零代码生成：TryPrefixExpr 在 VM 里就是直接 eval，在 AOT 里生成与不加完全相同的代码——它不进运行时，不进符号表，不进 traceback。为将来 linter 预留 AST 字段即可。
AOT landing pad 局部性：不含 try/catch 的生成函数不产生 personality routine 元数据；含 try 的函数把 try 块尽量收紧（文档里给用户这条性能建议：hot 循环别套大 try，把 try 挪到循环外只做一次）。
catch (A | B) 解析期拆成有序子句，运行期没有任何联合类型结构。
递归限制（第 3.3 条）同时是异常安全阀：限制解释器栈深，保证 C++ unwinding 不会二次爆栈。
基准验证（把这三项加回临时 bench harness，对齐 performance.md 的既有格式）：
基准 	目标 
try_hot：热循环内 try/catch 但循环体不抛	与无 try 版本差异 < 2%（验证零成本）
unwind_deep：深度 200 的调用链末端抛出并捕获	记录绝对值，作为回归基线
iteration（现有）：对比 StopIteration 单例前后	应观察到可测量的改善
七、收尾事项
测试矩阵（补进 testing.md 套件）：嵌套 try、catch 匹配顺序与继承、finally ×（正常/异常/return/break/continue/再抛）的 3×4 组合、跨函数/闭包/方法/__call__ 传播、try? 吞异常后外围 currentException 干净、裸 throw 在 catch 外 = 编译错、AOT 全用例同步生成验证（吸取 loop { break value } 生成器漏网的教训）。
诊断格式：顶层未捕获 → 完整 traceback（逐帧 File "...", line N, in func + 链式 During handling of the above exception...），无源码时退回两行格式；try! 的 fatal 输出走同一渲染路径。
文档：新增 exceptions.md；README 的 feature index、"最重要的差异"、diagnostics 节同步更新；argparse.md 里"Pycp 没有 raise/SystemExit"那句话要改写——有了异常后 argparse 的错误出口应该改成 throw + 用户可 catch。
实现顺序建议：第五节 GC 注册表 → 3.1 统一 PycpThrow + 内置类重挂载 → 3.2/3.4 语句与糖 → 3.3 帧守卫 + traceback → AOT → 基准。GC 和统一抛出通道是所有后续工作的地基，必须先做扎实。

## Ideas

- 支持更语义化的运算符表达，例如 `equals` `is greater than` `is not ...` 等
- 支持网络库
- 支持指定直接生成原生	C++，如 `Integer` -> `int64_t`， `func f(i, s) -> NoReturn` -> `void f(int64_t i, const std::string& s)`， `class obj{...}` -> `class obj{...};`
- 对 `of` 关键字添加更多应用（更加语义化）
- 为不需要返回值的场景做优化，提供无返回值的函数

## Done

中等:f-string(词法复杂度较高)
较大:Type Hints(先「解析+忽略」)。
独立/研究线:网络库(标准库工程)、原生 C++ 生成、语义化运算符。