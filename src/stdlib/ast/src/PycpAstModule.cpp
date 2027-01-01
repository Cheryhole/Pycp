#include "ast_stdlib.hpp"

#include "object/PycpModule.hpp"
#include "object/PycpFunction.hpp"
#include "object/PycpString.hpp"
#include "object/PycpNone.hpp"
#include "object/PycpList.hpp"
#include "object/PycpFixedList.hpp"
#include "object/PycpExtension.hpp"   // 参数规范框架 / PYCP_EXPORT_MODULE
#include "object/PycpModuleNativeRegistry.hpp"

#include "abi/PycpNativeExt.hpp"      // ParseSourceString（宿主注册的解析钩子）

#include <string>
#include <unordered_set>
#include <vector>

namespace Pycp {

namespace {

// 参数拆箱辅助（业务侧自行判型：框架只校验个数与名字）。
std::string require_string(const char* fn, const char* param, Object* v) {
	if (v == nullptr || !IsString(v)) {
		throw TypeError(std::string(fn) + ": argument '" + param +
		                "' expects a string, got '" +
		                (v != nullptr ? v->type_name() : std::string("None")) + "'.");
	}
	return AsString(v);
}

// ast.parse(source [, filename]) -> 节点树根（pycp 对象）
Object* _builtin_parse(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("parse", {
		Extension::Arg::Required("source"),
		Extension::Arg::Optional("filename"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string source = require_string("parse", "source", r["source"]);

	std::string filename = "<ast>";
	Object* fn = r["filename"];
	if (r.given("filename") && fn != nullptr && fn != None::instance) {
		filename = require_string("parse", "filename", fn);
	}
	return ParseSourceString(source, filename); // Owned
}

// ast.dump(node) -> String（该节点的 to_string 文本）
Object* _builtin_dump(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("dump", {
		Extension::Arg::Required("node"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	Object* node = r["node"];
	if (node == nullptr) throw TypeError("dump: argument 'node' is null.");
	return node->__string__(); // Owned
}

// ast.type_of(node) -> String（节点类型名）
Object* _builtin_type_of(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("type_of", {
		Extension::Arg::Required("node"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	Object* node = r["node"];
	if (node == nullptr) throw TypeError("type_of: argument 'node' is null.");
	return String::FromString(node->type_name());
}

// AST 节点类型名集合（与 PycpAstReflect.cpp 的 Make 名字保持一致）。
bool is_ast_node(Object* o) {
	if (o == nullptr) return false;
	static const std::unordered_set<std::string> kNodeTypes = {
	    "Program", "AssignmentStatement", "ReturnStatement",
	    "ExpressionStatement", "BreakStatement", "ContinueStatement",
	    "DeleteStatement", "ForeachStatement", "LoopStatement",
	    "LoopExpression", "MatchExpression", "MatchBranch", "IfStatement",
	    "IfBranch", "ImportStatement", "FromImportStatement",
	    "ClassDefinition", "MemberVariable", "MethodDefinition",
	    "UnaryExpression", "BinaryExpression", "FunctionExpression",
	    "CallExpression", "IdentifierExpression", "AttributeExpression",
	    "IndexExpression", "ListLiteral", "MapLiteral", "ClassExpression",
	    "FixedListLiteral", "ComparisonChainExpression",
	    "IntegerLiteral", "FloatLiteral", "DecimalLiteral", "StringLiteral",
	    "BooleanLiteral", "NoneLiteral", "EllipsisLiteral",
	    "FStringLiteral", "FStringPart",
	    "TypeHint", "LetStatement",
	    "TryStatement", "TryClause", "ThrowStatement", "TryExpression",
	    "Param", "Keyword", "Pair",
	};
	return kNodeTypes.count(o->type_name()) > 0;
}

// 收集直接子节点：遍历 member_pairs，跳过 type / lineno；值为节点直接收，
// 值为 List/FixedList 时展开其中的节点。返回 Borrowed 指针（源节点持有）。
void collect_child_nodes(Object* node, std::vector<Object*>* out) {
	if (!is_ast_node(node)) return;
	for (const auto& kv : node->member_pairs()) {
		if (kv.first == "type" || kv.first == "lineno") continue;
		Object* v = kv.second;
		if (is_ast_node(v)) {
			out->push_back(v);
			continue;
		}
		if (auto* lst = dynamic_cast<List*>(v)) {
			for (std::size_t i = 0; i < lst->size(); ++i) {
				Object* item = lst->at(i);
				if (is_ast_node(item)) out->push_back(item);
			}
		} else if (auto* fl = dynamic_cast<FixedList*>(v)) {
			for (std::size_t i = 0; i < fl->size(); ++i) {
				Object* item = fl->at(i);
				if (is_ast_node(item)) out->push_back(item);
			}
		}
	}
}

// ast.iter_child_nodes(node) -> List（直接子节点，Owned）
Object* _builtin_iter_child_nodes(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec =
	    Extension::CompileArgs("iter_child_nodes", {
	        Extension::Arg::Required("node"),
	    });
	Extension::ArgResult r = spec.Bind(args, kwargs);
	Object* node = r["node"];
	if (!is_ast_node(node)) {
		throw TypeError("iter_child_nodes: argument 'node' is not an AST node.");
	}
	std::vector<Object*> kids;
	collect_child_nodes(node, &kids);
	List* out = List::New();
	for (Object* k : kids) out->append(k);   // append 内部 Incref
	return out;
}

// ast.walk(node) -> List（节点自身 + 全部后代，BFS 顺序，对齐 Python）
Object* _builtin_walk(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("walk", {
		Extension::Arg::Required("node"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	Object* node = r["node"];
	if (!is_ast_node(node)) {
		throw TypeError("walk: argument 'node' is not an AST node.");
	}
	List* out = List::New();
	std::vector<Object*> queue;
	queue.push_back(node);
	for (std::size_t qi = 0; qi < queue.size(); ++qi) {
		Object* cur = queue[qi];
		out->append(cur);   // 结果持有引用
		std::vector<Object*> kids;
		collect_child_nodes(cur, &kids);
		for (Object* k : kids) queue.push_back(k);
	}
	return out;
}

Module* make_ast_module() {
	Module* mod = Module::New(MODULE_NAME);
	// 均开启关键字支持：parse 带可选 filename，dump / type_of 允许 node= 关键字。
	mod->set_function("parse", _builtin_parse, /*with_keywords=*/true);
	mod->set_function("dump", _builtin_dump, /*with_keywords=*/true);
	mod->set_function("type_of", _builtin_type_of, /*with_keywords=*/true);
	mod->set_function("iter_child_nodes", _builtin_iter_child_nodes,
	                  /*with_keywords=*/true);
	mod->set_function("walk", _builtin_walk, /*with_keywords=*/true);
	RegisterModuleNativeFunctions(MODULE_NAME, {
	    {"parse", _builtin_parse}, {"dump", _builtin_dump}, {"type_of", _builtin_type_of},
	    {"iter_child_nodes", _builtin_iter_child_nodes}, {"walk", _builtin_walk},
	});
	return mod;
}

} // anonymous namespace

// 动态库入口（符号名 PycpModule_ast，按模块名导出）。
// 由 VM::load_module 经 Pycp::ImportModule 动态加载后 dlsym("PycpModule_ast") 调用。
// 必须走 PYCP_EXPORT_MODULE：Windows 下没有 __declspec(dllexport) 时，
// 一旦本 TU 出现其它导出符号，GetProcAddress 就找不到入口，import 会静默失效。
PYCP_EXPORT_MODULE(ast) {
	return make_ast_module();
}

} // namespace Pycp
