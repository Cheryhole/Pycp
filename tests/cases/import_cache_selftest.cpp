#include <iostream>
#include <string>

#include "abi/PycpABI.hpp"
#include "object/PycpException.hpp"
#include "object/PycpGC.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpManager.hpp"
#include "object/PycpModule.hpp"
#include "object/PycpString.hpp"

static int g_fail = 0;
static int g_ok_inits = 0;
static int g_cycle_inits = 0;
static bool g_reentrant_same = false;
static int g_reinit_inits = 0;
static void check(bool cond, const char* what) {
    if (!cond) {
        std::cerr << "[FAIL] " << what << std::endl;
        ++g_fail;
    }
}

// 模拟失败路径：占位发布后抛异常（验证 InitStaticModule 回滚缓存项）。
static Pycp::Module* init_boom() {
    Pycp::Module* mod = Pycp::GetOrCreateImportPlaceholder("__pycp_boom");
    Pycp::FinalizeImportPlaceholder("__pycp_boom", mod);
    throw Pycp::ValueError("init boom");
}

static Pycp::Module* init_ok() {
    ++g_ok_inits;
    Pycp::Module* mod = Pycp::GetOrCreateImportPlaceholder("__pycp_ok");
    Pycp::FinalizeImportPlaceholder("__pycp_ok", mod);
    return mod;
}

// 模拟 A->A 循环：初始化期间再次作为静态模块被引用时必须命中占位对象，
// 而不是重入初始化。
static Pycp::Module* init_cycle() {
    ++g_cycle_inits;
    Pycp::Module* placeholder = Pycp::GetOrCreateImportPlaceholder("__pycp_cycle");
    Pycp::Module* again = Pycp::InitStaticModule("__pycp_cycle", &init_cycle);
    g_reentrant_same = (placeholder == again);
    placeholder->set_variable("val", Pycp::Integer::FromLong(7));
    Pycp::FinalizeImportPlaceholder("__pycp_cycle", placeholder);
    return placeholder;
}

// 模拟 AOT 生成模块的 static done / mod，验证 ImportCache_Finalize 会调用
// 已注册的 reset 回调，使 Finalize -> Initialize 后顶层可重新执行。
static bool g_reinit_done = false;
static Pycp::Module* g_reinit_mod = nullptr;

static Pycp::Module* init_reinit() {
    if (!g_reinit_done) {
        g_reinit_mod = Pycp::GetOrCreateImportPlaceholder("__pycp_reinit");
        Pycp::FinalizeImportPlaceholder("__pycp_reinit", g_reinit_mod);
        ++g_reinit_inits;
        g_reinit_done = true;
    }
    return g_reinit_mod;
}

static void reset_reinit() {
    g_reinit_done = false;
    g_reinit_mod = nullptr;
}

int main() {
    Pycp::Initialize();
    // 预热一次成功静态初始化并清理，建立包含惰性类型类/缓存的稳定基线。
    Pycp::InitStaticModule("__pycp_ok", &init_ok);
    Pycp::ImportCache_Finalize();
    const int warm_inits = g_ok_inits;
    const std::size_t baseline = Pycp::GC::LiveCount();
    Pycp::RegisterAotModuleReset("__pycp_reinit", &reset_reinit);

    // ImportModule 只做动态导入：不得发现/初始化静态模块。
    std::string diag;
    Pycp::Module* not_found = Pycp::ImportModule("__pycp_ok", nullptr, &diag);
    check(not_found == nullptr, "ImportModule does not discover static modules");
    check(g_ok_inits == warm_inits, "dynamic import does not invoke static init");
    check(diag.find("registry") == std::string::npos &&
          diag.find("in-process") == std::string::npos,
          "dynamic import diagnostics have no static registry layer");

    // 静态失败回滚：占位项移除，可重试，且不泄漏 GC 对象。
    int caught = 0;
    for (int i = 0; i < 3; ++i) {
        try {
            Pycp::InitStaticModule("__pycp_boom", &init_boom);
        } catch (const Pycp::Exception& e) {
            if (std::string(e.what()).find("init boom") != std::string::npos) ++caught;
        }
    }
    check(caught == 3, "failed static init rolls back placeholder for retry");
    check(Pycp::GC::LiveCount() == baseline,
          "failed static placeholder releases initial owned reference");

    // 静态初始化直接调用 + 缓存复用。
    Pycp::Module* first = Pycp::InitStaticModule("__pycp_ok", &init_ok);
    Pycp::Module* second = Pycp::InitStaticModule("__pycp_ok", &init_ok);
    check(g_ok_inits == warm_inits + 1, "static init runs once per cache load");
    check(first != nullptr && first == second, "static init cache returns same module");
    check(Pycp::ImportModule("__pycp_ok") == first,
          "ImportModule hits process cache after static init");

    // 循环初始化：重入请求返回正在初始化的占位模块。
    Pycp::Module* cyc = Pycp::InitStaticModule("__pycp_cycle", &init_cycle);
    check(cyc != nullptr && g_cycle_inits == 1 && g_reentrant_same,
          "reentrant static init hits placeholder without recursion");

    Pycp::ImportCache_Finalize();
    check(Pycp::GC::LiveCount() == baseline,
          "ImportCache_Finalize releases cached module without leak");
    Pycp::Module* third = Pycp::InitStaticModule("__pycp_ok", &init_ok);
    check(third != nullptr && g_ok_inits == warm_inits + 2,
          "ImportCache_Finalize allows fresh static init");

    Pycp::InitStaticModule("__pycp_reinit", &init_reinit);
    check(g_reinit_inits == 1, "AOT-style static module initializes once");

    Pycp::Finalize();
    Pycp::Initialize();
    check(Pycp::GC::LiveCount() == baseline, "Finalize/Initialize returns to baseline");
    Pycp::RegisterAotModuleReset("__pycp_reinit", &reset_reinit);
    Pycp::Module* fourth = Pycp::InitStaticModule("__pycp_ok", &init_ok);
    check(fourth != nullptr && g_ok_inits == warm_inits + 3,
          "re-initialized runtime loads fresh static module");
    Pycp::InitStaticModule("__pycp_reinit", &init_reinit);
    check(g_reinit_inits == 2,
          "ImportCache_Finalize resets AOT-style static module state");

    // GC Collecting 期间拒绝 Finalize：不得提前清空 ImportCache。
    Pycp::Module* cached = Pycp::InitStaticModule("__pycp_ok", &init_ok);
    {
        Pycp::GC::PhaseGuard phase(Pycp::GC::Phase::Collecting);
        Pycp::Finalize();
        check(Pycp::GC::IsIdle() == false, "reentrant Finalize skipped during Collecting");
    }
    check(Pycp::InitStaticModule("__pycp_ok", &init_ok) == cached,
          "rejected Finalize leaves import cache intact");
    Pycp::Finalize();
    check(Pycp::GC::LiveCount() <= baseline, "final Finalize releases all modules");
    Pycp::Initialize();
    check(Pycp::GC::LiveCount() == baseline, "baseline restored after final re-init");
    Pycp::Finalize();

    std::cout << (g_fail == 0 ? "IMPORT CACHE SELFTEST PASS" : "IMPORT CACHE SELFTEST FAIL")
              << std::endl;
    return g_fail == 0 ? 0 : 1;
}
