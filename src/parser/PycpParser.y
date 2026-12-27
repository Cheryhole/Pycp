%{
#include <iostream>
#include <fstream>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_set>
#include "parser/PycpAstNode.hpp"
#include "PycpLexer.hpp"
#include "parser/preprocessor/PycpPreprocessor.hpp"
#include "object/PycpDiagnostics.hpp"
#include "object/PycpException.hpp"

using namespace Pycp::Ast;


//Pycp::Ast::Node* _final_asttree;

// 当前正在解析的源文件路径（供词法/语法错误输出 File "<file>", line <lineno> 两行格式）。
// 由 parsef(path) 在解析前设置，Pycperror 与 lexer 的诊断据此输出文件路径。
std::string g_current_source_path;

// 词法错误标志：lexer 遇到错误时置为 true 并立即停止扫描；
// parse() 据此返回 nullptr 以中止解析。每次 parse 前由 parse() 重置。
bool g_lexer_error = false;

void Pycperror(Pycp::Ast::Node*&, const char *);
extern int Pycplex();
extern int Pycplineno;
extern YY_BUFFER_STATE Pycp_scan_string(const char*);
extern void Pycp_delete_buffer(YY_BUFFER_STATE);

// scan_string 分配的 buffer 必须由 RAII 释放（异常/提前返回也不泄漏）。
struct ScanBufferGuard {
	explicit ScanBufferGuard(YY_BUFFER_STATE b) : buffer(b) {}
	~ScanBufferGuard() { if (buffer != nullptr) Pycp_delete_buffer(buffer); }
	YY_BUFFER_STATE buffer;
};

// 语法错误计数（定义于本文件末尾）；解析期语义动作据此标记“已报错”，
// 使后续 ModuleLoader 抛出空消息异常中止编译（错误内容已在此直接输出）。
extern int Pycp_parse_error_count;

// 词法器跨次解析状态复位（实现于 PycpLexer.l 第三部分）。
extern void PycpLexerResetState();

// 解析器串行保护 + 上下文保存/恢复（PARSER-002）：当前 Flex/Bison 生成物
// 使用全局状态，进程内嵌套/并发解析会互相污染；这里用互斥量串行化并显式
// 拒绝嵌套解析（递归锁会允许重入并让 PycpLexerResetState 破坏外层状态），
// 同时在异常/错误返回时恢复全局源路径、词法错误标志、行号与错误计数。
// 完整 Bison pure + Flex reentrant 迁移列为后续工作。
namespace {
std::recursive_mutex g_parse_mutex;
bool g_parse_active = false;

struct ParseContextGuard {
	// lock 必须先声明：C++ 成员按声明顺序初始化，必须先持锁再读取全局状态。
	std::unique_lock<std::recursive_mutex> lock;
	std::string saved_path;
	bool saved_lexer_error;
	int saved_lineno;
	int saved_error_count;

	ParseContextGuard(const char* new_path, int initial_line, bool reset_errors)
	    : lock(g_parse_mutex),
	      saved_path(g_current_source_path),
	      saved_lexer_error(g_lexer_error),
	      saved_lineno(Pycplineno),
	      saved_error_count(Pycp_parse_error_count) {
		if (g_parse_active) {
			throw Pycp::Exception("nested parser invocation is not allowed.");
		}
		g_parse_active = true;
		if (new_path != nullptr) g_current_source_path = new_path;
		g_lexer_error = false;
		Pycplineno = initial_line;
		if (reset_errors) Pycp_parse_error_count = 0;
	}
	~ParseContextGuard() {
		g_current_source_path = saved_path;
		g_lexer_error = saved_lexer_error;
		Pycplineno = saved_lineno;
		Pycp_parse_error_count = saved_error_count;
		g_parse_active = false;
	}
	ParseContextGuard(const ParseContextGuard&) = delete;
	ParseContextGuard& operator=(const ParseContextGuard&) = delete;
};
} // anonymous namespace

// 报语法错误：与 Python 一致在【解析期】报为 SyntaxError，输出
// File "<file>", line N + 源码行 + caret + SyntaxError: <msg>，并递增错误计数
// 使编译中止。源码行由 Diag 缓存提供（parsef 已登记），未登记时自动回退。
static void report_syntax_error(int line, const std::string& msg, int column) {
	++Pycp_parse_error_count;
	std::cerr << Pycp::Diag::FormatLocation(g_current_source_path, line, column)
	          << "SyntaxError: " << msg << std::endl;
}

// match 分支语义校验：同一 match 内不得混用语句块与表达式分支；
// 默认绑定分支（裸标识符 Bind）必须是最后一条分支。
static void validate_match_branches(
		const std::vector<Pycp::Ast::MatchBranch*>* branches) {
	using namespace Pycp::Ast;
	if (branches == nullptr || branches->empty()) return;
	const bool statement_mode = branches->front()->rhs_is_block;
	const std::string mode = statement_mode
		? "statement ({ ... }) branches"
		: "expression (=> ...) branches";
	const std::string expected = statement_mode
		? "a statement block { ... }"
		: "an expression after =>";
	bool saw_default = false;
	for (std::size_t i = 0; i < branches->size(); ++i) {
		const MatchBranch* b = (*branches)[i];
		if (b == nullptr) continue;
		if (b->rhs_is_block != statement_mode) {
			report_syntax_error(b->line,
				"cannot mix statement and expression branches in one match: "
				"this match uses " + mode + ", but branch at line " +
				std::to_string(b->line) + " should use " + expected + ".", -1);
		}
		if (saw_default) {
			report_syntax_error(b->line,
				"default binding branch must be the last match branch "
				"(conflicting branch at line " + std::to_string(b->line) + ").", -1);
		}
		if (b->kind == MatchPatternKind::Bind) saw_default = true;
	}
}

// f-string 插值内禁止块表达式（loop / match）：首版只允许单行普通表达式。
// 递归检查各表达式载体（如 `f"{1 + loop { break 2 }}"` 也要拦下），命中返回 true，
// 由 fstring_item 的语义动作统一报一条固定文案的语法错误。
static bool expr_has_block_construct(Pycp::Ast::Expression* e) {
	if (e == nullptr) return false;
	using namespace Pycp::Ast;
	switch (e->get_type()) {
		case NodeType::LOOP_EXPRESSION:
		case NodeType::MATCH_EXPRESSION:
			return true;
		case NodeType::UNARY_EXPRESSION:
			return expr_has_block_construct(
				static_cast<UnaryExpression*>(e)->operand);
		case NodeType::BINARY_EXPRESSION: {
			BinaryExpression* be = static_cast<BinaryExpression*>(e);
			return expr_has_block_construct(be->left) ||
			       expr_has_block_construct(be->right);
		}
		case NodeType::CALL_EXPRESSION: {
			CallExpression* ce = static_cast<CallExpression*>(e);
			if (expr_has_block_construct(ce->callee)) return true;
			for (Expression* a : ce->arguments)
				if (expr_has_block_construct(a)) return true;
			for (auto& kw : ce->keyword_arguments)
				if (expr_has_block_construct(kw.second)) return true;
			return false;
		}
		case NodeType::ATTRIBUTE_EXPRESSION:
			return expr_has_block_construct(
				static_cast<AttributeExpression*>(e)->target);
		case NodeType::INDEX_EXPRESSION: {
			IndexExpression* ie = static_cast<IndexExpression*>(e);
			return expr_has_block_construct(ie->target) ||
			       expr_has_block_construct(ie->index);
		}
		case NodeType::LIST_LITERAL: {
			ListLiteral* ll = static_cast<ListLiteral*>(e);
			if (ll->elements == nullptr) return false;
			for (Expression* x : *ll->elements)
				if (expr_has_block_construct(x)) return true;
			return false;
		}
		case NodeType::FIXED_LIST_LITERAL: {
			FixedListLiteral* fl = static_cast<FixedListLiteral*>(e);
			if (fl->elements == nullptr) return false;
			for (Expression* x : *fl->elements)
				if (expr_has_block_construct(x)) return true;
			return false;
		}
		case NodeType::MAP_LITERAL: {
			MapLiteral* ml = static_cast<MapLiteral*>(e);
			if (ml->pairs == nullptr) return false;
			for (auto& kv : *ml->pairs)
				if (expr_has_block_construct(kv.first) ||
				    expr_has_block_construct(kv.second)) return true;
			return false;
		}
		case NodeType::TRY_EXPRESSION:
			return expr_has_block_construct(
				static_cast<TryExpression*>(e)->operand);
		default:
			return false;
	}
}


// 构建函数表达式节点：把解析期收集的 Param* 列表折叠为按值持有的
// std::vector<Param>（转移成员所有权后释放外壳），再构造 FunctionExpression。
// 顶层函数 / 匿名函数 / 类内方法三处共用，统一所有权管理。
//
// 形参结构校验集中在此【单一漏斗】（与 Python 一致，均为解析期 SyntaxError）：
//   1) `**kwargs` 之后不得再有任何形参；
//   2) `*args` / `**kwargs` / 裸 `*` 各至多一个；
//   3) 裸 `*` 之后必须至少有一个关键字-only 形参（named arguments must follow bare *）；
//   4) 位置形参不得接在带默认值的位置形参之后（仅限 `*` 之前的位置段）；
//   5) 形参名不得重复。
// 星号之后出现的普通形参在此改写为 ParamKind::KeywordOnly（关键字-only 由
// 「位于 `*` / `*args` 之后」隐含，与 Python 一致）。
//
// 裸 `*` 标记【保留】在 params 中（name 为 nullptr）：它是关键字-only 段的
// 起点，codegen 会为它分配一个占位局部槽并用专门的 param_kinds 字节表示，
// 从而保证 names 与 param_kinds 逐项对齐、且多余位置实参仍能被正确拒绝。
static Pycp::Ast::FunctionExpression* make_func_expr(
	std::vector<Pycp::Ast::Param*>* params,
	Pycp::Ast::Program* body,
	const std::string& name,
	int line,
	std::vector<Pycp::Ast::Expression*>* decos = nullptr) {
	std::vector<Pycp::Ast::Param> pv;
	if (params != nullptr) {
		pv.reserve(params->size());
		bool seen_star    = false;  // 已出现 *args 或裸 *
		bool seen_kw      = false;  // 已出现 **kwargs
		bool seen_default = false;  // 位置段已出现带默认值的形参
		bool has_bare_star = false;
		bool kwonly_after_bare_star = false;
		std::unordered_set<std::string> seen_names;
		for (Pycp::Ast::Param* item : *params) {
			if (item == nullptr) continue;
			// 1) **kwargs 必须是最后一个形参。
			if (seen_kw) {
				report_syntax_error(item->line,
				                    "arguments cannot follow var-keyword argument", -1);
				delete item;
				continue;
			}
			// 5) 重名（星号无名字，跳过）。
			if (item->name != nullptr &&
			    !seen_names.insert(*item->name).second) {
				report_syntax_error(item->line,
				                    "duplicate argument '" + *item->name +
				                        "' in function definition", -1);
			}
			switch (item->kind) {
			case Pycp::Ast::ParamKind::VarPositional:
				if (seen_star) {
					report_syntax_error(item->line, "*args may only appear once", -1);
				}
				if (item->default_value != nullptr) {
					report_syntax_error(item->line,
					                    "*args cannot have a default value", -1);
				}
				seen_star = true;
				break;
			case Pycp::Ast::ParamKind::BareStar:
				if (seen_star) {
					report_syntax_error(item->line, "bare * may only appear once", -1);
				}
				seen_star     = true;
				has_bare_star = true;
				break;
			case Pycp::Ast::ParamKind::VarKeyword:
				if (item->default_value != nullptr) {
					report_syntax_error(item->line,
					                    "**kwargs cannot have a default value", -1);
				}
				seen_kw = true;
				break;
			default:   // Positional：位置段形参，或星号之后的关键字-only 形参
				if (seen_star) {
					item->kind = Pycp::Ast::ParamKind::KeywordOnly;
					if (has_bare_star) kwonly_after_bare_star = true;
				} else if (item->default_value != nullptr) {
					seen_default = true;
				} else if (seen_default) {
					// 4) 位置段：带默认值形参之后不得再接无默认值形参。
					report_syntax_error(
						item->line,
						"parameter without a default follows parameter with a default",
						-1);
				}
				break;
			}
			pv.push_back(std::move(*item));
			delete item;
		}
		delete params;
		// 3) 裸 * 之后必须至少有一个命名 keyword-only 形参（**kwargs 不算）。
		if (has_bare_star && !kwonly_after_bare_star) {
			report_syntax_error(line, "named arguments must follow bare *", -1);
		}
	}
	return new Pycp::Ast::FunctionExpression(std::move(pv), body, name, line, decos);
}
%}

%union {
	std::string* text; // for Lexer

	Pycp::Ast::Node* node; // for Parser
	Pycp::Ast::Program* program_node; // start symbol（成功返回给宿主的 AST，不设 %destructor）
	Pycp::Ast::IfBranch* if_branch;            // single if/elif branch
	std::vector<Pycp::Ast::IfBranch*>* if_branches; // elif branch list
	std::vector<Pycp::Ast::Statement*>* statements;
	std::vector<std::string>* identifiers;
	std::vector<std::string*>* string_ptrs;   // identifier lists (from_import_names)
	Pycp::Ast::Param* param_def_item;         // single parameter (name + optional default)
	std::vector<Pycp::Ast::Param*>* param_defs; // parameter items (owning Param*)
	Pycp::Ast::TypeHint* type_hint;           // single type annotation (owning)
	std::vector<Pycp::Ast::TypeHint*>* type_hints; // subscript arguments (owning)
	CallArg* call_arg;                        // 单个调用实参项（owning）
	std::vector<CallArg>* call_args;          // 调用实参项列表（owning）
	std::vector<Pycp::Ast::Expression*>* expressions; // call arguments
	std::vector<std::pair<Pycp::Ast::Expression*, Pycp::Ast::Expression*>>* pair_list; // map 键值对列表
	std::pair<Pycp::Ast::Expression*, Pycp::Ast::Expression*>* key_value_pair;
	// match 分支表（owning）：元素为 MatchBranch*，由 MatchExpression 接管
	std::vector<Pycp::Ast::MatchBranch*>* match_branches;
	Pycp::Ast::MatchBranch* match_branch;   // 单个 match 分支（owning）
	// if 语句可选后缀：elif 分支列表 + 可选 else 代码块
	IfSuffix if_suffix;
	// try 语句的 catch 子句列表（owning）：元素为 TryClause*，由 TryStatement 接管
	std::vector<Pycp::Ast::TryClause*>* try_clauses;
	// f-string 片段：fstring_item 为单个片段（POD：两个指针 + bool，可放入 union），
	// fstring_items 为片段列表（owning），由 FStringLiteral 接管。
	Pycp::Ast::FStringPart fstring_part;
	std::vector<Pycp::Ast::FStringPart>* fstring_parts;
}

%define api.prefix {Pycp}
// 详细语法错误：保留 unexpected / expecting 记号列表，明确提示缺失的 case / 模式 / 分支体。
%define parse.error verbose
// LAC：避免空 match_branches 的默认归约把 "expecting KW_CASE" 掩盖成 "expecting OP_RBRACE"。
%define parse.lac full
%parse-param { Pycp::Ast::Node*& _final_asttree }

// 启用位置跟踪（%locations）：每个符号携带 first_line/last_line/first_column/last_column。
// 语义动作统一使用 @$.first_line 记录语句/表达式行号——它是【规则内第一个符号】的
// 起始行，不受 bison 归约时刻 lookahead 已读入的影响（此前直接用 @$.first_line 会在
// 归约时被后续换行等 lookahead 推进，导致行号 +1 偏移，例如 import 报 48 而非 47）。
%locations

// 该块内容会注入生成的头文件，确保 IfSuffix 在 union 与所有包含
// PycpParser.hpp 的翻译单元中均可见。
%code requires {
	#include <vector>
	#include <utility>
	#include "object/PycpConfig.hpp"
	#include "parser/PycpAstNode.hpp"
	// if 语句的可选后缀：承载 elif 分支列表与可选的 else 代码块。
	// 仅含裸指针，平凡可拷贝，可直接作为 Bison %union 成员。
	struct IfSuffix {
		std::vector<Pycp::Ast::IfBranch*>* elif_branches;
		Pycp::Ast::Program* else_body;
	};
	// 调用实参项（owning）：位置实参 kind==0，关键字实参 kind==1（name 非空）。
	// 仅含裸指针/整型，平凡可拷贝，可直接作为 Bison %union 成员。
	struct CallArg {
		int kind;                      // 0 = 位置实参，1 = 关键字实参
		Pycp::Ast::Expression* value;  // 实参表达式（owning）
		std::string* name;             // 关键字名（owning；仅 kind==1）
		int line;                      // 所在行（错误报告用）
	};
}

// 该块内容注入实现文件（在 prologue 之后、解析器状态机之前），可使用
// %code requires 中声明的 CallArg / IfSuffix 等类型。
%code {
	// 构建调用表达式节点：把解析期收集的实参项折叠为位置实参 / 关键字实参两组，
	// 并做调用侧结构校验（与 Python 一致，均为解析期 SyntaxError）：
	//   1) 位置实参不得出现在关键字实参之后；
	//   2) 同一调用内关键字名不得重复。
	// 普通后缀调用与 `try` 前缀操作数（`try f()` / `try? f()` / `try! f()`）
	// 共用这一漏斗，保证两种写法的实参校验完全一致。
	static Pycp::Ast::Expression* make_call_expr(Pycp::Ast::Expression* callee,
	                                             std::vector<CallArg>* args,
	                                             int line) {
		std::vector<Pycp::Ast::Expression*> pos_args;
		std::vector<std::pair<std::string*, Pycp::Ast::Expression*>> kw_args;
		bool seen_keyword = false;
		std::unordered_set<std::string> kw_names;
		for (CallArg& a : *args) {
			if (a.kind == 0) {
				if (seen_keyword) {
					report_syntax_error(
						a.line, "positional argument follows keyword argument", -1);
				}
				pos_args.push_back(a.value);
			} else {
				seen_keyword = true;
				if (!kw_names.insert(*a.name).second) {
					report_syntax_error(
						a.line, "keyword argument repeated: " + *a.name, -1);
				}
				kw_args.emplace_back(a.name, a.value);
			}
		}
		Pycp::Ast::CallExpression* call = new Pycp::Ast::CallExpression(
			callee, std::move(pos_args), line, std::move(kw_args));
		delete args; // 实参已移动进 CallExpression
		return call;
	}

	static bool is_comparison_op(Pycp::Ast::BinaryOp op) {
		switch (op) {
			case Pycp::Ast::BinaryOp::LESS_THAN:
			case Pycp::Ast::BinaryOp::GREATER_THAN:
			case Pycp::Ast::BinaryOp::LESS_EQUAL:
			case Pycp::Ast::BinaryOp::GREATER_EQUAL:
			case Pycp::Ast::BinaryOp::EQUAL:
			case Pycp::Ast::BinaryOp::NOT_EQUAL:
			case Pycp::Ast::BinaryOp::IS_IN:
				return true;
			default: return false;
		}
	}

	// 构建 Python 风格链式比较：中间操作数只求值一次，且短路。
	// 首次比较生成二元 BinaryExpression；后续比较把它提升为 ComparisonChainExpression
	// 并追加运算符/操作数，避免嵌套 `(a < b) < c`。
	static Pycp::Ast::Expression* make_comparison_chain(
	    Pycp::Ast::Expression* lhs, Pycp::Ast::BinaryOp op,
	    Pycp::Ast::Expression* rhs, int line) {
		if (auto* be = dynamic_cast<Pycp::Ast::BinaryExpression*>(lhs)) {
			if (is_comparison_op(be->op)) {
				auto* ops = new std::vector<Pycp::Ast::BinaryOp>{be->op, op};
				auto* operands = new std::vector<Pycp::Ast::Expression*>{be->right, rhs};
				Pycp::Ast::Expression* first = be->left;
				be->left = nullptr;
				be->right = nullptr;
				delete be;
				return new Pycp::Ast::ComparisonChainExpression(first, ops, operands, line);
			}
		}
		if (auto* cc = dynamic_cast<Pycp::Ast::ComparisonChainExpression*>(lhs)) {
			cc->ops->push_back(op);
			cc->operands->push_back(rhs);
			return cc;
		}
		return new Pycp::Ast::BinaryExpression(op, lhs, rhs, line);
	}
}

%token NEWLINE
%token <text> LT_INTEGER LT_FLOAT LT_DECIMAL LT_STRING IDENTIFIER
%token KW_FUNC KW_RETURN KW_IF KW_ELIF KW_ELSE KW_NONE KW_IMPORT KW_AS KW_CLASS KW_TRUE KW_FALSE
%token KW_FROM KW_INHERITS KW_LOOP KW_BREAK KW_CONTINUE KW_DELETE
%token KW_FOR KW_IN
%token KW_NOT KW_OF
%token KW_LET
%token KW_TRY KW_CATCH KW_THROW KW_TRY_NONE KW_TRY_FATAL
%token OP_PLUS OP_MINUS OP_MULTIPLY OP_DIVIDE OP_POWER
%token OP_LPARENTHESES OP_RPARENTHESES
%token OP_LBRACKET OP_RBRACKET
%token OP_LBRACE OP_RBRACE
%token OP_EQUALS OP_COMMA OP_COLON
%token OP_LT OP_GT OP_LE OP_GE OP_EQ OP_NE OP_BANG
%token OP_LSHIFT OP_RSHIFT OP_BIT_OR OP_BIT_XOR OP_BIT_AND
%token OP_DOT OP_AT
%token KW_MATCH KW_CASE KW_OR KW_AND OP_ARROW OP_TYPE_ARROW ELLIPSIS
// f-string 字面量 token 流（由词法器在 FSTRING / BRACKET_BODY 状态间产生）：
//   LT_FSTRING_BEGIN (LT_FSTRING_TEXT | LT_FSTRING_EXPR_BEGIN expr LT_FSTRING_EXPR_END)* LT_FSTRING_END
%token LT_FSTRING_BEGIN LT_FSTRING_EXPR_BEGIN LT_FSTRING_EXPR_END LT_FSTRING_END
%token <text> LT_FSTRING_TEXT
// 容器字面量前缀 token：`#[` FixedList，`#{` Map。
%token LT_FIXEDLIST_BEGIN LT_MAP_BEGIN

// 位运算优先级（低 -> 高）：| < ^ < & < 位移 < 加减 < 乘除。
%left OP_BIT_OR
%left OP_BIT_XOR
%left OP_BIT_AND
%left OP_LSHIFT OP_RSHIFT
%left OP_PLUS OP_MINUS
%left OP_MULTIPLY OP_DIVIDE
%right OP_POWER
%right UMINUS
%left OP_LPARENTHESES OP_RPARENTHESES
%left OP_LT OP_GT OP_LE OP_GE OP_EQ OP_NE KW_IN
// 模块路径归约优先级：低于 OP_DOT，使 `import a.b` 遇到 '.' 时优先移进
// （继续读点号路径），而不是先归约成单段模块名。该符号只用于定优先级，
// 词法层永远不会产出。
%precedence MODULE_PATH_DOT
// 后缀绑定（属性访问 / 下标）最紧：`a | b.c` 解析为 `a | (b.c)`，
// `a | b[c]` 解析为 `a | (b[c])`。
%left OP_DOT OP_LBRACKET

%type <program_node> program 
%type <statements> statements
%type <node> statement
%type <node> return_statement
%type <node> assignment_statement
%type <node> import_statement
%type <node> from_import_statement
%type <text> module_path
%type <string_ptrs> from_import_names

%type <node> function_def_statement
%type <node> function_expr
%type <param_def_item> parameter_def
%type <param_defs> parameter_list
%type <type_hint> type_hint opt_return_hint
%type <type_hints> type_arguments
%type <statements> code_block
%type <call_arg> call_arg_item
%type <call_args> call_arguments
%type <expressions> arguments
%type <pair_list> map_literal
%type <pair_list> map_pairs
%type <key_value_pair> map_pair

%type <node> class_def_statement
%type <node> class_expr
%type <text> opt_inherits
%type <text> dotted_ident
%type <statements> class_body
%type <statements> class_members
%type <node> class_member
%type <node> member_variable
%type <node> method_definition
%type <node> class_member_with_modifier
%type <node> decorator_expr
%type <expressions> decorator_list

%type <node> if_statement
%type <if_branches> elif_clauses
%type <if_suffix> opt_elif_else
%type <node> try_statement
%type <node> throw_statement
%type <node> try_clause
%type <try_clauses> try_clauses
%type <statements> opt_try_else
%type <string_ptrs> catch_types catch_type_list
%type <text> catch_type dotted_path opt_as_name
%type <node> try_operand try_operand_base
%type <node> loop_statement
%type <node> loop_expression
%type <node> break_statement
%type <node> continue_statement
%type <node> delete_statement
%type <node> for_statement

%type <node> match_expression
%type <match_branches> match_branches
%type <match_branches> match_branch_list
%type <match_branch> match_branch
%type <match_branch> match_pattern
%type <expressions> pattern_atom_list
%type <node> pattern_atom
%type <statements> match_rhs_block

%type <node> expression
%type <node> or_expression
%type <node> and_expression
%type <node> not_expression
%type <node> comparison_expression comparison_chain
%type <node> shift_expression
%type <node> bit_and_expression bit_xor_expression bit_or_expression
%type <node> additive_expression
%type <node> multiplicative_expression
%type <node> unary_expression
%type <node> power_expression
%type <node> of_expression
%type <node> primary_expression
%type <node> fstring_literal
%type <fstring_parts> fstring_items
%type <fstring_part> fstring_item

%start program

// ------------------------------------------------------------
// 语义值析构（PARSER-001）：错误恢复/中止时释放栈上被丢弃的 owning 值。
// 正常归约不会对已弹出的 RHS 调用 %destructor，因此不与动作内手动
// delete / 所有权转移冲突；所有析构均做空指针保护。
// ------------------------------------------------------------
%destructor { delete $$; } <text>
%destructor { delete $$; } <node>
%destructor {
	if ($$ != nullptr) {
		for (auto* b : *$$) delete b;
		delete $$;
	}
} <if_branches>
%destructor {
	if ($$ != nullptr) {
		for (auto* s : *$$) delete s;
		delete $$;
	}
} <statements>
%destructor {
	if ($$ != nullptr) {
		for (auto* s : *$$) delete s;
		delete $$;
	}
} <string_ptrs>
%destructor {
	if ($$ != nullptr) {
		delete $$->name;
		delete $$->default_value;
		delete $$->type_hint;
		delete $$;
	}
} <param_def_item>
%destructor {
	if ($$ != nullptr) {
		for (auto* p : *$$) {
			if (p != nullptr) {
				delete p->name;
				delete p->default_value;
				delete p->type_hint;
				delete p;
			}
		}
		delete $$;
	}
} <param_defs>
%destructor { delete $$; } <type_hint>
%destructor {
	if ($$ != nullptr) {
		for (auto* t : *$$) delete t;
		delete $$;
	}
} <type_hints>
%destructor {
	if ($$ != nullptr) {
		delete $$->value;
		delete $$->name;
		delete $$;
	}
} <call_arg>
%destructor {
	if ($$ != nullptr) {
		for (auto& a : *$$) {
			delete a.value;
			delete a.name;
		}
		delete $$;
	}
} <call_args>
%destructor {
	if ($$ != nullptr) {
		for (auto* e : *$$) delete e;
		delete $$;
	}
} <expressions>
%destructor {
	if ($$ != nullptr) {
		for (auto& kv : *$$) {
			delete kv.first;
			delete kv.second;
		}
		delete $$;
	}
} <pair_list>
%destructor {
	if ($$ != nullptr) {
		delete $$->first;
		delete $$->second;
		delete $$;
	}
} <key_value_pair>
%destructor {
	if ($$ != nullptr) {
		for (auto* b : *$$) {
			if (b != nullptr) {
				if (b->constants != nullptr) {
					for (auto* e : *b->constants) delete e;
					delete b->constants;
				}
				delete b->bind_name;
				delete b->guard;
				delete b->rhs_expr;
				delete b->rhs_block;
				delete b;
			}
		}
		delete $$;
	}
} <match_branches>
%destructor {
	if ($$ != nullptr) {
		if ($$->constants != nullptr) {
			for (auto* e : *$$->constants) delete e;
			delete $$->constants;
		}
		delete $$->bind_name;
		delete $$->guard;
		delete $$->rhs_expr;
		delete $$->rhs_block;
		delete $$;
	}
} <match_branch>
%destructor {
	if ($$ != nullptr) {
		for (auto* c : *$$) delete c;
		delete $$;
	}
} <try_clauses>
%destructor {
	if ($$.elif_branches != nullptr) {
		for (auto* b : *$$.elif_branches) delete b;
		delete $$.elif_branches;
	}
	delete $$.else_body;
} <if_suffix>
%destructor {
	if ($$.is_text) delete $$.text;
	else delete $$.expr;
} <fstring_part>
%destructor {
	if ($$ != nullptr) {
		for (auto& part : *$$) {
			if (part.is_text) delete part.text;
			else delete part.expr;
		}
		delete $$;
	}
} <fstring_parts>

%%

program: statements {
			$$ = new Program(
				static_cast<std::vector<Statement*>*>($1)
			);
			_final_asttree = static_cast<Node*>($$);
		}
		| newlines statements {
			$$ = new Program(
				static_cast<std::vector<Statement*>*>($2)
			);
			_final_asttree = static_cast<Node*>($$);
		}
		| statements newlines {
			$$ = new Program(
				static_cast<std::vector<Statement*>*>($1)
			);
			_final_asttree = static_cast<Node*>($$);
		}
		| newlines statements newlines {
			$$ = new Program(
				static_cast<std::vector<Statement*>*>($2)
			);
			_final_asttree = static_cast<Node*>($$);
		}
;

// 语句列表：首条语句直接书写，其后每条语句必须由至少一个换行符分隔。
// 不提供“无换行直接续接”的推导，从而强制换行作为唯一分隔符；
// 同一行书写多条语句（缺少 NEWLINE）将无可推导路径，触发语法错误。
// 换行语义由词法器的 NEWLINE（\n / \r\n / \r）统一产出，横向空白 [ \t ] 被忽略，
// 因此换行是语句之间唯一的边界标记，空行（连续 NEWLINE）在此被压缩合并，不入 AST。
statements: statement {
				$$ = new std::vector<Statement*>();
				$$->push_back(static_cast<Statement*>($1));
		}
		| statements newlines statement {
				$1->push_back(static_cast<Statement*>($3));
				$$ = $1;
		}
		// 错误恢复：捕获“同一行无换行续接”的非法写法（如 a = 1 b = 2）。
		// 恢复锚点强制为下一个 NEWLINE —— 即跳过违规 token 直到遇到换行。
		// 以 NEWLINE 作为恢复终止条件可消除结尾 $end 处的 shift/reduce 歧义，
		// 避免 Bison 在文件末尾错误地处理 error。
		// 两个分支分别处理两种情形：
		//   (a) statements error NEWLINE
		//         同行非法且其后已无更多语句，丢弃违规片段并结束。
		//   (b) statements error NEWLINE statement
		//         同行非法，但换行后仍有合法语句（如 `a = 1 b = 2\nc = 3`），
		//         丢弃违规片段后继续解析下一行的 statement，实现真正恢复。
		// 注意：Bison 在检测到语法错误时已自动调用一次 yyerror(Pycperror)，
		// 输出唯一的 `SyntaxError: invalid syntax`（行号=出错语句所在行）。
		// 故这两个恢复分支【只做恢复、不再重复报错】——否则同一错误会输出两条，
		// 且第二条在换行 token 之后才执行，导致行号被抬高 1。
		| statements error NEWLINE {
				yyerrok;
				$$ = $1;
		}
		| statements error NEWLINE statement {
				yyerrok;
				$1->push_back(static_cast<Statement*>($4));
				$$ = $1;
		}
;

newlines: NEWLINE
		| newlines NEWLINE
;

statement: assignment_statement {
			$$ = $1;
		}
		| import_statement {
			$$ = $1;
		}
		| from_import_statement {
			$$ = $1;
		}
		| return_statement {
			$$ = $1;
		}
		| function_def_statement {
			$$ = $1;
		}
		| class_def_statement {
			$$ = $1;
		}
		| if_statement {
			$$ = $1;
		}
		| try_statement {
			$$ = $1;
		}
		| throw_statement {
			$$ = $1;
		}
		| loop_statement {
			$$ = $1;
		}
		| break_statement {
			$$ = $1;
		}
		| continue_statement {
			$$ = $1;
		}
		| for_statement {
			$$ = $1;
		}
		| delete_statement {
			$$ = $1;
		}
		| expression {
			$$ = new ExpressionStatement(
				static_cast<Expression*>($1),
				@$.first_line
			);
		}
		// 装饰器列表 + name = expr：变量声明装饰（@readonly x = expr 常量绑定，可叠加）。
		| decorator_list IDENTIFIER OP_EQUALS expression {
			AssignmentStatement* as = new AssignmentStatement(
				new IdentifierExpression(new std::string(*$2), @$.first_line),
				static_cast<Expression*>($4),
				@$.first_line,
				$1                               // decorators
			);
			delete $2;
			$$ = as;
		}
;

// ============================================================
// delete 语句：delete obj / delete obj.attr / delete obj[key]
// ============================================================
delete_statement: KW_DELETE expression {
			$$ = new DeleteStatement(
				static_cast<Expression*>($2),
				@$.first_line
			);
		}
;

// 代码块：大括号包裹的语句序列。
// 函数体内部的语句同样以换行作为唯一分隔符，
// 与顶层 statements 保持一致；空代码块等价于空语句列表。
// 大括号与内部语句之间允许出现任意数量换行（即允许空行/前导换行/尾部换行）。
code_block: OP_LBRACE OP_RBRACE {
			$$ = new std::vector<Statement*>();
		}
		| OP_LBRACE newlines OP_RBRACE {
			$$ = new std::vector<Statement*>();
		}
		| OP_LBRACE statements OP_RBRACE {
			$$ = static_cast<std::vector<Statement*>*>($2);
		}
		| OP_LBRACE newlines statements OP_RBRACE {
			$$ = static_cast<std::vector<Statement*>*>($3);
		}
		| OP_LBRACE statements newlines OP_RBRACE {
			$$ = static_cast<std::vector<Statement*>*>($2);
		}
		| OP_LBRACE newlines statements newlines OP_RBRACE {
			$$ = static_cast<std::vector<Statement*>*>($3);
		}
;

// 类型标注（纯 AST 元数据）：名字 / 点分名 / 字符串 / ... / 下标形式。
// 不接受任意表达式，避免与 map literal 或运行时表达式求值冲突。
type_hint: IDENTIFIER {
			$$ = new Pycp::Ast::TypeHint(
				Pycp::Ast::TypeHintKind::Name, *$1, @1.first_line);
			delete $1;
		}
	| type_hint OP_DOT IDENTIFIER {
			$1->text += "." + *$3;
			$1->kind = Pycp::Ast::TypeHintKind::Attribute;
			delete $3;
			$$ = $1;
		}
	| LT_STRING {
			std::string text = std::string("\"") + *$1 + "\"";
			$$ = new Pycp::Ast::TypeHint(
				Pycp::Ast::TypeHintKind::String, text, @1.first_line);
			delete $1;
		}
	| ELLIPSIS {
			$$ = new Pycp::Ast::TypeHint(
				Pycp::Ast::TypeHintKind::Ellipsis, "...", @1.first_line);
		}
	| KW_NONE {
			$$ = new Pycp::Ast::TypeHint(
				Pycp::Ast::TypeHintKind::Name, "None", @1.first_line);
		}
	| type_hint OP_BIT_OR type_hint {
			Pycp::Ast::TypeHint* hint = new Pycp::Ast::TypeHint(
				Pycp::Ast::TypeHintKind::Union,
				$1->text + " | " + $3->text, @1.first_line);
			delete $1; delete $3;
			$$ = hint;
		}
	| type_hint OP_LBRACKET type_arguments OP_RBRACKET {
			$1->kind = Pycp::Ast::TypeHintKind::Subscript;
			$1->arguments = $3;
			$$ = $1;
		}
;

type_arguments: type_hint {
			$$ = new std::vector<Pycp::Ast::TypeHint*>();
			$$->push_back($1);
		}
	| type_arguments OP_COMMA type_hint {
			$1->push_back($3);
			$$ = $1;
		}
;

opt_return_hint: %empty {
			$$ = nullptr;
		}
	| OP_TYPE_ARROW type_hint {
			$$ = $2;
		}
;

// 参数定义项（形参）：
//   name              普通形参（调用侧按位置或关键字传皆可）
//   name = default    带默认值的普通形参（默认值可为任意表达式，定义时求值一次）
//   *args             可变位置形参（收集多余位置实参为元组）
//   **kwargs          可变关键字形参（收集未匹配关键字实参为字典）
//   *                 裸星号：仅作「其后形参为关键字-only」的分隔标记
// 顺序 / 唯一性 / 重名等全部结构校验集中在 make_func_expr（解析期 SyntaxError）。
parameter_def: IDENTIFIER {
			$$ = new Pycp::Ast::Param($1, nullptr,
			                          Pycp::Ast::ParamKind::Positional,
			                          @1.first_line, nullptr);
		}
		| IDENTIFIER OP_COLON type_hint {
			$$ = new Pycp::Ast::Param($1, nullptr,
			                          Pycp::Ast::ParamKind::Positional,
			                          @1.first_line, $3);
		}
		| IDENTIFIER OP_EQUALS expression {
			$$ = new Pycp::Ast::Param($1, static_cast<Expression*>($3),
			                          Pycp::Ast::ParamKind::Positional,
			                          @1.first_line, nullptr);
		}
		| IDENTIFIER OP_COLON type_hint OP_EQUALS expression {
			$$ = new Pycp::Ast::Param($1, static_cast<Expression*>($5),
			                          Pycp::Ast::ParamKind::Positional,
			                          @1.first_line, $3);
		}
		| OP_MULTIPLY IDENTIFIER {
			$$ = new Pycp::Ast::Param($2, nullptr,
			                          Pycp::Ast::ParamKind::VarPositional,
			                          @1.first_line, nullptr);
		}
		| OP_MULTIPLY IDENTIFIER OP_COLON type_hint {
			$$ = new Pycp::Ast::Param($2, nullptr,
			                          Pycp::Ast::ParamKind::VarPositional,
			                          @1.first_line, $4);
		}
		| OP_MULTIPLY IDENTIFIER OP_COLON type_hint OP_EQUALS expression {
			$$ = new Pycp::Ast::Param($2, static_cast<Expression*>($6),
			                          Pycp::Ast::ParamKind::VarPositional,
			                          @1.first_line, $4);
		}
		| OP_POWER IDENTIFIER {
			$$ = new Pycp::Ast::Param($2, nullptr,
			                          Pycp::Ast::ParamKind::VarKeyword,
			                          @1.first_line, nullptr);
		}
		| OP_POWER IDENTIFIER OP_COLON type_hint {
			$$ = new Pycp::Ast::Param($2, nullptr,
			                          Pycp::Ast::ParamKind::VarKeyword,
			                          @1.first_line, $4);
		}
		| OP_POWER IDENTIFIER OP_COLON type_hint OP_EQUALS expression {
			$$ = new Pycp::Ast::Param($2, static_cast<Expression*>($6),
			                          Pycp::Ast::ParamKind::VarKeyword,
			                          @1.first_line, $4);
		}
		| OP_MULTIPLY {
			$$ = new Pycp::Ast::Param(nullptr, nullptr,
			                          Pycp::Ast::ParamKind::BareStar,
			                          @1.first_line, nullptr);
		}
;

// 参数列表：逗号分隔的形参项。形如 (a, b = 1, *args, c, **kwargs) 或空 ()。
parameter_list: %empty {
				$$ = new std::vector<Pycp::Ast::Param*>();
		}
		| parameter_def {
				$$ = new std::vector<Pycp::Ast::Param*>();
				$$->push_back($1);
		}
		| parameter_list OP_COMMA parameter_def {
				$1->push_back($3);
				$$ = $1;
		}
;

// 序列字面量元素列表（列表字面量 [a, b] 专用）：逗号分隔的表达式，不支持关键字实参。
arguments: %empty {
				$$ = new std::vector<Expression*>();
		}
		| expression {
				$$ = new std::vector<Expression*>();
				$$->push_back(static_cast<Expression*>($1));
		}
		| arguments OP_COMMA expression {
				$1->push_back(static_cast<Expression*>($3));
				$$ = $1;
		}
		| arguments OP_COMMA {
				// 尾逗号（Python 风格）：[a, ]
				$$ = $1;
		}
;

// 调用实参列表：逗号分隔的实参项（位置实参 / 关键字实参 name = expr）。
// 形如 (1, a + 2) 或 (x, k = 1) 或空 ()。
// 关键字实参写作「expression OP_EQUALS expression」而非「IDENTIFIER OP_EQUALS」，
// 以避免与表达式归约产生 LALR 冲突：左侧在语义动作中校验必须是裸标识符。
call_arguments: %empty {
				$$ = new std::vector<CallArg>();
		}
		| call_arg_item {
				$$ = new std::vector<CallArg>();
				if ($1 != nullptr) $$->push_back(*$1);
				delete $1;
		}
		| call_arguments OP_COMMA call_arg_item {
				if ($3 != nullptr) $1->push_back(*$3);
				delete $3;
				$$ = $1;
		}
		| call_arguments OP_COMMA {
				// 尾逗号（Python 风格）：f(a, )
				$$ = $1;
		}
;

// 单个调用实参项：
//   expression                       位置实参
//   expression OP_EQUALS expression  关键字实参（左侧须为裸标识符，名字由左侧借用）
call_arg_item: expression {
				$$ = new CallArg{0, static_cast<Expression*>($1), nullptr,
				                 @1.first_line};
		}
		| expression OP_EQUALS expression {
				Expression* lhs = static_cast<Expression*>($1);
				Expression* rhs = static_cast<Expression*>($3);
				if (lhs == nullptr || rhs == nullptr) {
					$$ = nullptr;
				} else if (lhs->get_type() != NodeType::IDENTIFIER_EXPRESSION) {
					// Python 同样拒绝 f(a.b = 1) 这类写法（非裸标识符不可作关键字名）。
					report_syntax_error(
						@2.first_line,
						"keyword argument must be a plain identifier", -1);
					delete lhs;
					delete rhs;
					$$ = nullptr;
				} else {
					auto* id = static_cast<IdentifierExpression*>(lhs);
					$$ = new CallArg{1, rhs, new std::string(*id->name),
					                 @2.first_line};
					delete lhs;   // 只借用其名字
				}
		}
;

// map 字面量：{k1: v1, k2: v2, ...} 或空 {}。
// 每个键值对 key/value 均为普通表达式（键的可哈希性由运行时 SetItem 校验）。
// 跨行定义由 lexer 的 BRACKET_BODY 状态抑制括号内换行实现，此处无需 newlines。
map_literal: %empty {
				$$ = new std::vector<std::pair<Expression*, Expression*>>();
		}
		| map_pairs {
				$$ = $1;
		}
;

map_pairs: map_pair {
				$$ = new std::vector<std::pair<Expression*, Expression*>>();
				$$->push_back(*$1);
				delete $1;
		}
		| map_pairs OP_COMMA map_pair {
				$1->push_back(*$3);
				delete $3;
				$$ = $1;
		}
		| map_pairs OP_COMMA {
				// 尾逗号（Python 风格）：{k: v, }
				$$ = $1;
		}
;

map_pair: expression OP_COLON expression {
				$$ = new std::pair<Expression*, Expression*>(
					static_cast<Expression*>($1),
					static_cast<Expression*>($3)
				);
		}
;

// 函数定义语句：func name(params) { body }
// 语法糖 —— 等价于将匿名函数表达式赋值给 name，
// 与 .old PLY 版本的实现一致。
// 可选装饰器前缀：@decorator [换行] @decorator ... func name(...){...}，
// 装饰器列表存入 FunctionExpression::decorators，运行时由 codegen 逐个发射
// 装饰器调用替换（最靠近函数的装饰器最先应用）。
function_def_statement: KW_FUNC IDENTIFIER OP_LPARENTHESES parameter_list OP_RPARENTHESES opt_return_hint code_block {
			FunctionExpression* func = make_func_expr(
				$4,                                  // params
				new Program($7),                     // body
				*($2),                               // name
				@$.first_line
			);
			func->return_type_hint = $6;
			delete $2;

			AssignmentStatement* as = new AssignmentStatement(
				new IdentifierExpression(new std::string(func->name)),
				static_cast<Expression*>(func),
				@$.first_line
			);
			as->declaration = true;  // `func name(){}` 是声明，无需预先 `let`
			$$ = as;
		}
	| decorator_list KW_FUNC IDENTIFIER OP_LPARENTHESES parameter_list OP_RPARENTHESES opt_return_hint code_block {
			FunctionExpression* func = make_func_expr(
				$5,                                  // params
				new Program($8),                     // body
				*($3),                               // name
				@$.first_line,
				$1                                   // decorators
			);
			func->return_type_hint = $7;
			delete $3;

			AssignmentStatement* as = new AssignmentStatement(
				new IdentifierExpression(new std::string(func->name)),
				static_cast<Expression*>(func),
				@$.first_line
			);
			as->declaration = true;  // `@deco func name(){}` 是声明
			$$ = as;
		}
;

// 匿名函数表达式：func(params) { body }
function_expr: KW_FUNC OP_LPARENTHESES parameter_list OP_RPARENTHESES opt_return_hint code_block {
			FunctionExpression* func = make_func_expr(
				$3,                        // params
				new Program($6),           // body
				Pycp::ANONYMOUS_FUNCTION,  // name（config 常量）
				@$.first_line
			);
			func->return_type_hint = $5;
			$$ = func;
		}
;

// ============================================================
// 类定义：class name [inherits parent] { 成员变量... 方法... }
//
// 语法：
//   class name [inherits parent]{
//       variables...
//       functions...
//       func __initialize__(self, ...){...}
//       func __string__(self){...}
//       magic_methods...
//   }
//
// 成员变量声明：`name = expr` 或 `name`（仅声明）。
// 方法定义：`func name(params){ body }`（复用 function 语法）。
// 成员可用 @private / @public 修饰（可叠加多个装饰器修饰一个成员）。
// ============================================================
class_def_statement: KW_CLASS IDENTIFIER opt_inherits OP_LBRACE class_body OP_RBRACE {
			// 分离成员变量与方法。
			std::vector<Statement*>* members = static_cast<std::vector<Statement*>*>($5);
			std::vector<Statement*>* vars = new std::vector<Statement*>();
			std::vector<Statement*>* methods = new std::vector<Statement*>();
			for (Statement* m : *members) {
				if (m->get_type() == NodeType::MEMBER_VARIABLE) {
					vars->push_back(m);
				} else if (m->get_type() == NodeType::METHOD_DEFINITION) {
					methods->push_back(m);
				} else {
					delete m;
				}
			}
			delete members;
			$$ = new ClassDefinition($2, $3, vars, methods, @$.first_line);
		}
	// 装饰器列表 + class name {...}：类定义装饰（@readonly class B{} 常量绑定，可叠加）。
	| decorator_list KW_CLASS IDENTIFIER opt_inherits OP_LBRACE class_body OP_RBRACE {
			std::vector<Statement*>* members = static_cast<std::vector<Statement*>*>($6);
			std::vector<Statement*>* vars = new std::vector<Statement*>();
			std::vector<Statement*>* methods = new std::vector<Statement*>();
			for (Statement* m : *members) {
				if (m->get_type() == NodeType::MEMBER_VARIABLE) {
					vars->push_back(m);
				} else if (m->get_type() == NodeType::METHOD_DEFINITION) {
					methods->push_back(m);
				} else {
					delete m;
				}
			}
			delete members;
			$$ = new ClassDefinition($3, $4, vars, methods, @$.first_line,
			                         $1); // decorators
		}
;

// 匿名类表达式：class [inherits parent]{...}，无名字，内部名由 Codegen 填
// 入 config 常量 ANONYMOUS_CLASS。用于 `X = class inherits pycp.Object{...}`。
class_expr: KW_CLASS opt_inherits OP_LBRACE class_body OP_RBRACE {
			std::vector<Statement*>* members = static_cast<std::vector<Statement*>*>($4);
			std::vector<Statement*>* vars = new std::vector<Statement*>();
			std::vector<Statement*>* methods = new std::vector<Statement*>();
			for (Statement* m : *members) {
				if (m->get_type() == NodeType::MEMBER_VARIABLE) {
					vars->push_back(m);
				} else if (m->get_type() == NodeType::METHOD_DEFINITION) {
					methods->push_back(m);
				} else {
					delete m;
				}
			}
			delete members;
			// 匿名类：name 为 nullptr，Codegen 使用 ANONYMOUS_CLASS 内部名。
			$$ = new ClassExpression($2, vars, methods, @$.first_line);
		}
;

// 可选继承子句：inherits parent，无则 nullptr。
// parent 可为单个标识符（inherits A）或任意点号路径（inherits pycp.Object /
// inherits pycp.exceptions.ValueError）。
opt_inherits: %empty {
			$$ = nullptr;
		}
		| KW_INHERITS dotted_ident {
			$$ = $2;
		}
;

dotted_ident: IDENTIFIER {
			$$ = $1;
		}
		| dotted_ident OP_DOT IDENTIFIER {
			std::string* path = new std::string(*$1 + "." + *$3);
			delete $1;
			delete $3;
			$$ = path;
		}
;

// 类体：成员列表（成员变量或方法），可为空。
// 允许前导/尾部换行（与 code_block 一致）。
class_body: %empty {
			$$ = new std::vector<Statement*>();
		}
		| newlines {
			$$ = new std::vector<Statement*>();
		}
		| class_members {
			$$ = $1;
		}
		| class_members newlines {
			$$ = $1;
		}
		| newlines class_members {
			$$ = $2;
		}
		| newlines class_members newlines {
			$$ = $2;
		}
;

class_members: class_member {
			$$ = new std::vector<Statement*>();
			$$->push_back(static_cast<Statement*>($1));
		}
		| class_members newlines class_member {
			$1->push_back(static_cast<Statement*>($3));
			$$ = $1;
		}
;

class_member: member_variable {
			$$ = $1;
		}
		| method_definition {
			$$ = $1;
		}
		| class_member_with_modifier {
			$$ = $1;
		}
;

// 带装饰器的成员：装饰器列表后跟一个成员变量或方法。装饰器表达式可为单个
// 标识符（@private）或点分名称路径（@classtools.private），运行时求值得到
// 装饰器函数（如 classtools 导出的 private/public），由 MAKE_CLASS 调用该函数
// 设置被装饰对象的可见性；多个装饰器叠加时由内向外依次应用。
// 装饰器与成员之间、装饰器之间均允许换行（与 class_object 示例一致）。
class_member_with_modifier: decorator_list member_variable {
		MemberVariable* mv = static_cast<MemberVariable*>($2);
		mv->decorators = $1;
		$$ = $2;
	}
	| decorator_list method_definition {
		MethodDefinition* md = static_cast<MethodDefinition*>($2);
		md->decorators = $1;
		$$ = $2;
	}
;

// 装饰器表达式：单个标识符（@private）或点分名称路径（@classtools.private）。
// 前者解析为 IdentifierExpression，后者解析为链式 AttributeExpression，
// 复用现有属性访问表达式语义（运行时 LOAD_VAR + LOAD_ATTR 求值）。
decorator_expr: IDENTIFIER {
		$$ = new IdentifierExpression($1, @$.first_line);
	}
	| decorator_expr OP_DOT IDENTIFIER {
		$$ = new AttributeExpression(
			static_cast<Expression*>($1), $3, @$.first_line);
	}
;

// 装饰器列表：@d0 [换行] @d1 [换行] ...，按源码【自上而下】顺序收集。
// 列表长度即装饰器个数（单个装饰器为长度 1 的列表，与旧语法等价）；
// 应用语义与 Python 一致：列表末尾（最靠近被装饰对象）的装饰器最先应用，
// 即 @a 换行 @b 换行 target 等价于 a(b(target))。
decorator_list: OP_AT decorator_expr opt_newlines {
		std::vector<Expression*>* list = new std::vector<Expression*>();
		list->push_back(static_cast<Expression*>($2));
		$$ = list;
	}
	| decorator_list OP_AT decorator_expr opt_newlines {
		$1->push_back(static_cast<Expression*>($3));
		$$ = $1;
	}
;

// 可选换行（0 或多个 NEWLINE）。
opt_newlines: %empty
		| newlines
;

// 成员变量声明：可选初始值（var1 = Pycp.None()）。
// 无初始值则 value 为 nullptr，初始化由 __initialize__ 负责；
// 有初始值则实例化时自动求值并赋值给实例字段。
member_variable: IDENTIFIER {
			$$ = new MemberVariable($1, nullptr, @$.first_line, nullptr, nullptr);
		}
		| IDENTIFIER OP_COLON type_hint {
			$$ = new MemberVariable($1, nullptr, @$.first_line, nullptr, $3);
		}
		| IDENTIFIER OP_EQUALS expression {
			$$ = new MemberVariable($1, static_cast<Expression*>($3), @$.first_line,
			                        nullptr, nullptr);
		}
		| IDENTIFIER OP_COLON type_hint OP_EQUALS expression {
			$$ = new MemberVariable($1, static_cast<Expression*>($5), @$.first_line,
			                        nullptr, $3);
		}
;

// 方法定义：func name(params){ body }
method_definition: KW_FUNC IDENTIFIER OP_LPARENTHESES parameter_list OP_RPARENTHESES opt_return_hint code_block {
			FunctionExpression* func = make_func_expr(
				$4,                                  // params
				new Program($7),                     // body
				*($2),                               // name
				@$.first_line
			);
			func->return_type_hint = $6;
			delete $2;
			$$ = new MethodDefinition(func, @$.first_line);
		}
;

// ============================================================
// 条件判断语句
//   条件表达式不要求括号括起（如 `if a > b { ... }`）。
//   每个分支的执行块使用与函数体相同的 code_block 语法（大括号包裹，
//   内部以换行作为语句唯一分隔符）。
//   if / elif / else 是同一个条件语句的组成部分，关键字之间直接相邻，
//   不使用换行分隔（与函数定义 `func name(params) {}` 的单行结构一致）。
//   嵌套条件通过在 code_block 内再出现 if_statement 自然支持。
// ============================================================
if_statement: KW_IF expression code_block opt_elif_else {
			$$ = new IfStatement(
				new IfBranch(
					static_cast<Expression*>($2),
					new Program($3),
					@$.first_line
				),
				$4.elif_branches,   // elif 分支列表（可能为空）
				$4.else_body,       // else 代码块（可能为空指针）
				@$.first_line
			);
		}
;

// 可选的 elif / else 后缀。
// 返回一个 pair：第一项为 elif 分支列表，第二项为 else 代码块（无则 nullptr）。
// 采用非终结符承载返回值是 Bison 的惯用法；此处用一个辅助结构避免
// 多条 if_statement 分支造成的 shift/reduce 歧义。
opt_elif_else: %empty {
			$$ = IfSuffix{ new std::vector<IfBranch*>(), nullptr };
		}
		| elif_clauses {
			$$ = IfSuffix{ $1, nullptr };
		}
		| KW_ELSE code_block {
			$$ = IfSuffix{ new std::vector<IfBranch*>(), new Program($2) };
		}
		| elif_clauses KW_ELSE code_block {
			$$ = IfSuffix{ $1, new Program($3) };
		}
;

// elif 分支序列：一个或多个 elif，每个带条件表达式与大括号代码块。
elif_clauses: KW_ELIF expression code_block {
			$$ = new std::vector<IfBranch*>();
			$$->push_back(new IfBranch(
				static_cast<Expression*>($2),
				new Program($3),
				@$.first_line,
				/*is_elif=*/true
			));
		}
		| elif_clauses KW_ELIF expression code_block {
			$1->push_back(new IfBranch(
				static_cast<Expression*>($3),
				new Program($4),
				@$.first_line,
				/*is_elif=*/true
			));
			$$ = $1;
		}
;

// ============================================================
// 异常处理：try / catch / else 与 throw
//
//   try { ... } catch <types> [as <name>] { ... } catch { ... } else { ... }
//
// 设计要点（对齐 features.md 的构想，仅省略 finally）：
//   - catch 子句串由后缀非终结符 try_clauses 承载，避免多条 try 规则歧义；
//   - `}` 之后允许跨行写 catch / else（词法 EXPECT_ELIF 状态忽略换行与注释）；
//   - 裸 catch（`catch { }`）必须最后一个：其后的类型匹配永远不可达，
//     故在归约时按 Python 习惯报语法错误；
//   - else 仅在 try 体正常结束时执行，其内异常不被本条 try 捕获
//     （由 Codegen 的跳转布局保证）；
//   - 不提供 finally：需要清理时写 `catch { cleanup(); throw }`。
// ============================================================
try_statement: KW_TRY code_block try_clauses opt_try_else {
			$$ = new TryStatement(
				new Program($2),
				static_cast<std::vector<TryClause*>*>($3),
				$4 != nullptr ? new Program($4) : nullptr,
				@$.first_line
			);
		}
;

try_clauses: try_clause {
			$$ = new std::vector<TryClause*>();
			$$->push_back(static_cast<TryClause*>($1));
		}
		| try_clauses try_clause {
			TryClause* prev = $1->back();
			if (prev->type_names == nullptr || prev->type_names->empty()) {
				report_syntax_error(
					@2.first_line, "bare catch must be the last clause", -1);
			}
			$1->push_back(static_cast<TryClause*>($2));
			$$ = $1;
		}
;

try_clause: KW_CATCH catch_types opt_as_name code_block {
			$$ = new TryClause(
				static_cast<std::vector<std::string*>*>($2),
				$3,
				new Program($4),
				@$.first_line
			);
		}
		| KW_CATCH code_block {
			// 裸 catch：捕获一切（类型名列表为空）。
			$$ = new TryClause(nullptr, nullptr, new Program($2), @$.first_line);
		}
;

catch_types: catch_type {
			$$ = new std::vector<std::string*>();
			$$->push_back($1);
		}
		| OP_LPARENTHESES catch_type_list OP_RPARENTHESES {
			$$ = $2;
		}
;

catch_type_list: catch_type {
			$$ = new std::vector<std::string*>();
			$$->push_back($1);
		}
		| catch_type_list OP_BIT_OR catch_type {
			$1->push_back($3);
			$$ = $1;
		}
;

// 异常类型路径：任意长度点分路径，保存完整路径供类身份匹配。
catch_type: dotted_path {
			$$ = $1;
		}
;

dotted_path: IDENTIFIER {
			$$ = new std::string(*$1);
			delete $1;
		}
		| dotted_path OP_DOT IDENTIFIER {
			$$ = new std::string(*$1 + "." + *$3);
			delete $1;
			delete $3;
		}
;

opt_as_name: %empty {
			$$ = nullptr;
		}
		| KW_AS IDENTIFIER {
			$$ = $2;
		}
;

opt_try_else: %empty {
			$$ = nullptr;
		}
		| KW_ELSE code_block {
			$$ = $2;
		}
;

// throw：`throw <expr>` 抛出异常对象；裸 `throw` 重抛当前正在处理的异常
// （仅 catch 块内合法，由 Codegen 校验）。表达式不可能以 NEWLINE / `}` 起始，
// 故两种形式靠 1 个 lookahead 即可区分。
throw_statement: KW_THROW expression {
			$$ = new ThrowStatement(static_cast<Expression*>($2), @$.first_line);
		}
		| KW_THROW {
			$$ = new ThrowStatement(nullptr, @$.first_line);
		}
;

/// ============================================================
// loop 循环语句 / 无限循环表达式
//
// 语法形式：
//   loop if <cond> { }     条件循环（while 语义）：cond 为假时退出（每轮先判断）
//   loop { ... }           无限循环**表达式**（见 loop_expression）：等价 while true，
//                          用 break 退出；可带值：`x = loop { ... break 5 }`
//
// 历史（均已于 2026-10-11 移除）：`repeat if` / `repeat <N> [as <i>]` /
// `repeat from <a> to <b> [by <s>] [as <i>]`（原关键字 `repeat` 更名为 `loop`）。
// 计数/范围遍历请用 `for i in pycp.range(...)`。
// `repeat` / `to` / `by` 已释放为普通标识符；`as` 现仅用于 import 别名。
// ============================================================
loop_statement: KW_LOOP KW_IF expression code_block {
			$$ = new LoopStatement(
				static_cast<Expression*>($3),
				new Program($4),
				@$.first_line
			);
		}
;

// 无限循环表达式：loop { ... }（等价 while true；用 break 退出，可带返回值）。
loop_expression: KW_LOOP code_block {
			$$ = new LoopExpression(
				new Program($2),
				@$.first_line
			);
		}
;

// ============================================================
// f-string 字面量：f"..." / F"..."
// ------------------------------------------------------------
// 词法器保证 token 流形如：
//   LT_FSTRING_BEGIN (LT_FSTRING_TEXT | LT_FSTRING_EXPR_BEGIN expr LT_FSTRING_EXPR_END)* LT_FSTRING_END
// 插值内是完整表达式（走 expression 规则），故 `{f(a) + b[0]}` 等写法天然可用；
// 首版限制（块表达式 / 格式说明符 / 转换后缀 / 嵌套 / 多行）均在词法层或此处的
// 语义动作里报错。
// ============================================================
fstring_literal: LT_FSTRING_BEGIN fstring_items LT_FSTRING_END {
			$$ = new FStringLiteral($2, @$.first_line);
		}
;

fstring_items: %empty {
			$$ = new std::vector<FStringPart>();
		}
		| fstring_items fstring_item {
			$1->push_back($2);
			$$ = $1;
		}
;

fstring_item: LT_FSTRING_TEXT {
			FStringPart part;
			part.is_text = true;
			part.text = $1;      // 所有权随片段移交给 FStringLiteral
			part.expr = nullptr;
			$$ = part;
		}
		| LT_FSTRING_EXPR_BEGIN expression LT_FSTRING_EXPR_END {
			Expression* e = static_cast<Expression*>($2);
			if (expr_has_block_construct(e)) {
				report_syntax_error(@2.first_line,
					"block expressions (loop/match) are not allowed in f-string interpolation; "
					"compute the value into a variable first.", -1);
				delete e;
				e = new NoneLiteral(@2.first_line);   // 占位，避免后续空指针
			}
			FStringPart part;
			part.is_text = false;
			part.text = nullptr;
			part.expr = e;
			$$ = part;
		}
;

// ============================================================
// match 匹配表达式
// ============================================================
// 语法：
//   match <scrutinee> {
//   case <常量 [or 常量 …]> => <表达式>
//   case <标识符> if <守卫> => <表达式>
//   case <标识符>           => <表达式>          // 裸标识符 = 绑定（默认分支）
//   }
// 或（语句模式，所有分支均为代码块）：
//   match <scrutinee> {
//   case <模式> { <语句…> }
//   }
//
// 约定：
//   * 每个分支必须以 `case` 开头；表达式分支用 `=>`，语句分支直接跟 `{ ... }`。
//   * 同一个 match 不得混用语句分支与表达式分支；默认绑定分支必须放在最后。
//   * scrutinee 只求值一次（codegen 存入临时变量后反复读取）。
//   * 单个「裸标识符」模式是绑定且恒真（默认分支），RHS 可引用该名；常量必须写成
//     非裸标识符形式（字面量 / maths.PI / (expr) / or 列表）。
//   * `or` 列表整体按常量逐项 `==` 比较，命中任一即匹配。
//   * 语句模式 match 若被用在表达式位置（赋值右侧、实参等）由 codegen 报错。
//   * 模式里的 `or` 是 alternatives 分隔符，与表达式里的逻辑 `or` 同 token 不同
//     上下文——模式原子取 additive_expression 层级，天然不含 or/and/比较，
//     从文法上消除歧义。
// ============================================================
match_expression: KW_MATCH expression OP_LBRACE match_branches OP_RBRACE {
			std::vector<MatchBranch*>* branches =
				static_cast<std::vector<MatchBranch*>*>($4);
			validate_match_branches(branches);
			$$ = new MatchExpression(
				static_cast<Expression*>($2),
				branches,
				@$.first_line
			);
		}
;

// 分支表（结构对齐 code_block：允许空表、前导/尾随/分支间空行）。
match_branches: %empty {
			$$ = new std::vector<MatchBranch*>();
		}
		| newlines {
			$$ = new std::vector<MatchBranch*>();
		}
		| match_branch_list {
			$$ = $1;
		}
		| newlines match_branch_list {
			$$ = $2;
		}
		| match_branch_list newlines {
			$$ = $1;
		}
		| newlines match_branch_list newlines {
			$$ = $2;
		}
;

match_branch_list: match_branch {
			std::vector<MatchBranch*>* v = new std::vector<MatchBranch*>();
			v->push_back(static_cast<MatchBranch*>($1));
			$$ = v;
		}
		| match_branch_list newlines match_branch {
			static_cast<std::vector<MatchBranch*>*>($1)->push_back(
				static_cast<MatchBranch*>($3));
			$$ = $1;
		}
;

// 模式：常量列表（含 or 列表）/ 绑定 + 守卫。
// 单原子且为裸标识符 → Bind（恒真默认分支，所有权转移其名字）；否则 → Constants。
match_pattern: pattern_atom_list {
			std::vector<Expression*>* atoms =
				static_cast<std::vector<Expression*>*>($1);
			MatchBranch* b = new MatchBranch();
			if (atoms->size() == 1 &&
			    (*atoms)[0]->get_type() == NodeType::IDENTIFIER_EXPRESSION) {
				IdentifierExpression* id =
					static_cast<IdentifierExpression*>((*atoms)[0]);
				b->kind = MatchPatternKind::Bind;
				b->bind_name = id->name;   // 所有权转移，避免拷贝
				id->name = nullptr;
				delete id;
				delete atoms;
			} else {
				b->kind = MatchPatternKind::Constants;
				b->constants = atoms;
			}
			$$ = b;
		}
		| IDENTIFIER KW_IF expression {
			MatchBranch* b = new MatchBranch();
			b->kind = MatchPatternKind::BindGuard;
			b->bind_name = new std::string(*$1);
			delete $1;
			b->guard = static_cast<Expression*>($3);
			$$ = b;
		}
;

// 模式原子：刻意取 additive_expression 层级（不含 or/and/比较），
// 使 `1 or 2` 在此上下文只能按 alternatives 解析，不会与逻辑 `or` 竞争。
pattern_atom_list: pattern_atom {
			std::vector<Expression*>* v = new std::vector<Expression*>();
			v->push_back(static_cast<Expression*>($1));
			$$ = v;
		}
		| pattern_atom_list KW_OR pattern_atom {
			static_cast<std::vector<Expression*>*>($1)->push_back(
				static_cast<Expression*>($3));
			$$ = $1;
		}
;

pattern_atom: additive_expression {
			$$ = $1;
		}
;

// match 分支的语句体：直接跟在模式之后（无 `=>`），结构同 code_block，
// 允许空块 `{}`。Map 字面量使用 `#{`，在词法层与代码块区分。
match_rhs_block: OP_LBRACE OP_RBRACE {
			$$ = new std::vector<Statement*>();
		}
		| OP_LBRACE newlines OP_RBRACE {
			$$ = new std::vector<Statement*>();
		}
		| OP_LBRACE statements OP_RBRACE {
			$$ = $2;
		}
		| OP_LBRACE newlines statements OP_RBRACE {
			$$ = $3;
		}
		| OP_LBRACE statements newlines OP_RBRACE {
			$$ = $2;
		}
		| OP_LBRACE newlines statements newlines OP_RBRACE {
			$$ = $3;
		}
;

match_branch: KW_CASE match_pattern OP_ARROW expression {
			MatchBranch* b = static_cast<MatchBranch*>($2);
			b->rhs_is_block = false;
			b->rhs_expr = static_cast<Expression*>($4);
			b->line = @$.first_line;
			$$ = b;
		}
		| KW_CASE match_pattern match_rhs_block {
			MatchBranch* b = static_cast<MatchBranch*>($2);
			b->rhs_is_block = true;
			b->rhs_block = new Program(static_cast<std::vector<Statement*>*>($3));
			b->line = @$.first_line;
			$$ = b;
		}
;

// break 语句：退出当前一层循环；
// 仅 `loop { }` 内可带返回值（Rust 风格 `break <值>`），其它循环内带值由 codegen 报错。
break_statement: KW_BREAK {
			$$ = new BreakStatement(nullptr, @$.first_line);
		}
		| KW_BREAK expression {
			$$ = new BreakStatement(static_cast<Expression*>($2), @$.first_line);
		}
;

// continue 语句：跳到当前最内层循环的下一轮。
// 无值（continue 不是表达式），故不与 `loop { }` 的带值 break 交互；
// 仅影响最内层循环（由 codegen 的循环栈 push/pop 天然保证）。
continue_statement: KW_CONTINUE {
		$$ = new ContinueStatement(@$.first_line);
	}
;

// foreach 语句：for 变量 in 表达式 { 语句体 }
// 遍历可迭代对象（List/String）的每个元素绑定到变量。expression 不以
// OP_LBRACE 起始、code_block 以 OP_LBRACE 起始，两者边界无歧义。
for_statement: KW_FOR IDENTIFIER KW_IN expression code_block {
			$$ = new ForeachStatement(
				$2,
				static_cast<Expression*>($4),
				new Program($5),
				@$.first_line
			);
		}
;

// 模块路径：单段或点号多段（`a` / `a.b` / `a.b.c`）。
// 语义动作把各段以 '.' 拼成一个字符串（AST 只保存完整模块名）；父子关系与
// 解析顺序由 loader 负责——先按完整名解析，全部探测失败后再按
// 「父模块 + 同名成员」回退（见 src/abi/PycpABI.cpp 的 ImportModule）。
module_path: IDENTIFIER %prec MODULE_PATH_DOT {
			$$ = $1;
		}
		| module_path OP_DOT IDENTIFIER {
			$$ = new std::string(*$1 + "." + *$3);
			delete $1;
			delete $3;
		}
;

// import 语句：import foo / import foo as bar / import pkg.sub
// 点号路径按 Python 语义只绑定首段（见 PycpCodegen.cpp）。
import_statement: KW_IMPORT module_path {
			$$ = new ImportStatement($2, nullptr, @$.first_line);
		}
		| KW_IMPORT module_path KW_AS IDENTIFIER {
			$$ = new ImportStatement($2, $4, @$.first_line);
		}
;

// from ... import ... 语句：from module import name1, name2, ...
// 名称均为普通标识符（含 super/private/public，它们不再是关键字）。
from_import_statement: KW_FROM module_path KW_IMPORT from_import_names {
		$$ = new FromImportStatement($2, $4, @$.first_line);
	}
;

// 导入名称列表：逗号分隔的标识符。
from_import_names: IDENTIFIER {
		$$ = new std::vector<std::string*>();
		$$->push_back($1);
	}
	| from_import_names OP_COMMA IDENTIFIER {
		$1->push_back($3);
		$$ = $1;
	}
;

return_statement: KW_RETURN expression {
		$$ = new ReturnStatement(
			static_cast<Expression*>($2),
			@$.first_line
		);
	}
	| KW_RETURN {
		// 裸 `return` 等价于 `return None`；下游 Codegen / AOT 已按
		// NoneLiteral 特判，无需新增字节码或 AST 类型。
		$$ = new ReturnStatement(new NoneLiteral(@$.first_line),
		                         @$.first_line);
	}
;

// 赋值与声明：
//   `x = v`           仅用于对【已声明】变量赋值（Codegen 发 STORE_VAR_ASSIGN，
//                     运行期未声明则抛 NameError）。
//   `obj.attr = v`    成员赋值；`obj[k] = v` 下标赋值。
//   `let x` / `let x: T` / `let x = v` / `let x: T = v`
//                     声明变量；省略初值时绑定全局默认 Object 单例，
//                     类型标注 T 仅作元数据（不参与运行期校验）。
assignment_statement: primary_expression OP_EQUALS expression {
		// 赋值目标复用 primary_expression（标识符或属性访问 / 下标）。
		// 非法的目标（字面量、调用、函数等）在 Codegen 中校验拒绝。
		$$ = new AssignmentStatement(
			static_cast<Expression*>($1),
			static_cast<Expression*>($3),
			@$.first_line,
			nullptr,
			nullptr
		);
	}
	| KW_LET IDENTIFIER {
		$$ = new LetStatement($2, nullptr, nullptr, @$.first_line);
	}
	| KW_LET IDENTIFIER OP_COLON type_hint {
		$$ = new LetStatement($2, $4, nullptr, @$.first_line);
	}
	| KW_LET IDENTIFIER OP_EQUALS expression {
		$$ = new LetStatement($2, nullptr, static_cast<Expression*>($4),
		                      @$.first_line);
	}
	| KW_LET IDENTIFIER OP_COLON type_hint OP_EQUALS expression {
		$$ = new LetStatement($2, $4, static_cast<Expression*>($6),
		                      @$.first_line);
	}
;

// 逻辑或（最低优先级，左结合，短路求值）：
//   `a or b` 在 a 为真时结果为 a，否则为 b（返回操作数本身，不强制转 Boolean）。
or_expression: and_expression
	| or_expression KW_OR and_expression {
		$$ = new BinaryExpression(
			BinaryOp::LOGICAL_OR,
			static_cast<Expression*>($1),
			static_cast<Expression*>($3),
			@$.first_line
		);
	}
;

// 逻辑与（左结合，短路求值）：
//   `a and b` 在 a 为假时结果为 a，否则为 b（返回操作数本身）。
and_expression: not_expression
	| and_expression KW_AND not_expression {
		$$ = new BinaryExpression(
			BinaryOp::LOGICAL_AND,
			static_cast<Expression*>($1),
			static_cast<Expression*>($3),
			@$.first_line
		);
	}
;

expression: or_expression
;

// 逻辑取反：Python 风格优先级（低于比较表达式）。
//   `not a == b` 解析为 `not (a == b)`；`not x in y` 解析为 `not (x in y)`。
//   `!` 为 `not` 的完全别名（同优先级、同结果）；两者均可链式（`not not x` / `!!x`）。
not_expression: comparison_expression
	| KW_NOT not_expression {
		$$ = new UnaryExpression(
			UnaryOp::NOT,
			static_cast<Expression*>($2),
			@$.first_line
		);
	}
	| OP_BANG not_expression {
		$$ = new UnaryExpression(
			UnaryOp::NOT,
			static_cast<Expression*>($2),
			@$.first_line
		);
	}
;

// 位运算表达式层：| < ^ < & < 位移，全部左结合（与 Python 一致）。
bit_or_expression: bit_xor_expression
	| bit_or_expression OP_BIT_OR bit_xor_expression {
		$$ = new BinaryExpression(
			BinaryOp::BIT_OR,
			static_cast<Expression*>($1),
			static_cast<Expression*>($3),
			@$.first_line
		);
	}
;

bit_xor_expression: bit_and_expression
	| bit_xor_expression OP_BIT_XOR bit_and_expression {
		$$ = new BinaryExpression(
			BinaryOp::BIT_XOR,
			static_cast<Expression*>($1),
			static_cast<Expression*>($3),
			@$.first_line
		);
	}
;

bit_and_expression: shift_expression
	| bit_and_expression OP_BIT_AND shift_expression {
		$$ = new BinaryExpression(
			BinaryOp::BIT_AND,
			static_cast<Expression*>($1),
			static_cast<Expression*>($3),
			@$.first_line
		);
	}
;

// 位移表达式：优先级低于加减、高于位与（与 C/Python 一致），左结合。
//   `1 + 2 << 3` 解析为 (1 + 2) << 3；`1 << 2 + 3` 解析为 1 << (2 + 3)。
shift_expression: additive_expression
	| shift_expression OP_LSHIFT additive_expression {
		$$ = new BinaryExpression(
			BinaryOp::LSHIFT,
			static_cast<Expression*>($1),
			static_cast<Expression*>($3),
			@$.first_line
		);
	}
	| shift_expression OP_RSHIFT additive_expression {
		$$ = new BinaryExpression(
			BinaryOp::RSHIFT,
			static_cast<Expression*>($1),
			static_cast<Expression*>($3),
			@$.first_line
		);
	}
;

// 比较表达式：用于条件判断。优先级低于位移运算，
// 因此 `a + 1 > b * 2` 会被正确解析为 (a+1) > (b*2)。
comparison_expression: bit_or_expression
	| comparison_chain { $$ = $1; }
;

// 比较链：首个比较生成二元 BinaryExpression，后续经 make_comparison_chain 提升为链。
// 括号表达式先归约为 bit_or_expression，不会被误当作同层链而拆解。
comparison_chain:
	bit_or_expression OP_LT bit_or_expression {
		$$ = new BinaryExpression(BinaryOp::LESS_THAN, static_cast<Expression*>($1), static_cast<Expression*>($3), @$.first_line);
	}
	| comparison_chain OP_LT bit_or_expression {
		$$ = make_comparison_chain(static_cast<Expression*>($1), BinaryOp::LESS_THAN, static_cast<Expression*>($3), @$.first_line);
	}
	| bit_or_expression OP_GT bit_or_expression {
		$$ = new BinaryExpression(BinaryOp::GREATER_THAN, static_cast<Expression*>($1), static_cast<Expression*>($3), @$.first_line);
	}
	| comparison_chain OP_GT bit_or_expression {
		$$ = make_comparison_chain(static_cast<Expression*>($1), BinaryOp::GREATER_THAN, static_cast<Expression*>($3), @$.first_line);
	}
	| bit_or_expression OP_LE bit_or_expression {
		$$ = new BinaryExpression(BinaryOp::LESS_EQUAL, static_cast<Expression*>($1), static_cast<Expression*>($3), @$.first_line);
	}
	| comparison_chain OP_LE bit_or_expression {
		$$ = make_comparison_chain(static_cast<Expression*>($1), BinaryOp::LESS_EQUAL, static_cast<Expression*>($3), @$.first_line);
	}
	| bit_or_expression OP_GE bit_or_expression {
		$$ = new BinaryExpression(BinaryOp::GREATER_EQUAL, static_cast<Expression*>($1), static_cast<Expression*>($3), @$.first_line);
	}
	| comparison_chain OP_GE bit_or_expression {
		$$ = make_comparison_chain(static_cast<Expression*>($1), BinaryOp::GREATER_EQUAL, static_cast<Expression*>($3), @$.first_line);
	}
	| bit_or_expression OP_EQ bit_or_expression {
		$$ = new BinaryExpression(BinaryOp::EQUAL, static_cast<Expression*>($1), static_cast<Expression*>($3), @$.first_line);
	}
	| comparison_chain OP_EQ bit_or_expression {
		$$ = make_comparison_chain(static_cast<Expression*>($1), BinaryOp::EQUAL, static_cast<Expression*>($3), @$.first_line);
	}
	| bit_or_expression OP_NE bit_or_expression {
		$$ = new BinaryExpression(BinaryOp::NOT_EQUAL, static_cast<Expression*>($1), static_cast<Expression*>($3), @$.first_line);
	}
	| comparison_chain OP_NE bit_or_expression {
		$$ = make_comparison_chain(static_cast<Expression*>($1), BinaryOp::NOT_EQUAL, static_cast<Expression*>($3), @$.first_line);
	}
	| bit_or_expression KW_IN bit_or_expression {
		$$ = new BinaryExpression(BinaryOp::IS_IN, static_cast<Expression*>($1), static_cast<Expression*>($3), @$.first_line);
	}
	| comparison_chain KW_IN bit_or_expression {
		$$ = make_comparison_chain(static_cast<Expression*>($1), BinaryOp::IS_IN, static_cast<Expression*>($3), @$.first_line);
	}
;
additive_expression: multiplicative_expression
    | additive_expression OP_PLUS multiplicative_expression {
			$$ = new BinaryExpression(
				BinaryOp::PLUS,
				static_cast<Expression*>($1),
				static_cast<Expression*>($3),
				@$.first_line
			);
		}
    | additive_expression OP_MINUS multiplicative_expression {
			$$ = new BinaryExpression(
				BinaryOp::MINUS,
				static_cast<Expression*>($1),
				static_cast<Expression*>($3),
				@$.first_line
			);
		}
    ;

multiplicative_expression: unary_expression
    | multiplicative_expression OP_MULTIPLY unary_expression {
			$$ = new BinaryExpression(
				BinaryOp::MULTIPLY,
				static_cast<Expression*>($1),
				static_cast<Expression*>($3),
				@$.first_line
			);
		}
    | multiplicative_expression OP_DIVIDE unary_expression {
			$$ = new BinaryExpression(
				BinaryOp::DIVIDE,
				static_cast<Expression*>($1),
				static_cast<Expression*>($3),
				@$.first_line
			);
		}
    ;

// 乘方：右结合，优先级高于一元取负（-2**2 == -(2**2)）
unary_expression: power_expression
		| OP_MINUS power_expression %prec UMINUS {
			$$ = new UnaryExpression(
				UnaryOp::UMINUS,
				static_cast<Expression*>($2),
				@$.first_line
			);
		}
		// 异常糖与透明前缀：`try f()` / `try? f()` / `try! f()`。
		// 三者均只吃 postfix 链（见 try_operand），故 `try {` 恒为块形式。
		| KW_TRY try_operand {
			// 透明前缀：零语义，直接求值 operand（仅作可读性标注）。
			$$ = new TryExpression(TryExprKind::PREFIX,
			                       static_cast<Expression*>($2), @$.first_line);
		}
		| KW_TRY_NONE try_operand {
			// try? f()：捕获一切异常，整个表达式求值为 None。
			$$ = new TryExpression(TryExprKind::NONE,
			                       static_cast<Expression*>($2), @$.first_line);
		}
		| KW_TRY_FATAL try_operand {
			// try! f()：异常时打印回溯并终止进程。
			$$ = new TryExpression(TryExprKind::FATAL,
			                       static_cast<Expression*>($2), @$.first_line);
		};

power_expression: of_expression
		| of_expression OP_POWER unary_expression {
			$$ = new BinaryExpression(
				BinaryOp::POWER,
				static_cast<Expression*>($1),
				static_cast<Expression*>($3),
				@$.first_line
			);
		};

// 反向成员访问：`a of b` 等价于 `b.a`（左操作数 a 必为裸标识符，作为属性名，
// 不做变量求值）。右结合：`a of b of c` ≡ `a of (b of c)` ≡ `(c.b).a`。
// 与 `.` 同优先级（最紧）——右操作数复用 primary_expression 的完整后缀链
// （属性 / 调用 / 下标），故 `a of b.c`、`a of obj.method()`、`a of obj[0]` 均可用。
of_expression: IDENTIFIER KW_OF of_expression {
			$$ = new AttributeExpression(
				static_cast<Expression*>($3),
				$1,
				@$.first_line
			);
		}
		| primary_expression;

// `try` / `try?` / `try!` 的操作数：标识符、括号表达式、List/FixedList/Map 字面量 + 后缀链。
// `try {` 恒为 try_statement 的块形式；Map 字面量以 `#{` 起始，可直接作操作数。
try_operand: try_operand_base {
			$$ = $1;
		}
		| try_operand OP_DOT IDENTIFIER {
			$$ = new AttributeExpression(
				static_cast<Expression*>($1),
				$3,
				@$.first_line
			);
		}
		| try_operand OP_LBRACKET expression OP_RBRACKET {
			$$ = new IndexExpression(
				static_cast<Expression*>($1),
				static_cast<Expression*>($3),
				@$.first_line
			);
		}
		| try_operand OP_LPARENTHESES call_arguments OP_RPARENTHESES {
			$$ = make_call_expr(static_cast<Expression*>($1), $3, @$.first_line);
		}
;

try_operand_base: IDENTIFIER {
			$$ = new IdentifierExpression($1, @$.first_line);
		}
		| OP_LPARENTHESES expression OP_RPARENTHESES {
			$$ = $2;
		}
		| LT_MAP_BEGIN map_literal OP_RBRACE {
			$$ = new MapLiteral(
				static_cast<std::vector<std::pair<Expression*, Expression*>>*>($2),
				@$.first_line
			);
		}
		| LT_FIXEDLIST_BEGIN arguments OP_RBRACKET {
			$$ = new FixedListLiteral(
				static_cast<std::vector<Expression*>*>($2),
				@$.first_line
			);
		}
		| OP_LBRACKET arguments OP_RBRACKET {
			$$ = new ListLiteral(
				static_cast<std::vector<Expression*>*>($2),
				@$.first_line
			);
		}
;

primary_expression: LT_INTEGER {
			$$ = new IntegerLiteral($1, @$.first_line);
		}
		| LT_FLOAT {
			$$ = new FloatLiteral($1, @$.first_line);
		}
		| LT_DECIMAL {
			// d/D 后缀字面量：以原文文本精确构造 Decimal（保留尾零等
			// 十进制语义，如 0.10d -> Decimal("0.10")）。
			$$ = new DecimalLiteral($1, @$.first_line);
		}
		| LT_STRING {
			$$ = new StringLiteral($1, @$.first_line);
		}
		| fstring_literal {
			$$ = $1;
		}
		| KW_NONE {
			$$ = new NoneLiteral(@$.first_line);
		}
		| ELLIPSIS {
			$$ = new EllipsisLiteral(@$.first_line);
		}
		| KW_TRUE {
			$$ = new BooleanLiteral(true, @$.first_line);
		}
		| KW_FALSE {
			$$ = new BooleanLiteral(false, @$.first_line);
		}
		| OP_LPARENTHESES expression OP_RPARENTHESES {
			$$ = $2;
		}
		| OP_LBRACKET arguments OP_RBRACKET {
			// 列表字面量：[a, b, c] 或空 []
			$$ = new ListLiteral(
				static_cast<std::vector<Expression*>*>($2),
				@$.first_line
			);
		}
		| LT_FIXEDLIST_BEGIN arguments OP_RBRACKET {
			// FixedList 字面量：#[a, b, c] 或空 #[]
			$$ = new FixedListLiteral(
				static_cast<std::vector<Expression*>*>($2),
				@$.first_line
			);
		}
		| LT_MAP_BEGIN map_literal OP_RBRACE {
			// map 字面量：#{k: v, ...} 或空 #{}
			$$ = new MapLiteral(
				static_cast<std::vector<std::pair<Expression*, Expression*>>*>($2),
				@$.first_line
			);
		}
		| IDENTIFIER {
			$$ = new IdentifierExpression($1, @$.first_line);
		}
		| function_expr {
			$$ = $1;
		}
		| class_expr {
			$$ = $1;
		}
		| loop_expression {
			$$ = $1;
		}
		| match_expression {
			$$ = $1;
		}
		| primary_expression OP_LPARENTHESES call_arguments OP_RPARENTHESES {
			// 实参校验与折叠统一在 make_call_expr 中完成（与 try 前缀共用）。
			$$ = make_call_expr(static_cast<Expression*>($1), $3, @$.first_line);
		}
		| primary_expression OP_DOT IDENTIFIER {
			$$ = new AttributeExpression(
				static_cast<Expression*>($1),
				$3,
				@$.first_line
			);
		}
		| primary_expression OP_LBRACKET expression OP_RBRACKET {
			// 下标访问：obj[key]
			$$ = new IndexExpression(
				static_cast<Expression*>($1),
				static_cast<Expression*>($3),
				@$.first_line
			);
		}
;

%%

int Pycp_parse_error_count = 0;

void Pycperror(Node*& _, const char *s) {
	// 词法错误已由 lexer 输出并停止扫描，此时 parser 因提前 EOF 触发的
	// 语法错误是次生的，直接忽略，避免重复输出。
	if (g_lexer_error) {
		return;
	}
	++Pycp_parse_error_count;
	// Bison 内部默认 "syntax error" 统一规范为 Python 风格的语法错误文案；
	// verbose 模式下保留 unexpected / expecting 细节，避免笼统的 invalid syntax。
	std::string msg(s);
	if (msg == "syntax error") {
		msg = "SyntaxError: invalid syntax";
	} else if (msg.compare(0, 13, "syntax error,") == 0) {
		msg = "SyntaxError:" + msg.substr(13);
	}
	// Python 风格位置块（File 行 + 源码行 + caret）+ 错误文案。
	std::cerr << Pycp::Diag::FormatLocation(g_current_source_path, Pycplineno, -1)
	          << msg << std::endl;
}

Node* parse(const std::string& text){
	Node* _final_asttree = nullptr;
	// 串行化 + 上下文保存/恢复 + 重置错误计数/行号/词法状态。
	ParseContextGuard ctx(nullptr, 1, true);
	PycpLexerResetState();

	ScanBufferGuard buffer(Pycp_scan_string(text.c_str()));

	Pycpparse(_final_asttree);

	// 词法或语法错误：释放部分 AST 并返回 nullptr 中止解析（避免泄漏）。
	if (g_lexer_error || Pycp_parse_error_count > 0) {
		delete _final_asttree;
		return nullptr;
	}

	return _final_asttree;
}

// 带显式源路径的文本解析：调用方无需在锁外写全局源路径/错误计数。
Node* parse_text(const std::string& text, const std::string& path, int initial_line){
	Node* _final_asttree = nullptr;
	ParseContextGuard ctx(path.c_str(), initial_line, true);
	PycpLexerResetState();
	ScanBufferGuard buffer(Pycp_scan_string(text.c_str()));
	Pycpparse(_final_asttree);
	if (g_lexer_error || Pycp_parse_error_count > 0) {
		delete _final_asttree;
		return nullptr;
	}
	return _final_asttree;
}

// 面向文件源码的预处理解析入口（供 ast.parse / AOT 第二趟使用）：
// 与 parsef 使用完全相同的预处理和诊断行号映射规则。
Node* parse_source_text(const std::string& text, const std::string& path){
	Node* _final_asttree = nullptr;
	ParseContextGuard ctx(path.c_str(), 1, true);
	Pycp::Diag::RegisterSource(path, text);
	std::string processed;
	if (!Pycp::Preprocessor::process(text, path, processed)) {
		return nullptr;
	}
	PycpLexerResetState();
	ScanBufferGuard buffer(Pycp_scan_string(processed.c_str()));
	Pycpparse(_final_asttree);
	if (g_lexer_error || Pycp_parse_error_count > 0) {
		delete _final_asttree;
		return nullptr;
	}
	return _final_asttree;
}

Node* parsef(const std::string& path){
	ParseContextGuard ctx(path.c_str(), 1, true);

	std::ifstream file(path);
	if (!file) {
		// 文件不存在 / 不可读：明确报错，避免空文本被解析成
		// `SyntaxError: invalid syntax`（曾出现在 pycp -m aot 入口路径）。
		throw Pycp::FileNotFoundError(
			"No such file or directory: '" + path + "'");
	}
	std::string text((std::istreambuf_iterator<char>(file)),
					 std::istreambuf_iterator<char>());

	file.close();

	// 登记【原始】源码文本供诊断回显。必须登记原始文本而非预处理产物：
	// 预处理会插入行指令改写行号与文件名，回显需按原始物理行号。
	Pycp::Diag::RegisterSource(path, text);

	// 文本层预处理（# replace / # define / 行指令保留）：
	// 失败时错误已按 "File \"<path>\", line <n>" 两行格式输出，返回 nullptr 中止。
	std::string processed;
	if (!Pycp::Preprocessor::process(text, path, processed)) {
		return nullptr;
	}

	// 与 parse() 共享同一 ParseContextGuard：不再次进入 parse()，
	// 避免全局 Flex/Bison 状态被嵌套重置。
	PycpLexerResetState();
	Node* _final_asttree = nullptr;
	ScanBufferGuard buffer(Pycp_scan_string(processed.c_str()));
	Pycpparse(_final_asttree);
	if (g_lexer_error || Pycp_parse_error_count > 0) {
		delete _final_asttree;
		return nullptr;
	}
	return _final_asttree;
}

// 单语句解析 ABI（REPL 逐条执行 / 外部复用）。
// 语义对标 Python 的 "single" 解析模式：解析【一段完整语句】
// （可能跨多行，如类/函数/列表定义），整体作为一个解析单元返回。
// 实现上复用整段解析（parse），将 buffer 解析为 Program；REPL 的续行
// 启发式已保证 buffer 在调用本函数时是完整的单条语句单元。
// ParseContextGuard 统一保存/恢复全局源路径、错误计数与词法状态；
// 调用方无需在锁外手动重置这些全局量。
Node* parse_statement(const std::string& text, int initial_line){
	Node* _final_asttree = nullptr;
	ParseContextGuard ctx(nullptr, initial_line, true);
	PycpLexerResetState();

	ScanBufferGuard buffer(Pycp_scan_string(text.c_str()));

	Pycpparse(_final_asttree);

	// 词法或语法错误：释放部分 AST 并返回 nullptr 中止解析（避免泄漏）。
	if (g_lexer_error || Pycp_parse_error_count > 0) {
		delete _final_asttree;
		return nullptr;
	}

	return _final_asttree;
}



