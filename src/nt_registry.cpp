// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.
//
// Таблица имён/масс нейромедиаторов + register_neurotransmitter.

#include "nt_registry.h"
#include <cstring>

// Fallback-буферы (динамические — realloc по запросу, БЕЗ произвольных лимитов размера).
// Нужны для ручных сетей/тестов без .bion (g_*_storage не nullptr) и legacy v3-v14.
static Modifier* mod_fallback = nullptr;   static size_t mod_fallback_cap = 0;
static Gene*     gene_fallback = nullptr;  static size_t gene_fallback_cap = 0;
static float*    nt_fallback = nullptr;    static size_t nt_fallback_cap = 0;

Modifier* g_mod_storage = nullptr;
Gene*     g_gene_storage = nullptr;
float*    g_nt_storage = nullptr;
int       g_nt_count = NT_COUNT;
SoAStorage g_soa = { nullptr, nullptr, nullptr, NT_COUNT };

// Гарантировать ёмкость fallback (realloc при росте). n — количество элементов.
void mod_storage_ensure(size_t n) {
    if (n > mod_fallback_cap) {
        mod_fallback = (Modifier*)realloc(mod_fallback, n * sizeof(Modifier));
        mod_fallback_cap = n;
    }
}
void gene_storage_ensure(size_t n) {
    if (n > gene_fallback_cap) {
        gene_fallback = (Gene*)realloc(gene_fallback, n * sizeof(Gene));
        gene_fallback_cap = n;
    }
}
void nt_storage_ensure(size_t n) {
    if (n > nt_fallback_cap) {
        nt_fallback = (float*)realloc(nt_fallback, n * sizeof(float));
        nt_fallback_cap = n;
    }
}

#define MAX_NT_REGISTRY 256  // host-side таблица имён (потолок на имена, НЕ на данные NT)

struct NtEntry { const char* name; float mass; };
static NtEntry nt_table[MAX_NT_REGISTRY];
static int nt_registered = 0;

extern "C" int register_neurotransmitter(const char* name, float molecular_mass) {
    if (!name || nt_registered >= MAX_NT_REGISTRY) return -1;
    nt_table[nt_registered].name = name;
    nt_table[nt_registered].mass = molecular_mass;
    return nt_registered++;
}

const char* nt_name(int idx) {
    return (idx >= 0 && idx < nt_registered) ? nt_table[idx].name : "???";
}

float nt_mass(int idx) {
    return (idx >= 0 && idx < nt_registered) ? nt_table[idx].mass : 0.0f;
}

int nt_total_count(void) { return nt_registered; }

void soa_storage_sync(void) {
    g_soa.mods = g_mod_storage;
    g_soa.nt = g_nt_storage;
    g_soa.genes = g_gene_storage;
    g_soa.nt_count = g_nt_count;
}

void nt_registry_init(void) {
    // Динамический fallback — аллоцировать с запасом для ручных сетей/тестов (без .bion).
    mod_storage_ensure(65536);    // ~2048 сегментов × 32
    nt_storage_ensure(65536);     // ~2048 сегментов × 2 × 16
    gene_storage_ensure(65536);   // ~2048 ядер × 32 гена
    g_mod_storage = mod_fallback;
    g_nt_storage  = nt_fallback;
    g_gene_storage = gene_fallback;
    if (nt_registered > 0) {
        memset(mod_fallback, 0, mod_fallback_cap * sizeof(Modifier));  // чистый fallback между тестами
        memset(nt_fallback, 0, nt_fallback_cap * sizeof(float));
        memset(gene_fallback, 0, gene_fallback_cap * sizeof(Gene));
        return;
    }
    register_neurotransmitter("glutamate", 147.0f);
    register_neurotransmitter("GABA", 103.0f);
    register_neurotransmitter("dopamine", 153.0f);
    register_neurotransmitter("serotonin", 176.0f);
    register_neurotransmitter("acetylcholine", 146.0f);
    register_neurotransmitter("adenosine", 267.0f);
    register_neurotransmitter("noradrenaline", 169.0f);
    register_neurotransmitter("glycine", 75.0f);
    register_neurotransmitter("histamine", 111.0f);
    register_neurotransmitter("endocannabinoid", 348.0f);
    register_neurotransmitter("ATP", 507.0f);
    register_neurotransmitter("melatonin", 232.0f);
    register_neurotransmitter("Mg2+", 24.0f);
    register_neurotransmitter("nicotine", 162.0f);
    register_neurotransmitter("capsaicin", 305.0f);
    // Дрозофильные NT (добавлены динамически — БЕЗ смены sizeof(Segment)/BION)
    register_neurotransmitter("octopamine", 153.0f);  // C8H11NO2
    register_neurotransmitter("tyramine", 137.0f);    // C8H11NO
    // Нейропептиды личинки дрозофилы (#153) — массы приблизительные (Да), точные — в справочниках Фазы 1.
    register_neurotransmitter("NPF", 4400.0f);       // neuropeptide F (~36 aa)
    register_neurotransmitter("Dms", 1187.0f);       // myosuppressin (TDVDHVFLRFamide)
    register_neurotransmitter("Hugin-PK", 1069.0f);  // pyrokinin-2
    register_neurotransmitter("CRZ", 1369.0f);       // corazonin
    register_neurotransmitter("CAPA-1", 1394.0f);    // periviscerokinin-1
    register_neurotransmitter("CAPA-2", 1173.0f);    // periviscerokinin-2
    register_neurotransmitter("DH44", 3540.0f);      // diuretic hormone 44
    register_neurotransmitter("DH31", 3460.0f);      // diuretic hormone 31
    register_neurotransmitter("DILP2", 6300.0f);     // insulin-like peptide 2
    register_neurotransmitter("DILP3", 6200.0f);     // insulin-like peptide 3
    register_neurotransmitter("DILP5", 6400.0f);     // insulin-like peptide 5
    register_neurotransmitter("PTTH", 2240.0f);      // prothoracicotropic hormone
    register_neurotransmitter("EH", 7000.0f);        // eclosion hormone
    register_neurotransmitter("ITP", 4550.0f);       // ion transport peptide
    g_nt_count = nt_registered;
    soa_storage_sync();
}

void nt_storage_reset(void) {
    memset(nt_fallback, 0, nt_fallback_cap * sizeof(float));
    g_nt_storage = nt_fallback;
    g_nt_count = NT_COUNT;
    soa_storage_sync();
}

void nt_storage_clear_fallback(void) {
    memset(nt_fallback, 0, nt_fallback_cap * sizeof(float));
}

void mod_storage_reset(void) {
    g_mod_storage = mod_fallback;
    soa_storage_sync();
}

void gene_storage_reset(void) {
    g_gene_storage = gene_fallback;
    soa_storage_sync();
}
