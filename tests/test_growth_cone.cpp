// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.
//
// Тесты кинетики growth cone (фаза 2): tip_Ca, elongation, branch.

#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>
#include "../include/modifier_helpers.h"
#include "../include/types.h"
#include "../include/kernel_dispatch.h"

TEST_CASE("Growth cone: tip_Ca steady-state", "[growth]") {
    // occ_netrin=0 → насос выкачивает Ca → 0 (τ~50 с при буфере κ=100)
    float ca = 1.0f;
    for (int i = 0; i < 20000; i++) ca = growth_cone_tipca_step(ca, 0.0f, -60.0f, 0.01f);
    REQUIRE(ca < 0.05f);
    // occ_netrin=1 → TRPC3 вток → steady Ca > 0.1 µM (базальный рост)
    ca = 0.0f;
    for (int i = 0; i < 20000; i++) ca = growth_cone_tipca_step(ca, 1.0f, -60.0f, 0.01f);
    REQUIRE(ca > 0.1f);
}

TEST_CASE("Growth cone: elongation bell + retraction", "[growth]") {
    // рост растёт с Ca до оптимума
    REQUIRE(growth_cone_velong(0.15f) > growth_cone_velong(0.05f));
    REQUIRE(growth_cone_velong(0.15f) > 0.0f);
    // высокий Ca → ретракция (Gomez&Spitzer коллапс)
    REQUIRE(growth_cone_velong(0.8f) < 0.0f);
}

TEST_CASE("Growth cone: branch Ca-dependent", "[growth]") {
    REQUIRE(growth_cone_branch(0.3f) > 0.0f);
    REQUIRE(growth_cone_branch(0.0f) == Approx(0.0f));
}

TEST_CASE("Growth cone: steering rotates direction", "[growth]") {
    Vec3 dir = {1.0f, 0.0f, 0.0f};
    Vec3 out = growth_cone_steer(dir, 3.14159f / 2.0f);  // 90°
    REQUIRE(out.x == Approx(0.0f).margin(1e-4f));
    REQUIRE(out.y == Approx(1.0f).margin(1e-4f));
}

TEST_CASE("Growth cone: current integrates length + tip_Ca", "[growth]") {
    Segment s{};
    s.modifier_count = 2;
    seg_modifier(&s, 0).type = MOD_DCC; seg_modifier(&s, 0).state[0] = 1.0f;          // occ_netrin
    seg_modifier(&s, 1).type = MOD_GROWTH_CONE; seg_modifier(&s, 1).state[0] = 0.0f;  // tip_Ca
    s.length = 10.0f;
    s.V_m = -60.0f;
    for (int i = 0; i < 20000; i++) growth_cone_current(&seg_modifier(&s, 1), &s, 0.01f, &g_soa);
    REQUIRE(seg_modifier(&s, 1).state[0] > 0.1f);   // tip_Ca вырос (netrin→TRPC3)
    REQUIRE(seg_modifier(&s, 1).state[4] > 0.0f);   // v_elong > 0 (рост)
    REQUIRE(s.length > 10.0f);                 // length вырос (elongation)
}

TEST_CASE("Growth cone: Sema3A collapse retracts", "[growth]") {
    Segment s{};
    s.modifier_count = 2;
    seg_modifier(&s, 0).type = MOD_PLEXINA4; seg_modifier(&s, 0).state[0] = 1.0f;     // occ_Sema3A
    seg_modifier(&s, 1).type = MOD_GROWTH_CONE; seg_modifier(&s, 1).state[0] = 0.15f; // tip_Ca (оптимум)
    s.length = 10.0f;
    s.V_m = -60.0f;
    growth_cone_current(&seg_modifier(&s, 1), &s, 0.01f, &g_soa);
    REQUIRE(seg_modifier(&s, 1).state[4] < 0.0f);   // v_elong < 0 (коллапс-ретракция)
    REQUIRE(s.length < 10.0f);                 // length уменьшился
}
