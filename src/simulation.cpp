// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.

#include "simulation.h"
#include "modifier_interface.h"
#include "kernel_dispatch.h"
#include "run_tick_common.h"
#include "diffusion_kernel.h"  // единый шаг 2.5 (Нернст-Планк диффузия)
#include "modifier_helpers.h"  // spine_plasticity_step, spine_ca_step
#include <cmath>

// Декларации из kernels_part1.sycl
void compute_modifier_currents(sycl::queue& q, Segment* segs, uint32_t N,
                                float dt,
                                const GpuStimulusData* stim_data, const SoAStorage* st);
void update_membrane(sycl::queue& q, Segment* segs, uint32_t N, float dt, uint64_t tick,
                     const GpuStimulusData* stim_data, const SoAStorage* st);
void compute_clamp_segments(sycl::queue& q, Segment* segs, uint32_t N, const SoAStorage* st);

// Декларации из kernels_part2.sycl
void compute_synaptic_currents(sycl::queue& q, Segment* segs, Synapse* syns,
                                uint32_t K, uint32_t num_segs, uint64_t tick, float dt,
                                DelayedRelease* delay_buffer,
                                uint32_t* glial_indices, uint32_t glial_count, const SoAStorage* st);
void compute_receptor_currents(sycl::queue& q, Segment* segs, Synapse* syns,
                               uint32_t K, uint32_t num_segs, float dt, const SoAStorage* st);
void compute_plasticity(sycl::queue& q, Segment* segs, Synapse* syns,
                        uint32_t K, uint32_t num_segs, float dt, const SoAStorage* st);

// Декларация из kernels_diffusion.sycl (шаг 2.5 — электродиффузия на GPU)
void compute_diffusion(sycl::queue& q,
                       Segment* segs, uint32_t num_segs,
                       IntraConnection* conns, uint32_t num_conns,
                       float dt,
                       double* extra_delta, double* intra_delta_acc,
                       float* intra_nt_delta, float* nt_delta,
                       float* atp_delta, float* temp_delta, float* txn_delta,
                       double* g_diag, double* g_offdiag, double* i_np_diff,
                       double* offdiag, double* V_old, double* V_new,
                       double* phi_e, double* phi_new,
                       double* sigma_e, double* g_bath, double* diag,
                       const SoAStorage* st);

Simulation::Simulation(sycl::device dev) : q(dev) {
    segments = nullptr;
    connections = nullptr;
    synapses = nullptr;
    neurons = nullptr;
    delay_buffer = nullptr;
    stim_data = nullptr;
    glial_indices = nullptr;
    glial_count = 0;
    glial_capacity = 0;
    num_segments = 0;
    num_connections = 0;
    num_synapses = 0;
    num_neurons = 0;
    tick_count = 0;
    bion_loaded = false;
    memset(&header, 0, sizeof(header));
    memset(&bion_data, 0, sizeof(bion_data));
}

Simulation::~Simulation() {
    if (delay_buffer) { sycl::free(delay_buffer, q); delay_buffer = nullptr; }
    if (stim_data)    { sycl::free(stim_data, q);    stim_data = nullptr; }
    if (glial_indices) { sycl::free(glial_indices, q); glial_indices = nullptr; }
    if (dev_soa)        { sycl::free(dev_soa, q);        dev_soa = nullptr; }
    free_diffusion_scratch();
    if (bion_loaded) {
        bion_unload_usm(&bion_data, q);
    } else {
        if (segments)    sycl::free(segments, q);
        if (connections) sycl::free(connections, q);
        if (synapses)    sycl::free(synapses, q);
        if (neurons)     sycl::free(neurons, q);
    }
}

void Simulation::free_diffusion_scratch() {
    if (extra_delta)     { sycl::free(extra_delta, q);     extra_delta = nullptr; }
    if (intra_delta_acc) { sycl::free(intra_delta_acc, q); intra_delta_acc = nullptr; }
    if (intra_nt_delta)  { sycl::free(intra_nt_delta, q);  intra_nt_delta = nullptr; }
    if (nt_delta)        { sycl::free(nt_delta, q);        nt_delta = nullptr; }
    if (atp_delta)       { sycl::free(atp_delta, q);       atp_delta = nullptr; }
    if (temp_delta)      { sycl::free(temp_delta, q);      temp_delta = nullptr; }
    if (txn_delta)       { sycl::free(txn_delta, q);       txn_delta = nullptr; }
    if (g_diag)          { sycl::free(g_diag, q);          g_diag = nullptr; }
    if (g_offdiag)       { sycl::free(g_offdiag, q);       g_offdiag = nullptr; }
    if (i_np_diff)       { sycl::free(i_np_diff, q);       i_np_diff = nullptr; }
    if (offdiag)         { sycl::free(offdiag, q);         offdiag = nullptr; }
    if (V_old)           { sycl::free(V_old, q);           V_old = nullptr; }
    if (V_new)           { sycl::free(V_new, q);           V_new = nullptr; }
    if (phi_e)           { sycl::free(phi_e, q);           phi_e = nullptr; }
    if (phi_new)         { sycl::free(phi_new, q);         phi_new = nullptr; }
    if (sigma_e)         { sycl::free(sigma_e, q);         sigma_e = nullptr; }
    if (g_bath)          { sycl::free(g_bath, q);          g_bath = nullptr; }
    if (diag)            { sycl::free(diag, q);            diag = nullptr; }
    diff_seg_capacity = 0;
    diff_conn_capacity = 0;
}

void Simulation::upload_stimuli(const GpuStimulusData* src) {
    if (!stim_data) {
        stim_data = (GpuStimulusData*)sycl::malloc_shared(sizeof(GpuStimulusData), q);
        if (!stim_data) return;
    }
    memcpy(stim_data, src, sizeof(GpuStimulusData));
}

int Simulation::load_network(const char* filename) {
    return load_bion(filename);
}

int Simulation::load_bion(const char* filename) {
    // ── Читаем заголовок чтобы узнать размеры сети ─────────────────────
    FILE* f = fopen(filename, "rb");
    if (!f) return -1;
    NetworkHeader hdr;
    size_t base_hdr_size = sizeof(NetworkHeader) - 16;
    fread(&hdr, base_hdr_size, 1, f);
    if (hdr.version >= 5) fread(((uint8_t*)&hdr) + base_hdr_size, 16, 1, f);
    fclose(f);

    if (hdr.magic != BION_MAGIC) return -2;
    if (hdr.num_segments == 0) return -4;

    // ── Переиспользуем GPU-буферы если ёмкости хватает ────────────────
    bool can_reuse = (segments && connections && synapses &&
                      seg_capacity >= hdr.num_segments &&
                      conn_capacity >= hdr.num_intra_connections &&
                      syn_capacity >= hdr.num_synapses);

    if (can_reuse) {
        // НЕ освобождаем segments/connections/synapses — затираем и переиспользуем.
        // SoA-буферы (nt/mod/gene) освобождаем: размер зависит от num_segments/nt_count,
        // bion_load_into_buffers аллоцирует их заново.
        if (bion_data.nt_storage)  { sycl::free(bion_data.nt_storage, q);  bion_data.nt_storage = nullptr; }
        if (bion_data.mod_storage) { sycl::free(bion_data.mod_storage, q); bion_data.mod_storage = nullptr; }
        if (bion_data.gene_storage){ sycl::free(bion_data.gene_storage, q); bion_data.gene_storage = nullptr; }
        memset(segments,    0, seg_capacity * sizeof(Segment));
        memset(connections, 0, conn_capacity * sizeof(IntraConnection));
        memset(synapses,    0, syn_capacity * sizeof(Synapse));
        if (neurons) { delete[] neurons; neurons = nullptr; }
        if (bion_data.nuclei) { delete[] bion_data.nuclei; bion_data.nuclei = nullptr; }
        bion_loaded = false;
        memset(&bion_data, 0, sizeof(bion_data));

        // Загружаем данные в ПРЕДВЫДЕЛЕННЫЕ буферы (без аллокаций)
        bion_data.segments    = segments;
        bion_data.connections = connections;
        bion_data.synapses    = synapses;
        int ret = bion_load_into_buffers(filename, &bion_data, q);
        if (ret != 0) return ret;
    } else {
        // Буферов нет или сеть выросла — полная переаллокация
        if (bion_loaded) {
            bion_unload_usm(&bion_data, q);
        } else {
            if (segments)    { sycl::free(segments, q);    segments = nullptr; }
            if (connections) { sycl::free(connections, q); connections = nullptr; }
            if (synapses)    { sycl::free(synapses, q);    synapses = nullptr; }
            if (neurons)     { sycl::free(neurons, q);     neurons = nullptr; }
        }
        bion_loaded = false;
        memset(&bion_data, 0, sizeof(bion_data));

        int ret = bion_load_usm(filename, &bion_data, q);
        if (ret != 0) return ret;

        // Обновляем ёмкости
        seg_capacity  = bion_data.num_segments;
        conn_capacity = bion_data.num_connections;
        syn_capacity  = bion_data.num_synapses;
    }

    // Копируем указатели и счётчики
    header         = bion_data.header;
    neurons        = bion_data.neurons;
    segments       = bion_data.segments;
    connections    = bion_data.connections;
    synapses       = bion_data.synapses;
    num_neurons    = bion_data.num_neurons;
    num_segments   = bion_data.num_segments;
    num_connections = bion_data.num_connections;
    num_synapses   = bion_data.num_synapses;
    bion_loaded    = true;

    // Device-видимый SoAStorage (USM): ядра читают st->mods/nt/genes/nt_count.
    if (!dev_soa) dev_soa = (SoAStorage*)sycl::malloc_shared(sizeof(SoAStorage), q);
    if (dev_soa) {
        dev_soa->mods = g_mod_storage;
        dev_soa->nt = g_nt_storage;
        dev_soa->genes = g_gene_storage;
        dev_soa->nt_count = g_nt_count;
    }

    // ── Diffusion scratch (шаг 2.5) — переиспользуем при росте ────────
    if (num_segments > diff_seg_capacity || num_connections > diff_conn_capacity) {
        free_diffusion_scratch();
        diff_seg_capacity = num_segments;
        diff_conn_capacity = num_connections;
        extra_delta     = sycl::malloc_shared<double>((size_t)num_segments * ION_COUNT, q);
        intra_delta_acc = sycl::malloc_shared<double>((size_t)num_segments * ION_COUNT, q);
        intra_nt_delta  = sycl::malloc_shared<float>((size_t)num_segments * (size_t)g_nt_count, q);
        nt_delta        = sycl::malloc_shared<float>((size_t)num_segments * (size_t)g_nt_count, q);
        atp_delta       = sycl::malloc_shared<float>(num_segments, q);
        temp_delta      = sycl::malloc_shared<float>(num_segments, q);
        txn_delta       = sycl::malloc_shared<float>(num_segments, q);
        g_diag          = sycl::malloc_shared<double>(num_segments, q);
        g_offdiag       = sycl::malloc_shared<double>(num_connections > 0 ? num_connections : 1, q);
        i_np_diff       = sycl::malloc_shared<double>(num_segments, q);
        offdiag         = sycl::malloc_shared<double>(num_segments, q);
        V_old           = sycl::malloc_shared<double>(num_segments, q);
        V_new           = sycl::malloc_shared<double>(num_segments, q);
        phi_e           = sycl::malloc_shared<double>(num_segments, q);
        phi_new         = sycl::malloc_shared<double>(num_segments, q);
        sigma_e         = sycl::malloc_shared<double>(num_segments, q);
        g_bath          = sycl::malloc_shared<double>(num_segments, q);
        diag            = sycl::malloc_shared<double>(num_segments, q);
    }

    // ── Delay buffer: переиспользуем если хватает ─────────────────────
    size_t db_size = num_synapses > 0 ? (size_t)num_synapses * MAX_DELAY_SLOTS : 0;
    if (db_size > delay_capacity) {
        if (delay_buffer) { sycl::free(delay_buffer, q); delay_buffer = nullptr; }
        if (db_size > 0) {
            delay_buffer = sycl::malloc_shared<DelayedRelease>(db_size, q);
            delay_capacity = db_size;
        }
    }
    if (delay_buffer && db_size > 0)
        memset(delay_buffer, 0, db_size * sizeof(DelayedRelease));

    // ── Глиальные индексы (сегменты с MOD_GLAST) для шага 3 ───────────
    if (num_segments > glial_capacity) {
        if (glial_indices) { sycl::free(glial_indices, q); glial_indices = nullptr; }
        glial_indices = sycl::malloc_shared<uint32_t>(num_segments, q);
        glial_capacity = num_segments;
    }
    glial_count = 0;

    active_library = biological_library;
    active_modulators = biological_modulators;

    return validate_bion_data();
}

int Simulation::validate_bion_data() {
    // Дополнительная проверка согласованности уже загруженных данных
    if (num_segments == 0) return -1;
    return 0;
}

int Simulation::save_checkpoint(const char* filename) {
    header.num_segments = num_segments;
    header.num_intra_connections = num_connections;
    header.num_synapses = num_synapses;
    header.num_neurons = num_neurons;

    BionData save_data;
    memset(&save_data, 0, sizeof(save_data));
    save_data.header       = header;
    save_data.neurons      = neurons;
    save_data.segments     = segments;
    save_data.connections  = connections;
    save_data.synapses     = synapses;
    save_data.num_neurons    = num_neurons;
    save_data.num_segments   = num_segments;
    save_data.num_connections = num_connections;
    save_data.num_synapses   = num_synapses;

    return bion_save(filename, &save_data);
}

int Simulation::export_bion(const char* filename) {
    return save_checkpoint(filename);
}

void Simulation::run_tick(float dt) {
    uint64_t tick = tick_count++;

    // Шаг 0: pre-kernel санитизация — предотвращает GPU page fault от NaN/overflow
    for (uint32_t i = 0; i < num_segments; i++) {
        Segment* s = &segments[i];
        if (!(s->V_m == s->V_m) || s->V_m < VM_CLAMP_MIN || s->V_m > VM_CLAMP_MAX) {
            s->V_m = (s->V_m < VM_CLAMP_MIN) ? VM_CLAMP_MIN : ((s->V_m > VM_CLAMP_MAX) ? VM_CLAMP_MAX : -65.0f);
        }
        s->I_buffer = 0.0f;  // сброс перед каждым тиком (паритет с CPU: строка 658)
        if (s->modifier_count > MAX_MODIFIERS_PER_SEGMENT || s->modifier_count == 0) {
            // Не трогаем modifier_count==0 (глия), только >MAX
            if (s->modifier_count > MAX_MODIFIERS_PER_SEGMENT) s->modifier_count = 0;
        }
        for (int ion = 0; ion < ION_COUNT; ion++) {
            if (!(s->intra_ions[ion] == s->intra_ions[ion])) s->intra_ions[ion] = 1e-6f;
            if (!(s->extra_ions[ion] == s->extra_ions[ion])) s->extra_ions[ion] = 1e-6f;
        }
        if (!(s->temperature == s->temperature) || s->temperature < 10.0f || s->temperature > 50.0f)
            s->temperature = CELSIUS_37;
        if (!(s->ATP_level == s->ATP_level) || s->ATP_level < 0.0f) s->ATP_level = 1.0f;
        // Геометрия: NaN/нулевой radius/length → C_m=0 → крах GPU при I_buffer/C_m
        if (!(s->radius == s->radius) || s->radius < 0.1f) s->radius = 1.0f;
        if (!(s->length == s->length) || s->length < 0.1f) s->length = 10.0f;
        if (!(s->position.x == s->position.x)) s->position.x = 0.0f;
        if (!(s->position.y == s->position.y)) s->position.y = 50.0f;
        if (!(s->position.z == s->position.z)) s->position.z = 0.0f;
        if (!(s->direction.x == s->direction.x)) s->direction.x = 0.0f;
        if (!(s->direction.y == s->direction.y)) s->direction.y = 1.0f;
        if (!(s->direction.z == s->direction.z)) s->direction.z = 0.0f;
    }

    // Шаг 1: вычислить токи модификаторов — всегда GPU
    if (num_segments > 0) {
        if (stim_data) stim_data->current_tick = tick_count;
        compute_modifier_currents(q, segments, num_segments, dt, stim_data, dev_soa);
    }
    q.wait();

    // Шаг 2 (Осевой ток): убран Ohm-суррогат I=dV/R. Заряд-флюкс теперь в шаге 2.5
    // (электромиграция Нернст-Планка), применяется в host-петле диффузии.

    // Шаг 2.5: ионная электродиффузия (Нернст-Планк) — GPU (kernels_diffusion.sycl)
    compute_diffusion(q, segments, num_segments, connections, num_connections, dt,
                      extra_delta, intra_delta_acc,
                      intra_nt_delta, nt_delta,
                      atp_delta, temp_delta, txn_delta,
                      g_diag, g_offdiag, i_np_diff,
                      offdiag, V_old, V_new,
                      phi_e, phi_new,
                      sigma_e, g_bath, diag, dev_soa);

    // NaN-защита ионов после диффузии (только при реальном NaN)
    for (uint32_t i = 0; i < num_segments; i++) {
        for (int ion = 0; ion < ION_COUNT; ion++) {
            if (std::isnan(segments[i].intra_ions[ion]))
                segments[i].intra_ions[ion] = 1e-6f;
            if (std::isnan(segments[i].extra_ions[ion]))
                segments[i].extra_ions[ion] = 1e-6f;
            // Не clamp'аем нормальные значения — даём физике работать
        }
    }

    // Шаг 3: синаптические токи — всегда GPU
    if (num_synapses > 0) {
        // Обнуляем постсинаптические NT перед атомарным накоплением в GPU-ядре
        for (uint32_t i = 0; i < num_segments; i++) {
            for (int n = 0; n < dev_soa->nt_count; n++) seg_neuro_nt(dev_soa, &segments[i], n) = 0.0f;
        }

        // bath-NMDA (безусловный): постоянный фоновый глутамат для сегментов с NMDA-рецептором
        // — паритет с CPU (simulation_host.cpp). NMDAR-пейсмейкер dIN, Soffe & Roberts 1989.
        for (uint32_t i = 0; i < num_segments; i++)
            for (uint8_t j = 0; j < segments[i].modifier_count; j++)
                if (seg_modifier(&segments[i], j).type == MOD_NT_RECEPTOR_NMDA)
                    seg_neuro_nt(dev_soa, &segments[i], NT_GLUTAMATE) = BATH_NMDA_GLUTAMATE;

        // Protein→parameter mapping (BION v7): CPU-side loop перед GPU-ядром.
        // Обновляет RRP_max, release_probability, RRP_recovery из nucleus protein_level.
        // USM-память доступна с CPU — копирование не требуется.
        if (bion_data.nuclei && bion_data.num_nuclei > 0) {
            for (uint32_t i = 0; i < num_synapses; i++) {
                Synapse* syn = &synapses[i];
                if (syn->id == 0) continue;
                uint32_t pre_idx = syn->pre_segment;
                if (pre_idx < num_segments) {
                    uint32_t nid = segments[pre_idx].neuron_id;
                    if (nid < bion_data.num_nuclei) {
                        float pl[GENE_COUNT];
                        for (int g = 0; g < GENE_COUNT; g++) {
                            float* p = gene_protein_slot(&bion_data.nuclei[nid], g);
                            pl[g] = p ? *p : 0.0f;
                        }
                        rrp_apply_protein_mapping(syn, pl);
                    }
                }
            }
        }

        // ── Глиальные индексы (сегменты с MOD_GLAST) для посегментного захвата NT ──
        glial_count = 0;
        for (uint32_t g = 0; g < num_segments && glial_count < glial_capacity; g++)
            for (uint8_t j = 0; j < segments[g].modifier_count; j++)
                if (seg_modifier(&segments[g], j).type == MOD_GLAST) { glial_indices[glial_count++] = g; break; }

compute_synaptic_currents(q, segments, synapses, num_synapses, num_segments, tick, dt, delay_buffer,
                          glial_indices, glial_count, dev_soa);
    }
    q.wait();

    // Шаг 3b: постсинаптические рецепторные токи (вынесены из compute_synaptic_currents)
    if (num_synapses > 0) {
        compute_receptor_currents(q, segments, synapses, num_synapses, num_segments, dt, dev_soa);
    }
    q.wait();

    // Шаг 3.5: синаптическая пластичность (GPU — шипиковый Ca²⁺ микродомен)
    if (num_synapses > 0) {
        compute_plasticity(q, segments, synapses, num_synapses, num_segments, dt, dev_soa);
    }
    q.wait();

    // Шаг 4: обновить мембранный потенциал (не зависит от function pointers — всегда GPU)
    if (num_segments > 0) {
update_membrane(q, segments, num_segments, dt, tick, stim_data, dev_soa);
    }
    q.wait();
    // Шаг 5: clamp всех полей сегмента (NaN/overflow защита, паритет с CUDA)
    if (num_segments > 0) {
compute_clamp_segments(q, segments, num_segments, dev_soa);
    }
    q.wait();
}
