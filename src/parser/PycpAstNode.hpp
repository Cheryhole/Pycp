#pragma once

#include <vector>
#include <string>
#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace Pycp::Ast {

// ============================================================
// 枚举定义
// ============================================================
enum class NodeType : uint16_t {
	PROGRAM = 0,
	STATEMENT = 1,
	ASSIGNMENT_STATEMENT = 2,
	RETURN_STATEMENT = 3,
	EXPRESSION_STATEMENT = 4,
	EXPRESSION = 5,
	UNARY_EXPRESSION = 6,
	BINARY_EXPRESSION = 7,
	FUNCTION_EXPRESSION = 8,
	CALL_EXPRESSION = 9,
	IDENTIFIER_EXPRESSION = 10,
	LITERAL = 11,
	INTEGER_LITERAL = 12,
	STRING_LITERAL = 13,
	NONE_LITERAL = 14,
	BOOLEAN_LITERAL = 15,
	IF_STATEMENT = 15,
	IF_BRANCH = 16,
	IMPORT_STATEMENT = 17,
	ATTRIBUTE_EXPRESSION = 18,
	CLASS_DEFINITION = 19,
	MEMBER_VARIABLE = 20,
	METHOD_DEFINITION = 21,
	MEMBER_ASSIGNMENT = 22,
	CLASS_EXPRESSION = 24,
	FROM_IMPORT_STATEMENT = 25,
	LIST_LITERAL = 26,
	INDEX_EXPRESSION = 27,
	LOOP_STATEMENT = 28,      // 原 REPEAT_STATEMENT（`repeat if` 更名为 `loop if`），编号不变
	BREAK_STATEMENT = 29,
	FOREACH_STATEMENT = 30,
	DELETE_STATEMENT = 31,
	MAP_LITERAL = 32,
	FLOAT_LITERAL = 33,
	DECIMAL_LITERAL = 34,
	LOOP_EXPRESSION = 35,     // `loop { ... }` 无限循环表达式（值 = break 的值）
	MATCH_EXPRESSION = 36,     // `match <scrutinee> { pattern => rhs }`
	CONTINUE_STATEMENT = 37,   // `continue`：跳到当前最内层循环的下一轮
	TYPE_HINT = 38,            // 注释性类型标注（不进入 Codegen）
	ELLIPSIS_LITERAL = 39,     // `...` 字面量
	LET_STATEMENT = 40,        // `let x [: T] [= v]` 变量声明
	TRY_STATEMENT = 41,        // `try { } catch ... [else { }]`
	THROW_STATEMENT = 42,      // `throw <expr>` / 裸 `throw`（重抛）
	TRY_EXPRESSION = 43,       // `try <postfix>` / `try? <postfix>` / `try! <postfix>`
	TRY_CLAUSE = 44,           // try 的单个 catch 子句
	FSTRING_LITERAL = 45,      // `f"..."` / `F"..."` 字面量（片段列表）
	FIXED_LIST_LITERAL = 46,   // `#[...]` FixedList 字面量
	COMPARISON_CHAIN_EXPRESSION = 47 // Python 风格链式比较（中间操作数只求值一次）
};

enum class UnaryOp : uint16_t {
	UMINUS = 0,
	NOT = 1   // 逻辑取反（not / !）
};

enum class BinaryOp : uint16_t {
	PLUS = 0,
	MINUS = 1,
	MULTIPLY = 2,
	DIVIDE = 3,
	POWER = 4,  // 乘方（**）
	// 比较运算符（用于条件表达式）
	LESS_THAN = 5,
	GREATER_THAN = 6,
	LESS_EQUAL = 7,
	GREATER_EQUAL = 8,
	EQUAL = 9,
	NOT_EQUAL = 10,
	// 成员测试 `value in container`：左操作数为 value、右操作数为 container
	// （与其它比较一致，左/右字段语义即字面顺序）。
	IS_IN = 11,
	// 逻辑或（`or`，短路）：左真取左、否则取右
	LOGICAL_OR = 12,
	// 逻辑与（`and`，短路）：左假取左、否则取右
	LOGICAL_AND = 13,
	// 左移（`<<`）/ 右移（`>>`）：经 ABI 分发到 __left_shift__ / __right_shift__
	LSHIFT = 14,
	RSHIFT = 15,
	BIT_OR = 16,
	BIT_XOR = 17,
	BIT_AND = 18
};

// ============================================================
// 基类 Node
// ============================================================
struct Node {
	int lineno = -1;
	virtual ~Node() = default;
	virtual NodeType get_type() const = 0;
	virtual std::string to_string() const = 0;
};

// ============================================================
// Expression 基类
// ============================================================
struct Expression : Node {
	~Expression() override = default;

	NodeType get_type() const override { return NodeType::EXPRESSION; }
	std::string to_string() const override { return "<Expression>"; }
};

// ============================================================
// Statement 基类
// ============================================================
struct Statement : Node {
	~Statement() override = default;

	NodeType get_type() const override { return NodeType::STATEMENT; }
	std::string to_string() const override { return "<Statement>"; }
};

// ============================================================
// 装饰器列表辅助（@decorator 语法糖，支持叠加多个装饰器）
// ============================================================
//   列表按源码【自上而下】的顺序保存装饰器表达式；nullptr 或空列表表示无装饰器。
//   应用语义与 Python 一致：最靠近被装饰对象（列表末尾）的装饰器最先应用。
inline bool has_decorators(const std::vector<Expression*>* decorators) {
	return decorators != nullptr && !decorators->empty();
}

// 拼接装饰器前缀（如 "@a @b "），无装饰器时返回空串（供 to_string 使用）。
inline std::string decorators_prefix(const std::vector<Expression*>* decorators) {
	if (!has_decorators(decorators)) return "";
	std::string out;
	for (const Expression* d : *decorators) {
		out += "@" + d->to_string() + " ";
	}
	return out;
}

// ============================================================
// Program 节点
// ============================================================
struct Program : Node {
	std::vector<Statement*>* statements;

	Program() = default;
	explicit Program(std::vector<Statement*>* stmts);
	~Program() override;

	NodeType get_type() const override { return NodeType::PROGRAM; }
	std::string to_string() const override;

	void append(Statement* stmt);
};

// ============================================================
// TypeHint 节点（纯 AST 元数据，Codegen 完全忽略）
// ============================================================
enum class TypeHintKind : uint16_t {
	Name = 0,
	Attribute,
	String,
	Ellipsis,
	Subscript,
	Union
};

struct TypeHint : Node {
	TypeHintKind kind;
	std::string text;
	std::vector<TypeHint*>* arguments;

	TypeHint(TypeHintKind k, std::string t, int line = -1,
	         std::vector<TypeHint*>* args = nullptr)
		: kind(k), text(std::move(t)), arguments(args) { lineno = line; }
	~TypeHint() override;

	NodeType get_type() const override { return NodeType::TYPE_HINT; }
	std::string to_string() const override;
};

// `let x [: T] [= v]`：变量声明。
//   value 为 nullptr 表示省略初值，运行期绑定全局默认 Object 单例；
//   type_hint 为 nullptr 表示无类型标注（标注本身仅作元数据，不校验）。
struct LetStatement : Statement {
	std::string* name;
	TypeHint* type_hint;
	Expression* value;

	LetStatement(std::string* n, TypeHint* hint, Expression* v, int line = -1)
		: name(n), type_hint(hint), value(v) { lineno = line; }
	~LetStatement() override;

	NodeType get_type() const override { return NodeType::LET_STATEMENT; }
	std::string to_string() const override;
};

// ============================================================
// 异常处理：try / catch / throw
// ============================================================
// catch 子句：`catch <types> [as <name>] { ... }`。
//   type_names 为 nullptr 或空列表表示裸 catch（捕获一切，必须是最后一个子句）；
//   仅保留类型名末段（`pycp.ValueError` → `ValueError`），匹配按名字进行。
//   as_name 为 nullptr 表示不绑定异常对象。
struct TryClause : Node {
	std::vector<std::string*>* type_names;
	std::string* as_name;
	Program* body;

	TryClause(std::vector<std::string*>* types, std::string* as,
	          Program* b, int line = -1)
		: type_names(types), as_name(as), body(b) { lineno = line; }
	~TryClause() override;

	NodeType get_type() const override { return NodeType::TRY_CLAUSE; }
	std::string to_string() const override;
};

// try 语句：body 为受保护块；clauses 至少 1 个 catch；
// else_body 为 nullptr 表示无 else（无异常时才执行，其内异常不被本 try 捕获）。
struct TryStatement : Statement {
	Program* body;
	std::vector<TryClause*>* clauses;
	Program* else_body;

	TryStatement(Program* b, std::vector<TryClause*>* cls, Program* else_b,
	             int line = -1)
		: body(b), clauses(cls), else_body(else_b) { lineno = line; }
	~TryStatement() override;

	NodeType get_type() const override { return NodeType::TRY_STATEMENT; }
	std::string to_string() const override;
};

// throw 语句：value 为 nullptr 表示裸重抛（仅 catch 块内合法，
// 由 Codegen 在无活动异常时报告编译期错误）。
struct ThrowStatement : Statement {
	Expression* value;

	explicit ThrowStatement(Expression* v, int line = -1) : value(v) { lineno = line; }
	~ThrowStatement() override;

	NodeType get_type() const override { return NodeType::THROW_STATEMENT; }
	std::string to_string() const override;
};

// 调用点异常糖 / 透明前缀（三者共用同一节点，用 kind 区分）：
//   PREFIX : `try f()`   —— 零语义，直接求值 operand
//   NONE   : `try? f()`  —— 捕获一切异常，表达式求值为 None
//   FATAL  : `try! f()`  —— 捕获一切异常，打印回溯后终止进程
enum class TryExprKind : uint16_t {
	PREFIX = 0,
	NONE = 1,
	FATAL = 2
};

struct TryExpression : Expression {
	TryExprKind kind;
	Expression* operand;

	TryExpression(TryExprKind k, Expression* op, int line = -1)
		: kind(k), operand(op) { lineno = line; }
	~TryExpression() override;

	NodeType get_type() const override { return NodeType::TRY_EXPRESSION; }
	std::string to_string() const override;
};

// ============================================================
// AssignmentStatement 节点
// ============================================================
struct AssignmentStatement : Statement {
	Expression* target;
	Expression* value;
	// 变量声明装饰器列表（@readonly x = expr 语法糖，可叠加），nullptr 表示无装饰器。
	std::vector<Expression*>* decorators;
	TypeHint* type_hint;
	// 声明语义标记：由语法糖（`func name(){}`）产生的赋值是变量声明，
	// 即使目标名尚不存在也应成功绑定；裸赋值 `x = v` 则为 false，
	// 运行期要求目标已声明（否则 NameError）。
	bool declaration = false;

	AssignmentStatement(Expression* t, Expression* v, int line = -1,
	                    std::vector<Expression*>* decos = nullptr,
	                    TypeHint* hint = nullptr);
	~AssignmentStatement() override;

	NodeType get_type() const override { return NodeType::ASSIGNMENT_STATEMENT; }
	std::string to_string() const override;
};

// ============================================================
// ReturnStatement 节点
// ============================================================
struct ReturnStatement : Statement {
	Expression* expression;

	explicit ReturnStatement(Expression* expr, int line = -1);
	~ReturnStatement() override;

	NodeType get_type() const override { return NodeType::RETURN_STATEMENT; }
	std::string to_string() const override;
};

// ============================================================
// ExpressionStatement 节点
// ============================================================
struct ExpressionStatement : Statement {
	Expression* expression;

	explicit ExpressionStatement(Expression* expr, int line = -1);
	~ExpressionStatement() override;

	NodeType get_type() const override { return NodeType::EXPRESSION_STATEMENT; }
	std::string to_string() const override;
};

// ============================================================
// UnaryExpression 节点
// ============================================================
struct UnaryExpression : Expression {
	UnaryOp op;
	Expression* operand;

	UnaryExpression(UnaryOp o, Expression* operand_, int line = -1);
	~UnaryExpression() override;

	NodeType get_type() const override { return NodeType::UNARY_EXPRESSION; }
	std::string to_string() const override;
};

// ============================================================
// BinaryExpression 节点
// ============================================================
struct BinaryExpression : Expression {
	BinaryOp op;
	Expression* left;
	Expression* right;

	BinaryExpression(BinaryOp o, Expression* l, Expression* r, int line = -1);
	~BinaryExpression() override;

	NodeType get_type() const override { return NodeType::BINARY_EXPRESSION; }
	std::string to_string() const override;
};

// ============================================================
// ComparisonChainExpression 节点（Python 风格链式比较）
// ============================================================
//   first    : 第一个操作数（求值一次）
//   ops      : 比较运算符列（与 operands 等长，至少 1 项）
//   operands : 后续操作数列；operands[i-1] 同时作为第 i 次比较的左操作数，
//              因此每个中间操作数只求值一次，且比较按短路顺序执行。
struct ComparisonChainExpression : Expression {
	Expression* first;
	std::vector<BinaryOp>* ops;
	std::vector<Expression*>* operands;

	ComparisonChainExpression(Expression* f, std::vector<BinaryOp>* o,
	                          std::vector<Expression*>* args, int line = -1);
	~ComparisonChainExpression() override;

	NodeType get_type() const override { return NodeType::COMPARISON_CHAIN_EXPRESSION; }
	std::string to_string() const override;
};

// ============================================================
// FunctionExpression 节点
// ============================================================

// 形参种类（与 Python 语义一一对应）：
//   Positional    普通形参（调用侧按位置或关键字传皆可）
//   VarPositional *args（收集多余位置实参为元组）
//   KeywordOnly   关键字-only 形参（写在 `*` / `*args` 之后，必须按关键字传）
//   VarKeyword    **kwargs（收集未匹配关键字实参为字典）
//   BareStar      裸 `*` 分隔标记（仅解析期内部使用，make_func_expr 会剔除，
//                 故 AST 消费方（codegen）永远看不到它）
enum class ParamKind { Positional, VarPositional, KeywordOnly, VarKeyword, BareStar };

// 形参项：参数名（owning string*）+ 可选默认值表达式（owning Expression*；
// nullptr 表示该形参无默认值）+ 形参种类。
// 仅支持移动、禁止拷贝（避免成员被重复释放）。
struct Param {
	std::string* name;
	Expression* default_value;
	TypeHint* type_hint;
	ParamKind kind;
	int line;              // 形参所在行（解析期校验的报错定位）

	Param(std::string* n, Expression* dv = nullptr,
	      ParamKind k = ParamKind::Positional, int ln = -1,
	      TypeHint* hint = nullptr)
		: name(n), default_value(dv), type_hint(hint), kind(k), line(ln) {}
	Param(const Param&) = delete;
	Param& operator=(const Param&) = delete;
	Param(Param&& o) noexcept
		: name(o.name), default_value(o.default_value), type_hint(o.type_hint),
		  kind(o.kind), line(o.line) {
		o.name = nullptr;
		o.default_value = nullptr;
		o.type_hint = nullptr;
		o.kind = ParamKind::Positional;
		o.line = -1;
	}
};

struct FunctionExpression : Expression {
	std::string name;
	std::vector<Param> params;
	Program* body;
	// 顶层函数装饰器列表（@decorator，可叠加），nullptr 表示无装饰器。
	// 仅用于顶层函数定义（func name(){}）；匿名函数/类内方法无此字段。
	std::vector<Expression*>* decorators;
	TypeHint* return_type_hint;

	FunctionExpression(std::vector<Param> p, Program* b,
	                   std::string n = "@anonymous", int line = -1,
	                   std::vector<Expression*>* decos = nullptr,
	                   TypeHint* ret_hint = nullptr);
	~FunctionExpression() override;

	NodeType get_type() const override { return NodeType::FUNCTION_EXPRESSION; }
	std::string to_string() const override;
};

// ============================================================
// CallExpression 节点
// ============================================================
struct CallExpression : Expression {
	Expression* callee;
	std::vector<Expression*> arguments;
	// 关键字实参（name = expr，源码顺序）；名字为 owning string*，
	// 值为 owning Expression*。位置实参恒在关键字实参之前（解析期已校验）。
	std::vector<std::pair<std::string*, Expression*>> keyword_arguments;

	CallExpression(Expression* callee_,
	               std::vector<Expression*> args, int line = -1,
	               std::vector<std::pair<std::string*, Expression*>> kwargs = {});
	~CallExpression() override;

	NodeType get_type() const override { return NodeType::CALL_EXPRESSION; }
	std::string to_string() const override;
};

// ============================================================
// IdentifierExpression 节点
// ============================================================
struct IdentifierExpression : Expression {
	std::string* name;

	explicit IdentifierExpression(std::string* n, int line = -1);
	~IdentifierExpression() override;

	NodeType get_type() const override { return NodeType::IDENTIFIER_EXPRESSION; }
	std::string to_string() const override;
};

// ============================================================
// Literal 基类
// ============================================================
struct Literal : Expression {
	~Literal() override = default;

	NodeType get_type() const override { return NodeType::LITERAL; }
	std::string to_string() const override { return "<Literal>"; }
};

// ============================================================
// IntegerLiteral 节点
// ============================================================
struct IntegerLiteral : Literal {
	std::string* value;

	explicit IntegerLiteral(std::string* v, int line = -1);
	~IntegerLiteral() override;

	NodeType get_type() const override { return NodeType::INTEGER_LITERAL; }
	std::string to_string() const override;
};

// ============================================================
// FloatLiteral 节点（1.23 / 0.34 等小数字面量，含 f/F 后缀形式）
// ============================================================
struct FloatLiteral : Literal {
	std::string* value;

	explicit FloatLiteral(std::string* v, int line = -1);
	~FloatLiteral() override;

	NodeType get_type() const override { return NodeType::FLOAT_LITERAL; }
	std::string to_string() const override;
};

// ============================================================
// DecimalLiteral 节点（d/D 后缀字面量：0.1d / 2d 等，value 保留
// 剥离后缀的原文文本，供 Decimal 按字符串精确构造）
// ============================================================
struct DecimalLiteral : Literal {
	std::string* value;

	explicit DecimalLiteral(std::string* v, int line = -1);
	~DecimalLiteral() override;

	NodeType get_type() const override { return NodeType::DECIMAL_LITERAL; }
	std::string to_string() const override;
};

// ============================================================
// StringLiteral 节点
// ============================================================
struct StringLiteral : Literal {
	std::string* value;

	explicit StringLiteral(std::string* v, int line = -1);
	~StringLiteral() override;

	NodeType get_type() const override { return NodeType::STRING_LITERAL; }
	std::string to_string() const override;
};

// ============================================================
// f-string 字面量节点（f"..." / F"..."）
// ============================================================
// 片段语义：按源码顺序交替出现「字面量文本」与「插值表达式」，例如
//   f"用户 {name} 年龄 {age}"
//   -> [text:"用户 ", expr:name, text:" 年龄 ", expr:age]
// 注意：{{ / }} 已在词法层解码为单个花括号，故文本片段中出现的 `{`/`}`
// 就是字面量花括号，无需二次处理。
struct FStringPart {
	bool is_text;          // true: text 有效；false: expr 有效
	std::string* text;     // owning（is_text 时）
	Expression* expr;      // owning（!is_text 时）
};

struct FStringLiteral : Expression {
	std::vector<FStringPart>* parts;   // owning

	explicit FStringLiteral(std::vector<FStringPart>* p, int line = -1);
	~FStringLiteral() override;

	NodeType get_type() const override { return NodeType::FSTRING_LITERAL; }
	std::string to_string() const override;
};

// ============================================================
// NoneLiteral 节点
// ============================================================
struct NoneLiteral : Literal {
	explicit NoneLiteral(int line = -1);
	~NoneLiteral() override = default;

	NodeType get_type() const override { return NodeType::NONE_LITERAL; }
	std::string to_string() const override;
};

// ============================================================
// EllipsisLiteral 节点（`...`）
// ============================================================
struct EllipsisLiteral : Literal {
	explicit EllipsisLiteral(int line = -1);
	~EllipsisLiteral() override = default;

	NodeType get_type() const override { return NodeType::ELLIPSIS_LITERAL; }
	std::string to_string() const override;
};

// ============================================================
// BooleanLiteral 节点（True / False 关键字字面量）
// ============================================================
struct BooleanLiteral : Literal {
	bool value;  // true 表示 True，false 表示 False

	explicit BooleanLiteral(bool v, int line = -1);
	~BooleanLiteral() override = default;

	NodeType get_type() const override { return NodeType::BOOLEAN_LITERAL; }
	std::string to_string() const override;
};

// ============================================================
// IfBranch 节点（单个条件分支：if / elif / else）
//   condition 为 nullptr 时表示 else 分支（无条件）
//   body     为大括号代码块对应的语句列表
//   is_elif  标记该分支是否为 elif（区别 if / elif 输出标签）
// ============================================================
struct IfBranch : Node {
	Expression* condition;
	Program* body;
	bool is_elif;

	IfBranch(Expression* cond, Program* b, int line = -1, bool elif = false);
	~IfBranch() override;

	NodeType get_type() const override { return NodeType::IF_BRANCH; }
	std::string to_string() const override;
	// 生成带关键字标签（if / elif / else）的分支字符串，indent 为前缀缩进
	std::string to_string(const std::string& indent) const;
};

// ============================================================
// IfStatement 节点（完整条件判断）
//   if_branch      必有的 if 分支
//   elif_branches  0..n 个 elif 分支（按书写顺序）
//   else_body      可选的 else 分支语句块（nullptr 表示无 else）
// 嵌套条件通过 body / else_body 内再包含 IfStatement 自然支持。
// ============================================================
struct IfStatement : Statement {
	IfBranch* if_branch;
	std::vector<IfBranch*>* elif_branches;
	Program* else_body;

	IfStatement(IfBranch* if_br,
	            std::vector<IfBranch*>* elif_brs,
	            Program* else_b,
	            int line = -1);
	~IfStatement() override;

	NodeType get_type() const override { return NodeType::IF_STATEMENT; }
	std::string to_string() const override;
};

// ============================================================
// ImportStatement 节点
// ============================================================
// import 语句：`import foo` 或 `import foo as bar`
//   module_name : 被导入的模块名（不含 .pycp 后缀）
//   alias       : 可选别名（as bar），无则 nullptr，此时绑定名为 module_name
struct ImportStatement : Statement {
	std::string* module_name;
	std::string* alias;

	ImportStatement(std::string* mod, std::string* al, int line = -1);
	~ImportStatement() override;

	NodeType get_type() const override { return NodeType::IMPORT_STATEMENT; }
	std::string to_string() const override;
};

// ============================================================
// FromImportStatement 节点（from module import a, b, ...）
// ============================================================
//   module_name : 被导入的模块名
//   names       : 导入的名称列表（含关键字 super/private/public，以字符串承载）
// 语义：加载模块；对普通标识符绑定模块属性，对关键字名（super/private/
// public）仅触发模块加载（它们本身是语言关键字，无需绑定）。
struct FromImportStatement : Statement {
	std::string* module_name;
	std::vector<std::string*>* names;

	FromImportStatement(std::string* mod, std::vector<std::string*>* ns, int line = -1);
	~FromImportStatement() override;

	NodeType get_type() const override { return NodeType::FROM_IMPORT_STATEMENT; }
	std::string to_string() const override;
};

// ============================================================
// AttributeExpression 节点（属性访问：obj.attr）
// ============================================================
// 用于 import 后的模块成员访问（如 mod_math.pi）。
//   target : 被访问的对象表达式
//   attr   : 属性名（标识符）
struct AttributeExpression : Expression {
	Expression* target;
	std::string* attr;

	AttributeExpression(Expression* t, std::string* a, int line = -1);
	~AttributeExpression() override;

	NodeType get_type() const override { return NodeType::ATTRIBUTE_EXPRESSION; }
	std::string to_string() const override;
};

// ============================================================
// ListLiteral 节点（列表字面量：[a, b, c]）
// ============================================================
//   elements : 元素表达式列表（可能为空，即 []）。
struct ListLiteral : Expression {
	std::vector<Expression*>* elements;

	explicit ListLiteral(std::vector<Expression*>* elems, int line = -1);
	~ListLiteral() override;

	NodeType get_type() const override { return NodeType::LIST_LITERAL; }
	std::string to_string() const override;
};

// ============================================================
// FixedListLiteral 节点（FixedList 字面量：#[a, b, c]）
// ============================================================
//   elements : 元素表达式列表（可能为空，即 #[]）。
//   语义与 ListLiteral 一致，仅容器类型不同（不可变 FixedList）。
struct FixedListLiteral : Expression {
	std::vector<Expression*>* elements;

	explicit FixedListLiteral(std::vector<Expression*>* elems, int line = -1);
	~FixedListLiteral() override;

	NodeType get_type() const override { return NodeType::FIXED_LIST_LITERAL; }
	std::string to_string() const override;
};

// ============================================================
// MapLiteral 节点（map 字面量：#{k1: v1, k2: v2} 或空 #{}）
// ============================================================
//   pairs : 键值对表达式列表（每对为 key/value 表达式，可为空）。
//           每个 pair 的 key/value 为普通表达式，运行时可哈希性由
//           Map::__set_item__ 校验。
struct MapLiteral : Expression {
	std::vector<std::pair<Expression*, Expression*>>* pairs;

	explicit MapLiteral(std::vector<std::pair<Expression*, Expression*>>* p, int line = -1);
	~MapLiteral() override;

	NodeType get_type() const override { return NodeType::MAP_LITERAL; }
	std::string to_string() const override;
};

// ============================================================
// IndexExpression 节点（下标访问/赋值：obj[key] / obj[key] = value）
// ============================================================
//   target : 被访问的对象表达式
//   index  : 下标表达式
struct IndexExpression : Expression {
	Expression* target;
	Expression* index;

	IndexExpression(Expression* t, Expression* idx, int line = -1);
	~IndexExpression() override;

	NodeType get_type() const override { return NodeType::INDEX_EXPRESSION; }
	std::string to_string() const override;
};

// ============================================================
// ClassExpression 节点（匿名类：class [inherits parent]{...}）
// ============================================================
// 匿名类作为表达式（如 X = class inherits pycp.Object{...}）。
// 字段与 ClassDefinition 一致，name 恒为 nullptr（内部名由 Codegen 填）。
struct ClassExpression : Expression {
	std::string* parent_name;
	std::vector<Statement*>* member_variables;
	std::vector<Statement*>* methods;

	ClassExpression(std::string* parent,
	                std::vector<Statement*>* mv,
	                std::vector<Statement*>* ms, int line = -1);
	~ClassExpression() override;

	NodeType get_type() const override { return NodeType::CLASS_EXPRESSION; }
	std::string to_string() const override;
};

// ============================================================
// ClassDefinition 节点（类定义：class name{...} 或匿名类）
// ============================================================
//   name            : 类名（匿名类时为 nullptr，由 Codegen 填入内部名）
//   parent_name     : 继承的父类名（无继承时为 nullptr）
//   member_variables: 成员变量声明列表（MemberVariable）
//   methods         : 方法定义列表（MethodDefinition）
struct ClassDefinition : Statement {
	std::string* name;
	std::string* parent_name;
	std::vector<Statement*>* member_variables;
	std::vector<Statement*>* methods;
	// 类定义装饰器列表（@readonly class B{} 语法糖，可叠加），nullptr 表示无装饰器。
	std::vector<Expression*>* decorators;

	ClassDefinition(std::string* n,
	                std::string* parent,
	                std::vector<Statement*>* mv,
	                std::vector<Statement*>* ms, int line = -1,
	                std::vector<Expression*>* decos = nullptr);
	~ClassDefinition() override;

	NodeType get_type() const override { return NodeType::CLASS_DEFINITION; }
	std::string to_string() const override;
};

// ============================================================
// MemberVariable 节点（成员变量声明：name = value 或 name）
// ============================================================
//   name       : 成员变量名
//   value      : 初始值表达式（可能为 nullptr，表示仅声明不初始化）
//   decorators : 装饰器表达式列表（@expr，可叠加），nullptr 表示无装饰器（默认 public）。
//                元素可为 IdentifierExpression（@private）或 AttributeExpression
//                （@classtools.private），运行时求值得到装饰器函数。
struct MemberVariable : Statement {
	std::string* name;
	Expression* value;
	std::vector<Expression*>* decorators;
	TypeHint* type_hint;

	MemberVariable(std::string* n, Expression* v, int line = -1,
	               std::vector<Expression*>* decorators = nullptr,
	               TypeHint* hint = nullptr);
	~MemberVariable() override;

	NodeType get_type() const override { return NodeType::MEMBER_VARIABLE; }
	std::string to_string() const override;
};

// ============================================================
// MethodDefinition 节点（类内方法：func name(params){...}）
// ============================================================
//   复用 FunctionExpression 承载方法签名与函数体。
//   decorators : 装饰器表达式列表（@expr，可叠加），nullptr 表示无装饰器（默认 public）。
struct MethodDefinition : Statement {
	FunctionExpression* function;
	std::vector<Expression*>* decorators;

	explicit MethodDefinition(FunctionExpression* f, int line = -1,
	                           std::vector<Expression*>* decorators = nullptr);
	~MethodDefinition() override;

	NodeType get_type() const override { return NodeType::METHOD_DEFINITION; }
	std::string to_string() const override;
};

// ============================================================
// LoopStatement 节点（条件循环 `loop if <cond> { }`，while 语义）
// ============================================================
//   原 `repeat if`（关键字 `repeat` 已于 2026-10-11 更名为 `loop`）。
//   cond_expr : 每轮先判断的条件（为假退出）。
//   body      : 循环体语句块。
//   注：无限循环 `loop { ... }` 不是本节点，而是表达式 LoopExpression。
struct LoopStatement : Statement {
	Expression* cond_expr;
	Program* body;

	LoopStatement(Expression* cond, Program* b, int line = -1);
	~LoopStatement() override;

	NodeType get_type() const override { return NodeType::LOOP_STATEMENT; }
	std::string to_string() const override;
};

// ============================================================
// LoopExpression 节点（无限循环表达式 `loop { ... }`）
// ============================================================
//   等价 while true；用 `break` 退出。作为表达式，其**值**即 `break <值>`
//   给出的值；`break`（无值）时值为 None（对齐 Rust 的 `loop`）。
//   注：仅无限循环支持带值 break；`loop if` 与 `for` 内带值 break 由 Codegen 报错。
struct LoopExpression : Expression {
	Program* body;

	explicit LoopExpression(Program* b, int line = -1);
	~LoopExpression() override;

	NodeType get_type() const override { return NodeType::LOOP_EXPRESSION; }
	std::string to_string() const override;
};

// ============================================================
// BreakStatement 节点（break 语句）
// ============================================================
//   退出当前一层循环。仅允许出现在循环体内，循环外使用由 Codegen 报错。
//   value : 可空的返回值表达式（Rust 风格 `break <值>`）；仅 `loop { }` 内允许，
//           其它循环内带值由 Codegen 报错。
struct BreakStatement : Statement {
	Expression* value;

	explicit BreakStatement(Expression* value, int line = -1);
	~BreakStatement() override;

	NodeType get_type() const override { return NodeType::BREAK_STATEMENT; }
	std::string to_string() const override;
};

// ============================================================
// ContinueStatement 节点（continue：跳到最内层循环的下一轮）
// ============================================================
struct ContinueStatement : Statement {
	explicit ContinueStatement(int line = -1);
	~ContinueStatement() override;

	NodeType get_type() const override { return NodeType::CONTINUE_STATEMENT; }
	std::string to_string() const override;
};

// ============================================================
// match 分支模式与 match 表达式
// ============================================================
//   MatchPatternKind:
//     Constants  常量（或常量 or 列表）：逐项以 == 比较，命中任一即匹配
//     BindGuard  绑定 + 守卫：把 scrutinee 绑定到 bind_name 后求值 guard，
//               guard 为真才匹配
//     Bind       裸标识符绑定：恒真（默认分支），RHS 可引用 bind_name
//   MatchBranch 右侧两种形态：
//     rhs_is_block == false -> rhs_expr（表达式，match 有值）
//     rhs_is_block == true  -> rhs_block（{ 语句… }，match 退化为语句）
enum class MatchPatternKind : uint16_t {
	Constants = 0,
	BindGuard = 1,
	Bind = 2
};

struct MatchBranch {
	MatchPatternKind kind = MatchPatternKind::Constants;
	std::vector<Expression*>* constants = nullptr;  // Constants：1..n 个常量表达式
	std::string* bind_name = nullptr;               // Bind / BindGuard
	Expression* guard = nullptr;                    // BindGuard（可空）
	bool rhs_is_block = false;                      // true = { 语句… }（无值）
	Expression* rhs_expr = nullptr;                 // rhs_is_block == false
	Program* rhs_block = nullptr;                   // rhs_is_block == true
	int line = -1;
};

// match 表达式（可作表达式，也可作语句——取决于分支体形态）。
//   scrutinee  : 被匹配的表达式（codegen 只求值一次）
//   branches   : 分支表（按源码顺序匹配）
//   has_default: 是否存在 Bind（裸标识符恒真）分支；无则不匹配时抛 MatchError
struct MatchExpression : Expression {
	Expression* scrutinee;
	std::vector<MatchBranch*>* branches;
	bool has_default;

	MatchExpression(Expression* s, std::vector<MatchBranch*>* b, int line = -1);
	~MatchExpression() override;

	NodeType get_type() const override { return NodeType::MATCH_EXPRESSION; }
	std::string to_string() const override;
};

// ============================================================
// DeleteStatement 节点（delete obj / delete obj.attr / delete obj[key]）
// ============================================================
//   target : 待删除的目标表达式（标识符 / 属性访问 / 下标访问）。
struct DeleteStatement : Statement {
	Expression* target;

	explicit DeleteStatement(Expression* t, int line = -1);
	~DeleteStatement() override;

	NodeType get_type() const override { return NodeType::DELETE_STATEMENT; }
	std::string to_string() const override;
};

// ============================================================
// ForeachStatement 节点（for i in iterable { ... }）
// ============================================================
//   遍历可迭代对象（List/String）的每个元素，绑定到 var_name，执行 body。
//   运行时可迭代性判断：iterable 非可迭代对象时抛 TypeError。
struct ForeachStatement : Statement {
	std::string* var_name;   // 每次迭代绑定的变量名
	Expression* iterable;    // 被遍历的可迭代对象表达式
	Program* body;

	ForeachStatement(std::string* var, Expression* it, Program* b, int line = -1);
	~ForeachStatement() override;

	NodeType get_type() const override { return NodeType::FOREACH_STATEMENT; }
	std::string to_string() const override;
};

} // namespace Pycp::AstNode