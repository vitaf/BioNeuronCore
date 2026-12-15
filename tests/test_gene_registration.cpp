// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.
//
// Тесты динамической регистрации генов: таблицы правил, register API, gene_rule_sum.

#define CATCH_CONFIG_MAIN
#include "catch2/catch.hpp"
#include "gene_interface.h"

TEST_CASE("Gene: register rule fills table", "[gene]") {
    GeneRule r{};
    r.gene_id = 57;
    r.rate = 0.005f;
    r.offset = 0.0f;
    r.n_inputs = 1;
    r.inputs[0].src_type = GENE_SRC_FACTOR;
    r.inputs[0].src_id   = GENE_FACTOR_PCREB;
    r.inputs[0].weight   = 0.4f;
    register_gene_rule(&r);
    REQUIRE(gene_rule_table[57].gene_id == 57);
    REQUIRE(gene_rule_table[57].rate == 0.005f);
    REQUIRE(gene_rule_table[57].inputs[0].weight == 0.4f);
}

TEST_CASE("Gene: rule sum linear combination", "[gene]") {
    Nucleus nc{};
    gene_pool_init(&nc);
    nc.pcreb_level = 0.5f;
    GeneRule r{};
    r.gene_id = 57;
    r.rate = 0.0f;
    r.offset = 0.3f;
    r.n_inputs = 2;
    r.inputs[0].src_type = GENE_SRC_FACTOR;
    r.inputs[0].src_id   = GENE_FACTOR_PCREB;
    r.inputs[0].weight   = 0.4f;
    r.inputs[1].src_type = GENE_SRC_GENE;
    r.inputs[1].src_id   = GENE_CFOS;
    r.inputs[1].weight   = 0.3f;
    GENE_ACT(&nc, GENE_CFOS) = 0.8f;
    float sum = gene_rule_sum(&r, &nc, 0.1f);
    REQUIRE(sum == Approx(0.3f + 0.4f * 0.5f + 0.3f * 0.8f));
}

TEST_CASE("Gene: builtin registers 68 rules", "[gene]") {
    gene_builtin_register();
    int n = 0;
    for (int g = 0; g < MAX_GENES; g++) if (gene_rule_table[g].rate != 0.0f) n++;
    REQUIRE(n == 68);
    REQUIRE(gene_rule_table[GENE_STARGAZIN].inputs[0].weight == 0.4f);
    REQUIRE(gene_mod_map[GENE_KCNQ2].n_genes == 2);
    REQUIRE(gene_mod_map[GENE_KCNQ3].mod_type == 0);
}

TEST_CASE("Gene: phase1 interpreter parity", "[gene]") {
    gene_builtin_register();
    Nucleus nc{};
    gene_pool_init(&nc);
    nc.pcreb_level = 0.6f; nc.erk_level = 0.4f; nc.nfkb_level = 0.3f;
    nc.mtorc1_level = 0.2f; nc.amino_acid_level = 0.5f;
    run_gene_phase1(&nc, 0.1f, 1.0f);
    // STARGAZIN = (pCREB*0.4 − 0)·(1−exp(−rate·dt)) = 0.24·(1−exp(−0.005))
    REQUIRE(GENE_ACT(&nc, GENE_STARGAZIN) == Approx(0.24f * (1.0f - expf(-0.005f))));
    // GLUR1 зависит от CFOS (обновлённого ранее — порядок по gene_id)
    REQUIRE(GENE_ACT(&nc, GENE_GLUR1) > 0.0f);
    // clamp: всё в [0,1]
    REQUIRE(GENE_ACT(&nc, GENE_TIMP) >= 0.0f);
    REQUIRE(GENE_ACT(&nc, GENE_TIMP) <= 1.0f);
}

TEST_CASE("Gene: mod map combination protein", "[gene]") {
    gene_builtin_register();
    Nucleus nc{};
    gene_pool_init(&nc);
    GENE_PROT(&nc, GENE_KCNQ2) = 0.8f;
    GENE_PROT(&nc, GENE_KCNQ3) = 0.4f;
    const GeneModMap* m = &gene_mod_map[GENE_KCNQ2];
    REQUIRE(m->n_genes == 2);
    float protein = gene_mod_protein(m, &nc);
    REQUIRE(protein == Approx(0.5f * 0.8f + 0.5f * 0.4f));
}

TEST_CASE("Gene: pool init includes registered genes", "[gene]") {
    gene_builtin_register();
    Nucleus nc{};
    gene_pool_init(&nc);
    REQUIRE(nc.gene_count == 68);
    // новый ген 100 (id вне GENE_COUNT) — регистрируется и попадает в пул
    GeneRule r{};
    r.gene_id = 100; r.rate = 0.001f;
    register_gene_rule(&r);
    gene_pool_init(&nc);
    REQUIRE(gene_activity_slot(&nc, 100) != nullptr);
    REQUIRE(nc.gene_count == 69);
}
