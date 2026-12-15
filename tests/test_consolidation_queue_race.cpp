// test_consolidation_queue_race.cpp - regression tests for the pending-event
// queue shared by the consolidation thread (producer) and the simulation
// thread (consumer, ConsolidationThread::applyPendingEvents).
//
// 1. Lost events (TOCTOU): applyPendingEvents read event_count_ before it
//    took event_mutex_. Events enqueued between that read and the lock were
//    never applied, and event_count_.store(0) then dropped them silently.
// 2. Overflow: the structural phase reserved slots with
//    event_count_.fetch_add(1) and only skipped the write when the index
//    was out of range, but the counter kept growing past MAX_CONSOL_EVENTS
//    (one diameter event per segment), so the consumer loop read past the
//    end of pending_events_.
// 3. apply_tick was ignored: events were applied on the next tick and the
//    whole queue was cleared. With current_tick given, events that are not
//    due yet must stay queued, compacted to the front, in order.
// 4. Self-deadlock: the structural phase held event_mutex_ while it called
//    emitTopologyEvents(), whose enqueueEvent() locks event_mutex_ again.
//
// Assertions use CHECK((expr)) so that Catch2's expression decomposition does
// not form a chained comparison; values are reported via CAPTURE.

#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

#include "consolidation.h"
#include "modifier_helpers.h"
#include "nt_registry.h"
#include "types.h"

namespace {

constexpr uint64_t kTick = 10000;      // == global interval: exactly one cycle
constexpr uint32_t kInterval = 10000;
constexpr float kRadius = 1.0f;

struct Net {
    std::vector<Segment> segs;
    std::vector<IntraConnection> conns;
    std::vector<Synapse> syns;
    std::vector<Neuron> neurons;
    std::vector<Nucleus> nuclei;
    uint32_t num_segs = 0;
    uint32_t num_conns = 0;
    uint32_t num_syns = 0;
    uint64_t tick = kTick;  // never written while the producer runs

    // num_neurons neurons with segs_per_neuron segments each, plus one extra
    // segment owned by no nucleus that receives num_filler_syns synapses.
    // The filler synapses only lengthen the producer's critical section.
    // Each soma carries MOD_COFILIN with F-actin = 1, so the diameter phase
    // emits one event per segment of the neuron.
    Net(uint32_t num_neurons, uint32_t segs_per_neuron, uint32_t num_filler_syns)
        : segs(num_neurons * segs_per_neuron + 1),
          conns(1),
          syns(num_filler_syns > 0 ? num_filler_syns : 1),
          neurons(num_neurons),
          nuclei(num_neurons),
          num_segs(num_neurons * segs_per_neuron + 1),
          num_syns(num_filler_syns) {
        nt_registry_init();  // fresh SoA storage for modifiers and genes
        for (uint32_t n = 0; n < num_neurons; n++) {
            neurons[n].id = n + 1;
            neurons[n].segment_start = n * segs_per_neuron;
            neurons[n].segment_count = segs_per_neuron;
            neurons[n].soma_index = 0;
            for (uint32_t k = 0; k < segs_per_neuron; k++) {
                Segment& s = segs[n * segs_per_neuron + k];
                s.id = n * segs_per_neuron + k + 1;
                s.neuron_id = n + 1;
                s.radius = kRadius;
                s.length = 10.0f;
                s.V_m = -65.0f;
            }
            Segment& soma = segs[n * segs_per_neuron];
            soma.mod_offset = n;
            soma.modifier_count = 1;
            seg_modifier(&soma, 0).type = MOD_COFILIN;
            seg_modifier(&soma, 0).density = 1.0f;
            seg_modifier(&soma, 0).state[3] = 1.0f;  // F-actin

            Nucleus& nc = nuclei[n];
            nc.neuron_id = n + 1;
            nc.enabled = 1;
            nc.consolidation_interval_ticks = 0;  // use the global interval
            nc.protein_synthesis_rate = 1.0f;
            nc.gene_offset = n * MAX_GENES;
            gene_pool_init(&nc);
            GENE_PROT(&nc, GENE_COFILIN) = 1.0f;
        }
        Segment& sink = segs.back();
        sink.id = num_segs;
        sink.neuron_id = 999999;
        sink.radius = kRadius;
        const uint32_t sink_idx = num_segs - 1;
        for (uint32_t s = 0; s < num_filler_syns; s++) {
            syns[s].id = s + 1;
            syns[s].pre_segment = sink_idx;
            syns[s].post_segment = sink_idx;
            syns[s].weight = 1.0f;
        }
    }

    void start(ConsolidationThread& ct) {
        ct.setGlobalInterval(kInterval);
        ct.start(segs.data(), &num_segs, static_cast<uint32_t>(segs.size()),
                 conns.data(), &num_conns, static_cast<uint32_t>(conns.size()),
                 syns.data(), &num_syns, static_cast<uint32_t>(syns.size()),
                 neurons.data(), static_cast<uint32_t>(neurons.size()),
                 nuclei.data(), static_cast<uint32_t>(nuclei.size()), &tick);
    }

    uint32_t apply(ConsolidationThread& ct) {
        return ct.applyPendingEvents(segs.data(), &num_segs, static_cast<uint32_t>(segs.size()),
                                     conns.data(), &num_conns, static_cast<uint32_t>(conns.size()),
                                     syns.data(), &num_syns, static_cast<uint32_t>(syns.size()));
    }

    uint32_t applyAt(ConsolidationThread& ct, uint64_t now) {
        return ct.applyPendingEvents(segs.data(), &num_segs, static_cast<uint32_t>(segs.size()),
                                     conns.data(), &num_conns, static_cast<uint32_t>(conns.size()),
                                     syns.data(), &num_syns, static_cast<uint32_t>(syns.size()),
                                     now);
    }

    // Number of segments of neuron n whose radius changed exactly once:
    // every segment of a neuron receives the same delta, so a lost event
    // leaves kRadius and a duplicated one gives a different value.
    uint32_t changedOnce(uint32_t first, uint32_t count) const {
        const float expected = segs[first].radius;
        if (expected == kRadius) return 0;
        uint32_t same = 0;
        for (uint32_t i = first; i < first + count; i++)
            if (segs[i].radius == expected) same++;
        return same;
    }
};

// Waits until the producer has finished its cycle (the nucleus snapshot is
// refreshed under nucleus_mutex_ after the cycle), then stops the thread.
bool finish_one_cycle(ConsolidationThread& ct) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    Nucleus snap{};
    while (std::chrono::steady_clock::now() < deadline) {
        if (ct.getNucleusSnapshot(0, &snap) && snap.last_consolidation_tick == kTick) {
            ct.stop();
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;  // the thread is left running: stop() could block forever
}

ConsolidationEvent diameter_event(uint32_t seg, float delta, uint64_t apply_tick) {
    ConsolidationEvent evt{};
    evt.event_type = CONSOL_EVENT_DIAMETER_CHANGE;
    evt.segment_a = seg;
    evt.param1 = delta;
    evt.apply_tick = apply_tick;
    return evt;
}

}  // namespace

TEST_CASE("concurrent enqueueEvent producers lose no events", "[consolidation][queue][race]") {
    constexpr uint32_t kProducers = 4;
    constexpr uint32_t kPerProducer = 5000;
    Net net(1, kProducers * kPerProducer, 0);
    for (Segment& s : net.segs) s.radius = kRadius;
    auto ct = std::make_unique<ConsolidationThread>();  // never started

    std::atomic<bool> done{false};
    std::atomic<uint32_t> applied_total{0};
    std::thread consumer([&] {
        while (!done.load(std::memory_order_acquire))
            applied_total.fetch_add(net.apply(*ct), std::memory_order_relaxed);
    });
    std::vector<std::thread> producers;
    for (uint32_t p = 0; p < kProducers; p++) {
        producers.emplace_back([&, p] {
            for (uint32_t i = 0; i < kPerProducer; i++) {
                const ConsolidationEvent evt = diameter_event(p * kPerProducer + i, 1.0f, 0);
                while (!ct->enqueueEvent(evt)) std::this_thread::yield();  // queue full
            }
        });
    }
    for (std::thread& t : producers) t.join();
    done.store(true, std::memory_order_release);
    consumer.join();
    applied_total.fetch_add(net.apply(*ct), std::memory_order_relaxed);

    uint32_t once = 0;
    for (uint32_t i = 0; i < kProducers * kPerProducer; i++)
        if (net.segs[i].radius == kRadius + 1.0f) once++;
    CAPTURE(applied_total.load(), once);
    CHECK((ct->getPendingEventCount() == 0));
    CHECK((applied_total.load() == kProducers * kPerProducer));
    CHECK((once == kProducers * kPerProducer));
}

TEST_CASE("consumer racing the structural phase loses no events", "[consolidation][queue][race]") {
    constexpr uint32_t kNeurons = 6;
    constexpr uint32_t kSegsPerNeuron = 100;
    Net net(kNeurons, kSegsPerNeuron, 30000);
    auto ct = std::make_unique<ConsolidationThread>();

    std::atomic<bool> done{false};
    std::thread consumer([&] {
        while (!done.load(std::memory_order_acquire)) net.apply(*ct);
    });
    net.start(*ct);
    const bool finished = finish_one_cycle(*ct);
    done.store(true, std::memory_order_release);
    consumer.join();
    REQUIRE(finished);
    net.apply(*ct);
    CHECK((ct->getPendingEventCount() == 0));

    for (uint32_t n = 0; n < kNeurons; n++) {
        const uint32_t once = net.changedOnce(n * kSegsPerNeuron, kSegsPerNeuron);
        CAPTURE(n, once, net.segs[n * kSegsPerNeuron].radius);
        CHECK((once == kSegsPerNeuron));
    }
    CHECK((net.segs.back().radius == kRadius));
}

TEST_CASE("producer never overflows MAX_CONSOL_EVENTS", "[consolidation][queue][overflow]") {
    constexpr uint32_t kSegs = MAX_CONSOL_EVENTS + 76;  // one diameter event per segment
    Net net(1, kSegs, 0);
    auto ct = std::make_unique<ConsolidationThread>();
    net.start(*ct);
    REQUIRE(finish_one_cycle(*ct));

    // Must be checked before any apply: an out-of-range count makes the
    // consumer read past pending_events_.
    CAPTURE(ct->getPendingEventCount());
    REQUIRE((ct->getPendingEventCount() <= MAX_CONSOL_EVENTS));
    CHECK((ct->getPendingEventCount() == MAX_CONSOL_EVENTS));

    // Nothing is due at the producer's own tick.
    CHECK((net.applyAt(*ct, kTick) == 0));
    CHECK((ct->getPendingEventCount() == MAX_CONSOL_EVENTS));

    CHECK((net.applyAt(*ct, kTick + 100) == MAX_CONSOL_EVENTS));
    CHECK((ct->getPendingEventCount() == 0));
    const uint32_t once = net.changedOnce(0, MAX_CONSOL_EVENTS);
    uint32_t untouched = 0;
    for (uint32_t i = MAX_CONSOL_EVENTS; i < kSegs; i++)
        if (net.segs[i].radius == kRadius) untouched++;
    CAPTURE(once, untouched);
    CHECK((once == MAX_CONSOL_EVENTS));
    CHECK((untouched == kSegs - MAX_CONSOL_EVENTS));
}

TEST_CASE("events are deferred until apply_tick and compacted in order", "[consolidation][queue][apply_tick]") {
    Net net(1, 8, 0);
    for (Segment& s : net.segs) s.radius = kRadius;
    auto ct = std::make_unique<ConsolidationThread>();  // never started

    // Segment i grows by 1 at tick 10 * (i + 1); queued out of order.
    const uint32_t order[] = {3, 0, 5, 1, 7, 2, 6, 4};
    for (uint32_t i : order) REQUIRE(ct->enqueueEvent(diameter_event(i, 1.0f, 10 * (i + 1))));
    REQUIRE((ct->getPendingEventCount() == 8));

    CHECK((net.applyAt(*ct, 9) == 0));
    CHECK((ct->getPendingEventCount() == 8));

    CHECK((net.applyAt(*ct, 30) == 3));  // segments 0, 1, 2
    CHECK((ct->getPendingEventCount() == 5));
    for (uint32_t i = 0; i < 8; i++) {
        CAPTURE(i);
        CHECK((net.segs[i].radius == (i < 3 ? kRadius + 1.0f : kRadius)));
    }

    // A second call at the same tick finds nothing new.
    CHECK((net.applyAt(*ct, 30) == 0));
    CHECK((ct->getPendingEventCount() == 5));

    CHECK((net.applyAt(*ct, 65) == 3));  // segments 3, 4, 5
    CHECK((ct->getPendingEventCount() == 2));

    CHECK((net.apply(*ct) == 2));  // default tick: everything left
    CHECK((ct->getPendingEventCount() == 0));
    for (uint32_t i = 0; i < 8; i++) {
        CAPTURE(i);
        CHECK((net.segs[i].radius == kRadius + 1.0f));
    }
}

TEST_CASE("growth-cone topology events do not deadlock the cycle", "[consolidation][queue][topology]") {
    Net net(1, 4, 0);
    Segment& tip = net.segs[3];
    tip.mod_offset = 1;  // the soma uses slot 0
    tip.modifier_count = 1;
    seg_modifier(&tip, 0).type = MOD_GROWTH_CONE;
    tip.length = GROWTH_CONE_SEG_MAX + 5.0f;  // long tip -> NEW_SEGMENT event
    auto ct = std::make_unique<ConsolidationThread>();
    net.start(*ct);
    const bool finished = finish_one_cycle(*ct);
    REQUIRE(finished);  // on failure the producer is stuck on event_mutex_

    CHECK((tip.length == GROWTH_CONE_TIP_LEN));  // the tip was handled
    CHECK((ct->getPendingEventCount() == 5));    // 4 diameter + 1 NEW_SEGMENT
}
