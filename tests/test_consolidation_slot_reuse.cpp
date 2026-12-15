// test_consolidation_slot_reuse.cpp - regression test for synapse slot
// initialization in ConsolidationThread::applyPendingEvents
// (CONSOL_EVENT_NEW_SYNAPSE).
//
// A new synapse either reuses a deleted (tombstone, id == 0) slot or appends
// a slot beyond num_synapses. Even when microdomain/RRP/STP fields are reset
// individually, stale pre_autoreceptors, receptor gating states, extra
// post-receptors and release_amount survive unless the slot is zero-initialized
// before populating it (while preserving its SoA nt_offset).
//
// The event queue is private; the test reaches it through the standard
// explicit-instantiation access idiom instead of changing the production API.
//
// Assertions use CHECK((expr)) so that Catch2's expression decomposition does
// not form a chained comparison; values are reported via CAPTURE.

#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>

#include <atomic>
#include <cstdint>
#include <cstring>

#include "consolidation.h"
#include "modifier_helpers.h"
#include "nt_registry.h"
#include "types.h"

// ---- access to ConsolidationThread private members (test only) ----
namespace slot_reuse_access {

template <typename Tag, typename Tag::type Member>
struct PrivateAccess {
    friend typename Tag::type get_member(Tag) { return Member; }
};

struct EventsTag {
    using type = ConsolidationEvent (ConsolidationThread::*)[MAX_CONSOL_EVENTS];
    friend type get_member(EventsTag);
};
struct EventCountTag {
    using type = std::atomic<uint32_t> ConsolidationThread::*;
    friend type get_member(EventCountTag);
};
struct NumSynapsesPtrTag {
    using type = uint32_t* ConsolidationThread::*;
    friend type get_member(NumSynapsesPtrTag);
};

template struct PrivateAccess<EventsTag, &ConsolidationThread::pending_events_>;
template struct PrivateAccess<EventCountTag, &ConsolidationThread::event_count_>;
template struct PrivateAccess<NumSynapsesPtrTag, &ConsolidationThread::num_synapses_ptr_>;

}  // namespace slot_reuse_access

namespace {

using slot_reuse_access::EventCountTag;
using slot_reuse_access::EventsTag;
using slot_reuse_access::NumSynapsesPtrTag;

void push_event(ConsolidationThread* ct, const ConsolidationEvent& evt) {
    std::atomic<uint32_t>& count = ct->*get_member(EventCountTag{});
    const uint32_t idx = count.load();
    (ct->*get_member(EventsTag{}))[idx] = evt;
    count.store(idx + 1);
}

ConsolidationEvent make_event(uint8_t type, uint32_t pre, uint32_t post) {
    ConsolidationEvent e;
    std::memset(&e, 0, sizeof(e));
    e.event_type = type;
    e.segment_a = pre;
    e.segment_b = post;
    e.param1 = 0.1f;  // weight (silent NMDA-only sets weight = 0)
    e.param2 = 0.2f;  // post_area
    e.param3 = 0.3f;  // pre_area
    return e;
}

// Fills a synapse with non-zero "previous occupant" state and binds a distinct
// SoA cleft NT offset so preservation of nt_offset is also checked.
void make_stale(Synapse* s, uint32_t nt_offset) {
    std::memset(s, 0, sizeof(*s));
    s->pre_segment = 0;
    s->post_segment = 1;
    s->type = SYNAPSE_TYPE_CHEMICAL;
    s->weight = 2.5f;
    s->delay = 3.0f;
    s->pre_autoreceptor_count = 2;
    s->pre_autoreceptors[0].type = MOD_NT_RECEPTOR_GABAB;
    s->pre_autoreceptors[0].density = 0.5;
    s->pre_autoreceptors[0].state[0] = 0.7;
    s->post_receptor_count = 3;
    for (int r = 0; r < 3; r++) {
        s->post_receptors[r].type = MOD_NT_RECEPTOR_AMPA;
        s->post_receptors[r].density = 0.9;
        s->post_receptors[r].state[0] = 0.8;
        s->post_receptors[r].state[2] = 0.4;
    }
    s->release_amount = 0.6f;
    s->nt_offset = nt_offset;
    for (int n = 0; n < g_nt_count; n++) g_nt_storage[nt_offset + n] = 0.5f;
    s->facilitation = 0.7f;
    s->depression = 0.3f;
    s->refractory = 5;
    s->RRP = 4.0f;
    s->RRP_max = 9.0f;
    s->RRP_recovery = 0.05f;
    s->bouton_Ca = 0.004f;
    s->spine_Ca = 0.003f;
    s->spine_camkii = 0.8f;
    s->spine_calcineurin = 0.6f;
}

void check_fresh_synapse(const Synapse& s, uint32_t pre, uint32_t post, uint32_t expected_nt_offset) {
    CAPTURE(s.spine_Ca, s.bouton_Ca, s.spine_camkii, s.spine_calcineurin,
            s.facilitation, s.depression, s.RRP, s.RRP_max, s.RRP_recovery,
            s.release_amount, s.nt_offset, static_cast<int>(s.refractory),
            static_cast<int>(s.pre_autoreceptor_count));
    // Populated by the event (silent NMDA-only nascent synapse).
    CHECK((s.id != 0));
    CHECK((s.pre_segment == pre));
    CHECK((s.post_segment == post));
    CHECK((s.type == SYNAPSE_TYPE_CHEMICAL));
    CHECK((s.weight == 0.0f));
    CHECK((s.post_area == 0.2f));
    CHECK((s.pre_area == 0.3f));
    CHECK((s.post_receptor_count == 1));
    CHECK((s.post_receptors[0].type == MOD_NT_RECEPTOR_NMDA));
    CHECK((s.post_receptors[0].density == 1.0));
    CHECK((s.RRP_max == 10.0f));
    CHECK((s.RRP_recovery == 0.02f));
    // SoA cleft NT offset must be preserved across memset.
    CHECK((s.nt_offset == expected_nt_offset));

    // Stale state from the previous occupant must be gone.
    CHECK((s.spine_Ca == 0.0f));
    CHECK((s.bouton_Ca == 0.0f));
    CHECK((s.spine_camkii == 0.0f));
    CHECK((s.spine_calcineurin == 0.0f));
    CHECK((s.facilitation == 0.0f));
    CHECK((s.depression == 0.0f));
    CHECK((s.RRP == 0.0f));
    CHECK((s.release_amount == 0.0f));
    CHECK((s.refractory == 0));
    CHECK((s.pre_autoreceptor_count == 0));
    CHECK((s.pre_autoreceptors[0].type == 0));
    CHECK((s.pre_autoreceptors[0].density == 0.0));
    CHECK((s.pre_autoreceptors[0].state[0] == 0.0));
    for (int n = 0; n < g_nt_count; n++) {
        CAPTURE(n);
        CHECK((g_nt_storage[s.nt_offset + n] == 0.0f));
    }
    for (int k = 0; k < MAX_STATE_VARS; k++) {
        CAPTURE(k);
        CHECK((s.post_receptors[0].state[k] == 0.0));
    }
    CHECK((s.post_receptors[1].type == 0));
    CHECK((s.post_receptors[1].density == 0.0));
    CHECK((s.post_receptors[1].state[0] == 0.0));
}

}  // namespace

TEST_CASE("NEW_SYNAPSE reusing a tombstone slot starts from a clean state", "[consolidation][tombstone]") {
    nt_registry_init();
    const uint32_t stride = static_cast<uint32_t>(g_nt_count);
    Synapse syn[4];
    // Use non-zero nt_offsets so a lost nt_offset (zeroed to 0) is caught.
    make_stale(&syn[0], 1 * stride);
    syn[0].id = 7;
    make_stale(&syn[1], 2 * stride);
    syn[1].id = 8;
    syn[1].pre_segment = 3;
    std::memset(&syn[2], 0, sizeof(syn[2]));
    std::memset(&syn[3], 0, sizeof(syn[3]));
    uint32_t num_segments = 0;
    uint32_t num_connections = 0;
    uint32_t num_synapses = 2;

    ConsolidationThread ct;
    ct.*get_member(NumSynapsesPtrTag{}) = &num_synapses;

    // Delete synapse 0 -> tombstone with stale fields, then sprout into it.
    push_event(&ct, make_event(CONSOL_EVENT_DELETE_SYNAPSE, 0, 1));
    push_event(&ct, make_event(CONSOL_EVENT_NEW_SYNAPSE, 2, 1));
    const uint32_t applied = ct.applyPendingEvents(
        nullptr, &num_segments, 0, nullptr, &num_connections, 0, syn, &num_synapses, 4);
    CAPTURE(applied, num_synapses);
    CHECK((applied == 2));
    CHECK((num_synapses == 2));  // slot reused, not appended

    check_fresh_synapse(syn[0], 2, 1, 1 * stride);
    // The untouched neighbour keeps its state and cleft NT.
    CHECK((syn[1].id == 8));
    CHECK((syn[1].spine_Ca == 0.003f));
    CHECK((g_nt_storage[syn[1].nt_offset] == 0.5f));
}

TEST_CASE("NEW_SYNAPSE appended beyond num_synapses starts from a clean state", "[consolidation][tombstone]") {
    nt_registry_init();
    const uint32_t stride = static_cast<uint32_t>(g_nt_count);
    Synapse syn[4];
    make_stale(&syn[0], 1 * stride);
    syn[0].id = 7;
    make_stale(&syn[1], 2 * stride);
    syn[1].id = 8;
    // Slot 2 holds leftovers from an earlier, larger synapse array.
    make_stale(&syn[2], 3 * stride);
    syn[2].id = 9;
    std::memset(&syn[3], 0, sizeof(syn[3]));
    uint32_t num_segments = 0;
    uint32_t num_connections = 0;
    uint32_t num_synapses = 2;

    ConsolidationThread ct;
    ct.*get_member(NumSynapsesPtrTag{}) = &num_synapses;

    push_event(&ct, make_event(CONSOL_EVENT_NEW_SYNAPSE, 4, 1));
    const uint32_t applied = ct.applyPendingEvents(
        nullptr, &num_segments, 0, nullptr, &num_connections, 0, syn, &num_synapses, 4);
    CAPTURE(applied, num_synapses);
    CHECK((applied == 1));
    CHECK((num_synapses == 3));

    check_fresh_synapse(syn[2], 4, 1, 3 * stride);
}
