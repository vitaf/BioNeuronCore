// test_pmca_atp_stoichiometry.cpp -- regression test for PMCA ATP consumption.
//
// PMCA hydrolyses 1 ATP per Ca2+ extruded; Na/K-ATPase hydrolyses 1 ATP per
// cycle (3 Na+ out / 2 K+ in). Both pumps scale ATP use with the same constant
// NA_K_PUMP_ATP_RATE_PA, which is calibrated for one elementary charge per
// cycle. PMCA moves 2 charges per cycle, so it must apply a 0.5 factor.
//
// Invariant checked here: ATP consumed per transport cycle (in the same
// concentration units) is identical for PMCA (core and mod_98_pmca plugin)
// and for the Na/K-ATPase:
//   PMCA:   dATP / d[Ca2+]_i
//   NaK:    dATP / (d[Na+]_i / 3)
//
// Modifiers live in the SoA storage (BION v16): every run starts from a
// fresh storage (nt_registry_init() + soa_storage_sync()), the segment uses
// mod_offset 0, and core functions are called with the host context &g_soa.
//
// Comparisons inside REQUIRE are wrapped in double parentheses so Catch2 does
// not expand them into a chained comparison (bugprone-chained-comparison).

#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>
#include <cmath>
#include <cstdio>
#include <dlfcn.h>
#include <initializer_list>

#include "kernel_dispatch.h"
#include "modifier_helpers.h"
#include "modifier_interface.h"
#include "nt_registry.h"
#include "types.h"

#ifndef BIOCORE_PLUGIN_DIR
#define BIOCORE_PLUGIN_DIR "plugins/builtin"
#endif

// Plugins register their entry point through register_modifier_current();
// the test captures it to call the plugin code directly.
namespace {
ModifierFunc g_captured[256] = {};
}  // namespace

extern "C" void register_modifier_current(uint8_t type, ModifierFunc func) {
    g_captured[type] = func;
}

namespace {

ModifierFunc load_plugin(const char* so_name, uint8_t type) {
    char path[512];
    (void)snprintf(path, sizeof(path), "%s/%s", BIOCORE_PLUGIN_DIR, so_name);
    g_captured[type] = nullptr;
    void* handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);  // kept loaded for the process lifetime
    if (handle == nullptr) {
        WARN("dlopen failed: " << dlerror());  // NOLINT(concurrency-mt-unsafe): single-threaded test
        return nullptr;
    }
    using InitFunc = int (*)();
    auto init = reinterpret_cast<InitFunc>(dlsym(handle, "biocore_plugin_init"));
    if (init == nullptr || init() <= 0) return nullptr;
    return g_captured[type];
}

Segment make_seg() {
    nt_registry_init();  // fresh SoA storage
    soa_storage_sync();
    Segment s = {};
    s.mod_offset = 0;
    s.V_m = -65.0f;
    s.temperature = 37.0f;
    s.radius = 5.64f;
    s.length = 10.0f;
    s.segment_type = 1;
    s.intra_ions[ION_NA] = 50.0f;  s.extra_ions[ION_NA] = 140.0f;  // saturate Na/K pump
    s.intra_ions[ION_K] = 140.0f;  s.extra_ions[ION_K] = 20.0f;
    s.intra_ions[ION_CA] = 0.01;   s.extra_ions[ION_CA] = 2.0f;    // saturate PMCA (K_m 0.3 uM)
    s.intra_ions[ION_CL] = 10.0f;  s.extra_ions[ION_CL] = 130.0f;
    // A low ATP level plus a high pump density keeps the per-step ATP change
    // large relative to the ATP level (well above rounding).
    s.ATP_level = 0.01f;  // mM
    seg_modifier(&s, 0).density = 1.0e7f;
    s.modifier_count = 1;
    return s;
}

// ATP consumed per Na/K-ATPase cycle (concentration units).
double nak_atp_per_cycle(float dt) {
    Segment s = make_seg();
    Modifier& m = seg_modifier(&s, 0);
    m.type = MOD_PUMP_NAK;
    const double atp0 = s.ATP_level;
    const double na0 = s.intra_ions[ION_NA];
    nak_pump_current(&m, &s, dt, &g_soa);
    const double cycles = (na0 - s.intra_ions[ION_NA]) / 3.0;
    REQUIRE((cycles > 0.0));
    return (atp0 - s.ATP_level) / cycles;
}

// Either a core function (called with the host SoA context) or a plugin.
struct Channel {
    ModifierFuncCtx core = nullptr;
    ModifierFunc plugin = nullptr;
};

double call_channel(const Channel& fn, Modifier* m, Segment* s, float dt) {
    return fn.core != nullptr ? fn.core(m, s, dt, &g_soa) : fn.plugin(m, s, dt);
}

// ATP consumed per PMCA cycle (= per Ca2+ extruded).
double pmca_atp_per_cycle(const Channel& fn, float dt) {
    Segment s = make_seg();
    Modifier& m = seg_modifier(&s, 0);
    m.type = MOD_PMCA;
    const double atp0 = s.ATP_level;
    const double ca0 = s.intra_ions[ION_CA];
    const double I = call_channel(fn, &m, &s, dt);
    REQUIRE(std::isfinite(I));
    const double cycles = ca0 - s.intra_ions[ION_CA];
    REQUIRE((cycles > 0.0));
    return (atp0 - s.ATP_level) / cycles;
}

}  // namespace

TEST_CASE("PMCA consumes 1 ATP per Ca2+ (same ATP per cycle as Na/K-ATPase)",
          "[pmca][atp]") {
    ModifierFunc plugin = load_plugin("mod_98_pmca.so", MOD_PMCA);
    REQUIRE((plugin != nullptr));
    for (const float dt : {0.025f, 0.1f}) {
        const double ref = nak_atp_per_cycle(dt);
        const double core = pmca_atp_per_cycle(Channel{pmca_current, nullptr}, dt);
        const double plug = pmca_atp_per_cycle(Channel{nullptr, plugin}, dt);
        INFO("dt = " << dt << " ms: ATP/cycle NaK = " << ref << ", PMCA core = " << core
             << " (x" << core / ref << "), PMCA plugin = " << plug << " (x" << plug / ref << ")");
        REQUIRE((ref > 0.0));
        REQUIRE((std::fabs(core - ref) <= 1e-2 * ref));
        REQUIRE((std::fabs(plug - ref) <= 1e-2 * ref));
    }
}
