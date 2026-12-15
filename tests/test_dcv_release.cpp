// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.
//
// Тест DCV-выброса нейропептидов (синаптотагмин-7): медленный/градуированный выброс
// из плотных везикул — в отличие от Syt1 (быстрый вероятностный квант).

#define CATCH_CONFIG_MAIN
#include "catch2/catch.hpp"
#include "run_tick_common.h"
#include <cmath>

TEST_CASE("DCV release: no Ca2+ → no release", "[dcv_release]") {
    float pool = 100.0f;
    float r = dcv_release(0.0f, pool, 0.1f);
    REQUIRE(r == 0.0f);
    REQUIRE(pool == 100.0f);
}

TEST_CASE("DCV release: high Ca2+ releases graded, not quantum", "[dcv_release]") {
    float pool = 100.0f;
    float r = dcv_release(10.0f, pool, 0.1f);  // 10 µM, выше Kd=2µM
    REQUIRE(r > 0.0f);
    REQUIRE(r < 1.0f);                          // НЕ мгновенный квант (Syt1 — полный)
    REQUIRE(pool == Approx(100.0f - r));        // пул уменьшился ровно на r
}

TEST_CASE("DCV release: higher Ca2+ → more release (monotonic)", "[dcv_release]") {
    float pool_low = 100.0f, pool_high = 100.0f;
    float r_low  = dcv_release(0.5f,  pool_low,  0.1f);
    float r_high = dcv_release(20.0f, pool_high, 0.1f);
    REQUIRE(r_high > r_low);
}

TEST_CASE("DCV release: pool depletes toward zero", "[dcv_release]") {
    float pool = 1.0f;
    for (int i = 0; i < 100000 && pool > 0.0f; i++)
        dcv_release(10.0f, pool, 0.1f);
    REQUIRE(pool < 0.001f);
}
