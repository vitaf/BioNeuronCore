// test_kv7_pip2_init.cpp - regression test for Kv7 (KCNQ2/3) M-current (112)
// PIP2 initialization.
//
// state[6] is the PIP2 factor (0 = depleted -> channel closed). A freshly
// zero-initialized Modifier read it as 0, so the M-current was permanently
// disabled. A one-time init flag in state[3] (documented g_max slot, never
// read) now maps an unset PIP2 to 1.0 on the first tick, while an explicit
// state[6] = 0 written after initialization still closes the channel.
//
// Modifiers live in the SoA storage (BION v16): each check starts from a
// fresh storage (nt_registry_init() + soa_storage_sync()), every segment gets
// its own mod_offset/nt_offset slot, and the core function is called with the
// host context &g_soa.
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
Segment make_segment(float V, uint32_t slot) {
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
    s.intra_ions[ION_CA] = 0.0001f;
    s.extra_ions[ION_CA] = 2.0f;
    seg_modifier(&s, 0).type = MOD_KV7_MCURRENT;
    seg_modifier(&s, 0).density = 1.0;
    s.modifier_count = 1;
    return s;
}

Channel load_plugin() {
    plugin_manager_init();
    const char* path = "plugins/builtin/mod_112_kv7_mcurrent.so";
    const int loaded = plugin_load(path);
    CAPTURE(path, loaded);
    REQUIRE((loaded > 0));
    ModifierFunc fn = modifier_current_table[MOD_KV7_MCURRENT];
    REQUIRE((fn != nullptr));
    return Channel{nullptr, fn};
}

void check_kv7(const Channel& fn) {
    reset_soa_storage();
    const float dt = 0.1f;
    const float V = -30.0f;  // above V_half (-38 mV): M-current is outward

    // (1) Zero-initialized modifier conducts on tick 1, exactly like an
    //     explicitly initialized PIP2 = 1 control.
    Segment fresh = make_segment(V, 0);
    Segment ctrl = make_segment(V, 1);
    seg_modifier(&ctrl, 0).state[6] = 1.0;

    const double I_fresh = call_channel(fn, &seg_modifier(&fresh, 0), &fresh, dt);
    const double I_ctrl = call_channel(fn, &seg_modifier(&ctrl, 0), &ctrl, dt);
    const double pip2 = seg_modifier(&fresh, 0).state[6];
    CAPTURE(I_fresh, I_ctrl, pip2);
    CHECK((I_fresh != 0.0));
    CHECK((I_fresh < 0.0));  // K+ efflux = hyperpolarizing (negative return)
    CHECK((I_fresh == Approx(I_ctrl).epsilon(1e-9)));
    CHECK((pip2 == 1.0));
    CHECK((seg_modifier(&fresh, 0).state[3] == 1.0));  // init flag set
    CHECK((seg_modifier(&fresh, 0).state[7] == 0.0));  // effective_area_mod untouched

    double I_on = 0.0;
    for (int i = 0; i < 2000; i++) I_on = call_channel(fn, &seg_modifier(&fresh, 0), &fresh, dt);
    CAPTURE(I_on);
    CHECK((I_on < 0.0));

    // (2) Explicit post-init PIP2 depletion closes the channel cleanly and
    //     stays closed (the init flag does not re-arm).
    seg_modifier(&fresh, 0).state[6] = 0.0;
    for (int i = 0; i < 100; i++) {
        const double I_closed = call_channel(fn, &seg_modifier(&fresh, 0), &fresh, dt);
        if (I_closed != 0.0) {
            CAPTURE(i, I_closed);
            FAIL("PIP2-depleted Kv7 conducted");
        }
    }
    CHECK((seg_modifier(&fresh, 0).state[6] == 0.0));

    // (3) Restoring PIP2 re-opens it.
    seg_modifier(&fresh, 0).state[6] = 1.0;
    const double I_restored = call_channel(fn, &seg_modifier(&fresh, 0), &fresh, dt);
    CAPTURE(I_restored);
    CHECK((I_restored < 0.0));

    // (4) A partial PIP2 level set before the first tick is preserved.
    Segment partial = make_segment(V, 2);
    seg_modifier(&partial, 0).state[6] = 0.5;
    const double I_half = call_channel(fn, &seg_modifier(&partial, 0), &partial, dt);
    CAPTURE(I_half);
    CHECK((seg_modifier(&partial, 0).state[6] == 0.5));
    CHECK((I_half == Approx(0.5 * I_ctrl).epsilon(1e-6)));

    // (5) Edge dt: tiny and large steps stay finite.
    for (const float edge_dt : {1e-4f, 50.0f}) {
        Segment e = make_segment(V, 3);
        const double I_edge = call_channel(fn, &seg_modifier(&e, 0), &e, edge_dt);
        CAPTURE(edge_dt, I_edge);
        CHECK((std::isfinite(I_edge) && I_edge < 0.0));
    }
}

}  // namespace

TEST_CASE("Kv7: zero-init PIP2 conducts, post-init depletion closes (core)", "[kv7][zero_init]") {
    check_kv7(Channel{kv7_mcurrent_current, nullptr});
}

TEST_CASE("Kv7: zero-init PIP2 conducts, post-init depletion closes (mod_112)", "[kv7][zero_init][plugin]") {
    check_kv7(load_plugin());
}
