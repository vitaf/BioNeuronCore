// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.
//
// Тесты нейропептидных метаботропных GPCR-рецепторов личинки дрозофилы (#153).
// Gi/o-рецепторы (NPFR/DmsR1/DmsR2) → Gβγ → GIRK (Kir3) — гиперполяризующий K⁺-ток.

#define CATCH_CONFIG_MAIN
#include "catch2/catch.hpp"
#include "types.h"
#include "modifier_helpers.h"
#include "modifier_interface.h"
#include <cmath>

// Настроить постсегмент с Gi-рецептором и лигандом (пептидом) в щели.
static void setup_gi_receptor(Segment& post, uint8_t mod_type, int nt_idx) {
    memset(&post, 0, sizeof(post));
    post.V_m = -55.0f;  // деполяризованный покой — GIRK (K⁺-эффлюкс) должен гиперполяризовать
    post.intra_ions[ION_NA] = 10.0f;  post.extra_ions[ION_NA] = 140.0f;
    post.intra_ions[ION_K]  = 140.0f; post.extra_ions[ION_K]  = 4.0f;
    post.intra_ions[ION_CL] = 10.0f;  post.extra_ions[ION_CL] = 120.0f;
    post.length = 100.0f; post.radius = 10.0f;
    seg_neuro_nt(&post, nt_idx) = 1.0f;  // лиганд (NPF/Dms) в щели
    seg_modifier(&post, 0) = {mod_type, {0,0,0}, 1.0f, {0.0f}, 0, 0, {0,0}};
    post.modifier_count = 1;
}

static float gi_current_after(uint8_t mod_type, int nt_idx) {
    Segment post;
    setup_gi_receptor(post, mod_type, nt_idx);
    // Прогнать ~300 мс, чтобы G-белковая активация r поднялась (τ_act=70 мс).
    for (int t = 0; t < 3000; t++)
        biological_library[mod_type](&seg_modifier(&post, 0), &post, 0.1f, &g_soa);
    return biological_library[mod_type](&seg_modifier(&post, 0), &post, 0.1f, &g_soa);
}

TEST_CASE("NPFR: NPF → Gi → GIRK K⁺-ток (I < 0)", "[neuropeptide_gpcr]") {
    init_biological_library();
    float I = gi_current_after(MOD_NPFR, NT_NPF);
    REQUIRE(I < -0.1f);  // отрицательный (K⁺-эффлюкс), нетривиальный
}

TEST_CASE("DmsR1: Dms → Gi → GIRK K⁺-ток (I < 0)", "[neuropeptide_gpcr]") {
    init_biological_library();
    float I = gi_current_after(MOD_DMSR1, NT_DMS);
    REQUIRE(I < -0.1f);
}

TEST_CASE("DmsR2: Dms → Gi → GIRK K⁺-ток (I < 0)", "[neuropeptide_gpcr]") {
    init_biological_library();
    float I = gi_current_after(MOD_DMSR2, NT_DMS);
    REQUIRE(I < -0.1f);
}

TEST_CASE("Gi-рецепторы без лиганда → нет тока", "[neuropeptide_gpcr]") {
    init_biological_library();
    Segment post;
    setup_gi_receptor(post, MOD_NPFR, NT_NPF);
    seg_neuro_nt(&post, NT_NPF) = 0.0f;  // убрать лиганд
    float I = biological_library[MOD_NPFR](&seg_modifier(&post, 0), &post, 0.1f, &g_soa);
    REQUIRE(I == Approx(0.0f).margin(1e-6));
}

// ── Gq-рецепторы: сигнальные (return 0), питают пул IP3/DAG (MOD_PLC_IP3_DAG) ──
static float gq_pool_dag(uint8_t mod_type, int nt_idx) {
    Segment post = {};
    post.V_m = -65.0f;
    post.intra_ions[ION_NA] = 10.0f; post.extra_ions[ION_NA] = 140.0f;
    post.intra_ions[ION_K] = 140.0f;  post.extra_ions[ION_K] = 4.0f;
    post.intra_ions[ION_CL] = 10.0f;  post.extra_ions[ION_CL] = 120.0f;
    post.length = 100.0f; post.radius = 10.0f;
    seg_neuro_nt(&post, nt_idx) = 1.0f;  // лиганд (CRZ/Hugin-PK/CAPA-1)

    seg_modifier(&post, 0).type = MOD_PLC_IP3_DAG;  // пул
    seg_modifier(&post, 0).density = 1.0f;
    seg_modifier(&post, 1).type = mod_type;         // Gq-рецептор
    seg_modifier(&post, 1).density = 1.0f;
    post.modifier_count = 2;

    for (int t = 0; t < 3000; t++) {
        biological_library[mod_type](&seg_modifier(&post, 1), &post, 0.1f, &g_soa);       // gq_signal → state[0]
        biological_library[MOD_PLC_IP3_DAG](&seg_modifier(&post, 0), &post, 0.1f, &g_soa); // пул агрегирует → DAG
    }
    return seg_modifier(&post, 0).state[1];  // DAG (норм.)
}

TEST_CASE("CrzR: CRZ → Gq → пул IP3/DAG (DAG растёт)", "[neuropeptide_gpcr]") {
    init_biological_library();
    REQUIRE(gq_pool_dag(MOD_CRZR, NT_CRZ) > 0.0f);
}

TEST_CASE("PK2-R1: Hugin-PK → Gq → DAG растёт", "[neuropeptide_gpcr]") {
    init_biological_library();
    REQUIRE(gq_pool_dag(MOD_PK2R1, NT_HUGIN_PK) > 0.0f);
}

TEST_CASE("PK2-R2: Hugin-PK → Gq → DAG растёт", "[neuropeptide_gpcr]") {
    init_biological_library();
    REQUIRE(gq_pool_dag(MOD_PK2R2, NT_HUGIN_PK) > 0.0f);
}

TEST_CASE("CapaR: CAPA-1 → Gq → DAG растёт", "[neuropeptide_gpcr]") {
    init_biological_library();
    REQUIRE(gq_pool_dag(MOD_CAPAR, NT_CAPA1) > 0.0f);
}

// ── Gs-рецепторы: сигнальные (return 0), питают пул cAMP (MOD_CAMP_PKA) ──
static float gs_pool_camp(uint8_t mod_type, int nt_idx) {
    Segment post = {};
    post.V_m = -65.0f;
    post.intra_ions[ION_NA] = 10.0f; post.extra_ions[ION_NA] = 140.0f;
    post.intra_ions[ION_K] = 140.0f;  post.extra_ions[ION_K] = 4.0f;
    post.intra_ions[ION_CL] = 10.0f;  post.extra_ions[ION_CL] = 120.0f;
    post.length = 100.0f; post.radius = 10.0f;
    post.ATP_level = 1.0f;  // 1 мМ ATP (AC: ATP→cAMP, иначе f_atp=0)
    seg_neuro_nt(&post, nt_idx) = 1.0f;  // лиганд (DH44/DH31)

    seg_modifier(&post, 0).type = MOD_CAMP_PKA;  // пул
    seg_modifier(&post, 0).density = 1.0f;
    seg_modifier(&post, 1).type = mod_type;      // Gs-рецептор
    seg_modifier(&post, 1).density = 1.0f;
    post.modifier_count = 2;

    for (int t = 0; t < 50000; t++) {  // cAMP-равновесие ~5 с (PDE τ~2с)
        biological_library[mod_type](&seg_modifier(&post, 1), &post, 0.1f, &g_soa);     // gs_camp_signal
        biological_library[MOD_CAMP_PKA](&seg_modifier(&post, 0), &post, 0.1f, &g_soa); // пул агрегирует → cAMP
    }
    return seg_modifier(&post, 0).state[0];  // [cAMP] µM
}

TEST_CASE("DH44-R1: DH44 → Gs → пул cAMP (cAMP растёт)", "[neuropeptide_gpcr]") {
    init_biological_library();
    REQUIRE(gs_pool_camp(MOD_DH44R1, NT_DH44) > 0.1f);  // выше базального CAMP_BASAL_UM=0.1
}

TEST_CASE("DH44-R2: DH44 → Gs → cAMP растёт", "[neuropeptide_gpcr]") {
    init_biological_library();
    REQUIRE(gs_pool_camp(MOD_DH44R2, NT_DH44) > 0.1f);
}

TEST_CASE("DH31-R: DH31 → Gs → cAMP растёт", "[neuropeptide_gpcr]") {
    init_biological_library();
    REQUIRE(gs_pool_camp(MOD_DH31R, NT_DH31) > 0.1f);
}

// ── Рецепторные гуанилатциклазы: сигнальные (return 0), питают пул cGMP (MOD_CGMP_PKG) ──
static float gc_pool_cgmp(uint8_t mod_type, int nt_idx) {
    Segment post = {};
    post.V_m = -65.0f;
    post.intra_ions[ION_NA] = 10.0f; post.extra_ions[ION_NA] = 140.0f;
    post.intra_ions[ION_K] = 140.0f;  post.extra_ions[ION_K] = 4.0f;
    post.intra_ions[ION_CL] = 10.0f;  post.extra_ions[ION_CL] = 120.0f;
    post.length = 100.0f; post.radius = 10.0f;
    post.ATP_level = 1.0f;  // GTP ~ ATP через NDPK
    seg_neuro_nt(&post, nt_idx) = 1.0f;  // лиганд (EH/ITP)

    seg_modifier(&post, 0).type = MOD_CGMP_PKG;  // пул
    seg_modifier(&post, 0).density = 1.0f;
    seg_modifier(&post, 1).type = mod_type;      // GC-рецептор
    seg_modifier(&post, 1).density = 1.0f;
    post.modifier_count = 2;

    for (int t = 0; t < 50000; t++) {
        biological_library[mod_type](&seg_modifier(&post, 1), &post, 0.1f, &g_soa);     // gc_cgmp_signal
        biological_library[MOD_CGMP_PKG](&seg_modifier(&post, 0), &post, 0.1f, &g_soa); // пул → cGMP
    }
    return seg_modifier(&post, 0).state[0];  // [cGMP] µM
}

TEST_CASE("EHR: EH → GC → cGMP (cGMP растёт)", "[neuropeptide_gpcr]") {
    init_biological_library();
    REQUIRE(gc_pool_cgmp(MOD_EHR, NT_EH) > 0.01f);  // выше CGMP_BASAL_UM=0.01
}

TEST_CASE("ITPR: ITP → GC → cGMP (cGMP растёт)", "[neuropeptide_gpcr]") {
    init_biological_library();
    REQUIRE(gc_pool_cgmp(MOD_ITPR, NT_ITP) > 0.01f);
}

// ── RTK (рецепторные тирозин-киназы): медленный (мин) каскад ──
static float rtk_state(uint8_t mod_type, int nt_idx, int state_idx) {
    Segment post = {};
    post.V_m = -65.0f;
    post.intra_ions[ION_NA] = 10.0f; post.extra_ions[ION_NA] = 140.0f;
    post.intra_ions[ION_K] = 140.0f;  post.extra_ions[ION_K] = 4.0f;
    post.intra_ions[ION_CL] = 10.0f;  post.extra_ions[ION_CL] = 120.0f;
    post.length = 100.0f; post.radius = 10.0f;
    seg_neuro_nt(&post, nt_idx) = 1.0f;  // лиганд (DILP2/PTTH)
    seg_modifier(&post, 0).type = mod_type;
    seg_modifier(&post, 0).density = 1.0f;
    post.modifier_count = 1;
    for (int t = 0; t < 600000; t++)  // 60 с: RTK (τ5с) + киназа (τ30с)
        biological_library[mod_type](&seg_modifier(&post, 0), &post, 0.1f, &g_soa);
    return seg_modifier(&post, 0).state[state_idx];
}

TEST_CASE("InR: DILP2 → RTK-аутофосф. + фосфо-Akt", "[neuropeptide_gpcr]") {
    init_biological_library();
    REQUIRE(rtk_state(MOD_INR, NT_DILP2, 0) > 0.3f);  // RTK-аутофосфорилирование
    REQUIRE(rtk_state(MOD_INR, NT_DILP2, 1) > 0.3f);  // фосфо-Akt (через PI3K)
}

TEST_CASE("Torso: PTTH → RTK-аутофосф. + фосфо-ERK", "[neuropeptide_gpcr]") {
    init_biological_library();
    REQUIRE(rtk_state(MOD_TORSO, NT_PTTH, 0) > 0.3f);
    REQUIRE(rtk_state(MOD_TORSO, NT_PTTH, 1) > 0.3f);  // фосфо-ERK (через Ras/MAPK)
}
