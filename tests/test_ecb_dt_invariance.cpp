// test_ecb_dt_invariance.cpp - regression test for step-size invariance of the
// retrograde eCB consumption in core_run_tick (simulation_host.cpp).
//
// The postsynaptic MOD_ECB_SYNTHESIS pool (state[0]) was multiplied by 0.9 on
// every tick, independent of dt: 4 x 0.025 ms consumed 34 % of the pool while
// 1 x 0.1 ms consumed 10 %. The decay is now exp(-dt / 0.95 ms), which keeps
// the 0.1 ms behaviour (exp(-0.1 / 0.95) = 0.900) and is dt-invariant.
//
// The MOD_ECB_SYNTHESIS modifier is given density 0, so its own synthesis /
// degradation kinetics (dt *= density) are inert and only the consumption in
// the synapse loop changes state[0].
//
// The session path (core_run_tick_ctx) is checked as well: the RRP protein
// mapping in the same synapse loop must read the session's consolidation
// state (ptrs->cons_started / ptrs->cons->getProteinLevel), not the globals.
//
// Assertions use CHECK((expr)) so that Catch2's expression decomposition does
// not form a chained comparison; values are reported via CAPTURE.

#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#include "consolidation.h"
#include "daemon_session.h"
#include "modifier_helpers.h"
#include "nt_registry.h"
#include "types.h"

extern "C" {
void core_run_tick(Segment* segments, uint32_t num_segments,
                   IntraConnection* connections, uint32_t num_connections,
                   Synapse* synapses, uint32_t num_synapses,
                   uint8_t mode, uint64_t* tick_count, float dt,
                   CurrentStimulus* stimuli, uint32_t* stimulus_count,
                   VoltageClamp* vclamps, uint32_t* vclamp_count,
                   RampStimulus* ramps, uint32_t* ramp_count,
                   IonInjection* ion_inj, uint32_t* ion_inj_count,
                   LigandInjection* lig_inj, uint32_t* lig_inj_count,
                   MechanoStimulus* mechano, uint32_t* mechano_count);
void core_run_tick_ctx(struct SessionContext* ctx,
                       Segment* segments, uint32_t* num_segments, uint32_t max_segments,
                       IntraConnection* connections, uint32_t* num_connections, uint32_t max_connections,
                       Synapse* synapses, uint32_t* num_synapses, uint32_t max_synapses,
                       uint8_t mode, uint64_t* tick_count, float dt,
                       CurrentStimulus* stimuli, uint32_t* stimulus_count,
                       VoltageClamp* vclamps, uint32_t* vclamp_count,
                       RampStimulus* ramps, uint32_t* ramp_count,
                       IonInjection* ion_inj, uint32_t* ion_inj_count,
                       LigandInjection* lig_inj, uint32_t* lig_inj_count);
}

// Access ConsolidationThread private nuclei_ / num_nuclei_ without spawning a thread.
namespace ecb_test_access {

template <typename Tag, typename Tag::type Member>
struct PrivateAccess {
    friend typename Tag::type get_member(Tag) { return Member; }
};

struct NucleiTag {
    using type = Nucleus* ConsolidationThread::*;
    friend type get_member(NucleiTag);
};
struct NumNucleiTag {
    using type = uint32_t ConsolidationThread::*;
    friend type get_member(NumNucleiTag);
};

template struct PrivateAccess<NucleiTag, &ConsolidationThread::nuclei_>;
template struct PrivateAccess<NumNucleiTag, &ConsolidationThread::num_nuclei_>;

}  // namespace ecb_test_access

namespace {

using ecb_test_access::NucleiTag;
using ecb_test_access::NumNucleiTag;

const double kTauMs = 0.95;  // ECB_CONSUME_TAU_MS (include/run_tick_common.h)

void init_segment(Segment* s, uint32_t id, uint32_t mod_offset, uint32_t nt_offset) {
    std::memset(s, 0, sizeof(*s));
    s->id = id;
    s->neuron_id = id;
    s->segment_type = 1;
    s->position.x = 100.0f * static_cast<float>(id);
    s->radius = 5.0f;
    s->length = 10.0f;
    s->V_m = -65.0f;
    s->ATP_level = 1.0f;
    s->intra_ions[ION_NA] = 15.0f;
    s->extra_ions[ION_NA] = 140.0f;
    s->intra_ions[ION_K] = 140.0f;
    s->extra_ions[ION_K] = 4.0f;
    s->intra_ions[ION_CA] = 0.0001f;
    s->extra_ions[ION_CA] = 2.0f;
    s->intra_ions[ION_CL] = 5.0f;
    s->extra_ions[ION_CL] = 130.0f;
    s->mod_offset = mod_offset;
    s->nt_offset = nt_offset;
}

struct Net {
    std::vector<Segment> segs;
    Synapse syn;
};

// pre (segment 0) -> post (segment 1) with a postsynaptic eCB pool of 1.0.
Net make_net() {
    nt_registry_init();
    const uint32_t nt_stride = static_cast<uint32_t>(g_nt_count);
    Net n;
    n.segs.resize(2);
    init_segment(&n.segs[0], 0, 0, 0);
    init_segment(&n.segs[1], 1, 4, 2 * nt_stride);
    seg_modifier(&n.segs[1], 0).type = MOD_ECB_SYNTHESIS;
    seg_modifier(&n.segs[1], 0).density = 0.0;  // synthesis/degradation inert
    seg_modifier(&n.segs[1], 0).state[0] = 1.0;
    n.segs[1].modifier_count = 1;

    std::memset(&n.syn, 0, sizeof(n.syn));
    n.syn.id = 1;
    n.syn.pre_segment = 0;
    n.syn.post_segment = 1;
    n.syn.type = SYNAPSE_TYPE_CHEMICAL;
    n.syn.weight = 0.5f;
    n.syn.release_probability = 0.5f;
    n.syn.tau_clearance = 100.0f;
    n.syn.nt_offset = 4 * nt_stride;
    return n;
}

// Runs `steps` ticks of size dt through core_run_tick (ctx == nullptr) or
// core_run_tick_ctx.
void run(Net* n, int steps, float dt, SessionContext* ctx) {
    uint64_t tick = 0;
    uint32_t num_segs = 2;
    uint32_t num_conns = 0;
    uint32_t num_syns = 1;
    uint32_t n0 = 0;
    uint32_t n1 = 0;
    uint32_t n2 = 0;
    uint32_t n3 = 0;
    uint32_t n4 = 0;
    for (int i = 0; i < steps; i++) {
        if (ctx) {
            core_run_tick_ctx(ctx, n->segs.data(), &num_segs, 2,
                              nullptr, &num_conns, 0,
                              &n->syn, &num_syns, 1,
                              0, &tick, dt,
                              nullptr, &n0, nullptr, &n1, nullptr, &n2,
                              nullptr, &n3, nullptr, &n4);
        } else {
            core_run_tick(n->segs.data(), 2, nullptr, 0, &n->syn, 1, 0, &tick, dt,
                          nullptr, &n0, nullptr, &n1, nullptr, &n2,
                          nullptr, &n3, nullptr, &n4, nullptr, nullptr);
        }
    }
}

// Remaining postsynaptic eCB pool after `steps` ticks of size dt.
double ecb_after(int steps, float dt, SessionContext* ctx = nullptr) {
    Net n = make_net();
    run(&n, steps, dt, ctx);
    return seg_modifier(&n.segs[1], 0).state[0];
}

// Session with consolidation started and one nucleus (neuron 0 = pre).
// Populate genes after make_net() because nt_registry_init() zeroes fallback buffers.
struct Session {
    std::unique_ptr<SessionContext> ctx = std::make_unique<SessionContext>();
    Nucleus nucleus;
    Session() {
        std::memset(&nucleus, 0, sizeof(nucleus));
        nucleus.neuron_id = 0;
        nucleus.gene_offset = 0;
        nucleus.gene_count = 2;
        ctx->consolidation_started = true;
        ctx->cons_nuclei = &nucleus;
        ctx->cons_num_nuclei = 1;
        ctx->consolidation_thread.*get_member(NucleiTag{}) = &nucleus;
        ctx->consolidation_thread.*get_member(NumNucleiTag{}) = 1;
    }
    void bind_genes() {
        nuc_gene(&nucleus, 0).id = GENE_UNC13A;
        nuc_gene(&nucleus, 0).protein = 0.5f;  // RRP_max = 10 + 0.5 * 40 = 30
        nuc_gene(&nucleus, 1).id = GENE_SYT1;
        nuc_gene(&nucleus, 1).protein = 0.5f;  // release_probability = 0.3 + 0.5 * 0.7 = 0.65
    }
};

}  // namespace

TEST_CASE("eCB consumption: 4 x 0.025 ms == 1 x 0.1 ms", "[ecb][dt_invariance]") {
    const double coarse = ecb_after(1, 0.1f);
    const double fine = ecb_after(4, 0.025f);
    CAPTURE(coarse, fine);
    CHECK((std::fabs(coarse - fine) <= 1e-5));
    CHECK((coarse == Approx(std::exp(-0.1 / kTauMs)).epsilon(1e-5)));
}

TEST_CASE("eCB consumption: legacy dt = 0.1 ms factor (~0.9) preserved", "[ecb][dt_invariance]") {
    const double one = ecb_after(1, 0.1f);
    CAPTURE(one);
    CHECK((std::fabs(one - 0.9) < 1e-3));
}

TEST_CASE("eCB consumption: invariance holds for small and large dt", "[ecb][dt_invariance]") {
    const double tiny_coarse = ecb_after(1, 0.001f);
    const double tiny_fine = ecb_after(10, 0.0001f);
    const double big_coarse = ecb_after(1, 1.0f);
    const double big_fine = ecb_after(10, 0.1f);
    CAPTURE(tiny_coarse, tiny_fine, big_coarse, big_fine);
    CHECK((std::fabs(tiny_coarse - tiny_fine) <= 1e-5));
    CHECK((std::fabs(big_coarse - big_fine) <= 1e-5));
    CHECK((big_coarse == Approx(std::exp(-1.0 / kTauMs)).epsilon(1e-5)));
}

TEST_CASE("eCB consumption: session path (core_run_tick_ctx) is dt-invariant", "[ecb][dt_invariance][ctx]") {
    Session coarse_session;
    Session fine_session;
    Net nc = make_net();
    coarse_session.bind_genes();
    run(&nc, 1, 0.1f, coarse_session.ctx.get());
    const double coarse = seg_modifier(&nc.segs[1], 0).state[0];

    Net nf = make_net();
    fine_session.bind_genes();
    run(&nf, 4, 0.025f, fine_session.ctx.get());
    const double fine = seg_modifier(&nf.segs[1], 0).state[0];

    CAPTURE(coarse, fine);
    CHECK((std::fabs(coarse - fine) <= 1e-5));
    CHECK((coarse == Approx(std::exp(-0.1 / kTauMs)).epsilon(1e-5)));
}

TEST_CASE("RRP protein mapping: session path reads ptrs->cons_started / ptrs->cons", "[ecb][ctx][consolidation]") {
    // Session consolidation running, Studio globals not started.
    Session session;
    Net with_ctx = make_net();
    session.bind_genes();
    run(&with_ctx, 1, 0.1f, session.ctx.get());
    CAPTURE(with_ctx.syn.RRP_max, with_ctx.syn.release_probability);
    CHECK((with_ctx.syn.RRP_max == Approx(30.0f)));
    CHECK((with_ctx.syn.release_probability == Approx(0.65f)));

    // Session consolidation stopped: no mapping.
    session.ctx->consolidation_started = false;
    Net stopped = make_net();
    session.bind_genes();
    run(&stopped, 1, 0.1f, session.ctx.get());
    CAPTURE(stopped.syn.RRP_max, stopped.syn.release_probability);
    CHECK((stopped.syn.RRP_max == 0.0f));
    CHECK((stopped.syn.release_probability == 0.5f));

    // Global (Studio) path, consolidation never started: no mapping.
    Net global = make_net();
    run(&global, 1, 0.1f, nullptr);
    CAPTURE(global.syn.RRP_max, global.syn.release_probability);
    CHECK((global.syn.RRP_max == 0.0f));
    CHECK((global.syn.release_probability == 0.5f));
}
