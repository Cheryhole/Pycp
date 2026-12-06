#include "object/PycpDiagnostics.hpp"
#include "object/PycpException.hpp"

#include <cstddef>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Pycp {
namespace Diag {
namespace {

struct SourceCache {
	std::mutex mu;
	// 路径（原样 + 规范化别名）-> 物理行列表
	std::unordered_map<std::string, std::vector<std::string>> lines;
	// basename -> 规范化路径；仅在该 basename 唯一时可用
	std::unordered_map<std::string, std::string> basename_alias;
	std::unordered_set<std::string> ambiguous_basenames;
};

SourceCache& cache() {
	static SourceCache c;
	return c;
}

// 按 \n 切分；去掉每行尾部 \r（CRLF / 旧 Mac 换行）。
std::vector<std::string> split_lines(const std::string& text) {
	std::vector<std::string> out;
	std::string cur;
	for (char ch : text) {
		if (ch == '\n') {
			if (!cur.empty() && cur.back() == '\r') cur.pop_back();
			out.push_back(cur);
			cur.clear();
		} else {
			cur.push_back(ch);
		}
	}
	// 末行无换行符时也要收录（text 为空则无行）。
	if (!cur.empty()) {
		if (cur.back() == '\r') cur.pop_back();
		out.push_back(cur);
	}
	return out;
}

std::string canonical_key(const std::string& p) {
	std::error_code ec;
	std::filesystem::path cp = std::filesystem::weakly_canonical(
		std::filesystem::path(p), ec);
	if (ec) return p;
	return cp.string();
}

std::string base_key(const std::string& p) {
	return std::filesystem::path(p).filename().string();
}

} // anonymous namespace

void RegisterSource(const std::string& path, const std::string& text) {
	if (path.empty()) return;
	std::vector<std::string> parsed = split_lines(text);
	const std::string canon = canonical_key(path);
	const std::string base = base_key(path);

	SourceCache& c = cache();
	std::lock_guard<std::mutex> lk(c.mu);
	c.lines[path] = parsed;
	if (canon != path) c.lines[canon] = parsed;

	if (base.empty() || c.ambiguous_basenames.count(base) != 0) return;
	auto it = c.basename_alias.find(base);
	if (it == c.basename_alias.end()) {
		c.basename_alias.emplace(base, canon);
	} else if (it->second != canon) {
		// 同名不同路径：标记歧义，避免回显错误的源码行。
		c.basename_alias.erase(it);
		c.ambiguous_basenames.insert(base);
	}
}

std::string SourceLine(const std::string& path, int line) {
	if (path.empty() || line < 1) return std::string();
	const std::string canon = canonical_key(path);
	const std::string base = base_key(path);

	SourceCache& c = cache();
	std::lock_guard<std::mutex> lk(c.mu);
	const std::vector<std::string>* found = nullptr;

	auto it = c.lines.find(path);
	if (it != c.lines.end()) found = &it->second;
	if (found == nullptr && canon != path) {
		it = c.lines.find(canon);
		if (it != c.lines.end()) found = &it->second;
	}
	if (found == nullptr) {
		auto a = c.basename_alias.find(base);
		if (a != c.basename_alias.end()) {
			it = c.lines.find(a->second);
			if (it != c.lines.end()) found = &it->second;
		}
	}
	if (found == nullptr || static_cast<std::size_t>(line) > found->size())
		return std::string();
	return (*found)[static_cast<std::size_t>(line) - 1];
}

std::string FormatLocation(const std::string& file, int line, int column) {
	std::string out = "File \"" + file + "\", line " + std::to_string(line);
	if (column > 0) out += ", column " + std::to_string(column);
	out += "\n";

	const std::string src = SourceLine(file, line);
	if (src.empty()) return out;   // 缓存未命中：回退为原位置行

	// caret 落点：有列号时按列（1-based），否则指首个非空白字符。
	std::size_t caret_at = 0;
	if (column > 0) {
		caret_at = static_cast<std::size_t>(column - 1);
		if (caret_at > src.size()) caret_at = src.size();
	} else {
		while (caret_at < src.size() &&
		       (src[caret_at] == ' ' || src[caret_at] == '\t')) ++caret_at;
	}

	// 生成与显示列对齐的空格前缀：\t 按 4 个显示列计。
	std::string pad;
	for (std::size_t i = 0; i < caret_at && i < src.size(); ++i) {
		if (src[i] == '\t') pad += "    ";
		else pad += ' ';
	}

	out += "    " + src + "\n";
	out += "    " + pad + "^\n";
	return out;
}

} // namespace Diag

// =============================================================
// Exception::format()：从两行格式升级为 Python 风格位置块。
// 空消息（错误已由解析层直接打印）返回空串，彻底抑制多余的
// `File "...", line N` 光杆行。
// =============================================================
std::string Exception::format() const {
	const std::string msg = what();
	if (msg.empty()) return std::string();
	// 有回溯：Python 风格多帧输出（逐帧 File/line/in），末尾接错误类别与消息。
	// 无回溯：保持既有单帧格式，编译期诊断与旧行为完全一致。
	if (!traceback.empty()) {
		// 帧按「内层先入列」顺序存放（异常每穿过一帧追加一次），
		// 输出时逆序排列为 Python 习惯的「最外层在前」。
		std::string out = "Traceback (most recent call last):\n";
		for (std::size_t i = traceback.size(); i > 0; --i) {
			const TraceFrame& f = traceback[i - 1];
			out += "  File \"" + f.file + "\", line " + std::to_string(f.line) +
			       ", in " + (f.func.empty() ? std::string("<module>") : f.func) + "\n";
		}
		out += msg;
		return out;
	}
	if (file.empty() || !show_location) return msg;
	return Diag::FormatLocation(file, lineno, -1) + msg;
}

} // namespace Pycp
