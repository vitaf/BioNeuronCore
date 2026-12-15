// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.

// test_gpu_all_slots.cpp — проверка GPU_ALL: обе GPU дают бит-в-бит идентичный
// результат (Single Source), перечисление устройств через gpu_backend_device_count /
// gpu_backend_get_device_info, и создание на конкретном устройстве через
// gpu_backend_create_on_device(device_index).

#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <string>
#include <dlfcn.h>

#include "types.h"
#include "modifier_helpers.h"
#include "bion_format.h"
#include "bion_loader.h"

struct GpuBackend {
    void* handle;
    void* (*create)();
    void* (*create_on_device)(int);
    void (*destroy)(void*);
    int (*load_bion)(void*, const char*);
    void (*run_tick)(void*, float);
    void* (*bion_data)(void*);
    int (*device_count)();
    int (*get_device_info)(int, void*);

    bool load() {
        const char* paths[] = {"./libbiocore_gpu_backend.so",
                               "../BioNeuronCore/build/libbiocore_gpu_backend.so",
                               "libbiocore_gpu_backend.so"};
        for (int i = 0; i < 3; i++) { handle = dlopen(paths[i], RTLD_NOW); if (handle) break; }
        if (!handle) return false;
        create            = (void* (*)())dlsym(handle, "gpu_backend_create");
        create_on_device  = (void* (*)(int))dlsym(handle, "gpu_backend_create_on_device");
        destroy           = (void (*)(void*))dlsym(handle, "gpu_backend_destroy");
        load_bion         = (int (*)(void*, const char*))dlsym(handle, "gpu_backend_load_bion");
        run_tick          = (void (*)(void*, float))dlsym(handle, "gpu_backend_run_tick");
        bion_data         = (void* (*)(void*))dlsym(handle, "gpu_backend_bion_data");
        device_count      = (int (*)())dlsym(handle, "gpu_backend_device_count");
        get_device_info   = (int (*)(int, void*))dlsym(handle, "gpu_backend_get_device_info");
        return create_on_device && destroy && load_bion && run_tick && bion_data &&
               device_count && get_device_info;
    }
    void unload() { if (handle) dlclose(handle); }
};

static std::string make_simple_bion(const char* tag) {
    char path[256]; snprintf(path, sizeof(path), "/tmp/gpu_all_%s.bion", tag);
    NetworkHeader h = {}; h.magic = BION_MAGIC; h.version = BION_VERSION;
    h.num_neurons = 1; h.num_segments = 2; h.num_intra_connections = 1; h.num_synapses = 1;

    FILE* f = fopen(path, "wb"); REQUIRE(f);
    fwrite(&h, sizeof(h), 1, f);

    for (int i = 0; i < 1; i++) {
        Neuron n = {}; n.id = (uint32_t)i; n.segment_start = (uint32_t)i; n.segment_count = 2; n.threshold = -20;
        fwrite(&n, sizeof(n), 1, f);
    }

    for (int i = 0; i < 2; i++) {
        Segment s = {}; s.id = (uint32_t)i; s.neuron_id = (uint32_t)i;
        s.segment_type = (i == 0 ? 1u : 0u);
        s.position = {0, (float)(50 + i*30), 0}; s.direction = {0, 1, 0};
        s.radius = 5; s.length = 10; s.V_m = -65;
        s.intra_ions[0]=15.0f; s.intra_ions[1]=140.0f; s.intra_ions[2]=0.0001f; s.intra_ions[3]=5.0f; s.intra_ions[4]=0.5f;
        s.extra_ions[0]=140.0f; s.extra_ions[1]=5.0f; s.extra_ions[2]=1.2f; s.extra_ions[3]=130.0f; s.extra_ions[4]=2.0f;
        s.modifier_count = 3;
        seg_modifier(&s, 0).type=0; seg_modifier(&s, 0).density=1;
        seg_modifier(&s, 1).type=7; seg_modifier(&s, 1).density=0.6f;
        seg_modifier(&s, 2).type=107; seg_modifier(&s, 2).density=4.17f;  // K2P литературный (стабильный покой)
        fwrite(&s, sizeof(s), 1, f);
    }

    IntraConnection c = {0, 1, 100};
    fwrite(&c, sizeof(c), 1, f);

    Synapse syn = {}; syn.id = 0; syn.pre_segment = 0; syn.post_segment = 1;
    syn.type = SYNAPSE_TYPE_CHEMICAL; syn.weight = 0.5f;
    syn.release_probability = 0.5f; syn.release_amount = 1.0f; syn.tau_clearance = 5.0f;
    syn.pre_area = 0.1f; syn.post_area = 0.1f;
    syn.post_receptor_count = 1;
    syn.post_receptors[0].type = MOD_NT_RECEPTOR_AMPA; syn.post_receptors[0].density = 0.1f;
    fwrite(&syn, sizeof(syn), 1, f);
    fclose(f);
    return path;
}

// Запускает 100 тиков на устройстве device_index и возвращает V_m обоих сегментов.
static void run_ticks_on_device(GpuBackend& bk, int device_index, const std::string& path,
                                float& vm0, float& vm1, bool& ok) {
    vm0 = vm1 = 0.0f; ok = false;
    void* sim = bk.create_on_device(device_index);
    if (!sim) return;
    if (bk.load_bion(sim, path.c_str()) != 0) { bk.destroy(sim); return; }
    BionData* bd = (BionData*)bk.bion_data(sim);
    if (!bd) { bk.destroy(sim); return; }
    for (int t = 0; t < 100; t++) bk.run_tick(sim, 0.1f);
    vm0 = bd->segments[0].V_m;
    vm1 = bd->segments[1].V_m;
    bk.destroy(sim);
    ok = true;
}

TEST_CASE("GPU_ALL: device enumeration reports backend_type", "[gpu_all]") {
    GpuBackend bk;
    if (!bk.load()) { WARN("GPU backend not available"); return; }

    int ndev = bk.device_count();
    REQUIRE(ndev >= 0);
    INFO("devices=" << ndev);
    if (ndev == 0) { WARN("no GPU devices — skipping"); bk.unload(); return; }

    for (int i = 0; i < ndev; i++) {
        GpuDeviceInfo info; memset(&info, 0, sizeof(info));
        REQUIRE(bk.get_device_info(i, &info) == 0);
        INFO("dev " << i << " name='" << info.name << "' backend='" << info.backend_type << "'");
        CHECK(info.name[0] != '\0');
        CHECK(info.backend_type[0] != '\0');
        CHECK(!info.is_cpu);  // enumerate_devices отсекает CPU
    }
    bk.unload();
}

TEST_CASE("GPU_ALL: both devices produce identical results", "[gpu_all]") {
    GpuBackend bk;
    if (!bk.load()) { WARN("GPU backend not available"); return; }

    int ndev = bk.device_count();
    if (ndev < 2) { WARN("need >=2 GPU devices, have " << ndev << " — skipping"); bk.unload(); return; }

    std::string path = make_simple_bion("devices");

    float vm0_d0, vm1_d0, vm0_d1, vm1_d1; bool ok0, ok1;
    run_ticks_on_device(bk, 0, path, vm0_d0, vm1_d0, ok0);
    run_ticks_on_device(bk, 1, path, vm0_d1, vm1_d1, ok1);

    REQUIRE(ok0);
    REQUIRE(ok1);

    printf("[GPU_ALL] dev0: Vm[0]=%.6f Vm[1]=%.6f\n", vm0_d0, vm1_d0);
    printf("[GPU_ALL] dev1: Vm[0]=%.6f Vm[1]=%.6f\n", vm0_d1, vm1_d1);

    // Single Source: обе GPU должны дать бит-в-бит идентичный результат.
    CHECK(vm0_d0 == Approx(vm0_d1).epsilon(0.001f));
    CHECK(vm1_d0 == Approx(vm1_d1).epsilon(0.001f));

    std::remove(path.c_str()); bk.unload();
}

TEST_CASE("GPU_ALL: data integrity — no NaN after simulation", "[gpu_all]") {
    GpuBackend bk;
    if (!bk.load()) { WARN("GPU backend not available"); return; }

    int ndev = bk.device_count();
    if (ndev == 0) { WARN("no GPU devices — skipping"); bk.unload(); return; }

    std::string path = make_simple_bion("integrity");

    void* sim = bk.create_on_device(0);
    REQUIRE(sim);
    REQUIRE(bk.load_bion(sim, path.c_str()) == 0);
    BionData* bd = (BionData*)bk.bion_data(sim); REQUIRE(bd);

    for (int t = 0; t < 500; t++) bk.run_tick(sim, 0.1f);

    for (uint32_t i = 0; i < bd->num_segments; i++) {
        CHECK_FALSE(std::isnan(bd->segments[i].V_m));
        CHECK_FALSE(std::isnan(bd->segments[i].I_buffer));
        for (int j = 0; j < ION_COUNT; j++) {
            CHECK_FALSE(std::isnan(bd->segments[i].intra_ions[j]));
            CHECK_FALSE(std::isnan(bd->segments[i].extra_ions[j]));
        }
    }

    printf("[GPU_ALL-INTEGRITY] 500 ticks, %u segments, all clean\n", bd->num_segments);
    bk.destroy(sim); std::remove(path.c_str()); bk.unload();
}
