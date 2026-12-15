// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.

// test_connectome_gpu_parity.cpp — GPU-паритет полного коннектома личинки.
// Загружает пред-сгенерированный .bion (через env CONNECTOME_BION), гоняет 50 тиков
// на CPU и GPU, сравнивает V_m. .bion генерируется Studio-стороной (import_larva+SaveNetwork).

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

struct GpuBackend {
    void* handle; void* sim;
    void* (*create)(); void (*destroy)(void*);
    int (*load_bion)(void*, const char*);
    void (*run_tick)(void*, float);
    void* (*bion_data)(void*);
    bool load(const char* so) {
        handle = dlopen(so, RTLD_NOW);
        if (!handle) return false;
        create = (void*(*)())dlsym(handle, "gpu_backend_create");
        destroy = (void(*)(void*))dlsym(handle, "gpu_backend_destroy");
        load_bion = (int(*)(void*,const char*))dlsym(handle, "gpu_backend_load_bion");
        run_tick = (void(*)(void*,float))dlsym(handle, "gpu_backend_run_tick");
        bion_data = (void*(*)(void*))dlsym(handle, "gpu_backend_bion_data");
        return create && load_bion && run_tick && bion_data;
    }
    void unload() { if (handle) dlclose(handle); }
};

TEST_CASE("connectome: GPU parity (CPU vs GPU, full graph)", "[connectome_parity]") {
    const char* path = getenv("CONNECTOME_BION");
    if (!path) path = "/tmp/connectome.bion";
    FILE* f = fopen(path, "rb");
    if (!f) { WARN("коннектом .bion не найден — пропускаем (сгенерируй Studio-стороной)"); return; }
    fclose(f);

    // ── CPU ──
    BionData cpu; memset(&cpu, 0, sizeof(cpu));
    REQUIRE(bion_load_host(path, &cpu) == 0);
    REQUIRE(cpu.num_segments > 1000);
    uint64_t tc = 0;
    for (int t = 0; t < 50; t++)
        core_run_tick(cpu.segments, cpu.num_segments, cpu.connections, cpu.num_connections,
                      cpu.synapses, cpu.num_synapses, 0, &tc, 0.1f,
                      nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,
                      nullptr, nullptr);

    // ── GPU ──
    GpuBackend bk;
    const char* so = getenv("BIOCORE_GPU_BACKEND_SO");
    if (!so) so = "./libbiocore_gpu_backend.so";
    if (!bk.load(so)) { WARN("GPU backend не найден — пропускаем"); bion_unload_host(&cpu); return; }
    bk.sim = bk.create();
    REQUIRE(bk.sim != nullptr);
    REQUIRE(bk.load_bion(bk.sim, path) == 0);
    BionData* gpu = (BionData*)bk.bion_data(bk.sim);
    REQUIRE(gpu != nullptr);
    REQUIRE(gpu->num_segments == cpu.num_segments);
    for (int t = 0; t < 50; t++) bk.run_tick(bk.sim, 0.1f);

    // ── Сравнение ──
    float max_delta = 0.0f; uint32_t nan_cnt = 0, out_cnt = 0;
    for (uint32_t i = 0; i < cpu.num_segments; i++) {
        float cv = cpu.segments[i].V_m, gv = gpu->segments[i].V_m;
        if (std::isnan(cv) || std::isnan(gv)) { nan_cnt++; continue; }
        if (cv < -200.0f || cv > 150.0f || gv < -200.0f || gv > 150.0f) { out_cnt++; continue; }
        float d = fabsf(cv - gv);
        if (d > max_delta) max_delta = d;
    }
    printf("[CONNECTOME-GPU] seg=%u syn=%u, 50 ticks: max_delta=%.4f mV, NaN=%u, out=%u\n",
           cpu.num_segments, cpu.num_synapses, max_delta, nan_cnt, out_cnt);
    REQUIRE(nan_cnt == 0);
    REQUIRE(out_cnt == 0);
    REQUIRE(max_delta < 5.0f);   // parity (целевой бит-в-бит 0, порог 5 мВ)

    bk.destroy(bk.sim); bk.unload();
    bion_unload_host(&cpu);
}
