#include "object/PycpManager.hpp"
#include "object/PycpNone.hpp"
#include "object/PycpEllipsis.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpBoolean.hpp"
#include "object/PycpFloat.hpp"
#include "object/PycpDecimal.hpp"
#include "object/PycpString.hpp"
#include "object/PycpFunction.hpp"
#include "object/PycpException.hpp"
#include "object/PycpGC.hpp"
#include "abi/PycpABI.hpp"
#include "abi/PycpNativeExt.hpp"

#include <atomic>

namespace Pycp {

#ifdef PYCP_WITH_FRONTEND
// 前端注册入口（实现在 loader/PycpSourceBridge.cpp）。前置声明避免 object
// 层直接 include 前端头文件，保持分层解耦；运行时库合并前端后该符号同库可见。
void RegisterFrontend();
#endif

namespace {
	std::atomic<bool> g_initialized{false};
	// 全局默认 Object 单例：`let x`（省略初值）的绑定值。
	Object* g_default_object = nullptr;
}

Object* DefaultObject(){
	return g_default_object;
}

void Initialize(){
	// 幂等保护：重复调用直接返回
	if (g_initialized.exchange(true)) return;

	// 分层初始化顺序（修正原 None 早于 Integer 的 bug）
	None::Initialize();      // 常驻 None 实例（内部 lazy 触发 Integer 池亦可）
	Integer::Initialize();   // 小整数池（PERMANENT + root）
	Boolean::Initialize();   // 常驻 True/False 实例（依赖 Integer 池）
	Float::Initialize();     // 浮点类型（无常驻池，预留钩子）
	Decimal::Initialize();   // 精确小数类型（mpdecimal 无需全局初始化）
	String::Initialize();    // 预留：字符串驻留表等
	Ellipsis::Initialize();  // `...` 常驻单例（持有 String 文本）
	Function::Initialize();  // 内建函数（print 等）

	// 全局默认 Object 单例：`let x` 省略初值时的绑定值（PERMANENT + root）。
	g_default_object = New<Object>("Object");
	g_default_object->_set_gc_flags(g_default_object->_gc_flags() | GCFlag::PERMANENT);
	GC::AddRoot(g_default_object);

	// 将 None 实例登记为根（已在 None::Initialize 内完成 AddRoot）

	// 运行时自包含（前端并入运行时库）时，自动注册源码解析/编译/执行钩子，
	// 使 ast.parse / bytecode.compile / exec / import .pycp 在 AOT 产物中可用。
	// 仅做几次 std::atomic 赋值，无热路径开销。
#ifdef PYCP_WITH_FRONTEND
	RegisterFrontend();
#endif
}

void Finalize(){
	if (!g_initialized.exchange(false)) return;

	// 注意顺序：必须先回收对象再关闭原生扩展。原生扩展（io/Pycp.so）里的
	// 对象（File 等）其方法实现位于动态库，若先 dlclose 再 GC::Collect，
	// mark 阶段调用这些对象的虚函数（foreach_ref 等）会跳转到已卸载地址
	// 导致段错误。故先 GC::Collect（回收常驻 root 之外的对象），后关闭扩展。
	// 先释放进程级模块缓存持有的 Root 与引用，让模块对象在本轮 GC 中可被
	// 回收；必须在 NativeExt_Finalize 关闭动态库之前完成，避免虚函数跳转到
	// 已卸载地址。
	ImportCache_Finalize();
	GC::Collect();           // 常规回收仍允许，需在卸载原生扩展前完成

	// Finalize 期间禁止递归进入 GC（析构/扩展关闭回调可能再次调用 Collect）。
	GC::PhaseGuard finalizing(GC::Phase::Finalizing);
	if (!finalizing.entered()) {
		// 当前处于 GC Collecting/Finalizing 等非 Idle 阶段：拒绝卸载原生扩展等
		// 资源，并恢复初始化标志，待阶段结束后可安全重试。
		g_initialized.store(true);
		return;
	}

	NativeExt_Finalize();    // 关闭所有已加载的原生扩展句柄
	ClearExceptionClassRegistry();
	Function::Finalize();
	Ellipsis::Finalize();    // 先于 String 释放（持有 String 文本）
	String::Finalize();
	Decimal::Finalize();     // 无资源，保持与 Initialize 对称
	Float::Finalize();       // 无资源，保持与 Initialize 对称
	Boolean::Finalize();     // 先于 Integer 释放（Boolean 依赖 Integer 池）
	Integer::Finalize();

	// 默认 Object 单例（无子引用，顺序不敏感）。
	if (g_default_object != nullptr) {
		GC::RemoveRoot(g_default_object);
		g_default_object->_set_gc_flags(g_default_object->_gc_flags() & ~GCFlag::PERMANENT);
		Decref(g_default_object);
		g_default_object = nullptr;
	}

	None::Finalize();
}

} // namespace Pycp
