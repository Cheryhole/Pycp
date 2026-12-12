%{
#include <iostream>
#include <string>
#include <vector>
#include "parser/PycpAstNode.hpp"
#include "PycpParser.hpp"
#include "parser/escape_handler.hpp"
#include "object/PycpDiagnostics.hpp"

using namespace Pycp::Ast;

// 当前源文件路径（定义于 PycpParser.y，由 parsef 设置）。
// 词法错误诊断据此输出 File "<file>", line <lineno> 两行格式。
extern std::string g_current_source_path;

// 词法错误标志（定义于 PycpParser.y）。lexer 出错后置位并停止扫描。
extern bool g_lexer_error;

// bison %locations 支持（PycpParser.y 已声明 %locations）：
// 每个 token 匹配完成后、动作执行前，把当前行号写入全局位置 Pycpylloc。
// 单行 token 的 first_line == last_line == 该 token 所在行；bison 侧语义动作
// 通过 @$.first_line 取得规则首符号的起始行，不受归约时刻 lookahead 影响。
extern PYCPLTYPE Pycplloc;
#define YY_USER_ACTION \
	Pycplloc.first_line = Pycplineno; \
	Pycplloc.last_line = Pycplineno; \
	Pycplloc.first_column = 0; \
	Pycplloc.last_column = 0;

std::string _string_buffer; // 用于存储字符串内容
int _comment_return_state = 0; // 记录进入块注释前的状态（0=INITIAL），注释结束后恢复

// 行指令（预处理产物，形如 "// __pycp_pp# <lineno> \"<filename>\""，C #line 语义）
// 解析辅助状态：
//   _line_directive_line  : 指令所在行的真实行号（诊断用）
//   _line_directive_lineno: 指令指定的目标行号（其后第一个 token 从此行号开始计数）
//   _line_directive_has_num/_line_directive_has_file : 行号/文件名参数是否齐全
//   _line_ret_state : 非 0 表示当前 STRING 是行指令的文件名参数，收尾时不产生 token
int _line_directive_line = 0;
int _line_directive_lineno = 0;
int _line_directive_has_num = 0;
int _line_directive_has_file = 0;
int _line_ret_state = 0;

// 括号嵌套深度与"表达式上下文"标志（list/map 跨行支持）：
//   brk_depth   : 当前处于多少个未闭合的 ( [ { 之内。>0 时换行被抑制（隐式行续接）。
//   brk_expr_ctx: 仅用于 INITIAL 状态下区分 { 是 map literal（紧跟表达式）还是
//                 code_block（紧跟语句）。map 起始 { 进入 BRACKET_BODY 抑制换行，
//                 code_block 的 { 保持原 EXPECT_ELIF 流程（顶层换行仍为语句分隔符）。
//                 注意：`=>`（match 分支箭头）同样置 0，使 `=> {` 的 `{` 走代码块
//                 路径（分支体是语句块）；代价是 map 字面量作分支值需写 `=> ({...})`。
//                 异常关键字同理：`try` / `catch` 之后跟代码块（置 0），
//                 `throw` / `try?` / `try!` 之后跟表达式（置 1）。
int brk_depth = 0;
int brk_expr_ctx = 0;
// 花括号种类栈：0 = map 字面量 / 纯表达式括号内的 {，1 = 语句块 {。
// BRACKET_BODY 默认吞掉所有换行以支撑跨行 list/map；但回调函数体是语句块，
// 其中的换行必须作为 NEWLINE 返回，否则多行回调的语句分隔符会丢失。
std::vector<int> brace_kinds;
/* BRACKET_BODY 里的 `{` 可能是 map 字面量（跟在 =/,/(/[ 之后，brk_expr_ctx=1），
 * 也可能是语句块（跟在 func(...) / if / try / catch / => 之后，brk_expr_ctx=0）。
 * 只有语句块内的换行需要作为 NEWLINE 返回，否则多行回调的语句分隔符会丢失。 */
%}

%option yylineno
%option noyywrap
/* 关闭 flex 生成的 input() / yyinput()：
 * - lexer 只从 yyin 读入，规则中从未调用 input()，不需要该接口；
 * - 未关闭时 flex 2.6.4 会生成 static int yyinput()，而它唯一的引用是
 *   自身 C++ 分支里的 `return yyinput();`（自引用），clang 因此报
 *   -Wunneeded-internal-declaration。
 * 注意：不可同时声明 nounput —— EXPECT_ELIF 规则仍用 unput() 回退一个字符。 */
%option noinput

%option prefix="Pycp"

%x STRING
%x EXPECT_ELIF
%x COMMENT
%x MEMBER_ACCESS
%s BRACKET_BODY

%%

<BRACKET_BODY>"{"	{
		int kind = (brk_expr_ctx == 0) ? 1 : 0;
		brace_kinds.push_back(kind);
		brk_depth++;
		return OP_LBRACE;
	}
<BRACKET_BODY>"}"	{
		if (!brace_kinds.empty()) { brace_kinds.pop_back(); }
		brk_depth--;
		if (brk_depth == 0) { BEGIN(INITIAL); brk_expr_ctx = 0; }
		return OP_RBRACE;
	}
<BRACKET_BODY>"["	{ brk_depth++; brace_kinds.push_back(0); return OP_LBRACKET; }
<BRACKET_BODY>"]"	{ brk_depth--; if (!brace_kinds.empty()) brace_kinds.pop_back(); if (brk_depth == 0) { BEGIN(INITIAL); brk_expr_ctx = 0; } return OP_RBRACKET; }
<BRACKET_BODY>"("	{ brk_depth++; brace_kinds.push_back(0); return OP_LPARENTHESES; }
<BRACKET_BODY>")"	{ brk_depth--; if (!brace_kinds.empty()) brace_kinds.pop_back(); if (brk_depth == 0) { BEGIN(INITIAL); brk_expr_ctx = 0; } return OP_RPARENTHESES; }
<BRACKET_BODY>\n	{ if (!brace_kinds.empty() && brace_kinds.back() == 1) return NEWLINE; }
<BRACKET_BODY>\r\n	{ if (!brace_kinds.empty() && brace_kinds.back() == 1) return NEWLINE; }
<BRACKET_BODY>\r	{ if (!brace_kinds.empty() && brace_kinds.back() == 1) return NEWLINE; }
<BRACKET_BODY>"//"[^\n]*	{ /* 忽略单行注释 */ }
<BRACKET_BODY>"/*"	{ _comment_return_state = BRACKET_BODY; BEGIN(COMMENT); }
<BRACKET_BODY>[ \t]+	{ /* 忽略空白 */ }
<BRACKET_BODY>":"	{ return OP_COLON; }

func     { brk_expr_ctx = 0; return KW_FUNC; }
return   { brk_expr_ctx = 1; return KW_RETURN; }
if       { brk_expr_ctx = 1; return KW_IF; }
elif     { brk_expr_ctx = 1; return KW_ELIF; }
else     { return KW_ELSE; }
None     { brk_expr_ctx = 0; return KW_NONE; }
True     { brk_expr_ctx = 0; return KW_TRUE; }
False    { brk_expr_ctx = 0; return KW_FALSE; }
import   { return KW_IMPORT; }
from     { return KW_FROM; }
as       { return KW_AS; }
class    { return KW_CLASS; }
inherits { return KW_INHERITS; }
loop     { brk_expr_ctx = 0; return KW_LOOP; }
match    { brk_expr_ctx = 0; return KW_MATCH; }
break    { brk_expr_ctx = 1; return KW_BREAK; }
continue { brk_expr_ctx = 1; return KW_CONTINUE; }
delete   { return KW_DELETE; }
for      { return KW_FOR; }
in       { brk_expr_ctx = 1; return KW_IN; }
or       { brk_expr_ctx = 1; return KW_OR; }
and      { brk_expr_ctx = 1; return KW_AND; }
not      { brk_expr_ctx = 1; return KW_NOT; }
of       { brk_expr_ctx = 1; return KW_OF; }
let      { return KW_LET; }
try\?    { brk_expr_ctx = 1; return KW_TRY_NONE; }
try!     { brk_expr_ctx = 1; return KW_TRY_FATAL; }
try      { brk_expr_ctx = 0; return KW_TRY; }
catch    { brk_expr_ctx = 0; return KW_CATCH; }
throw    { brk_expr_ctx = 1; return KW_THROW; }

[a-zA-Z_][a-zA-Z0-9_]* { // identifier
	Pycplval.text = new std::string(Pycptext);
	brk_expr_ctx = 0;
	return IDENTIFIER;
}

[0-9]+ { // integer
	Pycplval.text = new std::string(Pycptext);
	brk_expr_ctx = 0;
	return LT_INTEGER;
}

0[xX][0-9a-fA-F]+ { // hexadecimal integer（0x/0X 前缀）
	// 统一转成十进制文本后交给既有 LT_INTEGER 通路（AST/代码生成零改动）。
	try {
		Pycplval.text = new std::string(
			std::to_string(std::stoll(Pycptext, nullptr, 16)));
	} catch (const std::out_of_range&) {
		std::cerr << Pycp::Diag::FormatLocation(g_current_source_path, Pycplineno, -1)
		          << "Hexadecimal integer literal out of range: "
		          << Pycptext << std::endl;
		g_lexer_error = true;
		return 0;
	}
	brk_expr_ctx = 0;
	return LT_INTEGER;
}

[0-9]+\.[0-9]+ { // float literal（1.23 / 0.34 等；flex 最长匹配优先，
                 // 不影响 obj.attr 成员访问与 0x 十六进制规则）
	Pycplval.text = new std::string(Pycptext);
	brk_expr_ctx = 0;
	return LT_FLOAT;
}

[0-9]+\.[0-9]+[fFdD] { // 小数字面量 + f/F（Float）或 d/D（Decimal）后缀
	// 剥离后缀后按类型分发：
	//   f/F -> LT_FLOAT（如 "0.1f" -> "0.1"）
	//   d/D -> LT_DECIMAL（如 "0.1d" -> "0.1"，保留原文以精确构造 Decimal）
	char suffix = Pycptext[Pycpleng - 1];
	Pycplval.text = new std::string(Pycptext, Pycpleng - 1);
	brk_expr_ctx = 0;
	return (suffix == 'f' || suffix == 'F') ? LT_FLOAT : LT_DECIMAL;
}

[0-9]+[fFdD] { // 整数形式 + 后缀：1f -> Float(1.0)，2d -> Decimal("2")
	char suffix = Pycptext[Pycpleng - 1];
	Pycplval.text = new std::string(Pycptext, Pycpleng - 1);
	brk_expr_ctx = 0;
	return (suffix == 'f' || suffix == 'F') ? LT_FLOAT : LT_DECIMAL;
}
<INITIAL,EXPECT_ELIF,MEMBER_ACCESS,BRACKET_BODY>"//"[ \t]*"__pycp_pp#"[^\n]*\n	{ /* line directive: // __pycp_pp# <lineno> "<file>"; consume whole line, set Pycplineno after '\n' auto-increment. <*> so it works after '}' (EXPECT_ELIF) etc. */
	const char* p = Pycptext + 2;   /* 跳过 "//" */
	while (*p == ' ' || *p == '\t') ++p;   /* 跳过 "//" 后空白 */
	p += 10;   /* 越过 "__pycp_pp#" 标记 */
	while (*p == ' ' || *p == '\t') ++p;   /* 跳过标记后空白 */
	int n = 0; bool ok = false;
	std::string file;
	while (*p >= '0' && *p <= '9') { n = n * 10 + (*p - '0'); ++p; ok = true; }
	while (*p == ' ' || *p == '\t') ++p;   /* 跳过行号后空白 */
	if (*p == '"') {
		++p;
		while (*p && *p != '"' && *p != '\n') {
			if (*p == '\\' && p[1]) { ++p; }   /* 处理转义（\" 与 \\） */
			file += *p;
			++p;
		}
		if (ok) {
			Pycplineno = n;
			g_current_source_path = file;
		}
	}
	/* 整行（含换行）已消费，不产生 token。 */
}
<INITIAL,EXPECT_ELIF,MEMBER_ACCESS,BRACKET_BODY,COMMENT>"//"[^\n]*	{ /* 单行（行内）注释：跳过到行尾，换行仍由 NEWLINE 规则处理 */ }
"/*"	{ _comment_return_state = INITIAL; BEGIN(COMMENT); }
<COMMENT>"*/"	{ BEGIN(_comment_return_state); }
<COMMENT>([^*]|\n)+	{ /* 吞掉块注释内容（含换行） */ }
<COMMENT>"*"+[^*/]	{ /* 吞掉块注释内的星号序列 */ }
<COMMENT>"*"+	{ /* 吞掉注释结尾前的星号 */ }
<COMMENT><<EOF>>	{
	std::cerr << Pycp::Diag::FormatLocation(g_current_source_path, Pycplineno, -1) << "Unterminated comment." << std::endl;
	g_lexer_error = true;
	return 0;
}

"+"    { brk_expr_ctx = 1; return OP_PLUS; }
"->"   { brk_expr_ctx = 0; return OP_TYPE_ARROW; }  // 返回类型标注（区别于 =>）
"-"    { brk_expr_ctx = 1; return OP_MINUS; }
"**"   { brk_expr_ctx = 1; return OP_POWER; }
"*"    { brk_expr_ctx = 1; return OP_MULTIPLY; }
"/"    { brk_expr_ctx = 1; return OP_DIVIDE; }
"("    { brk_depth = 1; brk_expr_ctx = 1; brace_kinds.push_back(0); BEGIN(BRACKET_BODY); return OP_LPARENTHESES; }
")"    { return OP_RPARENTHESES; }
"["    { brk_depth = 1; brk_expr_ctx = 1; brace_kinds.push_back(0); BEGIN(BRACKET_BODY); return OP_LBRACKET; }
"]"    { return OP_RBRACKET; }
"{"    {
	// brk_expr_ctx != 0 → map 字面量：进入 BRACKET_BODY 抑制跨行换行；
	// 否则是语句块：压入代码括号种类，供其中（含嵌套回调）的换行恢复为 NEWLINE。
	if (brk_expr_ctx != 0) {
		brace_kinds.push_back(0);
		brk_depth = 1; brk_expr_ctx = 0; BEGIN(BRACKET_BODY);
	} else {
		brace_kinds.push_back(1);
	}
	return OP_LBRACE;
}
"}"    {
	if (!brace_kinds.empty()) { brace_kinds.pop_back(); }
	brk_expr_ctx = 0;
	BEGIN(EXPECT_ELIF);
	return OP_RBRACE;
}

<EXPECT_ELIF>"elif"/[^a-zA-Z0-9_]	{ BEGIN(INITIAL); return KW_ELIF; }
<EXPECT_ELIF>"else"/[^a-zA-Z0-9_]	{ BEGIN(INITIAL); return KW_ELSE; }
<EXPECT_ELIF>"catch"/[^a-zA-Z0-9_]	{ BEGIN(INITIAL); return KW_CATCH; }
<EXPECT_ELIF>"/*"	{ _comment_return_state = EXPECT_ELIF; BEGIN(COMMENT); }
<EXPECT_ELIF>\n	{ /* 忽略换行 */ }
<EXPECT_ELIF>\r\n	{ /* 忽略换行 */ }
<EXPECT_ELIF>\r	{ /* 忽略换行 */ }
<EXPECT_ELIF>[ \t]+	{ /* 忽略空白 */ }
<EXPECT_ELIF>[a-zA-Z_][a-zA-Z0-9_]*	{ BEGIN(INITIAL); yyless(0); return NEWLINE; }
<EXPECT_ELIF>.	{ BEGIN(INITIAL); unput(Pycptext[0]); return NEWLINE; }
<EXPECT_ELIF><<EOF>>	{ BEGIN(INITIAL); return NEWLINE; }
"=>"    { brk_expr_ctx = 0; return OP_ARROW; }
"="    { brk_expr_ctx = 1; return OP_EQUALS; }
"=="   { brk_expr_ctx = 1; return OP_EQ; }
"!="   { brk_expr_ctx = 1; return OP_NE; }
"<<"   { brk_expr_ctx = 1; return OP_LSHIFT; }
">>"   { brk_expr_ctx = 1; return OP_RSHIFT; }
"|"    { brk_expr_ctx = 1; return OP_BIT_OR; }
"^"    { brk_expr_ctx = 1; return OP_BIT_XOR; }
"&"    { brk_expr_ctx = 1; return OP_BIT_AND; }
"<"    { brk_expr_ctx = 1; return OP_LT; }
">"    { brk_expr_ctx = 1; return OP_GT; }
"<="   { brk_expr_ctx = 1; return OP_LE; }
">="   { brk_expr_ctx = 1; return OP_GE; }
","    { brk_expr_ctx = 1; return OP_COMMA; }
"!"    { brk_expr_ctx = 1; return OP_BANG; }
":"    { return OP_COLON; }
"..."  { brk_expr_ctx = 0; return ELLIPSIS; }  // 必须早于 "."，否则会被拆成三个 OP_DOT
"."    { BEGIN(MEMBER_ACCESS); return OP_DOT; }
"@"    { return OP_AT; }

<MEMBER_ACCESS>[a-zA-Z_][a-zA-Z0-9_]* { Pycplval.text = new std::string(Pycptext); brk_expr_ctx = 0; BEGIN(brk_depth > 0 ? BRACKET_BODY : INITIAL); return IDENTIFIER; }
<MEMBER_ACCESS>[^a-zA-Z0-9_] { BEGIN(brk_depth > 0 ? BRACKET_BODY : INITIAL); yyless(0); }

\"   { 
	_string_buffer.clear();
	BEGIN(STRING);
}
<STRING>\" {
	if (_line_ret_state) {
		// 行指令的文件名参数：采用解码后的字符串作为新文件名，不产生 token。
		g_current_source_path = _string_buffer;
		_line_directive_has_file = 1;
		_line_ret_state = 0;
		BEGIN(INITIAL);
	} else {
		Pycplval.text = new std::string(_string_buffer);
		BEGIN(brk_depth > 0 ? BRACKET_BODY : INITIAL);
		brk_expr_ctx = 0;
		return LT_STRING;
	}
}

<STRING>\\u[0-9a-fA-F]{4} {
	// Unicode 转义 \uXXXX：剥离前导 '\' 后交给 escape_handler 解码（得到 "uXXXX"）。
	_string_buffer += Pycp::Lexer::decode_escape(std::string(Pycptext + 1));
}

<STRING>\\x[0-9a-fA-F]{2} {
	// 十六进制字节转义 \xHH：剥离前导 '\' 后交给 escape_handler 解码（得到 "xHH"）。
	_string_buffer += Pycp::Lexer::decode_escape(std::string(Pycptext + 1));
}

<STRING>\\. {
	// 常见转义（\n \t \r \0 \\ \" 等）。Pycptext 形如 "\n"（含前导反斜杠）。
	// 剥离前导 '\' 后交给 escape_handler 解码，追加解码结果到缓冲区。
	std::string seq(Pycptext + 1);
	_string_buffer += Pycp::Lexer::decode_escape(seq);
}

<STRING>[^\\\"\n]+ {
	_string_buffer += Pycptext;
}

<STRING>\n {
	std::cerr << Pycp::Diag::FormatLocation(g_current_source_path, Pycplineno, -1) << "Unterminated string." << std::endl;
	g_lexer_error = true;
	return 0;
}

\n        { return NEWLINE; }
\r\n     { return NEWLINE; }
\r       { return NEWLINE; }

[ \t]     { /* 忽略水平空白字符 */ }
.        { 
	std::cerr << Pycp::Diag::FormatLocation(g_current_source_path, Pycplineno, -1) << "Unexpected character: " << Pycptext << std::endl;
	g_lexer_error = true;
	return 0;
}

%%

