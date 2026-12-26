#include <iostream>
#include <string>

#include "abi/PycpABI.hpp"
#include "object/PycpException.hpp"
#include "object/PycpGC.hpp"
#include "object/PycpManager.hpp"
#include "object/PycpModule.hpp"
#include "object/PycpString.hpp"

static int g_fail = 0;
static int g_ok_inits = 0;
static int g_reinit_inits = 0;
static void check(bool cond, const char* what) {
    if (!cond) {
        std::cerr << "[FAIL] " << what << std::endl;
        ++g_fail;
    }
}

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

// 模拟 AOT 生成模块的 static done / mod，验证 ImportCache_Finalize
// 会调用已注册的 reset 回调，使 Finalize → Initialize 后顶层可重新执行。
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
    Pycp::RegisterAotModule("__pycp_boom", &init_boom);
    Pycp::RegisterAotModule("__pycp_ok", &init_ok);
    Pycp::RegisterAotModule("__pycp_reinit", &init_reinit, &reset_reinit);

    // 预热一次成功导入并清理，建立包含惰性类型类/缓存的稳定基线。
    Pycp::ImportModule("__pycp_ok");
    const int warm_inits = g_ok_inits;
    Pycp::ImportCache_Finalize();
    const std::size_t baseline = Pycp::GC::LiveCount();

    int caught = 0;
    for (int i = 0; i < 3; ++i) {
        try {
            Pycp::ImportModule("__pycp_boom");
        } catch (const Pycp::Exception& e) {
            if (std::string(e.what()).find("init boom") != std::string::npos) ++caught;
        }
    }
    check(caught == 3, "failed AOT init rolls back placeholder for retry");
    check(Pycp::GC::LiveCount() == baseline,
          "failed placeholder releases initial owned reference");

    Pycp::Module* first = Pycp::ImportModule("__pycp_ok");
    Pycp::Module* second = Pycp::ImportModule("__pycp_ok");
    check(g_ok_inits == warm_inits + 1, "AOT init runs once per cache load");
    check(first != nullptr && first == second, "import cache returns same module");

    Pycp::ImportCache_Finalize();
    check(Pycp::GC::LiveCount() == baseline,
          "ImportCache_Finalize releases cached module without leak");
    Pycp::Module* third = Pycp::ImportModule("__pycp_ok");
    check(third != nullptr && g_ok_inits == warm_inits + 2,
          "ImportCache_Finalize allows fresh init");

    Pycp::ImportModule("__pycp_reinit");
    check(g_reinit_inits == 1, "AOT-style static module initializes once");

    Pycp::Finalize();
    Pycp::Initialize();
    check(Pycp::GC::LiveCount() == baseline, "Finalize/Initialize returns to baseline");
    Pycp::RegisterAotModule("__pycp_ok", &init_ok);
    Pycp::Module* fourth = Pycp::ImportModule("__pycp_ok");
    check(fourth != nullptr && g_ok_inits == warm_inits + 3,
          "re-initialized runtime loads fresh module");
    Pycp::ImportModule("__pycp_reinit");
    check(g_reinit_inits == 2,
          "ImportCache_Finalize resets AOT-style static module state");
    // GC Collecting 期间拒绝 Finalize：不得提前清空 ImportCache。
    Pycp::Module* cached = Pycp::ImportModule("__pycp_ok");
    {
        Pycp::GC::PhaseGuard phase(Pycp::GC::Phase::Collecting);
        Pycp::Finalize();
        check(Pycp::GC::IsIdle() == false, "reentrant Finalize skipped during Collecting");
    }
    check(Pycp::ImportModule("__pycp_ok") == cached,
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
