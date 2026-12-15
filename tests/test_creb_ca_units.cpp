// test_creb_ca_units.cpp - regression test for NB_CREB_Transcription (79)
// Ca2+ units.
//
// Segment::intra_ions[ION_CA] is stored in mM (resting ~1e-4 mM), while the
// CaMK half-activation constant (default 0.5, state[3] override) is in uM.
// Comparing the two directly made CaMK ~4e-6 at 1 uM Ca2+, so pCREB could
// never be phosphorylated. Both the core fallback and the builtin plugin
// (mod_79) are checked.

#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>

#include <cmath>
#include <cstring>

#include "modifier_interface.h"
#include "nt_registry.h"
#include "plugin_manager.h"
#include "types.h"

extern double nb_creb_transcription_current(Modifier* m, Segment* s, float dt, const SoAStorage* st);

namespace {

const char* const kPluginPath = "plugins/builtin/mod_79_nb_creb_transcription.so";

// pCREB rate constant: dpCREB/dt = CaMK * (1 - pCREB) / 5000 - 1e-4 * pCREB.
const double kTauPCREB = 5000.0;

double core_creb_wrapper(Modifier* m, Segment* s, float dt) {
    return nb_creb_transcription_current(m, s, dt, &g_soa);
}

Segment make_segment(float ca_i_mM) {
    nt_registry_init();
    Segment s;
    std::memset(&s, 0, sizeof(s));
    s.V_m = -65.0f;
    s.radius = 10.0f;
    s.length = 20.0f;
    s.segment_type = 1;
    s.intra_ions[ION_CA] = ca_i_mM;
    s.extra_ions[ION_CA] = 2.0f;
    s.mod_offset = 0;
    seg_modifier(&s, 0).type = MOD_NB_CREB_TRANSCRIPTION;
    seg_modifier(&s, 0).density = 1.0;
    s.modifier_count = 1;
    return s;
}

ModifierFunc load_plugin() {
    plugin_manager_init();
    const int loaded = plugin_load(kPluginPath);
    CAPTURE(kPluginPath, loaded);
    REQUIRE((loaded > 0));
    ModifierFunc fn = modifier_current_table[MOD_NB_CREB_TRANSCRIPTION];
    REQUIRE((fn != nullptr));
    return fn;
}

// Recover CaMK activation from one Euler step starting at pCREB = 0.
double camk_from_first_step(ModifierFunc fn, float ca_i_mM, double kd_override, float dt) {
    Segment s = make_segment(ca_i_mM);
    seg_modifier(&s, 0).state[3] = kd_override;
    fn(&seg_modifier(&s, 0), &s, dt);
    return seg_modifier(&s, 0).state[0] * kTauPCREB / dt;
}

double run_pcreb(ModifierFunc fn, float ca_i_mM, int steps, float dt) {
    Segment s = make_segment(ca_i_mM);
    for (int i = 0; i < steps; i++) fn(&seg_modifier(&s, 0), &s, dt);
    return seg_modifier(&s, 0).state[0];
}

void check_units(ModifierFunc fn) {
    // Assertions use CHECK((expr)) so that Catch2's expression decomposition
    // does not form a chained comparison; values are reported via CAPTURE.

    // [Ca2+]i = 0.001 mM = 1 uM, default Kd = 0.5 uM, Hill n = 2:
    // CaMK = 1 / (1 + 0.25) = 0.8.
    const double camk_1uM = camk_from_first_step(fn, 0.001f, 0.0, 1.0f);
    CAPTURE(camk_1uM);
    CHECK((camk_1uM == Approx(0.8).epsilon(1e-3)));

    // Explicit Kd override (state[3], uM): Kd = 1 uM -> CaMK = 0.5 at 1 uM.
    const double camk_kd1 = camk_from_first_step(fn, 0.001f, 1.0, 1.0f);
    CAPTURE(camk_kd1);
    CHECK((camk_kd1 == Approx(0.5).epsilon(1e-3)));

    // Resting Ca2+ (0.1 uM) stays well below half activation: 0.01 / 0.26.
    const double camk_rest = camk_from_first_step(fn, 0.0001f, 0.0, 1.0f);
    CAPTURE(camk_rest);
    CHECK((camk_rest == Approx(0.01 / 0.26).epsilon(1e-3)));

    // pCREB accumulates at 1 uM Ca2+ (10 s): steady state 0.8/(0.8+0.5) ~ 0.615.
    const double pcreb_1uM = run_pcreb(fn, 0.001f, 10000, 1.0f);
    CAPTURE(pcreb_1uM);
    CHECK((pcreb_1uM > 0.3));
    CHECK((pcreb_1uM <= 1.0));

    // Activation is graded: resting Ca2+ gives far less pCREB than 1 uM.
    const double pcreb_rest = run_pcreb(fn, 0.0001f, 10000, 1.0f);
    CAPTURE(pcreb_rest);
    CHECK((pcreb_rest < 0.25 * pcreb_1uM));

    // Edge inputs: zero Ca2+ never activates CREB.
    const double pcreb_zero = run_pcreb(fn, 0.0f, 1000, 1.0f);
    CAPTURE(pcreb_zero);
    CHECK((pcreb_zero == 0.0));

    // Step size: the first-step CaMK estimate does not depend on dt.
    const double camk_small_dt = camk_from_first_step(fn, 0.001f, 0.0, 0.025f);
    CAPTURE(camk_small_dt);
    CHECK((camk_small_dt == Approx(0.8).epsilon(1e-3)));

    // Large dt keeps all cascade states within [0, 1].
    Segment s = make_segment(0.001f);
    for (int i = 0; i < 100; i++) fn(&seg_modifier(&s, 0), &s, 1000.0f);
    for (int k = 0; k < 3; k++) {
        const double v = seg_modifier(&s, 0).state[k];
        CAPTURE(k, v);
        CHECK((v >= 0.0 && v <= 1.0));
    }
}

}  // namespace

TEST_CASE("NB_CREB: core fallback compares Ca2+ in uM", "[creb][units]") {
    check_units(core_creb_wrapper);
}

TEST_CASE("NB_CREB: mod_79 plugin compares Ca2+ in uM", "[creb][units][plugin]") {
    check_units(load_plugin());
}
