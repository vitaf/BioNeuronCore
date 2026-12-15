// CPU-процесс паритета: загружает .bion через libbiocore_gcc.a, гоняет 50 тиков,
// сохраняет V_m в бинарный файл (для сравнения GPU-процессом).
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "bion_loader.h"

extern "C" {
    void core_run_tick(Segment* segs, uint32_t N, IntraConnection* conns, uint32_t M,
                       Synapse* syns, uint32_t K, int mode, uint64_t* tick, float dt,
                       void*,void*,void*,void*,void*,void*,void*,void*,void*,void*,
                       MechanoStimulus* mechano, uint32_t* mechano_count);
}

int main() {
    const char* path = getenv("CONNECTOME_BION");
    const char* out = getenv("CPU_VM_OUT");
    if (!path) path = "/mnt/backup/workarea/develop/MindCopy/analiz/larva_full.bion";
    if (!out) out = "/tmp/cpu_vm.bin";
    BionData cpu; memset(&cpu, 0, sizeof(cpu));
    int rc = bion_load_host(path, &cpu);
    printf("[CPU] load rc=%d seg=%u syn=%u\n", rc, cpu.num_segments, cpu.num_synapses); fflush(stdout);
    if (rc != 0) return 1;
    uint64_t tc = 0;
    for (int t = 0; t < 50; t++) {
        core_run_tick(cpu.segments, cpu.num_segments, cpu.connections, cpu.num_connections,
                      cpu.synapses, cpu.num_synapses, 0, &tc, 0.1f,
                      nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,
                      nullptr, nullptr);
        if (t % 10 == 0) { printf("[CPU] tick %d done\n", t); fflush(stdout); }
    }
    // сохранить только V_m (float)
    FILE* f = fopen(out, "wb");
    if (!f) { printf("[CPU] can't open %s\n", out); return 2; }
    fwrite(&cpu.num_segments, sizeof(uint32_t), 1, f);
    for (uint32_t i = 0; i < cpu.num_segments; i++) {
        float vm = cpu.segments[i].V_m;
        fwrite(&vm, sizeof(float), 1, f);
    }
    fclose(f);
    printf("[CPU] saved %u V_m to %s\n", cpu.num_segments, out); fflush(stdout);
    bion_unload_host(&cpu);
    return 0;
}
