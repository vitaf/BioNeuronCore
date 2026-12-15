// test_cdi_zero_init.cpp - regression test for zero-initialized inactivation
// gates in Cav1.2 L-type (84) and NMDA CDI (9).
//
// Modifier structs are zero-initialized, but ca_l_type_current() stores the
// availability gates h_VDI (state[1]) and h_CDI (state[5]) and
// nmda_cdi_coagonist() stores h_CDI (state[2]) with 1 = not inactivated. A
// fresh modifier therefore started fully inactivated: L-type open
// probability ~1e-7 after the first step, and NMDA silenced for ~9 s
// (tau_recovery = 9000 ms). A one-time init flag (state[6]) now maps a zero
// gate to 1 on the first tick. Explicitly set gates are left untouched.
//
// Modifiers and NT concentrations live in the SoA storage (BION v16): each
// check starts from a fresh storage (nt_registry_init() + soa_storage_sync()),
// every segment gets its own mod_offset/nt_offset slot, and core functions are
// called with the host context &g_soa.
//
// Assertions use CHECK((expr)) so that Catch2's expression decomposition does
// not form a chained comparison; values are reported via CAPTURE.

#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>

#include <cmath>
#include <cstring>

#include "kernel_dispatch.h"
#include "modifier_helpers.h"
#include "modifier_interface.h"
#include "nt_registry.h"
#include "plugin_manager.h"
#include "types.h"

namespace {

// Either a core function (called with the host SoA context) or a plugin.
struct Channel {
    ModifierFuncCtx core = nullptr;
    ModifierFunc plugin = nullptr;
};

double call_channel(const Channel& fn, Modifier* m, Segment* s, float dt) {
    return fn.core != nullptr ? fn.core(m, s, dt, &g_soa) : fn.plugin(m, s, dt);
}

// Fresh SoA storage (zeroed modifiers and NT); call once per check.
void reset_soa_storage() {
    nt_registry_init();
    soa_storage_sync();
}

// Segments of one check use distinct slots of the SoA storage.
Segment make_segment(uint8_t type, float V, uint32_t slot) {
    Segment s;
    std::memset(&s, 0, sizeof(s));
    s.mod_offset = slot * MAX_MODIFIERS_PER_SEGMENT;
    s.nt_offset = slot * 2U * static_cast<uint32_t>(g_nt_count);  // intra_nt + neurotransmitter
    s.V_m = V;
    s.radius = 5.0f;
    s.length = 10.0f;
    s.segment_type = 1;
    s.ATP_level = 1.0f;
    s.intra_ions[ION_NA] = 15.0f;
    s.extra_ions[ION_NA] = 140.0f;
    s.intra_ions[ION_K] = 140.0f;
    s.extra_ions[ION_K] = 4.0f;
    s.intra_ions[ION_CA] = 0.0001f;  // 0.1 uM
    s.extra_ions[ION_CA] = 2.0f;
    s.intra_ions[ION_CL] = 5.0f;
    s.extra_ions[ION_CL] = 130.0f;
    s.extra_ions[ION_MG] = 1.0f;
    seg_neuro_nt(&s, NT_GLUTAMATE) = 1.0f;
    seg_modifier(&s, 0).type = type;
    seg_modifier(&s, 0).density = 1.0;
    s.modifier_count = 1;
    return s;
}

Channel load_plugin(const char* path, uint8_t type) {
    plugin_manager_init();
    const int loaded = plugin_load(path);
    CAPTURE(path, loaded);
    REQUIRE((loaded > 0));
    ModifierFunc fn = modifier_current_table[type];
    REQUIRE((fn != nullptr));
    return Channel{nullptr, fn};
}

// ---- Cav1.2 L-type (84): h_VDI = state[1], h_CDI = state[5] ----

void check_ca_l_type(const Channel& fn) {
    reset_soa_storage();
    const float dt = 0.1f;
    const float V = 0.0f;  // m_inf(0 mV) ~ 0.83: channel conducts once m rises

    Segment fresh = make_segment(MOD_CA_L_TYPE, V, 0);
    Segment ctrl = make_segment(MOD_CA_L_TYPE, V, 1);
    seg_modifier(&ctrl, 0).state[1] = 1.0;  // explicitly initialized h_VDI
    seg_modifier(&ctrl, 0).state[5] = 1.0;  // explicitly initialized h_CDI

    const double I_fresh = call_channel(fn, &seg_modifier(&fresh, 0), &fresh, dt);
    const double I_ctrl = call_channel(fn, &seg_modifier(&ctrl, 0), &ctrl, dt);
    const double h_vdi = seg_modifier(&fresh, 0).state[1];
    const double h_cdi = seg_modifier(&fresh, 0).state[5];
    CAPTURE(I_fresh, I_ctrl, h_vdi, h_cdi);

    // Tick 1: zero-init behaves exactly like an explicit h = 1 start.
    CHECK((h_cdi > 0.9));
    CHECK((h_vdi > 0.9));
    CHECK((std::fabs(I_ctrl) > 0.0));
    CHECK((I_fresh == Approx(I_ctrl).epsilon(1e-9)));
    CHECK((seg_modifier(&fresh, 0).state[6] == 1.0));

    // After 20 ms both stay identical and the channel carries real current.
    double I_fresh_20 = 0.0;
    double I_ctrl_20 = 0.0;
    for (int i = 0; i < 200; i++) {
        I_fresh_20 = call_channel(fn, &seg_modifier(&fresh, 0), &fresh, dt);
        I_ctrl_20 = call_channel(fn, &seg_modifier(&ctrl, 0), &ctrl, dt);
    }
    CAPTURE(I_fresh_20, I_ctrl_20);
    CHECK((I_fresh_20 == Approx(I_ctrl_20).epsilon(1e-9)));
    CHECK((std::fabs(I_fresh_20) > 100.0 * std::fabs(I_fresh)));

    // Explicit post-init inactivation is honored (flag already set).
    seg_modifier(&fresh, 0).state[5] = 0.0;
    const double I_depleted = call_channel(fn, &seg_modifier(&fresh, 0), &fresh, dt);
    const double h_cdi_depleted = seg_modifier(&fresh, 0).state[5];
    CAPTURE(I_depleted, h_cdi_depleted);
    CHECK((h_cdi_depleted < 0.01));
    CHECK((std::fabs(I_depleted) < 0.01 * std::fabs(I_fresh_20)));

    // Edge: tiny and large dt keep the gates within [0, 1].
    for (const float edge_dt : {1e-4f, 50.0f}) {
        Segment e = make_segment(MOD_CA_L_TYPE, V, 2);
        call_channel(fn, &seg_modifier(&e, 0), &e, edge_dt);
        const double g1 = seg_modifier(&e, 0).state[1];
        const double g5 = seg_modifier(&e, 0).state[5];
        CAPTURE(edge_dt, g1, g5);
        CHECK((g1 > 0.0 && g1 <= 1.0));
        CHECK((g5 > 0.0 && g5 <= 1.0));
    }
}

// ---- NMDA (9): h_CDI = state[2] ----

void check_nmda(const Channel& fn) {
    reset_soa_storage();
    const float dt = 0.1f;
    const float V = -20.0f;  // partly relieved Mg2+ block

    Segment fresh = make_segment(MOD_NT_RECEPTOR_NMDA, V, 0);
    Segment ctrl = make_segment(MOD_NT_RECEPTOR_NMDA, V, 1);
    seg_modifier(&ctrl, 0).state[2] = 1.0;  // explicitly initialized h_CDI

    const double I_fresh = call_channel(fn, &seg_modifier(&fresh, 0), &fresh, dt);
    const double I_ctrl = call_channel(fn, &seg_modifier(&ctrl, 0), &ctrl, dt);
    const double h_cdi = seg_modifier(&fresh, 0).state[2];
    CAPTURE(I_fresh, I_ctrl, h_cdi);

    CHECK((h_cdi > 0.9));
    CHECK((std::fabs(I_ctrl) > 0.0));
    CHECK((I_fresh == Approx(I_ctrl).epsilon(1e-9)));
    CHECK((seg_modifier(&fresh, 0).state[6] == 1.0));

    // 50 ms later the zero-initialized receptor still matches the control
    // (on origin/main it would still be recovering with tau = 9 s).
    double I_fresh_50 = 0.0;
    double I_ctrl_50 = 0.0;
    for (int i = 0; i < 500; i++) {
        I_fresh_50 = call_channel(fn, &seg_modifier(&fresh, 0), &fresh, dt);
        I_ctrl_50 = call_channel(fn, &seg_modifier(&ctrl, 0), &ctrl, dt);
    }
    CAPTURE(I_fresh_50, I_ctrl_50);
    CHECK((I_fresh_50 == Approx(I_ctrl_50).epsilon(1e-9)));

    // Explicit post-init inactivation is honored (flag already set).
    seg_modifier(&fresh, 0).state[2] = 0.0;
    const double I_depleted = call_channel(fn, &seg_modifier(&fresh, 0), &fresh, dt);
    const double h_cdi_depleted = seg_modifier(&fresh, 0).state[2];
    CAPTURE(I_depleted, h_cdi_depleted);
    CHECK((h_cdi_depleted < 0.01));
    CHECK((std::fabs(I_depleted) < 0.01 * std::fabs(I_fresh_50)));

    // Edge: tiny and large dt keep the gate within [0, 1].
    for (const float edge_dt : {1e-4f, 50.0f}) {
        Segment e = make_segment(MOD_NT_RECEPTOR_NMDA, V, 2);
        call_channel(fn, &seg_modifier(&e, 0), &e, edge_dt);
        const double g2 = seg_modifier(&e, 0).state[2];
        CAPTURE(edge_dt, g2);
        CHECK((g2 > 0.0 && g2 <= 1.0));
    }
}

}  // namespace

TEST_CASE("Ca_L_type: zero-initialized h_VDI/h_CDI start available (core)", "[cdi][zero_init]") {
    check_ca_l_type(Channel{ca_l_type_current, nullptr});
}

TEST_CASE("Ca_L_type: zero-initialized h_VDI/h_CDI start available (mod_84)", "[cdi][zero_init][plugin]") {
    check_ca_l_type(load_plugin("plugins/builtin/mod_84_ca_l_type.so", MOD_CA_L_TYPE));
}

TEST_CASE("NMDA: zero-initialized CDI gate starts available (core)", "[cdi][zero_init]") {
    check_nmda(Channel{nmda_current, nullptr});
}

TEST_CASE("NMDA: zero-initialized CDI gate starts available (mod_09)", "[cdi][zero_init][plugin]") {
    check_nmda(load_plugin("plugins/builtin/mod_09_nmda.so", MOD_NT_RECEPTOR_NMDA));
}
