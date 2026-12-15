// test_ca_extra_conservation.cpp -- regression test for Ca2+ mass conservation
// across the membrane in L-type Ca2+ channels (core fallback + builtin plugins).
//
// Ca2+ influx (I_Ca < 0) must raise [Ca2+]_i and lower [Ca2+]_o so that the
// closed-system total  intra + EXTRA_VOLUME_RATIO * extra  stays constant.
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
    s.V_m = 0.0f;  // strong Ca2+ driving force, HVA gates open
    s.temperature = 37.0f;
    s.radius = 5.64f;
    s.length = 10.0f;
    s.segment_type = 1;
    s.intra_ions[ION_NA] = 15.0f;  s.extra_ions[ION_NA] = 140.0f;
    s.intra_ions[ION_K] = 140.0f;  s.extra_ions[ION_K] = 5.0f;
    s.intra_ions[ION_CA] = 1e-4;   s.extra_ions[ION_CA] = 2.0f;
    s.intra_ions[ION_CL] = 10.0f;  s.extra_ions[ION_CL] = 130.0f;
    Modifier& m = seg_modifier(&s, 0);
    m.type = type;
    m.density = 1.0f;
    // Pre-open activation/inactivation gates (state layout per channel).
    m.state[0] = 1.0f;  // m
    if (type == MOD_CAV13 || type == MOD_CA_L_TYPE) m.state[1] = 1.0f;  // h (VDI)
    if (type == MOD_CA_L_TYPE) m.state[5] = 1.0f;                       // h (CDI)
    s.modifier_count = 1;
    return s;
}

double ca_total(const Segment& s) {
    return s.intra_ions[ION_CA] + EXTRA_VOLUME_RATIO * s.extra_ions[ION_CA];
}

// Either a core function (called with the host SoA context) or a plugin.
struct Channel {
    ModifierFuncCtx core = nullptr;
    ModifierFunc plugin = nullptr;
};

double call_channel(const Channel& fn, Modifier* m, Segment* s, float dt) {
    return fn.core != nullptr ? fn.core(m, s, dt, &g_soa) : fn.plugin(m, s, dt);
}

void require_ca_conserved(const Channel& fn, uint8_t type) {
    REQUIRE((fn.core != nullptr || fn.plugin != nullptr));
    for (const float dt : {0.025f, 0.1f}) {
        Segment s = make_seg(type);
        const double total0 = ca_total(s);
        const double ca_in0 = s.intra_ions[ION_CA];
        const double ca_out0 = s.extra_ions[ION_CA];
        const int steps = static_cast<int>(10.0f / dt);  // 10 ms
        for (int i = 0; i < steps; ++i) {
            const double I = call_channel(fn, &seg_modifier(&s, 0), &s, dt);
            REQUIRE(std::isfinite(I));
        }
        const double total1 = ca_total(s);
        INFO("type " << static_cast<int>(type) << ", dt = " << dt << " ms: Ca_i "
             << ca_in0 << " -> " << s.intra_ions[ION_CA] << ", Ca_o " << ca_out0
             << " -> " << s.extra_ions[ION_CA] << ", total " << total0 << " -> " << total1);
        REQUIRE((s.intra_ions[ION_CA] > ca_in0));   // influx happened
        REQUIRE((s.extra_ions[ION_CA] < ca_out0));  // and depleted the outside
        REQUIRE((std::fabs(total1 - total0) <= 1e-6 * total0));
    }
}

struct PluginCase {
    const char* so_name;
    uint8_t type;
};

}  // namespace

TEST_CASE("Core: L-type Ca2+ channels conserve Ca2+ across the membrane",
          "[ion_conservation][core]") {
    require_ca_conserved(Channel{ca_current, nullptr}, MOD_CAV13);
    require_ca_conserved(Channel{ca_l_type_current, nullptr}, MOD_CA_L_TYPE);
    require_ca_conserved(Channel{cav14_current, nullptr}, MOD_CAV14);
}

TEST_CASE("Plugins: L-type Ca2+ channels conserve Ca2+ across the membrane",
          "[ion_conservation][plugin]") {
    const PluginCase cases[] = {
        {"mod_01_cav13.so", MOD_CAV13},
        {"mod_84_ca_l_type.so", MOD_CA_L_TYPE},
        {"mod_144_cav14.so", MOD_CAV14},
    };
    for (const PluginCase& c : cases) {
        INFO("plugin " << c.so_name);
        require_ca_conserved(Channel{nullptr, load_plugin(c.so_name, c.type)}, c.type);
    }
}
