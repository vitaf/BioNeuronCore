// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.

// test_connectome_dynamics.cpp — динамика полного коннектома: стимул NOMPC на
// механосенсоры → коннектом → МН. Проверяет, что сигнал доходит до МН (петля).

#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <dlfcn.h>

#include "types.h"
#include "modifier_helpers.h"
#include "bion_format.h"
#include "bion_loader.h"

extern "C" {
    void core_run_tick(Segment* segs, uint32_t N, IntraConnection* conns, uint32_t M,
                       Synapse* syns, uint32_t K, int mode, uint64_t* tick, float dt,
                       void*,void*,void*,void*,void*,void*,void*,void*,void*,void*,
                       MechanoStimulus* mechano, uint32_t* mechano_count);
}

TEST_CASE("connectome: dynamics (NOMPC stimulus → MN)", "[connectome_dyn]") {
    const char* path = getenv("CONNECTOME_BION");
    if (!path) path = "/tmp/connectome.bion";
    FILE* f = fopen(path, "rb");
    if (!f) { WARN("коннектом .bion не найден — пропускаем"); return; }
    fclose(f);

    BionData d; memset(&d, 0, sizeof(d));
    REQUIRE(bion_load_host(path, &d) == 0);
    REQUIRE(d.num_segments > 1000);

    // ── Стимул: NOMPC (state[1]=1) на все механосенсорные дендриты ──
    uint32_t stim_cnt = 0;
    for (uint32_t i = 0; i < d.num_segments; i++) {
        for (uint8_t j = 0; j < d.segments[i].modifier_count; j++) {
            Modifier* m = &seg_modifier(&d.segments[i], j);
            if (m->type == MOD_NOMPC) { m->state[1] = 1.0f; stim_cnt++; }
        }
    }
    printf("[CONNECTOME-DYN] NOMPC сегментов со стимулом: %u\n", stim_cnt);
    REQUIRE(stim_cnt > 0);

    // ── Покой (без стимула) МН: 16 последних нейронов ──
    auto mn_peak = [&](bool after_stim) {
        float pk = -1e9f;
        for (uint32_t i = 0; i < d.num_segments; i++) {
            Segment& s = d.segments[i];
            if (s.segment_type == SEG_TYPE_SOMA && s.neuron_id >= d.num_neurons - 16)
                if (s.V_m > pk) pk = s.V_m;
        }
        (void)after_stim;
        return pk;
    };

    // ── Гоняем 2000 тиков, считаем пик МН ──
    uint64_t tc = 0;
    float mn_max = -1e9f;
    for (int t = 0; t < 2000; t++) {
        core_run_tick(d.segments, d.num_segments, d.connections, d.num_connections,
                      d.synapses, d.num_synapses, 0, &tc, 0.1f,
                      nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,
                      nullptr, nullptr);
        float pk = mn_peak(false);
        if (pk > mn_max) mn_max = pk;
    }
    printf("[CONNECTOME-DYN] 2000 тиков: пик V_m МН = %.2f мВ (покой МН ~ -62)\n", mn_max);
    // Сигнал дошёл до МН — деполяризация выше покоя (~-62) хотя бы до -40.
    REQUIRE(mn_max > -40.0f);

    bion_unload_host(&d);
}
