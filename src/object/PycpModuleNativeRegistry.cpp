#include "object/PycpModuleNativeRegistry.hpp"

#include <string>
#include <unordered_map>

namespace Pycp {
namespace {

using FunctionMap = std::unordered_map<std::string, PycpCFunction>;
using Registry = std::unordered_map<std::string, FunctionMap>;

Registry& registry() {
	static Registry r;
	return r;
}

} // namespace

void RegisterModuleNativeFunctions(const char* module_name,
                                   const ModuleNativeFunctionTable& table) {
	if (module_name == nullptr || *module_name == '\0') return;
	FunctionMap& dst = registry()[module_name];
	for (const ModuleNativeFunction& entry : table) {
		if (entry.name != nullptr && entry.fn != nullptr) {
			dst[entry.name] = entry.fn;
		}
	}
}

PycpCFunction FindModuleNativeFunction(const char* module_name,
                                       const char* symbol_name) {
	if (module_name == nullptr || symbol_name == nullptr) return nullptr;
	Registry& r = registry();
	auto it = r.find(module_name);
	if (it == r.end()) return nullptr;
	auto fn = it->second.find(symbol_name);
	if (fn == it->second.end()) return nullptr;
	return fn->second;
}

} // namespace Pycp
