// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.
//
// Таблицы и регистрация генных правил + интерпретатор gene_rule_sum.

#include "gene_interface.h"

GeneRule   gene_rule_table[MAX_GENES];
GeneModMap gene_mod_map[MAX_GENES];

extern "C" void register_gene_rule(const GeneRule* r) {
    if (!r || r->gene_id >= MAX_GENES) return;
    gene_rule_table[r->gene_id] = *r;
}

extern "C" void register_gene_mod_map(const GeneModMap* m) {
    if (!m || m->n_genes == 0) return;
    uint16_t key = m->gene_ids[0];
    if (key < MAX_GENES) gene_mod_map[key] = *m;
}

// const-чтение activity гена по id (поиск в разреженном пуле).
static float gene_activity_get(const Nucleus* nc, uint32_t gene_id) {
    for (uint16_t i = 0; i < nc->gene_count; i++)
        if (nuc_gene(nc, i).id == gene_id) return nuc_gene(nc, i).activity;
    return 0.0f;
}
static float gene_protein_get(const Nucleus* nc, uint32_t gene_id) {
    for (uint16_t i = 0; i < nc->gene_count; i++)
        if (nuc_gene(nc, i).id == gene_id) return nuc_gene(nc, i).protein;
    return 0.0f;
}

float gene_mod_protein(const GeneModMap* m, const Nucleus* nc) {
    float p = 0.0f;
    for (uint8_t j = 0; j < m->n_genes; j++)
        p += m->gene_weights[j] * gene_protein_get(nc, m->gene_ids[j]);
    return p;
}

static float gene_factor_value(uint8_t factor_id, const Nucleus* nc, float nfat) {
    switch (factor_id) {
        case GENE_FACTOR_PCREB:      return nc->pcreb_level;
        case GENE_FACTOR_ERK:        return nc->erk_level;
        case GENE_FACTOR_NFKB:       return nc->nfkb_level;
        case GENE_FACTOR_MTORC1:     return nc->mtorc1_level;
        case GENE_FACTOR_AMINO_ACID: return nc->amino_acid_level;
        case GENE_FACTOR_NFAT:       return nfat;
        default: return 0.0f;
    }
}

float gene_rule_sum(const GeneRule* r, const Nucleus* nc, float nfat) {
    float sum = r->offset;
    for (uint8_t i = 0; i < r->n_inputs; i++) {
        const GeneInput* in = &r->inputs[i];
        float v = 0.0f;
        if (in->src_type == GENE_SRC_GENE) {
            v = gene_activity_get(nc, in->src_id);
        } else if (in->src_type == GENE_SRC_FACTOR) {
            v = gene_factor_value(in->src_id, nc, nfat);
        }
        sum += in->weight * v;
    }
    return sum;
}

// Фаза 1: применить правила ко всем генам пула (порядок по gene_id — зависимости
// ген→ген с источником меньшего id корректны). Clamp [0,1] после.
// rate — first-order rate (s⁻¹): activity += (sum−activity)·(1−exp(−rate·dt)).
void run_gene_phase1(Nucleus* nc, float nfat, float dt_consol) {
    for (uint16_t i = 0; i < nc->gene_count; i++) {
        uint16_t g = nuc_gene(nc, i).id;
        if (g >= MAX_GENES) continue;
        const GeneRule* r = &gene_rule_table[g];
        if (r->rate == 0.0f) continue;
        float sum = gene_rule_sum(r, nc, nfat);
        float alpha = 1.0f - expf(-r->rate * dt_consol);
        GENE_ACT(nc, g) += (sum - GENE_ACT(nc, g)) * alpha;
    }
    for (uint16_t i = 0; i < nc->gene_count; i++) {
        float* a = &nuc_gene(nc, i).activity;
        if (*a < 0.0f) *a = 0.0f;
        if (*a > 1.0f) *a = 1.0f;
    }
}
