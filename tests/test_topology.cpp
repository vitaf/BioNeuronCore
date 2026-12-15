// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.
//
// Тесты топологии отростков: NEW_SEGMENT (вставка) + REMOVE_SEGMENT (элиминация).

#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>
#include "../include/consolidation.h"
#include "../include/types.h"

TEST_CASE("Topology: NEW_SEGMENT appends segment + connection", "[topology]") {
    ConsolidationThread ct;
    Segment segs[8] = {}; IntraConnection conns[8] = {}; Synapse syns[8] = {};
    uint32_t n_seg = 1, n_conn = 0, n_syn = 0;
    Neuron neurons[1] = {}; neurons[0].segment_start = 0; neurons[0].segment_count = 1;
    Nucleus nuclei[1] = {}; nuclei[0].enabled = 1;
    uint64_t tick = 0;
    segs[0].id = 100; segs[0].neuron_id = 0; segs[0].length = 10.0f; segs[0].radius = 1.0f; segs[0].V_m = -60.0f;
    ct.start(segs, &n_seg, 8, conns, &n_conn, 8, syns, &n_syn, 8, neurons, 1, nuclei, 1, &tick);

    ConsolidationEvent evt{};
    evt.event_type = CONSOL_EVENT_NEW_SEGMENT; evt.neuron_id = 0; evt.segment_a = 0; evt.param1 = 5.0f;
    REQUIRE(ct.enqueueEvent(evt));
    uint32_t applied = ct.applyPendingEvents(segs, &n_seg, 8, conns, &n_conn, 8, syns, &n_syn, 8);
    REQUIRE(applied == 1);
    REQUIRE(n_seg == 2);
    REQUIRE(n_conn == 1);
    REQUIRE(conns[0].segment_a == 0);
    REQUIRE(conns[0].segment_b == 1);
    REQUIRE(conns[0].is_intracellular == 1);
    REQUIRE(segs[1].id == 101);          // next_segment_id_ = 100+1
    REQUIRE(segs[1].neuron_id == 0);
    REQUIRE(segs[1].length == 5.0f);
    ct.stop();
}

TEST_CASE("Topology: NEW_SEGMENT наследует ионы от родителя", "[topology]") {
    ConsolidationThread ct;
    Segment segs[8] = {}; IntraConnection conns[8] = {}; Synapse syns[8] = {};
    uint32_t n_seg = 1, n_conn = 0, n_syn = 0;
    Neuron neurons[1] = {}; neurons[0].segment_start = 0; neurons[0].segment_count = 1;
    Nucleus nuclei[1] = {}; nuclei[0].enabled = 1;
    uint64_t tick = 0;
    segs[0].id = 100; segs[0].neuron_id = 0; segs[0].length = 10.0f; segs[0].radius = 1.0f;
    segs[0].intra_ions[ION_NA] = 15.0; segs[0].intra_ions[ION_K] = 140.0;
    segs[0].extra_ions[ION_NA] = 140.0; segs[0].extra_ions[ION_K] = 4.0;
    ct.start(segs, &n_seg, 8, conns, &n_conn, 8, syns, &n_syn, 8, neurons, 1, nuclei, 1, &tick);

    ConsolidationEvent evt{};
    evt.event_type = CONSOL_EVENT_NEW_SEGMENT; evt.neuron_id = 0; evt.segment_a = 0; evt.param1 = 5.0f;
    REQUIRE(ct.enqueueEvent(evt));
    ct.applyPendingEvents(segs, &n_seg, 8, conns, &n_conn, 8, syns, &n_syn, 8);
    REQUIRE(segs[1].intra_ions[ION_NA] == 15.0);   // наследование Na
    REQUIRE(segs[1].intra_ions[ION_K] == 140.0);   // наследование K
    REQUIRE(segs[1].extra_ions[ION_NA] == 140.0);
    REQUIRE(segs[1].extra_ions[ION_K] == 4.0);
    ct.stop();
}

TEST_CASE("Topology: REMOVE_SEGMENT tombstones", "[topology]") {
    ConsolidationThread ct;
    Segment segs[4] = {}; IntraConnection conns[4] = {}; Synapse syns[4] = {};
    uint32_t n_seg = 2, n_conn = 1, n_syn = 0;
    Neuron neurons[1] = {}; neurons[0].segment_start = 0; neurons[0].segment_count = 2;
    Nucleus nuclei[1] = {}; nuclei[0].enabled = 1;
    uint64_t tick = 0;
    segs[0].id = 1; segs[1].id = 2;
    conns[0].segment_a = 0; conns[0].segment_b = 1; conns[0].is_intracellular = 1;
    ct.start(segs, &n_seg, 4, conns, &n_conn, 4, syns, &n_syn, 4, neurons, 1, nuclei, 1, &tick);

    ConsolidationEvent evt{};
    evt.event_type = CONSOL_EVENT_REMOVE_SEGMENT; evt.segment_a = 1;
    REQUIRE(ct.enqueueEvent(evt));
    ct.applyPendingEvents(segs, &n_seg, 4, conns, &n_conn, 4, syns, &n_syn, 4);
    REQUIRE(segs[1].reserved1[0] == 1);   // tombstone
    REQUIRE((conns[0].segment_a == UINT32_MAX || conns[0].segment_b == UINT32_MAX));
    ct.stop();
}

TEST_CASE("Topology: tip growth triggers NEW_SEGMENT", "[topology]") {
    ConsolidationThread ct;
    Segment segs[8] = {}; IntraConnection conns[8] = {}; Synapse syns[8] = {};
    uint32_t n_seg = 1, n_conn = 0, n_syn = 0;
    Neuron neurons[1] = {}; neurons[0].segment_start = 0; neurons[0].segment_count = 1;
    Nucleus nuclei[1] = {}; nuclei[0].enabled = 1;
    uint64_t tick = 0;
    segs[0].id = 100; segs[0].neuron_id = 0; segs[0].length = 25.0f;  // > SEG_MAX (20)
    segs[0].modifier_count = 1; seg_modifier(&segs[0], 0).type = MOD_GROWTH_CONE;
    ct.start(segs, &n_seg, 8, conns, &n_conn, 8, syns, &n_syn, 8, neurons, 1, nuclei, 1, &tick);
    ct.emitTopologyEvents(0);
    uint32_t applied = ct.applyPendingEvents(segs, &n_seg, 8, conns, &n_conn, 8, syns, &n_syn, 8);
    REQUIRE(applied == 1);
    REQUIRE(n_seg == 2);
    REQUIRE(segs[0].length == Approx(5.0f));  // tip сброшен до TIP_LEN
    ct.stop();
}
