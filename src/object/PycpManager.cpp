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
#include <mutex>
#include <vector>

namespace Pycp {

#ifdef PYCP_WITH_FRONTEND
// 前端注册入口（实现在 loader/PycpSourceBridge.cpp）。前置声明避免 object
// 层直接 include 前端头文件，保持分层解耦；运行时库合并前端后该符号同库可见。
void RegisterFrontend();
#endif

namespace {
	// Runtime 生命周期状态机：Finalize 在不可逆清理前取得 Finalizing 权限，
	// 避免重入/并发 Finalize 或 GC Collecting 阶段留下「已初始化但已部分清理」。
	enum class RuntimeState { Uninitialized, Initializing, Initialized, Finalizing };
	std::mutex g_state_mutex;
	RuntimeState g_state = RuntimeState::Uninitialized;
	// 全局默认 Object 单例：`let x`（省略初值）的绑定值。
	Object* g_default_object = nullptr;
}

Object* DefaultObject(){
	return g_default_object;
}

void Initialize(){
	{
		std::lock_guard<std::mutex> lock(g_state_mutex);
		if (g_state != RuntimeState::Uninitialized) return;
		g_state = RuntimeState::Initializing;
	}

	// 记录已完成的初始化步骤；任一步骤抛异常时按逆序回滚。
	std::vector<void(*)()> done;
	auto step = [&](void (*init_fn)(), void (*fini_fn)()) {
		init_fn();
		done.push_back(fini_fn);
	};
	try {
		// 分层初始化顺序（修正原 None 早于 Integer 的 bug）
		step(None::Initialize, None::Finalize);
		step(Integer::Initialize, Integer::Finalize);
		step(Boolean::Initialize, Boolean::Finalize);
		step(Float::Initialize, Float::Finalize);
		step(Decimal::Initialize, Decimal::Finalize);
		step(String::Initialize, String::Finalize);
		step(Ellipsis::Initialize, Ellipsis::Finalize);
		step(Function::Initialize, Function::Finalize);

		// 全局默认 Object 单例：`let x` 省略初值时的绑定值（PERMANENT + root）。
		g_default_object = New<Object>("Object");
		g_default_object->_set_gc_flags(g_default_object->_gc_flags() | GCFlag::PERMANENT);
		GC::AddRoot(g_default_object);

#ifdef PYCP_WITH_FRONTEND
		RegisterFrontend();
#endif
	} catch (...) {
		if (g_default_object != nullptr) {
			GC::RemoveRoot(g_default_object);
			Decref(g_default_object);
			g_default_object = nullptr;
		}
		for (auto it = done.rbegin(); it != done.rend(); ++it) (*it)();
		std::lock_guard<std::mutex> lock(g_state_mutex);
		g_state = RuntimeState::Uninitialized;
		throw;
	}
	std::lock_guard<std::mutex> lock(g_state_mutex);
	g_state = RuntimeState::Initialized;
}

void Finalize(){
	{
		std::lock_guard<std::mutex> lock(g_state_mutex);
		if (g_state != RuntimeState::Initialized) return;
		// GC 非 Idle 时拒绝终结：此时不执行任何不可逆清理，
		// 待阶段结束后调用方可安全重试。
		if (!GC::IsIdle()) return;
		g_state = RuntimeState::Finalizing;
	}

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
		// 正常路径已预检 IsIdle；若仍无法进入，保持 Finalizing 避免半销毁后复用。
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
	{
		std::lock_guard<std::mutex> lock(g_state_mutex);
		g_state = RuntimeState::Uninitialized;
	}
}

} // namespace Pycp
