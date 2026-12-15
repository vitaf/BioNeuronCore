// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.
//
// Builtin-набор генных правил (68 генов) + gene_to_mod. Перенос 1:1 из
// consolidation.cpp (фаза 1 + gene_to_mod) в декларативные данные.

#include "gene_interface.h"

// Хелперы построения входов правила.
static GeneInput fin(uint8_t factor, float w) {
    GeneInput in{};
    in.src_type = GENE_SRC_FACTOR;
    in.src_id   = factor;
    in.weight   = w;
    return in;
}
static GeneInput gin(uint16_t gene, float w) {
    GeneInput in{};
    in.src_type = GENE_SRC_GENE;
    in.src_id   = (uint8_t)gene;
    in.weight   = w;
    return in;
}

static void add_rule(uint16_t gid, float rate, float offset, uint8_t n,
                     GeneInput i0 = {}, GeneInput i1 = {}, GeneInput i2 = {}, GeneInput i3 = {}) {
    GeneRule r{};
    r.gene_id = gid;
    r.rate    = rate;
    r.offset  = offset;
    r.n_inputs = n;
    r.inputs[0] = i0; r.inputs[1] = i1; r.inputs[2] = i2; r.inputs[3] = i3;
    register_gene_rule(&r);
}

static void add_mod(uint16_t mod, uint16_t g0, uint16_t g1, float w0, float w1, uint8_t n) {
    GeneModMap m{};
    m.mod_type = mod;
    m.n_genes  = n;
    m.gene_ids[0] = g0; m.gene_ids[1] = g1;
    m.gene_weights[0] = w0; m.gene_weights[1] = w1;
    register_gene_mod_map(&m);
}

void gene_builtin_register(void) {
    // ── Пластичность (0-19) ────────────────────────────────────────────
    add_rule(GENE_CREB,    0.002f, 0.0f, 1, fin(GENE_FACTOR_PCREB, 0.1f));
    add_rule(GENE_CFOS,    0.01f,  0.0f, 1, fin(GENE_FACTOR_PCREB, 0.5f));
    add_rule(GENE_ZIF268,  0.01f,  0.0f, 1, fin(GENE_FACTOR_NFKB, 0.5f));
    add_rule(GENE_ARC,     0.01f,  0.0f, 2, fin(GENE_FACTOR_PCREB, 0.4f), fin(GENE_FACTOR_ERK, 0.4f));
    add_rule(GENE_BDNF,    0.01f,  0.0f, 2, fin(GENE_FACTOR_PCREB, 0.6f), fin(GENE_FACTOR_ERK, 0.3f));
    add_rule(GENE_COFILIN, 0.008f, 0.0f, 1, fin(GENE_FACTOR_ERK, 0.4f));
    add_rule(GENE_MMP9,    0.005f, 0.0f, 2, fin(GENE_FACTOR_ERK, 0.3f), fin(GENE_FACTOR_NFKB, 0.3f));
    add_rule(GENE_TIMP,    0.005f, 0.3f, 1, gin(GENE_MMP9, -0.3f));
    add_rule(GENE_GLUR1,   0.005f, 0.0f, 1, gin(GENE_CFOS, 0.3f));
    add_rule(GENE_GLUR2,   0.005f, 0.0f, 1, gin(GENE_CFOS, 0.25f));
    add_rule(GENE_PSD95,   0.005f, 0.0f, 1, gin(GENE_ARC, 0.3f));
    add_rule(GENE_NEUREXIN, 0.004f, 0.0f, 1, gin(GENE_BDNF, 0.2f));
    add_rule(GENE_NEUROLIGIN, 0.004f, 0.0f, 1, gin(GENE_BDNF, 0.2f));
    add_rule(GENE_DYNAMIN, 0.003f, 0.0f, 1, fin(GENE_FACTOR_PCREB, 0.2f));
    add_rule(GENE_CLATHRIN, 0.003f, 0.0f, 1, fin(GENE_FACTOR_PCREB, 0.2f));
    add_rule(GENE_INTEGRINB3, 0.003f, 0.0f, 1, gin(GENE_MMP9, 0.15f));
    add_rule(GENE_TRKB,    0.004f, 0.0f, 1, gin(GENE_BDNF, 0.15f));
    add_rule(GENE_MTOR,    0.003f, 0.0f, 1, fin(GENE_FACTOR_AMINO_ACID, 0.3f));
    add_rule(GENE_S6K1,    0.005f, 0.0f, 1, fin(GENE_FACTOR_MTORC1, 0.3f));
    add_rule(GENE_4EBP,    0.005f, 0.0f, 1, fin(GENE_FACTOR_MTORC1, 0.25f));

    // ── Транскрипционные факторы (20-25) ───────────────────────────────
    add_rule(GENE_TF_LHX3,  0.003f, 0.0f, 1, fin(GENE_FACTOR_PCREB, 0.15f));
    add_rule(GENE_TF_ISLET1,0.003f, 0.0f, 1, fin(GENE_FACTOR_PCREB, 0.12f));
    add_rule(GENE_TF_PAX2,  0.003f, 0.0f, 1, fin(GENE_FACTOR_PCREB, 0.08f));
    add_rule(GENE_TF_BRN3A, 0.003f, 0.0f, 1, fin(GENE_FACTOR_PCREB, 0.10f));
    add_rule(GENE_TF_MNX1,  0.003f, 0.0f, 1, fin(GENE_FACTOR_PCREB, 0.10f));
    add_rule(GENE_TF_LMX1B, 0.003f, 0.0f, 1, fin(GENE_FACTOR_PCREB, 0.08f));

    // ── TFs → ионные каналы (26-35) ────────────────────────────────────
    add_rule(GENE_SCN1A,  0.005f, 0.0f, 3, gin(GENE_TF_LHX3, 0.4f), gin(GENE_TF_BRN3A, 0.3f), gin(GENE_TF_ISLET1, 0.3f));
    add_rule(GENE_KCND2,  0.005f, 0.0f, 2, gin(GENE_TF_LHX3, 0.5f), gin(GENE_TF_MNX1, 0.3f));
    add_rule(GENE_KCNQ2,  0.005f, 0.0f, 2, gin(GENE_TF_PAX2, 0.3f), gin(GENE_TF_LMX1B, 0.4f));
    add_rule(GENE_KCNQ3,  0.005f, 0.0f, 2, gin(GENE_TF_PAX2, 0.2f), gin(GENE_TF_LMX1B, 0.3f));
    add_rule(GENE_CACNA1G,0.005f, 0.0f, 2, gin(GENE_TF_ISLET1, 0.5f), gin(GENE_TF_LHX3, 0.3f));
    add_rule(GENE_HCN1,   0.005f, 0.0f, 2, gin(GENE_TF_ISLET1, 0.4f), fin(GENE_FACTOR_NFAT, 0.5f));
    add_rule(GENE_HCN2,   0.005f, 0.0f, 2, gin(GENE_TF_ISLET1, 0.5f), fin(GENE_FACTOR_NFAT, 0.5f));
    add_rule(GENE_KCNJ2,  0.005f, 0.0f, 1, gin(GENE_TF_PAX2, 0.4f));
    add_rule(GENE_KCNK2,  0.005f, 0.0f, 2, gin(GENE_TF_BRN3A, 0.3f), gin(GENE_TF_PAX2, 0.3f));
    add_rule(GENE_KCNMA1, 0.005f, 0.0f, 2, gin(GENE_TF_MNX1, 0.4f), gin(GENE_TF_LHX3, 0.3f));

    // ── Везикулярные гены (36-45) ──────────────────────────────────────
    add_rule(GENE_SYN1,   0.003f, 0.0f, 1, fin(GENE_FACTOR_PCREB, 0.6f));
    add_rule(GENE_VAMP2,  0.003f, 0.3f, 1, fin(GENE_FACTOR_PCREB, 0.4f));
    add_rule(GENE_SNAP25, 0.003f, 0.3f, 1, fin(GENE_FACTOR_PCREB, 0.4f));
    add_rule(GENE_STX1A,  0.003f, 0.3f, 1, fin(GENE_FACTOR_PCREB, 0.4f));
    add_rule(GENE_SYT1,   0.003f, 0.0f, 1, fin(GENE_FACTOR_PCREB, 0.5f));
    add_rule(GENE_SYT7,   0.003f, 0.0f, 1, fin(GENE_FACTOR_PCREB, 0.3f));
    add_rule(GENE_UNC13A, 0.003f, 0.0f, 1, fin(GENE_FACTOR_PCREB, 0.5f));
    add_rule(GENE_RIMS1,  0.003f, 0.0f, 1, fin(GENE_FACTOR_PCREB, 0.4f));
    add_rule(GENE_CPLX1,  0.003f, 0.2f, 1, fin(GENE_FACTOR_PCREB, 0.3f));
    add_rule(GENE_KCNT1,  0.005f, 0.0f, 3, fin(GENE_FACTOR_PCREB, 0.5f), gin(GENE_TF_LHX3, 0.2f), gin(GENE_TF_ISLET1, 0.3f));

    // ── Изоформы #8 (46-56) ────────────────────────────────────────────
    add_rule(GENE_CACNA1H, 0.005f, 0.0f, 2, gin(GENE_TF_ISLET1, 0.5f), gin(GENE_TF_LHX3, 0.3f));
    add_rule(GENE_KCND3,   0.005f, 0.0f, 2, gin(GENE_TF_LHX3, 0.5f), gin(GENE_TF_MNX1, 0.3f));
    add_rule(GENE_KCNC2,   0.005f, 0.0f, 2, gin(GENE_TF_LHX3, 0.4f), gin(GENE_TF_ISLET1, 0.4f));
    add_rule(GENE_KCNC3,   0.005f, 0.0f, 2, gin(GENE_TF_LHX3, 0.4f), gin(GENE_TF_ISLET1, 0.4f));
    add_rule(GENE_KCNB2,   0.005f, 0.0f, 2, gin(GENE_TF_LHX3, 0.4f), gin(GENE_TF_MNX1, 0.3f));
    add_rule(GENE_KCNA4,   0.005f, 0.0f, 2, gin(GENE_TF_BRN3A, 0.3f), gin(GENE_TF_PAX2, 0.3f));
    add_rule(GENE_KCNA6,   0.005f, 0.0f, 2, gin(GENE_TF_BRN3A, 0.3f), gin(GENE_TF_PAX2, 0.3f));
    add_rule(GENE_KCNJ12,  0.005f, 0.0f, 1, gin(GENE_TF_PAX2, 0.4f));
    add_rule(GENE_KCNN4,   0.005f, 0.0f, 1, gin(GENE_TF_ISLET1, 0.4f));
    add_rule(GENE_TRPC3,   0.005f, 0.0f, 2, gin(GENE_TF_ISLET1, 0.3f), gin(GENE_TF_BRN3A, 0.3f));
    add_rule(GENE_TRPM7,   0.005f, 0.0f, 1, gin(GENE_TF_ISLET1, 0.3f));

    // ── Синаптогенез (57-63) ───────────────────────────────────────────
    add_rule(GENE_STARGAZIN, 0.005f, 0.0f, 1, fin(GENE_FACTOR_PCREB, 0.4f));
    add_rule(GENE_SAP97,     0.005f, 0.0f, 1, fin(GENE_FACTOR_PCREB, 0.4f));
    add_rule(GENE_NCAD,      0.004f, 0.0f, 1, gin(GENE_BDNF, 0.3f));
    add_rule(GENE_EPHRINB,   0.003f, 0.0f, 1, fin(GENE_FACTOR_PCREB, 0.2f));
    add_rule(GENE_EPHB,      0.003f, 0.0f, 1, fin(GENE_FACTOR_PCREB, 0.2f));
    add_rule(GENE_LRRTM2,    0.004f, 0.0f, 1, gin(GENE_BDNF, 0.25f));
    add_rule(GENE_NLGN1,     0.004f, 0.0f, 1, gin(GENE_BDNF, 0.25f));

    // ── Рост отростков (64-67) ─────────────────────────────────────────
    add_rule(GENE_DCC,    0.004f, 0.0f, 1, gin(GENE_BDNF, 0.2f));
    add_rule(GENE_NRP1,   0.004f, 0.0f, 1, gin(GENE_BDNF, 0.2f));
    add_rule(GENE_PLXNA4, 0.004f, 0.0f, 1, gin(GENE_BDNF, 0.15f));
    add_rule(GENE_ARP23,  0.004f, 0.0f, 1, gin(GENE_BDNF, 0.25f));

    // ── gene_to_mod: protein_level → modifier.density ──────────────────
    add_mod(199, GENE_SCN1A,  0, 1.0f, 0.0f, 1);   // Nav1.1
    add_mod(85,  GENE_KCND2,  0, 1.0f, 0.0f, 1);   // Kv4.2
    add_mod(112, GENE_KCNQ2, GENE_KCNQ3, 0.5f, 0.5f, 2); // Kv7 (KCNQ2+KCNQ3 среднее)
    add_mod(200, GENE_CACNA1G, 0, 1.0f, 0.0f, 1);  // Cav3.1
    add_mod(129, GENE_HCN1, GENE_HCN2, 0.5f, 0.5f, 2);    // HCN (HCN1+HCN2 среднее)
    add_mod(106, GENE_KCNJ2,  0, 1.0f, 0.0f, 1);   // Kir2.1
    add_mod(107, GENE_KCNK2,  0, 1.0f, 0.0f, 1);   // K2P (TREK-1)
    add_mod(104, GENE_KCNMA1, 0, 1.0f, 0.0f, 1);   // BK
    add_mod(121, GENE_KCNT1,  0, 1.0f, 0.0f, 1);   // KNa
    add_mod(201, GENE_CACNA1H, 0, 1.0f, 0.0f, 1);  // Cav3.2
    add_mod(202, GENE_KCND3,  0, 1.0f, 0.0f, 1);   // Kv4.3
    add_mod(203, GENE_KCNC2,  0, 1.0f, 0.0f, 1);   // Kv3.2
    add_mod(204, GENE_KCNC3,  0, 1.0f, 0.0f, 1);   // Kv3.3
    add_mod(205, GENE_KCNB2,  0, 1.0f, 0.0f, 1);   // Kv2.2
    add_mod(206, GENE_KCNA4,  0, 1.0f, 0.0f, 1);   // Kv1.4
    add_mod(207, GENE_KCNA6,  0, 1.0f, 0.0f, 1);   // Kv1.6
    add_mod(208, GENE_KCNJ12, 0, 1.0f, 0.0f, 1);   // Kir2.2
    add_mod(209, GENE_KCNN4,  0, 1.0f, 0.0f, 1);   // KCa3.1
    add_mod(210, GENE_TRPC3,  0, 1.0f, 0.0f, 1);   // TRPC3
    add_mod(211, GENE_TRPM7,  0, 1.0f, 0.0f, 1);   // TRPM7
}
