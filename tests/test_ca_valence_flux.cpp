// test_ca_valence_flux.cpp -- regression test for the divalent (z = 2) factor
// in the Ca2+ molar flux of Ca2+-permeable channels (core fallback + plugins).
//
// The Ca2+ current I_Ca (pA) carries 2 elementary charges per ion, so the
// concentration change is  d[Ca2+]_i = -I_Ca * dt / (2 * F * V).
//
// Test setup: V_m = 0 mV and [Na+]_i == [Na+]_o, [K+]_i == [K+]_o, so the
// monovalent GHK terms vanish and the modifier returns exactly -I_Ca. Then
//   d[Ca2+]_i == I_returned * dt / (2 * cpm),  cpm = F * vol / 1000.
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

// Plugins register their entry point through register_modifier_current().
// The host table only covers IDs < MOD_TABLE_SIZE, so the test provides its
// own registration hook to capture the entry point of every builtin plugin
// (including IDs >= MOD_TABLE_SIZE) and calls the plugin code directly.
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

Segment make_seg(uint8_t type) {
    nt_registry_init();  // fresh SoA storage
    soa_storage_sync();
    Segment s = {};
    s.mod_offset = 0;
    s.V_m = 0.0f;
    s.temperature = 37.0f;
    s.radius = 5.64f;
    s.length = 10.0f;
    s.segment_type = 1;
    s.intra_ions[ION_NA] = 140.0f; s.extra_ions[ION_NA] = 140.0f;
    s.intra_ions[ION_K] = 5.0f;    s.extra_ions[ION_K] = 5.0f;
    s.intra_ions[ION_CA] = 1e-4;   s.extra_ions[ION_CA] = 2.0f;
    s.intra_ions[ION_CL] = 10.0f;  s.extra_ions[ION_CL] = 10.0f;
    Modifier& m = seg_modifier(&s, 0);
    m.type = type;
    m.density = 1.0f;
    double* st = m.state;
    switch (type) {
        case MOD_CNG:   st[0] = 1.0f; st[4] = 1000.0f; break;     // open, saturating cAMP (uM)
        case MOD_CAV23: st[0] = 1.0f; st[1] = 1.0f; st[2] = 1.0f; break;  // m, h_fast, h_slow
        case MOD_TRPC4:                                           // Gq/PLC
        case MOD_TRPC3:                                           // DAG
        case MOD_TRPC5: st[4] = 1.0f; break;                      // Gq (+ Ca2+_i)
        case MOD_CAV22: st[0] = 1.0f; st[1] = 1.0f; break;        // m, h
        default: break;                                           // TRPM7: open at [Mg2+]_i = 0
    }
    s.modifier_count = 1;
    return s;
}

// Either a core function (called with the host SoA context) or a plugin.
struct Channel {
    ModifierFuncCtx core = nullptr;
    ModifierFunc plugin = nullptr;
};

double call_channel(const Channel& fn, Modifier* m, Segment* s, float dt) {
    return fn.core != nullptr ? fn.core(m, s, dt, &g_soa) : fn.plugin(m, s, dt);
}

void require_divalent_flux(const Channel& fn, uint8_t type) {
    REQUIRE((fn.core != nullptr || fn.plugin != nullptr));
    for (const float dt : {0.025f, 0.1f}) {
        Segment s = make_seg(type);
        const double cpm = charge_per_mole(segment_volume(&s));
        const double ca0 = s.intra_ions[ION_CA];
        const double I = call_channel(fn, &seg_modifier(&s, 0), &s, dt);  // == -I_Ca (pA), > 0 for influx
        const double d_ca = s.intra_ions[ION_CA] - ca0;
        const double expected = I * dt / (2.0 * cpm);
        INFO("type " << static_cast<int>(type) << ", dt = " << dt << " ms: I = " << I
             << " pA, d[Ca]_i = " << d_ca << ", expected " << expected
             << " (ratio " << d_ca / expected << ")");
        REQUIRE(std::isfinite(I));
        REQUIRE((I > 0.0));  // Ca2+ influx actually happened
        REQUIRE((std::fabs(d_ca - expected) <= 1e-4 * std::fabs(expected)));
    }
}

struct Case {
    ModifierFuncCtx core;
    const char* so_name;
    uint8_t type;
};

}  // namespace

TEST_CASE("Ca2+ molar flux uses z = 2 (core and plugins)", "[ca_valence]") {
    const Case cases[] = {
        {cng_current, "mod_155_cng.so", MOD_CNG},
        {cav23_current, "mod_158_cav23.so", MOD_CAV23},
        {trpc4_current, "mod_162_trpc4.so", MOD_TRPC4},
        {trpc3_current, "mod_210_trpc3.so", MOD_TRPC3},
        {trpm7_current, "mod_211_trpm7.so", MOD_TRPM7},
        {trpc5_current, "mod_163_trpc5.so", MOD_TRPC5},
        {cav22_current, "mod_168_cav22.so", MOD_CAV22},
    };
    for (const Case& c : cases) {
        SECTION(c.so_name) {
            INFO("core");
            require_divalent_flux(Channel{c.core, nullptr}, c.type);
            INFO("plugin " << c.so_name);
            require_divalent_flux(Channel{nullptr, load_plugin(c.so_name, c.type)}, c.type);
        }
    }
}
