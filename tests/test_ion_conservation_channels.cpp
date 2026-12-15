// test_ion_conservation_channels.cpp - transmembrane ion conservation,
// channel by channel, for the core functions and the builtin .so plugins.
//
// Every ion a channel moves across the membrane must leave the other
// compartment: for each ion the closed-system total
//     intra + EXTRA_VOLUME_RATIO * extra
// stays constant (relative eps 1e-6). Cations: intra -= I*dt/(z*cpm) paired
// with extra += I*dt/(z*cpm*EXTRA_VOLUME_RATIO). Cl- (z = -1): intra += I*dt/cpm
// paired with extra -= I*dt/(cpm*EXTRA_VOLUME_RATIO). Each case runs 10 ms at
// dt = 0.025 and 0.1 ms with the membrane potential held fixed; the amount
// transferred must not depend on dt either.
//
// Plugins register through register_modifier_current(). The host table in
// plugin_manager.cpp only covers IDs < MOD_TABLE_SIZE, so this test defines
// its own registration hooks (exported with -rdynamic) and captures the entry
// point of every builtin plugin, including IDs >= MOD_TABLE_SIZE (Cav3.x).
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

#ifndef BIOCORE_PLUGIN_DIR
#define BIOCORE_PLUGIN_DIR "plugins/builtin"
#endif

namespace {
ModifierFunc g_plugin_funcs[256] = {};
}  // namespace

extern "C" void register_modifier_current(uint8_t type, ModifierFunc func) {
    g_plugin_funcs[type] = func;
}

// Some receptor plugins also register a release modulator; not needed here.
extern "C" void register_modulator_release(uint8_t /*type*/, ReleaseModulatorFunc /*func*/) {}

namespace {

ModifierFunc load_plugin(const char* so_name, uint8_t type) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", BIOCORE_PLUGIN_DIR, so_name);
    g_plugin_funcs[type] = nullptr;
    void* handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);  // kept loaded for the process lifetime
    if (handle == nullptr) {
        WARN("dlopen failed: " << dlerror());
        return nullptr;
    }
    using InitFunc = int (*)();
    auto init = reinterpret_cast<InitFunc>(dlsym(handle, "biocore_plugin_init"));
    if (init == nullptr || init() <= 0) return nullptr;
    return g_plugin_funcs[type];
}

// Ions carried by the channels under test (Mg2+, A-, H+ are not transported).
constexpr int kTransported = 4;  // ION_NA, ION_K, ION_CA, ION_CL
const char* const kIonName[kTransported] = {"Na", "K", "Ca", "Cl"};

double ion_total(const Segment& s, int ion) {
    return s.intra_ions[ion] + EXTRA_VOLUME_RATIO * s.extra_ions[ion];
}

struct ChannelCase {
    const char* name;
    ModifierFuncCtx core;  // core fallback
    const char* so_name;   // builtin plugin
    uint8_t type;
    float v_m;             // clamped membrane potential, mV
    int nt_index;          // agonist (-1: none)
    float ca_i;            // [Ca2+]_i, mM
    int moved;             // ion that must be transferred
};

// One channel = one segment + one standalone modifier. The segment owns NT
// slot 0 of the SoA storage (agonist at saturating concentration).
struct Rig {
    Segment seg{};
    Modifier mod{};
};

Rig make_rig(const ChannelCase& c) {
    nt_registry_init();  // fresh SoA storage
    soa_storage_sync();
    Rig r;
    Segment& s = r.seg;
    s.V_m = c.v_m;
    s.temperature = 37.0f;
    s.radius = 1.0f;
    s.length = 5.0f;
    s.segment_type = 1;
    s.nt_offset = 0;
    s.intra_ions[ION_NA] = 15.0;   s.extra_ions[ION_NA] = 140.0;
    s.intra_ions[ION_K] = 140.0;   s.extra_ions[ION_K] = 5.0;
    s.intra_ions[ION_CA] = c.ca_i; s.extra_ions[ION_CA] = 2.0;
    s.intra_ions[ION_CL] = 10.0;   s.extra_ions[ION_CL] = 130.0;
    s.intra_ions[ION_MG] = 0.5;    s.extra_ions[ION_MG] = 1.0;
    s.intra_ions[ION_A] = 100.0;   s.extra_ions[ION_A] = 1.0;
    s.intra_ions[ION_H] = 1e-4;    s.extra_ions[ION_H] = 1e-4;
    if (c.nt_index >= 0) seg_neuro_nt(&s, c.nt_index) = 10.0f;  // saturating agonist
    Modifier& m = r.mod;
    m.type = c.type;
    m.density = 1.0f;
    m.state[0] = 1.0f;  // activation gate / open probability pre-opened
    switch (c.type) {
        case MOD_CAV33: case MOD_CAV31: case MOD_CAV32:
            m.state[1] = 1.0f;  // h (inactivation) removed
            break;
        case MOD_NT_RECEPTOR_GABAB:
            m.active_vars = 2;  // r, d; parameter slots follow
            break;
        default:
            break;
    }
    return r;
}

// Calls either the core function (with the host SoA context) or the plugin.
struct Channel {
    ModifierFuncCtx core = nullptr;
    ModifierFunc plugin = nullptr;
    double operator()(Modifier* m, Segment* s, float dt) const {
        return core != nullptr ? core(m, s, dt, &g_soa) : plugin(m, s, dt);
    }
};

// Runs 10 ms and checks every transported ion; returns the change of the
// moved ion's extracellular concentration.
double run_conserved(const Channel& fn, const ChannelCase& c, float dt) {
    Rig r = make_rig(c);
    Segment& s = r.seg;
    double total0[kTransported];
    for (int ion = 0; ion < kTransported; ion++) total0[ion] = ion_total(s, ion);
    const double moved_in0 = s.intra_ions[c.moved];
    const double moved_out0 = s.extra_ions[c.moved];

    const int steps = static_cast<int>(std::lround(10.0f / dt));
    for (int i = 0; i < steps; ++i) {
        const double I = fn(&r.mod, &s, dt);
        REQUIRE(std::isfinite(I));
    }

    INFO(c.name << ", dt = " << dt << " ms: " << kIonName[c.moved] << "_i "
         << moved_in0 << " -> " << s.intra_ions[c.moved] << ", "
         << kIonName[c.moved] << "_o " << moved_out0 << " -> " << s.extra_ions[c.moved]);
    // The channel must actually carry the ion, well above the tolerance.
    REQUIRE((std::fabs(s.intra_ions[c.moved] - moved_in0) > 1e-5 * total0[c.moved]));
    for (int ion = 0; ion < kTransported; ion++) {
        const double total1 = ion_total(s, ion);
        INFO(kIonName[ion] << " total " << total0[ion] << " -> " << total1);
        REQUIRE((std::fabs(total1 - total0[ion]) <= 1e-6 * total0[ion]));
    }
    return s.extra_ions[c.moved] - moved_out0;
}

void require_channel_conserves(const Channel& fn, const ChannelCase& c) {
    REQUIRE((fn.core != nullptr || fn.plugin != nullptr));
    const double d_fine = run_conserved(fn, c, 0.025f);
    const double d_coarse = run_conserved(fn, c, 0.1f);
    INFO(c.name << ": extracellular " << kIonName[c.moved] << " change " << d_fine
         << " (dt 0.025) vs " << d_coarse << " (dt 0.1)");
    REQUIRE((std::fabs(d_coarse - d_fine) <= 0.05 * std::fabs(d_fine)));
}

const ChannelCase kChannelCases[] = {
    // name                 core                 plugin                    type                       V_m      agonist           Ca_i   moved
    {"AMPA (GHK Na/K)",     ampa_current,        "mod_08_ampa.so",         MOD_NT_RECEPTOR_AMPA,      -60.0f,  NT_GLUTAMATE,     1e-4f, ION_NA},
    {"nAChR a4b2 (GHK Ca)", nicotinic_current,   "mod_13_nicotinic.so",    MOD_NT_RECEPTOR_NICOTINIC, -60.0f,  NT_ACETYLCHOLINE, 1e-4f, ION_CA},
    {"GABA-A (GHK Cl-)",    gabaa_current,       "mod_11_gabaa.so",        MOD_NT_RECEPTOR_GABAA,     -30.0f,  NT_GABA,          1e-4f, ION_CL},
    {"Glycine (GHK Cl-)",   glycine_current,     "mod_12_glycine.so",      MOD_NT_RECEPTOR_GLYCINE,   -30.0f,  NT_GLYCINE,       1e-4f, ION_CL},
    {"GABA-B (Gi/o GIRK)",  gabab_current,       "mod_17_gabab.so",        MOD_NT_RECEPTOR_GABAB,     -40.0f,  NT_GABA,          1e-4f, ION_K},
    {"TRPV1 (MOD 16)",      trpv1_current,       "mod_16_trpv1.so",        MOD_NT_RECEPTOR_TRPV1,     -60.0f,  NT_CAPSAICIN,     1e-4f, ION_CA},
    {"Cav3.3",              cav33_current,       "mod_191_cav33.so",       MOD_CAV33,                 -40.0f,  -1,               1e-4f, ION_CA},
    {"Cav3.1",              cav31_current,       "mod_200_cav31.so",       MOD_CAV31,                 -40.0f,  -1,               1e-4f, ION_CA},
    {"Cav3.2",              cav32_current,       "mod_201_cav32.so",       MOD_CAV32,                 -40.0f,  -1,               1e-4f, ION_CA},
    {"SK (KCa2)",           sk_channel_current,  "mod_103_sk_channel.so",  MOD_SK_CHANNEL,            -40.0f,  -1,               1e-2f, ION_K},
    {"BK (KCa1.1)",         bk_channel_current,  "mod_104_bk_channel.so",  MOD_BK_CHANNEL,             20.0f,  -1,               1e-2f, ION_K},
    {"Kir2.x",              kir_channel_current, "mod_106_kir_channel.so", MOD_KIR_CHANNEL,          -100.0f,  -1,               1e-4f, ION_K},
};

}  // namespace

TEST_CASE("Core channels conserve every ion across the membrane", "[ion-conservation][channels][core]") {
    for (const ChannelCase& c : kChannelCases) {
        DYNAMIC_SECTION("core " << c.name) {
            Channel fn;
            fn.core = c.core;
            require_channel_conserves(fn, c);
        }
    }
}

TEST_CASE("Builtin plugins conserve every ion across the membrane", "[ion-conservation][channels][plugin]") {
    for (const ChannelCase& c : kChannelCases) {
        DYNAMIC_SECTION("plugin " << c.so_name << " (" << c.name << ")") {
            Channel fn;
            fn.plugin = load_plugin(c.so_name, c.type);
            require_channel_conserves(fn, c);
        }
    }
}
