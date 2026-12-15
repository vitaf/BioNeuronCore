// GPU-процесс паритета: dlopen GPU-бэкенд (без libbiocore_gcc.a!), 50 тиков,
// сравнивает V_m с сохранённым CPU-файлом.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <dlfcn.h>
#include "bion_loader.h"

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

int main() {
    const char* path = getenv("CONNECTOME_BION");
    const char* so = getenv("BIOCORE_GPU_BACKEND_SO");
    const char* cpu_in = getenv("CPU_VM_OUT");
    if (!path) path = "/mnt/backup/workarea/develop/MindCopy/analiz/larva_full.bion";
    if (!so) so = "/home/mindcopy/workarea/develop/MindCopy/BioNeuronCore/build/libbiocore_gpu_backend.so";
    if (!cpu_in) cpu_in = "/tmp/cpu_vm.bin";

    GpuBackend bk;
    if (!bk.load(so)) { printf("[GPU] dlopen FAIL: %s\n", dlerror()); return 1; }
    bk.sim = bk.create();
    printf("[GPU] load_bion...\n"); fflush(stdout);
    int rc = bk.load_bion(bk.sim, path);
    printf("[GPU] load rc=%d\n", rc); fflush(stdout);
    BionData* gpu = (BionData*)bk.bion_data(bk.sim);
    printf("[GPU] seg=%u syn=%u\n", gpu->num_segments, gpu->num_synapses); fflush(stdout);
    for (int t = 0; t < 50; t++) { bk.run_tick(bk.sim, 0.1f); if (t % 10 == 0) { printf("[GPU] tick %d\n", t); fflush(stdout); } }

    // читать CPU V_m
    FILE* f = fopen(cpu_in, "rb");
    if (!f) { printf("[GPU] can't open %s\n", cpu_in); return 2; }
    uint32_t nseg = 0; fread(&nseg, sizeof(uint32_t), 1, f);
    printf("[GPU] cpu file nseg=%u, gpu nseg=%u\n", nseg, gpu->num_segments); fflush(stdout);

    float max_delta = 0.0f; uint32_t nan_cnt = 0, out_cnt = 0;
    for (uint32_t i = 0; i < nseg && i < gpu->num_segments; i++) {
        float cv; fread(&cv, sizeof(float), 1, f);
        float gv = gpu->segments[i].V_m;
        if (std::isnan(cv) || std::isnan(gv)) { nan_cnt++; continue; }
        if (cv < -200.0f || cv > 150.0f || gv < -200.0f || gv > 150.0f) { out_cnt++; continue; }
        float d = fabsf(cv - gv);
        if (d > max_delta) max_delta = d;
    }
    fclose(f);
    printf("[GPU-PARITY] seg=%u, 50 ticks: max_delta=%.6f mV, NaN=%u, out=%u\n",
           nseg, max_delta, nan_cnt, out_cnt);
    bk.destroy(bk.sim); bk.unload();
    return 0;
}
