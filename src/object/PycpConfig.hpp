#ifndef PYCP_CONFIG_HPP
#define PYCP_CONFIG_HPP

// =============================================================
// Pycp 运行时统一配置
//   - 版本号（单一事实来源）
//   - 跨平台 ABI 导出宏 PYCP_API（C++ 风格，保留 namespace/重载）
//   - GC 策略开关与命名常量
// =============================================================

#include <cstdint>
#include <string>

namespace Pycp {

// 版本号：单一事实来源，CMake 与运行时均读取此处
constexpr const char* PYCP_VERSION = "1.0.1";

// AOT / C++ 嵌入层 ABI 版本。新增或改变跨边界对象生命周期、导出函数签名、
// 生成代码依赖的辅助入口时递增；纯实现修复不递增。
// 注：当前静态模块导入契约调整（生成代码直接引用 PycpModule_<name> 并经
// InitStaticModule 初始化、新增 RegisterAotModuleReset、移除
// RegisterAotModule / 静态注册表动态发现）尚未计入此版本号，是否递增待定。
constexpr uint32_t PYCP_ABI_VERSION = 2;

// =============================================================
// 文件扩展名（源文件 / 字节码 / 生成 C++ 产物）
// =============================================================
constexpr const char* EXT_PYCP  = ".pycp";    // Pycp 源文件
constexpr const char* EXT_CPYCP = ".cpycp";   // 序列化字节码
constexpr const char* EXT_CPP   = ".cpp";     // AOT 生成的 C++ 源码
constexpr const char* EXT_PP_PYCP = ".pp.pycp"; // 预处理输出的源文件

// 模块文件夹（package）的清单文件名：目录下存在该文件即为「包」。
// 不新增后缀：清单本身是普通 .pycp 源（可被既有解析/预处理链路处理），
// 只是文件名固定，便于「目录 -> 入口」的解析。
constexpr const char* MODULE_MANIFEST_FILENAME = "package.mpycp";
// 包内子模块的限定名分隔符（对齐 Python 的 pkg.sub）。
constexpr char MODULE_NAME_SEPARATOR = '.';

// 模块名 -> 可安全用于 C 标识符的名字（'.' 替换为 "__"）。
// 用途：AOT 生成的模块初始化符号 `PycpModule_<sanitized>` 与 CMake target
// 名。模块名本身（import 缓存键 / __name__ / CLI 覆盖键）保持原名，
// 仅生成层做映射；符号拼接与 dlsym 必须共用本函数，否则对不上。
inline std::string SanitizeModuleName(const std::string& name) {
	std::string out;
	out.reserve(name.size());
	for (char c : name) {
		if (c == MODULE_NAME_SEPARATOR) out += "__";
		else out += c;
	}
	return out;
}

// =============================================================
// AOT 输出命名约定
// =============================================================
// AOT 生成的 C++ 文件统一后缀（入口与依赖模块一致）
constexpr const char* AOT_CPP_SUFFIX = ".gen.cpp";
// 入口 .pycp 生成的 C++ 文件固定名（含 main 函数）
constexpr const char* AOT_ENTRY_CPP_FILENAME = "__pycp_main.gen.cpp";
// 静态链接模式（--static）专用：内置原生扩展的注册/链接拉入桩文件名。
// 该文件显式引用各内置扩展的 PycpModule_<name> 并登记进运行时注册表，
// 既让静态链接下 import 能命中，也强制链接器保留对应静态库成员。
constexpr const char* AOT_BUILTIN_REG_CPP_FILENAME = "__pycp_builtin_reg.gen.cpp";

// =============================================================
// 字节码魔数与格式版本（单一事实来源，序列化/反序列化共享）
// =============================================================
constexpr char BYTECODE_MAGIC[] = "CYCP";        // 4 字节魔数
constexpr uint16_t BYTECODE_VERSION_MAJOR = 3;
// minor 1：CodeObject 新增 default_count 字段（尾部默认值形参个数）。
// minor 2：ClassDef 的成员/方法装饰器改为【分组】编码（支持叠加装饰器），
//          每组为「槽数 + 各槽位」；minor < 2 仍按旧的单槽位格式读取。
// minor 3：CodeObject 新增 param_kinds（声明顺序的形参种类，含 *args/**kwargs/
//          裸 * 占位）与 Op::CALL_KW（带关键字实参的调用）；minor < 3 的旧产物
//          没有 param_kinds，读取侧按「前段必填 + 后段带默认值」合成纯位置形态。
// minor 4：新增 Op::LOAD_DEFAULT_OBJECT（`let x` 省略初值时压 None；操作码名保留兼容）
//          与 Op::STORE_VAR_ASSIGN（裸赋值 `x = v`：目标未声明即抛 NameError）。
//          记录布局未变，仅指令集扩充。
// minor 5：新增异常处理指令 PUSH_HANDLER / POP_HANDLER / MATCH_EXCEPT /
//          THROW / FATAL。记录布局未变，仅指令集扩充。
constexpr uint16_t BYTECODE_VERSION_MINOR = 5;

// =============================================================
// AOT 生成符号前缀（跨模块链接约定）
// =============================================================
// 模块初始化函数前缀：静态模块入口符号为 PycpModule_<sanitized-name>，
// 无哈希、按模块名唯一。AOT 生成代码对静态模块直接引用该符号并经
// InitStaticModule() 初始化；动态库仍由 ImportModule 加载后 dlsym 该符号。
constexpr const char* AOT_MODULE_INIT_PREFIX = "PycpModule_"; // 模块初始化函数前缀
constexpr const char* AOT_FN_PREFIX          = "pycp_fn_";      // 代码对象翻译函数前缀
constexpr const char* AOT_ENTRY_FN_NAME      = "pycp_main";     // 入口函数名

// =============================================================
// 模块查找（import）约定
// =============================================================
// 标准库目录名：位于可执行文件同级目录，存放原生扩展（<name>.so）与
// 源码模块（<name>.pycp）。解释器取 pycp 自身所在目录，AOT 编译出的
// 独立程序取该程序自身所在目录。
constexpr const char* STDLIB_DIR_NAME = "stdlib";

// =============================================================
// 特殊模块名
// =============================================================
constexpr const char* MODULE_TOP_NAME   = "<module>"; // 顶层代码对象名
constexpr const char* MODULE_ENTRY_NAME = "<entry>";  // 入口占位模块名

// =============================================================
// REPL 输入源名（报错显示用，等价于 Python 的 <stdin>）
// =============================================================
constexpr const char* REPL_SOURCE_NAME  = "<stdin>";  // REPL 逐条输入的源名称

// =============================================================
// 内建函数名
// =============================================================
constexpr const char* BUILTIN_PRINT = "print";

// =============================================================
// 魔术方法名
// =============================================================
constexpr const char* MAGIC_INITIALIZE = "__initialize__"; // 实例构造时调用
constexpr const char* MAGIC_STRING     = "__string__";     // 字符串转换
constexpr const char* MAGIC_RAW_STRING = "__raw_string__"; // 原始字符串（repr，容器渲染元素用）

// =============================================================
// 匿名对象内部名（匿名函数 / 匿名类）
// =============================================================
constexpr const char* ANONYMOUS_FUNCTION = "@anonymous"; // 匿名函数内部名
constexpr const char* ANONYMOUS_CLASS    = "@anonymous"; // 匿名类内部名

// GC 策略开关
//   PYCP_GC_RC       : 引用计数（默认开启，refcount_==0 立即释放）
//   PYCP_GC_CYCLE    : 标记-清除兜底（处理循环引用，由 GC::Collect 触发）
#ifndef PYCP_GC_RC
	#define PYCP_GC_RC 1
#endif
#ifndef PYCP_GC_CYCLE
	#define PYCP_GC_CYCLE 1
#endif

// =============================================================
// 导出符号命名约定（单一、明确规则）
//
// 规则由“声明所在位置”自动决定，与宏无关：
//
//   1) 命名空间内部导出（namespace Pycp { ... }）
//        - 采用 C++ 风格 ABI，保留 namespace 作用域，
//          支持重载、可被 C++ 直接 #include 使用。
//        - 符号【不】添加 PYCP 前缀，仅以 PYCP_API 标记可见性。
//        - 例：Pycp::GC::Track / Pycp::Add / Pycp::Initialize
//
//   2) C 语言方式导出（extern "C" 全局作用域）
//        - 供 C / FFI / 纯 C 链接器使用，无命名空间、无重载。
//        - 符号【保留】PYCP 前缀，以 PYCP_C_API 标记。
//        - 例：PYCP_GC_Track / PYCP_Add / PYCP_Initialize
//
// 两类宏仅控制可见性/链接属性，不改变命名本身；
// 前缀是否添加由上述位置规则决定。
// =============================================================

// C++ 风格导出（命名空间内部，无 PYCP 前缀）
//   Windows 下三分支：
//     PYCP_STATIC     : 静态库（无导入/导出属性，符号自包含）
//     PYCP_BUILD_DLL  : 构建动态库（dllexport）
//     其他            : 消费动态库（dllimport）
#ifdef _WIN32
	#ifdef PYCP_STATIC
		#define PYCP_API
	#elif defined(PYCP_BUILD_DLL)
		#define PYCP_API __declspec(dllexport)
	#else
		#define PYCP_API __declspec(dllimport)
	#endif
#else
	#define PYCP_API __attribute__((visibility("default")))
#endif

// C 语言风格导出（extern "C" 全局，保留 PYCP 前缀）
#ifdef _WIN32
	#ifdef PYCP_STATIC
		#define PYCP_C_API extern "C"
	#elif defined(PYCP_BUILD_DLL)
		#define PYCP_C_API extern "C" __declspec(dllexport)
	#else
		#define PYCP_C_API extern "C" __declspec(dllimport)
	#endif
#else
	#define PYCP_C_API extern "C" __attribute__((visibility("default")))
#endif

} // namespace Pycp

#endif // PYCP_CONFIG_HPP
