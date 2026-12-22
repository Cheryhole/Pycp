#include <iostream>
#include <string>

#include "abi/PycpABI.hpp"
#include "object/PycpException.hpp"
#include "object/PycpManager.hpp"
#include "object/PycpModule.hpp"
#include "object/PycpString.hpp"

static int g_fail = 0;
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
    Pycp::Module* mod = Pycp::GetOrCreateImportPlaceholder("__pycp_ok");
    mod->set_variable("__name__", Pycp::String::FromString("__pycp_ok", 9));
    Pycp::FinalizeImportPlaceholder("__pycp_ok", mod);
    return mod;
}

int main() {
    Pycp::Initialize();
    Pycp::RegisterAotModule("__pycp_boom", &init_boom);
    Pycp::RegisterAotModule("__pycp_ok", &init_ok);

    int caught = 0;
    for (int i = 0; i < 2; ++i) {
        try {
            Pycp::ImportModule("__pycp_boom");
        } catch (const Pycp::Exception& e) {
            if (std::string(e.what()).find("init boom") != std::string::npos) ++caught;
        }
    }
    check(caught == 2, "failed AOT init rolls back placeholder for retry");

    Pycp::Module* first = Pycp::ImportModule("__pycp_ok");
    Pycp::Module* second = Pycp::ImportModule("__pycp_ok");
    check(first != nullptr && first == second, "import cache returns same module");

    Pycp::ImportCache_Finalize();
    Pycp::Module* third = Pycp::ImportModule("__pycp_ok");
    check(third != nullptr && third != first, "ImportCache_Finalize releases cached module");

    Pycp::Finalize();
    Pycp::Initialize();
    Pycp::RegisterAotModule("__pycp_ok", &init_ok);
    Pycp::Module* fourth = Pycp::ImportModule("__pycp_ok");
    check(fourth != nullptr && fourth != third, "re-initialized runtime loads fresh module");
    Pycp::Finalize();

    std::cout << (g_fail == 0 ? "IMPORT CACHE SELFTEST PASS" : "IMPORT CACHE SELFTEST FAIL")
              << std::endl;
    return g_fail == 0 ? 0 : 1;
}
