// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.

// test_nap_tadpole.cpp — верификация NaP-tadpole (mod 195) против dIN INaP.
// Svensson 2017 (J Neurophysiol 118:121): dIN INaP активируется выше −40 мВ, пик ~0 мВ
// → V½≈−25 мВ (НЕ Nav1.6 Mes V V½=−58.7). Без инактивации (persistent), Po=1.6%.

#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>
#include <cmath>
#include "modifier_helpers.h"

extern double nap_tadpole_current(Modifier* m, Segment* s, float dt, const SoAStorage* st);

static uint32_t g_test_mod_off = 0;
static Segment make_seg(float V) {
    Segment s = {}; s.mod_offset = g_test_mod_off; g_test_mod_off += 4;
    s.V_m = V;
    s.intra_ions[ION_NA] = 15.0f; s.extra_ions[ION_NA] = 140.0f;  // мМ
    s.intra_ions[ION_K]  = 140.0f; s.extra_ions[ION_K]  = 4.0f;
    s.radius = 5.64f; s.length = 10.0f; s.segment_type = 1;
    seg_modifier(&s, 0).type = MOD_NAP_TADPOLE;
    seg_modifier(&s, 0).density = 1.0f;
    seg_modifier(&s, 0).state[3] = 20.8f;   // γ (пС, Nav1.2 Ben-Shalom 2017)
    seg_modifier(&s, 0).state[5] = 0.21f;   // Po (persistent-фракция, Svensson 2017 INaP/INaT=0.21)
    s.modifier_count = 1;
    return s;
}

TEST_CASE("NaP-tadpole: m_inf активация (V½=−30, Svensson dIN)", "[nap-tadpole]") {
    REQUIRE(nap_tad_m_inf(-30.0f) == Approx(0.5f).epsilon(1e-3));    // V½
    REQUIRE(nap_tad_m_inf(-10.0f) == Approx(0.965f).margin(0.01f));  // активирован (пик ~0 мВ)
    REQUIRE(nap_tad_m_inf(-51.0f) == Approx(0.029f).margin(0.003f)); // закрыт на покое (НЕ Nav1.6)
    // Контраст с Nav1.6 (V½=−58.7): на покое −51 Nav1.6 NaP открыт ~78%, а dIN-NaP — закрыт.
    REQUIRE(nap_tad_m_inf(-51.0f) < nap_m_inf(-51.0f));
}

TEST_CASE("NaP-tadpole: persistent — γ/Po не меняются (нет h-инактивации)", "[nap-tadpole]") {
    Segment s = make_seg(-60.0f);
    for (int t = 0; t < 200; t++) {
        s.V_m = (t % 2 == 0) ? -10.0f : -60.0f;
        nap_tadpole_current(&seg_modifier(&s, 0), &s, 0.01f, &g_soa);
    }
    REQUIRE(seg_modifier(&s, 0).state[3] == Approx(20.8f).epsilon(1e-4));   // γ
    REQUIRE(seg_modifier(&s, 0).state[5] == Approx(0.21f).epsilon(1e-4));   // Po (Svensson 2017 INaP/INaT=0.21)
}

TEST_CASE("NaP-tadpole: default persistent-фракция = 21% (Svensson 2017)", "[nap-tadpole]") {
    // state[5]=0 → используется NAP_TAD_PERSIST_FRAC. Должен совпадать с явным Svensson 0.21.
    Segment sDef = make_seg(-40.0f); seg_modifier(&sDef, 0).state[5] = 0.0f;   // default → #define
    Segment sRef = make_seg(-40.0f); seg_modifier(&sRef, 0).state[5] = 0.21f;  // explicit Svensson
    for (int t = 0; t < 1000; t++) {
        nap_tadpole_current(&seg_modifier(&sDef, 0), &sDef, 0.05f, &g_soa);
        nap_tadpole_current(&seg_modifier(&sRef, 0), &sRef, 0.05f, &g_soa);
    }
    double I_def = nap_tadpole_current(&seg_modifier(&sDef, 0), &sDef, 0.05f, &g_soa);
    double I_ref = nap_tadpole_current(&seg_modifier(&sRef, 0), &sRef, 0.05f, &g_soa);
    REQUIRE(I_def == Approx(I_ref).epsilon(1e-3));
}

TEST_CASE("NaP-tadpole: динамика — m-гейт релаксирует к m_inf (tau=5 мс)", "[nap-tadpole]") {
    Segment s = make_seg(-10.0f);  // деполяризация → m_inf ≈ 0.924
    seg_modifier(&s, 0).state[0] = 0.0f;  // m=0 старт
    for (int t = 0; t < 1000; t++) {  // 1000 × 0.05 мс = 50 мс >> 5·tau
        nap_tadpole_current(&seg_modifier(&s, 0), &s, 0.05f, &g_soa);
    }
    REQUIRE(seg_modifier(&s, 0).state[0] == Approx(nap_tad_m_inf(-10.0f)).margin(0.02f));  // m → m_inf
}

TEST_CASE("NaP-tadpole: m-активация растёт с деполяризацией (persistent)", "[nap-tadpole]") {
    Segment sA = make_seg(-60.0f);
    Segment sB = make_seg(-20.0f);
    for (int t = 0; t < 1000; t++) {  // релаксация m к m_inf (τ=5мс)
        nap_tadpole_current(&seg_modifier(&sA, 0), &sA, 0.05f, &g_soa);
        nap_tadpole_current(&seg_modifier(&sB, 0), &sB, 0.05f, &g_soa);
    }
    // m-гейт активируется при деполяризации: m(−20) > m(−60).
    // Ток (I-V) не монотонен из-за slow-inactivation (Fleidervish & Gutnick 1996) + GHK-выпрямления.
    REQUIRE(seg_modifier(&sB, 0).state[0] > seg_modifier(&sA, 0).state[0]);
}
