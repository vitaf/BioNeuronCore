// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.

#pragma once
// bion_loader.h — platform-agnostic declarations for .bion file I/O.
// For SYCL USM allocation, the USM variants are enabled when
// compiled with the Intel DPC++ compiler (__INTEL_LLVM_COMPILER defined).
#include <cstdio>
#include "types.h"
#include "bion_format.h"

// Структура, возвращаемая загрузчиком .bion.
// Указатели могут быть host-памятью (new[]) или USM (sycl::malloc_shared).
// Владение передаётся вызывающему — нужно вызвать соответствующий unload.
struct BionData {
    NetworkHeader     header;
    Neuron*           neurons;
    Segment*          segments;
    IntraConnection*  connections;
    Synapse*          synapses;
    Nucleus*          nuclei;
    float*            nt_storage;    // v16: SoA-буфер NT (intra+neuro+cleft)
    uint16_t          nt_count;      // v16: фактическое число NT
    Modifier*         mod_storage;   // v16: SoA-буфер модификаторов (per-сегмент)
    Gene*             gene_storage;  // v16: SoA-буфер генов (per-ядро)
    uint32_t          num_neurons;
    uint32_t          num_segments;
    uint32_t          num_connections;
    uint32_t          num_synapses;
    uint32_t          num_nuclei;
    uint32_t          seg_capacity;    // >= num_segments (запас для топологии роста)
    uint32_t          conn_capacity;   // >= num_connections
    uint32_t          syn_capacity;    // >= num_synapses
};

// ── Host-память (new[]/delete[], не требует SYCL) ───────────────────────

// Загрузка с запасом (capacity-pool) для роста топологии во время симуляции.
int  bion_load_host_capacity(const char* filename, BionData* data,
                             uint32_t seg_headroom, uint32_t conn_headroom, uint32_t syn_headroom);
int  bion_load_host(const char* filename, BionData* data);
void bion_unload_host(BionData* data);

// ── Сохранение (работает и с host, и с USM-памятью) ─────────────────────

int bion_save(const char* filename, const BionData* data);

// ── USM-память (sycl::malloc_shared, только с SYCL-компилятором) ───────

#if defined(__INTEL_LLVM_COMPILER) || defined(__ADAPTIVECPP__) || defined(__HIPSYCL__)
#include <sycl/sycl.hpp>
int  bion_load_usm(const char* filename, BionData* data, sycl::queue& q);
void bion_unload_usm(BionData* data, sycl::queue& q);
// Загрузка в ПРЕДВЫДЕЛЕННЫЕ буферы (data->segments/connections/synapses
// уже указывают на готовую память). Без аллокаций → без i915 GEM-утечки.
int  bion_load_into_buffers(const char* filename, BionData* data, sycl::queue& q);
#endif

// ── CUDA unified memory (cudaMallocManaged, только с nvcc) ─────────────

#if defined(__CUDACC__)
int  bion_load_cuda(const char* filename, BionData* data);
void bion_unload_cuda(BionData* data);
#endif
