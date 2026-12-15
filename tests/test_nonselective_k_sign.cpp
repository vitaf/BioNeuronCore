// test_nonselective_k_sign.cpp -- regression test for the K+ term sign in
// non-selective cation channels (core fallback + builtin plugins) and for
// Na+ mass conservation in pir_hcn_current.
//
// Convention: ghk_monovalent()/ghk_divalent() return OUTWARD-positive current,
// the modifier returns -(sum of outward currents), so an outward K+ current
// must make the returned value negative (hyperpolarizing).
//
// Test setup: V_m = 0 mV, [Na+]_i == [Na+]_o, [Ca2+]_i == [Ca2+]_o, so the
// only driving force is the K+ gradient (140 mM in, 5 mM out) -> pure outward
// K+ current -> returned current must be < 0.
//
// Modifiers live in the SoA storage (BION v16): every test starts from a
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

#include "kernel_dispatch.h"
#include "modifier_helpers.h"
#include "modifier_interface.h"
#include "nt_registry.h"
#include "types.h"

// physical_sensor/hunger_sensor/nalcn/can are declared in kernel_dispatch.h;
// pir_hcn_current is a deprecated free function without a public declaration.
extern double pir_hcn_current(Modifier* m, Segment* s, float dt, const SoAStorage* st);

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

// Fresh SoA storage; the segment's modifiers start at slot 0.
Segment make_seg() {
    nt_registry_init();
    soa_storage_sync();
    Segment s = {};
    s.mod_offset = 0;
    return s;
}

Segment make_k_only_seg(uint8_t type) {
    Segment s = make_seg();
    s.V_m = 0.0f;
    s.temperature = 37.0f;
    s.radius = 5.64f;
    s.length = 10.0f;
    s.segment_type = 1;
    s.intra_ions[ION_K] = 140.0f;  s.extra_ions[ION_K] = 5.0f;
    s.intra_ions[ION_NA] = 140.0f; s.extra_ions[ION_NA] = 140.0f;
    s.intra_ions[ION_CA] = 1.0f;   s.extra_ions[ION_CA] = 1.0f;
    s.intra_ions[ION_CL] = 10.0f;  s.extra_ions[ION_CL] = 10.0f;
    s.ATP_level = 0.0f;  // hunger sensor: maximal activation
    Modifier& m = seg_modifier(&s, 0);
    m.type = type;
    m.density = 1.0f;
    // Sensors: pre-open the gate; dt = 0 keeps gating state frozen.
    if (type == MOD_PHYSICAL_SENSOR || type == MOD_HUNGER_SENSOR) {
        m.state[0] = 1.0f;
    }
    s.modifier_count = 1;
    return s;
}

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

// Either a core function (called with the host SoA context) or a plugin.
struct Channel {
    ModifierFuncCtx core = nullptr;
    ModifierFunc plugin = nullptr;
};

double call_channel(const Channel& fn, Modifier* m, Segment* s, float dt) {
    return fn.core != nullptr ? fn.core(m, s, dt, &g_soa) : fn.plugin(m, s, dt);
}

void require_hyperpolarizing(const Channel& fn, uint8_t type) {
    REQUIRE((fn.core != nullptr || fn.plugin != nullptr));
    Segment s = make_k_only_seg(type);
    const double I = call_channel(fn, &seg_modifier(&s, 0), &s, 0.0f);
    INFO("modifier type " << static_cast<int>(type) << ": I = " << I);
    REQUIRE(std::isfinite(I));
    REQUIRE((I < 0.0));
}

struct PluginCase {
    const char* so_name;
    uint8_t type;
};

}  // namespace

TEST_CASE("Core: outward K+ current is hyperpolarizing in non-selective channels",
          "[ion_sign][core]") {
    require_hyperpolarizing(Channel{physical_sensor_current, nullptr}, MOD_PHYSICAL_SENSOR);
    require_hyperpolarizing(Channel{hunger_sensor_current, nullptr}, MOD_HUNGER_SENSOR);
    require_hyperpolarizing(Channel{nalcn_current, nullptr}, MOD_NALCN);
    require_hyperpolarizing(Channel{can_current, nullptr}, MOD_CAN);
}

TEST_CASE("Core: pir_hcn outward K+ current is hyperpolarizing", "[ion_sign][core]") {
    Segment s = make_k_only_seg(0);
    seg_modifier(&s, 0).state[0] = 1.0f;  // fully open (dt = 0 keeps it frozen)
    const double I = pir_hcn_current(&seg_modifier(&s, 0), &s, 0.0f, &g_soa);
    REQUIRE(std::isfinite(I));
    REQUIRE((I < 0.0));
}

TEST_CASE("Plugins: outward K+ current is hyperpolarizing in non-selective channels",
          "[ion_sign][plugin]") {
    const PluginCase cases[] = {
        {"mod_06_physical_sensor.so", MOD_PHYSICAL_SENSOR},
        {"mod_94_hunger_sensor.so", MOD_HUNGER_SENSOR},
        {"mod_133_nalcn.so", MOD_NALCN},
        {"mod_152_can.so", MOD_CAN},
    };
    for (const PluginCase& c : cases) {
        INFO("plugin " << c.so_name);
        require_hyperpolarizing(Channel{nullptr, load_plugin(c.so_name, c.type)}, c.type);
    }
}

TEST_CASE("Core: pir_hcn conserves Na+ and K+ mass across the membrane", "[ion_conservation][core]") {
    for (const float dt : {0.025f, 0.1f}) {
        Segment s = make_seg();
        s.V_m = -90.0f;  // hyperpolarized: HCN opens, Na+ influx / K+ efflux
        s.radius = 5.64f;
        s.length = 10.0f;
        s.segment_type = 1;
        s.intra_ions[ION_NA] = 15.0f;  s.extra_ions[ION_NA] = 140.0f;
        s.intra_ions[ION_K] = 140.0f;  s.extra_ions[ION_K] = 5.0f;
        Modifier& m = seg_modifier(&s, 0);
        m.density = 50.0f;
        m.state[0] = 1.0f;
        s.modifier_count = 1;

        const double na0 = s.intra_ions[ION_NA] + EXTRA_VOLUME_RATIO * s.extra_ions[ION_NA];
        const double k0 = s.intra_ions[ION_K] + EXTRA_VOLUME_RATIO * s.extra_ions[ION_K];
        const double na_in_start = s.intra_ions[ION_NA];
        const int steps = static_cast<int>(10.0f / dt);  // 10 ms
        for (int i = 0; i < steps; ++i) {
            const double I = pir_hcn_current(&m, &s, dt, &g_soa);
            REQUIRE(std::isfinite(I));
        }
        const double na1 = s.intra_ions[ION_NA] + EXTRA_VOLUME_RATIO * s.extra_ions[ION_NA];
        const double k1 = s.intra_ions[ION_K] + EXTRA_VOLUME_RATIO * s.extra_ions[ION_K];
        INFO("dt = " << dt << " ms, Na total " << na0 << " -> " << na1
             << ", K total " << k0 << " -> " << k1);
        REQUIRE((s.intra_ions[ION_NA] > na_in_start));  // Na+ influx actually happened
        REQUIRE((std::fabs(na1 - na0) <= 1e-6 * na0));
        REQUIRE((std::fabs(k1 - k0) <= 1e-6 * k0));
    }
}
