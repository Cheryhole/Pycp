#include "parser/PycpAstNode.hpp"

namespace Pycp::Ast {

// ============================================================
// 辅助函数
// ============================================================
static std::string unary_op_to_string(UnaryOp op) {
	switch (op) {
		case UnaryOp::UMINUS: return "UMINUS";
		case UnaryOp::NOT:    return "NOT";
		default: return "UNKNOWN";
	}
}

static std::string binary_op_to_string(BinaryOp op) {
	switch (op) {
		case BinaryOp::PLUS:     			return "PLUS";
		case BinaryOp::MINUS:    			return "MINUS";
		case BinaryOp::MULTIPLY: 			return "MULTIPLY";
		case BinaryOp::DIVIDE:   			return "DIVIDE";
		case BinaryOp::POWER:    			return "POWER";
		case BinaryOp::LESS_THAN:     return "LESS_THAN";
		case BinaryOp::GREATER_THAN:  return "GREATER_THAN";
		case BinaryOp::LESS_EQUAL:    return "LESS_EQUAL";
		case BinaryOp::GREATER_EQUAL: return "GREATER_EQUAL";
		case BinaryOp::EQUAL:         return "EQUAL";
		case BinaryOp::NOT_EQUAL:     return "NOT_EQUAL";
		case BinaryOp::IS_IN:         return "IS_IN";
		case BinaryOp::LSHIFT:        return "LSHIFT";
		case BinaryOp::RSHIFT:        return "RSHIFT";
		case BinaryOp::BIT_OR:        return "BIT_OR";
		case BinaryOp::BIT_XOR:       return "BIT_XOR";
		case BinaryOp::BIT_AND:       return "BIT_AND";
		case BinaryOp::LOGICAL_OR:    return "LOGICAL_OR";
		case BinaryOp::LOGICAL_AND:   return "LOGICAL_AND";
		default: return "UNKNOWN";
	}
}

// 释放装饰器列表（元素 + 容器），nullptr 安全。
static void free_decorators(std::vector<Expression*>*& decorators) {
	if (decorators != nullptr) {
		for (Expression* d : *decorators) delete d;
		delete decorators;
		decorators = nullptr;
	}
}

// ============================================================
// Program 实现
// ============================================================
Program::Program(std::vector<Statement*>* stmts)
	: statements(stmts) {}

Program::~Program() {
	if (statements == nullptr) {
	  return;
	}

	for (Statement* stmt : *statements) {
		delete stmt;
	}
	delete statements;
}

void Program::append(Statement* stmt) {
	statements->push_back(stmt);
}

std::string Program::to_string() const {
	std::string result;
	for (size_t i = 0; i < statements->size(); ++i) {
		if (i > 0) {
			result += "\n";
		}
		result += (*statements)[i]->to_string();
	}
	return result;
}

// ============================================================
// TypeHint / LetStatement 实现（标注为纯元数据，不参与运行）
// ============================================================
static const char* type_hint_kind_name(TypeHintKind kind) {
	switch (kind) {
		case TypeHintKind::Name:      return "Name";
		case TypeHintKind::Attribute: return "Attribute";
		case TypeHintKind::String:    return "String";
		case TypeHintKind::Ellipsis:  return "Ellipsis";
		case TypeHintKind::Subscript: return "Subscript";
		case TypeHintKind::Union:     return "Union";
	}
	return "Unknown";
}

TypeHint::~TypeHint() {
	if (arguments != nullptr) {
		for (TypeHint* arg : *arguments) delete arg;
		delete arguments;
	}
}

std::string TypeHint::to_string() const {
	std::string out = "<TypeHint: " + std::string(type_hint_kind_name(kind)) + " " + text;
	if (arguments != nullptr && !arguments->empty()) {
		out += "[";
		for (std::size_t i = 0; i < arguments->size(); ++i) {
			if (i > 0) out += ", ";
			if ((*arguments)[i] != nullptr) out += (*arguments)[i]->to_string();
		}
		out += "]";
	}
	return out + ">";
}

LetStatement::~LetStatement() {
	delete name;
	delete type_hint;
	delete value;
}

std::string LetStatement::to_string() const {
	std::string out = "<Let: " + (name != nullptr ? *name : std::string("?"));
	if (type_hint != nullptr) out += " : " + type_hint->to_string();
	if (value != nullptr) out += " = " + value->to_string();
	return out + ">";
}

// ============================================================
// 异常处理节点实现（try / catch / throw）
// ============================================================
TryClause::~TryClause() {
	if (type_names != nullptr) {
		for (std::string* n : *type_names) {
			delete n;
		}
		delete type_names;
	}
	delete as_name;
	delete body;
}

std::string TryClause::to_string() const {
	std::string out = "<Catch";
	if (type_names != nullptr && !type_names->empty()) {
		out += ": ";
		for (std::size_t i = 0; i < type_names->size(); ++i) {
			if (i != 0) out += " | ";
			out += *(*type_names)[i];
		}
		if (as_name != nullptr) out += " as " + *as_name;
	}
	if (body != nullptr) out += " " + body->to_string();
	return out + ">";
}

TryStatement::~TryStatement() {
	delete body;
	if (clauses != nullptr) {
		for (TryClause* c : *clauses) {
			delete c;
		}
		delete clauses;
	}
	delete else_body;
}

std::string TryStatement::to_string() const {
	std::string out = "<Try:";
	if (body != nullptr) out += " " + body->to_string();
	if (clauses != nullptr) {
		for (const TryClause* c : *clauses) {
			out += " " + c->to_string();
		}
	}
	if (else_body != nullptr) out += " <Else: " + else_body->to_string() + ">";
	return out + ">";
}

ThrowStatement::~ThrowStatement() {
	delete value;
}

std::string ThrowStatement::to_string() const {
	if (value == nullptr) return "<Throw: rethrow>";
	return "<Throw: " + value->to_string() + ">";
}

TryExpression::~TryExpression() {
	delete operand;
}

std::string TryExpression::to_string() const {
	const char* label = "<Try: ";
	if (kind == TryExprKind::NONE) {
		label = "<Try?: ";
	} else if (kind == TryExprKind::FATAL) {
		label = "<Try!: ";
	}
	std::string op = (operand != nullptr) ? operand->to_string() : std::string("?");
	return std::string(label) + op + ">";
}

// ============================================================
// AssignmentStatement 实现
// ============================================================
AssignmentStatement::AssignmentStatement(Expression* t, Expression* v, int line,
                                          std::vector<Expression*>* decos,
                                          TypeHint* hint)
	: target(t), value(v), decorators(decos), type_hint(hint) {
	lineno = line;
}

AssignmentStatement::~AssignmentStatement() {
	delete value;
	delete target;
	free_decorators(decorators);
	delete type_hint;
}

std::string AssignmentStatement::to_string() const {
	std::string out = "<Assignment: " + target->to_string() + " = " + value->to_string();
	if (type_hint != nullptr) out += " : " + type_hint->to_string();
	return out + ">";
}

// ============================================================
// ReturnStatement 实现
// ============================================================
ReturnStatement::ReturnStatement(Expression* expr, int line)
	: expression(expr) {
	lineno = line;
}

ReturnStatement::~ReturnStatement() {
	delete expression;
}

std::string ReturnStatement::to_string() const {
	return "<Return: " + expression->to_string() + ">";
}

// ============================================================
// ExpressionStatement 实现
// ============================================================
ExpressionStatement::ExpressionStatement(Expression* expr, int line)
	: expression(expr) {
	lineno = line;
}

ExpressionStatement::~ExpressionStatement() {
	delete expression;
}

std::string ExpressionStatement::to_string() const {
	return "<Expression: " + expression->to_string() + ">";
}

// ============================================================
// UnaryExpression 实现
// ============================================================
UnaryExpression::UnaryExpression(UnaryOp o, Expression* operand_, int line)
	: op(o), operand(operand_) {
	lineno = line;
}

UnaryExpression::~UnaryExpression() {
	delete operand;
}

std::string UnaryExpression::to_string() const {
	return "<Unary: " + unary_op_to_string(op) + " " + operand->to_string() + ">";
}

// ============================================================
// BinaryExpression 实现
// ============================================================
BinaryExpression::BinaryExpression(BinaryOp o, Expression* l, Expression* r, int line)
	: op(o), left(l), right(r) {
	lineno = line;
}

BinaryExpression::~BinaryExpression() {
	delete left;
	delete right;
}

std::string BinaryExpression::to_string() const {
	return "<Binary: " + left->to_string() + " " + binary_op_to_string(op) + " " + right->to_string() + ">";
}

// ============================================================
// ComparisonChainExpression 实现
// ============================================================
ComparisonChainExpression::ComparisonChainExpression(Expression* f,
                                                     std::vector<BinaryOp>* o,
                                                     std::vector<Expression*>* args,
                                                     int line)
	: first(f), ops(o), operands(args) {
	lineno = line;
}

ComparisonChainExpression::~ComparisonChainExpression() {
	delete first;
	if (ops != nullptr) delete ops;
	if (operands != nullptr) {
		for (Expression* e : *operands) delete e;
		delete operands;
	}
}

std::string ComparisonChainExpression::to_string() const {
	std::string result = "<CompareChain: " + (first ? first->to_string() : "<null>");
	if (ops != nullptr && operands != nullptr) {
		for (std::size_t i = 0; i < ops->size() && i < operands->size(); ++i) {
			result += " " + binary_op_to_string((*ops)[i]) + " " +
			          ((*operands)[i] ? (*operands)[i]->to_string() : "<null>");
		}
	}
	return result + ">";
}

// ============================================================
// FunctionExpression 实现
// ============================================================
FunctionExpression::FunctionExpression(std::vector<Param> p,
                                       Program* b,
                                       std::string n, int line,
                                       std::vector<Expression*>* decos,
                                       TypeHint* ret_hint)
	: name(std::move(n)), params(std::move(p)), body(b), decorators(decos),
	  return_type_hint(ret_hint) {
	lineno = line;
}

FunctionExpression::~FunctionExpression() {
	delete body;
	free_decorators(decorators);
	delete return_type_hint;
	for (Param& param : params) {
		delete param.name;
		delete param.default_value;
		delete param.type_hint;
	}
}

std::string FunctionExpression::to_string() const {
	std::string params_str;
	for (size_t i = 0; i < params.size(); ++i) {
		if (i > 0) params_str += ", ";
		// 星号前缀还原 Python 写法（*args / **kwargs）。
		if (params[i].kind == ParamKind::VarPositional) params_str += "*";
		else if (params[i].kind == ParamKind::VarKeyword) params_str += "**";
		if (params[i].name != nullptr) params_str += *(params[i].name);
		if (params[i].type_hint != nullptr) {
			params_str += ": " + params[i].type_hint->text;
		}
		if (params[i].default_value != nullptr) {
			params_str += " = " + params[i].default_value->to_string();
		}
	}

	std::string body_str = body->to_string();
	// 缩进处理
	size_t pos = 0;
	while (pos < body_str.length()) {
		pos = body_str.find('\n', pos);
		if (pos == std::string::npos) break;
		body_str.insert(pos + 1, "  ");
		pos += 3;
	}
	if (!body_str.empty()) {
		body_str = "\n  " + body_str + "\n";
	}

	std::string ret_str = (return_type_hint != nullptr)
	                          ? (" -> " + return_type_hint->text)
	                          : std::string();
	return "<Function: " + decorators_prefix(decorators) + name + "(" + params_str + ")" + ret_str + body_str + ">";
}

// ============================================================
// CallExpression 实现
// ============================================================
CallExpression::CallExpression(
	Expression* callee_,
	std::vector<Expression*> args, int line,
	std::vector<std::pair<std::string*, Expression*>> kwargs)
	: callee(callee_),
	  arguments(std::move(args)),
	  keyword_arguments(std::move(kwargs)) {
	lineno = line;
}

CallExpression::~CallExpression() {
	delete callee;
	for (Expression* arg : arguments) {
		delete arg;
	}
	for (auto& kv : keyword_arguments) {
		delete kv.first;
		delete kv.second;
	}
}

std::string CallExpression::to_string() const {
	std::string args_str;
	for (size_t i = 0; i < arguments.size(); ++i) {
		if (i > 0) args_str += ", ";
		args_str += arguments[i]->to_string();
	}
	for (size_t i = 0; i < keyword_arguments.size(); ++i) {
		if (i > 0 || !arguments.empty()) args_str += ", ";
		args_str += *(keyword_arguments[i].first) + " = " +
		            keyword_arguments[i].second->to_string();
	}
	return "<Call: " + callee->to_string() + "(" + args_str + ")>";
}

// ============================================================
// IdentifierExpression 实现
// ============================================================
IdentifierExpression::IdentifierExpression(std::string* n, int line)
	: name(n) {
	lineno = line;
}

IdentifierExpression::~IdentifierExpression() {
	delete name;
}

std::string IdentifierExpression::to_string() const {
	return "<Identifier: " + *name + ">";
}

// ============================================================
// IntegerLiteral 实现
// ============================================================
IntegerLiteral::IntegerLiteral(std::string* v, int line)
	: value(v) {
	lineno = line;
}

IntegerLiteral::~IntegerLiteral() {
  delete value;
}

std::string IntegerLiteral::to_string() const {
	return "<Integer: " + *value + ">";
}

// ============================================================
// FloatLiteral 实现
// ============================================================
FloatLiteral::FloatLiteral(std::string* v, int line)
	: value(v) {
	lineno = line;
}

FloatLiteral::~FloatLiteral() {
	delete value;
}

std::string FloatLiteral::to_string() const {
	return "<Float: " + *value + ">";
}

// ============================================================
// DecimalLiteral 实现
// ============================================================
DecimalLiteral::DecimalLiteral(std::string* v, int line)
	: value(v) {
	lineno = line;
}

DecimalLiteral::~DecimalLiteral() {
	delete value;
}

std::string DecimalLiteral::to_string() const {
	return "<Decimal: " + *value + ">";
}

// ============================================================
// StringLiteral 实现
// ============================================================
StringLiteral::StringLiteral(std::string* v, int line)
	: value(v) {
	lineno = line;
}

StringLiteral::~StringLiteral() {
  delete value;
}

std::string StringLiteral::to_string() const {
	return "<String: \"" + *value + "\">";
}

// ============================================================
// FStringLiteral 实现
// ============================================================
FStringLiteral::FStringLiteral(std::vector<FStringPart>* p, int line)
	: parts(p) {
	lineno = line;
}

FStringLiteral::~FStringLiteral() {
	if (parts != nullptr) {
		for (FStringPart& part : *parts) {
			delete part.text;
			delete part.expr;
		}
		delete parts;
	}
}

std::string FStringLiteral::to_string() const {
	std::string out = "<FString: ";
	if (parts != nullptr) {
		bool first = true;
		for (const FStringPart& part : *parts) {
			if (!first) out += " | ";
			first = false;
			if (part.is_text) {
				out += part.text != nullptr ? *part.text : std::string();
			} else {
				out += "{";
				out += part.expr != nullptr ? part.expr->to_string() : std::string();
				out += "}";
			}
		}
	}
	out += ">";
	return out;
}

// ============================================================
// NoneLiteral 实现
// ============================================================
NoneLiteral::NoneLiteral(int line) {
	lineno = line;
}

std::string NoneLiteral::to_string() const {
	return "<None>";
}

// ============================================================
// EllipsisLiteral 实现
// ============================================================
EllipsisLiteral::EllipsisLiteral(int line) {
	lineno = line;
}

std::string EllipsisLiteral::to_string() const {
	return "<Ellipsis>";
}

// ============================================================
// BooleanLiteral 实现
// ============================================================
BooleanLiteral::BooleanLiteral(bool v, int line) {
	lineno = line;
	value = v;
}

std::string BooleanLiteral::to_string() const {
	return value ? "<True>" : "<False>";
}

// ============================================================
// IfBranch 实现
// ============================================================
IfBranch::IfBranch(Expression* cond, Program* b, int line, bool elif)
	: condition(cond), body(b), is_elif(elif) {
	lineno = line;
}

IfBranch::~IfBranch() {
	delete condition;
	delete body;
}

// 对代码块内部做缩进处理，与 FunctionExpression 保持一致
static std::string indent_block(const std::string& raw, const std::string& base_indent) {
	std::string body_str = raw;
	size_t pos = 0;
	while (pos < body_str.length()) {
		pos = body_str.find('\n', pos);
		if (pos == std::string::npos) break;
		body_str.insert(pos + 1, base_indent + "  ");
		pos += base_indent.length() + 3;
	}
	if (!body_str.empty()) {
		body_str = "\n" + base_indent + "  " + body_str + "\n" + base_indent;
	}
	return body_str;
}

std::string IfBranch::to_string() const {
	return to_string("");
}

std::string IfBranch::to_string(const std::string& indent) const {
	std::string body_str = indent_block(body->to_string(), indent);

	if (condition == nullptr) {
		// else 分支：无条件
		return indent + "<Else:" + body_str + ">";
	}
	const std::string keyword = is_elif ? "<Elif: " : "<If: ";
	return indent + keyword + condition->to_string() + body_str + ">";
}

// ============================================================
// IfStatement 实现
// ============================================================
IfStatement::IfStatement(IfBranch* if_br,
                         std::vector<IfBranch*>* elif_brs,
                         Program* else_b,
                         int line)
	: if_branch(if_br), elif_branches(elif_brs), else_body(else_b) {
	lineno = line;
}

IfStatement::~IfStatement() {
	delete if_branch;
	if (elif_branches != nullptr) {
		for (IfBranch* br : *elif_branches) {
			delete br;
		}
		delete elif_branches;
	}
	delete else_body;
}

std::string IfStatement::to_string() const {
	// 不显式包裹组合节点标签，仅以 If/Elif/Else 区分各分支并体现层级关联。
	const std::string indent = "  ";
	std::string result = if_branch->to_string(indent);

	if (elif_branches != nullptr) {
		for (IfBranch* br : *elif_branches) {
			result += "\n" + br->to_string(indent);
		}
	}

	if (else_body != nullptr) {
		// else 分支以独立 IfBranch（condition==nullptr）形式复用打印逻辑
		IfBranch else_branch(nullptr, else_body);
		result += "\n" + else_branch.to_string(indent);
	}

	return result;
}

// ============================================================
// ImportStatement 实现
// ============================================================
ImportStatement::ImportStatement(std::string* mod, std::string* al, int line)
	: module_name(mod), alias(al) {
	lineno = line;
}

ImportStatement::~ImportStatement() {
	delete module_name;
	delete alias;
}

std::string ImportStatement::to_string() const {
	if (alias != nullptr) {
		return "<Import: " + *module_name + " as " + *alias + ">";
	}
	return "<Import: " + *module_name + ">";
}

// ============================================================
// FromImportStatement 实现
// ============================================================
FromImportStatement::FromImportStatement(std::string* mod,
                                         std::vector<std::string*>* ns, int line)
	: module_name(mod), names(ns) {
	lineno = line;
}

FromImportStatement::~FromImportStatement() {
	delete module_name;
	if (names != nullptr) {
		for (std::string* n : *names) delete n;
		delete names;
	}
}

std::string FromImportStatement::to_string() const {
	std::string result = "<FromImport: " + *module_name + " import ";
	if (names != nullptr) {
		for (std::size_t i = 0; i < names->size(); ++i) {
			if (i > 0) result += ", ";
			result += *((*names)[i]);
		}
	}
	return result + ">";
}

// ============================================================
// AttributeExpression 实现
// ============================================================
AttributeExpression::AttributeExpression(Expression* t, std::string* a, int line)
	: target(t), attr(a) {
	lineno = line;
}

AttributeExpression::~AttributeExpression() {
	delete target;
	delete attr;
}

std::string AttributeExpression::to_string() const {
	return "<Attribute: " + target->to_string() + "." + *attr + ">";
}

// ============================================================
// ListLiteral 实现
// ============================================================
ListLiteral::ListLiteral(std::vector<Expression*>* elems, int line)
	: elements(elems) {
	lineno = line;
}

ListLiteral::~ListLiteral() {
	if (elements != nullptr) {
		for (Expression* e : *elements) delete e;
		delete elements;
	}
}

std::string ListLiteral::to_string() const {
	std::string result = "[";
	if (elements != nullptr) {
		for (std::size_t i = 0; i < elements->size(); ++i) {
			if (i > 0) result += ", ";
			result += (*elements)[i]->to_string();
		}
	}
	return result + "]";
}

// ============================================================
// FixedListLiteral 实现
// ============================================================
FixedListLiteral::FixedListLiteral(std::vector<Expression*>* elems, int line)
	: elements(elems) {
	lineno = line;
}

FixedListLiteral::~FixedListLiteral() {
	if (elements != nullptr) {
		for (Expression* e : *elements) delete e;
		delete elements;
	}
}

std::string FixedListLiteral::to_string() const {
	std::string result = "#[";
	if (elements != nullptr) {
		for (std::size_t i = 0; i < elements->size(); ++i) {
			if (i > 0) result += ", ";
			result += (*elements)[i]->to_string();
		}
	}
	return result + "]";
}

// ============================================================
// MapLiteral 实现
// ============================================================
MapLiteral::MapLiteral(std::vector<std::pair<Expression*, Expression*>>* p, int line)
	: pairs(p) {
	lineno = line;
}

MapLiteral::~MapLiteral() {
	if (pairs != nullptr) {
		for (auto& kv : *pairs) {
			delete kv.first;
			delete kv.second;
		}
		delete pairs;
	}
}

std::string MapLiteral::to_string() const {
	std::string result = "#{";
	if (pairs != nullptr) {
		for (std::size_t i = 0; i < pairs->size(); ++i) {
			if (i > 0) result += ", ";
			result += (*pairs)[i].first->to_string();
			result += ": ";
			result += (*pairs)[i].second->to_string();
		}
	}
	return result + "}";
}

// ============================================================
// IndexExpression 实现
// ============================================================
IndexExpression::IndexExpression(Expression* t, Expression* idx, int line)
	: target(t), index(idx) {
	lineno = line;
}

IndexExpression::~IndexExpression() {
	delete target;
	delete index;
}

std::string IndexExpression::to_string() const {
	return target->to_string() + "[" + index->to_string() + "]";
}

// ============================================================
// ClassDefinition 实现
// ============================================================
ClassDefinition::ClassDefinition(std::string* n,
                                 std::string* parent,
                                 std::vector<Statement*>* mv,
                                 std::vector<Statement*>* ms, int line,
                                 std::vector<Expression*>* decos)
	: name(n), parent_name(parent), member_variables(mv), methods(ms),
	  decorators(decos) {
	lineno = line;
}

ClassDefinition::~ClassDefinition() {
	free_decorators(decorators);
	delete name;
	delete parent_name;
	if (member_variables != nullptr) {
		for (Statement* s : *member_variables) delete s;
		delete member_variables;
	}
	if (methods != nullptr) {
		for (Statement* s : *methods) delete s;
		delete methods;
	}
}

std::string ClassDefinition::to_string() const {
	std::string result = "<Class: " + (name ? *name : "?");
	if (parent_name != nullptr) {
		result += " inherits " + *parent_name;
	}
	if (member_variables != nullptr) {
		for (Statement* s : *member_variables) {
			result += "\n  " + s->to_string();
		}
	}
	if (methods != nullptr) {
		for (Statement* s : *methods) {
			result += "\n  " + s->to_string();
		}
	}
	return result + ">";
}

// ============================================================
// MemberVariable 实现
// ============================================================
MemberVariable::MemberVariable(std::string* n, Expression* v, int line,
                               std::vector<Expression*>* decorators_,
                               TypeHint* hint)
	: name(n), value(v), decorators(decorators_), type_hint(hint) {
	lineno = line;
}

MemberVariable::~MemberVariable() {
	delete name;
	delete value;
	free_decorators(decorators);
	delete type_hint;
}

std::string MemberVariable::to_string() const {
	std::string dec = decorators_prefix(decorators);
	std::string hint = (type_hint != nullptr) ? (" : " + type_hint->text) : std::string();
	if (value != nullptr) {
		return "<Member: " + dec + (name ? *name : "?") + hint + " = " + value->to_string() + ">";
	}
	return "<Member: " + dec + (name ? *name : "?") + hint + ">";
}

// ============================================================
// MethodDefinition 实现
// ============================================================
MethodDefinition::MethodDefinition(FunctionExpression* f, int line,
                                   std::vector<Expression*>* decorators_)
	: function(f), decorators(decorators_) {
	lineno = line;
}

MethodDefinition::~MethodDefinition() {
	delete function;
	free_decorators(decorators);
}

std::string MethodDefinition::to_string() const {
	std::string dec = decorators_prefix(decorators);
	return "<Method: " + dec + (function ? function->to_string() : "?") + ">";
}

// ============================================================
// LoopStatement 实现（条件循环 `loop if <cond> { }`）
// ============================================================
LoopStatement::LoopStatement(Expression* cond, Program* b, int line)
	: cond_expr(cond), body(b) {
	lineno = line;
}

LoopStatement::~LoopStatement() {
	delete cond_expr;
	delete body;
}

std::string LoopStatement::to_string() const {
	return "<Loop if>";
}

// ============================================================
// LoopExpression 实现（无限循环表达式 `loop { ... }`）
// ============================================================
LoopExpression::LoopExpression(Program* b, int line)
	: body(b) {
	lineno = line;
}

LoopExpression::~LoopExpression() {
	delete body;
}

std::string LoopExpression::to_string() const {
	return "<Loop>";
}

// ============================================================
// BreakStatement 实现（break / break <值>）
// ============================================================
BreakStatement::BreakStatement(Expression* value, int line)
	: value(value) {
	lineno = line;
}

BreakStatement::~BreakStatement() {
	delete value;
}

std::string BreakStatement::to_string() const {
	return value != nullptr ? "<Break value>" : "<Break>";
}

// ============================================================
// ContinueStatement 实现
// ============================================================
ContinueStatement::ContinueStatement(int line) {
	lineno = line;
}

ContinueStatement::~ContinueStatement() = default;

std::string ContinueStatement::to_string() const {
	return "<Continue>";
}

// ============================================================
// MatchExpression 实现
// ============================================================
MatchExpression::MatchExpression(Expression* s, std::vector<MatchBranch*>* b,
                                 int line)
	: scrutinee(s), branches(b), has_default(false) {
	lineno = line;
	if (branches != nullptr) {
		for (MatchBranch* br : *branches) {
			if (br != nullptr && br->kind == MatchPatternKind::Bind) {
				has_default = true;
				break;
			}
		}
	}
}

MatchExpression::~MatchExpression() {
	delete scrutinee;
	if (branches != nullptr) {
		for (MatchBranch* br : *branches) {
			if (br == nullptr) continue;
			if (br->constants != nullptr) {
				for (Expression* c : *(br->constants)) delete c;
				delete br->constants;
			}
			delete br->bind_name;
			delete br->guard;
			delete br->rhs_expr;
			delete br->rhs_block;
			delete br;
		}
		delete branches;
	}
}

std::string MatchExpression::to_string() const {
	std::size_t n = (branches != nullptr) ? branches->size() : 0;
	return "<Match " + std::to_string(n) + " branches>";
}

// ============================================================
// DeleteStatement 实现
// ============================================================
DeleteStatement::DeleteStatement(Expression* t, int line)
	: target(t) {
	lineno = line;
}

DeleteStatement::~DeleteStatement() {
	delete target;
}

std::string DeleteStatement::to_string() const {
	std::string t = (target != nullptr) ? target->to_string() : "?";
	return "<Delete " + t + ">";
}

// ============================================================
// ForeachStatement 实现
// ============================================================
ForeachStatement::ForeachStatement(std::string* var, Expression* it,
                                   Program* b, int line)
	: var_name(var), iterable(it), body(b) {
	lineno = line;
}

ForeachStatement::~ForeachStatement() {
	delete var_name;
	delete iterable;
	delete body;
}

std::string ForeachStatement::to_string() const {
	std::string var = (var_name != nullptr) ? *var_name : "?";
	std::string it = (iterable != nullptr) ? iterable->to_string() : "?";
	return "<For " + var + " in " + it + ">";
}

// ============================================================
// ClassExpression 实现
// ============================================================
ClassExpression::ClassExpression(std::string* parent,
                                 std::vector<Statement*>* mv,
                                 std::vector<Statement*>* ms, int line)
	: parent_name(parent), member_variables(mv), methods(ms) {
	lineno = line;
}

ClassExpression::~ClassExpression() {
	delete parent_name;
	if (member_variables != nullptr) {
		for (Statement* s : *member_variables) delete s;
		delete member_variables;
	}
	if (methods != nullptr) {
		for (Statement* s : *methods) delete s;
		delete methods;
	}
}

std::string ClassExpression::to_string() const {
	std::string result = "<ClassExpr: ?";
	if (parent_name != nullptr) result += " inherits " + *parent_name;
	if (member_variables != nullptr) {
		for (Statement* s : *member_variables) result += "\n  " + s->to_string();
	}
	if (methods != nullptr) {
		for (Statement* s : *methods) result += "\n  " + s->to_string();
	}
	return result + ">";
}

} // namespace Pycp::AstNode