// test_nmda_mg_ion_flux.cpp - regression test for Mg2+ block accounting in the
// NMDA ion fluxes.
//
// All NMDA implementations called ionotropic_ghk_current() with an unblocked
// mod_scale, so intra_ions[] (Na+, K+, Ca2+) received the full unblocked GHK
// flux even at -70 mV; only the returned electrical current was multiplied by
// the Mg2+ block afterwards. The block (and CDI/D1 scaling) is now passed as
// mod_scale, so the ion bookkeeping matches the current.
//
// Checked: nmda_current (9), nmda2b_current, nb_nmda_moradi_full_current (63),
// nb_nmda_destexhe_current (72), nb_msn_nmdar_current (75) and the builtin
// plugins mod_09, mod_63, mod_72 and mod_75 (loaded from their .so files).
// At V = -70 mV, [Mg2+]o = 1.0 mM must suppress the Ca2+ influx by ~94.6 %
// relative to [Mg2+]o = 0.01 mM (the lowest value that is not replaced by the
// 1 mM fallback), and the returned current must see the same block exactly
// once (a block applied twice would give a ratio of ~0.003).
//
// Assertions use CHECK((expr)) so that Catch2's expression decomposition does
// not form a chained comparison; values are reported via CAPTURE.

#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>

#include <cmath>
#include <cstring>

#include "modifier_helpers.h"
#include "modifier_interface.h"
#include "nt_registry.h"
#include "plugin_manager.h"
#include "types.h"
#include "units.h"

extern double nmda_current(Modifier* m, Segment* s, float dt, const SoAStorage* st);
extern double nmda2b_current(Modifier* m, Segment* s, float dt, const SoAStorage* st);
extern double nb_nmda_moradi_full_current(Modifier* m, Segment* s, float dt, const SoAStorage* st);
extern double nb_nmda_destexhe_current(Modifier* m, Segment* s, float dt, const SoAStorage* st);
extern double nb_msn_nmdar_current(Modifier* m, Segment* s, float dt, const SoAStorage* st);

namespace {

const float kV = -70.0f;
const float kDt = 0.1f;

using CoreFn = double (*)(Modifier*, Segment*, float, const SoAStorage*);

template <CoreFn Fn>
double core_wrapper(Modifier* m, Segment* s, float dt) {
    return Fn(m, s, dt, &g_soa);
}

Segment make_segment(uint8_t type, float mg_o) {
    nt_registry_init();
    Segment s;
    std::memset(&s, 0, sizeof(s));
    s.V_m = kV;
    s.radius = 5.0f;
    s.length = 10.0f;
    s.segment_type = 1;
    s.ATP_level = 1.0f;
    s.intra_ions[ION_NA] = 15.0f;
    s.extra_ions[ION_NA] = 140.0f;
    s.intra_ions[ION_K] = 140.0f;
    s.extra_ions[ION_K] = 4.0f;
    s.intra_ions[ION_CA] = 0.0001f;
    s.extra_ions[ION_CA] = 2.0f;
    s.intra_ions[ION_CL] = 5.0f;
    s.extra_ions[ION_CL] = 130.0f;
    s.extra_ions[ION_MG] = mg_o;
    s.nt_offset = 0;
    s.mod_offset = 0;
    seg_neuro_nt(&s, NT_GLUTAMATE) = 10.0f;
    seg_modifier(&s, 0).type = type;
    seg_modifier(&s, 0).density = 10.0;
    // CDI gate explicitly available (types 9 / 2B), independent of its
    // zero-initialization handling.
    seg_modifier(&s, 0).state[2] = 1.0;
    s.modifier_count = 1;
    return s;
}

double mg_block(float mg_o) {
    return 1.0 / (1.0 + (mg_o / NMDA_MG_K0_MM) * std::exp(-NMDA_MG_COEF_PER_MV * kV));
}

struct TickResult {
    double d_ca;
    double d_na;
    double current;
};

TickResult one_tick(ModifierFunc fn, uint8_t type, float mg_o) {
    Segment s = make_segment(type, mg_o);
    const double ca0 = s.intra_ions[ION_CA];
    const double na0 = s.intra_ions[ION_NA];
    const double I = fn(&seg_modifier(&s, 0), &s, kDt);
    return {s.intra_ions[ION_CA] - ca0, s.intra_ions[ION_NA] - na0, I};
}

void check_mg_accounting(ModifierFunc fn, uint8_t type) {
    const TickResult blocked = one_tick(fn, type, 1.0f);
    const TickResult open = one_tick(fn, type, 0.01f);
    const double expected = mg_block(1.0f) / mg_block(0.01f);  // ~0.054
    const double ca_ratio = blocked.d_ca / open.d_ca;
    const double na_ratio = blocked.d_na / open.d_na;
    const double i_ratio = blocked.current / open.current;
    CAPTURE(blocked.d_ca, open.d_ca, ca_ratio, na_ratio, i_ratio, expected);

    // Inward Ca2+/Na+ flux at -70 mV.
    CHECK((open.d_ca > 0.0));
    CHECK((open.d_na > 0.0));
    CHECK((blocked.d_ca > 0.0));

    // > 90 % suppression of the Ca2+ influx by 1 mM Mg2+ (theory: 94.6 %).
    CHECK((ca_ratio < 0.1));
    CHECK((ca_ratio == Approx(expected).epsilon(0.01)));
    CHECK((na_ratio == Approx(expected).epsilon(0.01)));

    // Ion bookkeeping and the returned current see the same block.
    CHECK((i_ratio == Approx(expected).epsilon(0.01)));

    // Edge: [Mg2+]o = 0 falls back to 1 mM.
    const TickResult fallback = one_tick(fn, type, 0.0f);
    CAPTURE(fallback.d_ca);
    CHECK((fallback.d_ca == Approx(blocked.d_ca).epsilon(1e-6)));
}

// Loads one builtin plugin .so and returns the function it registered. The
// plugin manager is reset once per process; the four NMDA plugins register
// different type ids, so they can coexist in modifier_current_table.
ModifierFunc load_plugin(const char* path, uint8_t type) {
    static bool initialized = false;
    if (!initialized) {
        plugin_manager_init();
        initialized = true;
    }
    if (modifier_current_table[type] == nullptr) {
        const int loaded = plugin_load(path);
        CAPTURE(path, loaded);
        REQUIRE((loaded > 0));
    }
    ModifierFunc fn = modifier_current_table[type];
    CAPTURE(path, static_cast<int>(type));
    REQUIRE((fn != nullptr));
    return fn;
}

}  // namespace

TEST_CASE("NMDA ion flux: Mg2+ block applied (nmda_current, 9)", "[nmda][mg]") {
    check_mg_accounting(core_wrapper<nmda_current>, MOD_NT_RECEPTOR_NMDA);
}

TEST_CASE("NMDA ion flux: Mg2+ block applied (nmda2b_current)", "[nmda][mg]") {
    check_mg_accounting(core_wrapper<nmda2b_current>, MOD_NT_RECEPTOR_NMDA_2B);
}

TEST_CASE("NMDA ion flux: Mg2+ block applied (NB_NMDA_Moradi_Full, 63)", "[nmda][mg]") {
    check_mg_accounting(core_wrapper<nb_nmda_moradi_full_current>, MOD_NB_NMDA_MORADI_FULL);
}

TEST_CASE("NMDA ion flux: Mg2+ block applied (NB_NMDA_Destexhe, 72)", "[nmda][mg]") {
    check_mg_accounting(core_wrapper<nb_nmda_destexhe_current>, MOD_NB_NMDA_DESTEXHE);
}

TEST_CASE("NMDA ion flux: Mg2+ block applied (NB_MsnNMDAR, 75)", "[nmda][mg]") {
    check_mg_accounting(core_wrapper<nb_msn_nmdar_current>, MOD_NB_MSN_NMDAR);
}

TEST_CASE("NMDA ion flux: Mg2+ block applied (mod_09 plugin)", "[nmda][mg][plugin]") {
    check_mg_accounting(load_plugin("plugins/builtin/mod_09_nmda.so", MOD_NT_RECEPTOR_NMDA),
                        MOD_NT_RECEPTOR_NMDA);
}

TEST_CASE("NMDA ion flux: Mg2+ block applied (mod_63 plugin)", "[nmda][mg][plugin]") {
    check_mg_accounting(load_plugin("plugins/builtin/mod_63_nb_nmda_moradi_full.so", MOD_NB_NMDA_MORADI_FULL),
                        MOD_NB_NMDA_MORADI_FULL);
}

TEST_CASE("NMDA ion flux: Mg2+ block applied (mod_72 plugin)", "[nmda][mg][plugin]") {
    check_mg_accounting(load_plugin("plugins/builtin/mod_72_nb_nmda_destexhe.so", MOD_NB_NMDA_DESTEXHE),
                        MOD_NB_NMDA_DESTEXHE);
}

TEST_CASE("NMDA ion flux: Mg2+ block applied (mod_75 plugin)", "[nmda][mg][plugin]") {
    check_mg_accounting(load_plugin("plugins/builtin/mod_75_nb_msn_nmdar.so", MOD_NB_MSN_NMDAR),
                        MOD_NB_MSN_NMDAR);
}
