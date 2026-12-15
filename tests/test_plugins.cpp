// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.

// test_plugins.cpp — тесты инфраструктуры плагинов
#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>
#include <cstring>
#include <cmath>
#include "types.h"
#include "modifier_helpers.h"
#include "modifier_interface.h"
#include "plugin_manager.h"
#include "kernel_dispatch.h"

TEST_CASE("Plugin manager initializes", "[plugins]") {
    plugin_manager_init();

    // Все слоты таблиц должны быть nullptr
    for (int i = 0; i < MOD_TABLE_SIZE; i++) {
        REQUIRE(modifier_current_table[i] == nullptr);
        REQUIRE(modulator_release_table[i] == nullptr);
    }

    // Нет загруженных плагинов
    REQUIRE(plugin_get_count() == 0);
}

TEST_CASE("register_modifier_current adds to table", "[plugins]") {
    plugin_manager_init();

    // Создаём тестовую функцию модификатора
    auto dummy = [](Modifier*, Segment*, float) -> double { return 42.0; };
    register_modifier_current(64, dummy);

    REQUIRE(modifier_current_table[64] != nullptr);
    REQUIRE(modifier_current_table[64](nullptr, nullptr, 0.0f) == 42.0f);

    // Выход за границы не должен регистрировать
    register_modifier_current(200, dummy);
    REQUIRE(modifier_current_table[64] != nullptr); // без изменений
}

TEST_CASE("dispatch_modifier_current uses table", "[plugins]") {
    plugin_manager_init();

    auto my_func = [](Modifier*, Segment*, float) -> double { return 77.0; };
    register_modifier_current(64, my_func);

    Modifier mod = {};
    mod.type = 64;
    Segment seg = {};

    float result = dispatch_modifier_current(64, &mod, &seg, 0.1f, &g_soa);
    REQUIRE(result == 77.0f);
}

TEST_CASE("dispatch_modifier_current returns 0 for unregistered user type", "[plugins]") {
    plugin_manager_init();

    Modifier mod = {};
    mod.type = 100;
    Segment seg = {};

    // Тип 100 не зарегистрирован и отсутствует в switch → 0.0
    float result = dispatch_modifier_current(100, &mod, &seg, 0.1f, &g_soa);
    REQUIRE(result == 0.0f);
}

TEST_CASE("dispatch_release_modulator uses table", "[plugins]") {
    plugin_manager_init();

    auto my_modulator = [](Modifier*, float*, float) -> float { return 0.5f; };
    register_modulator_release(64, my_modulator);

    Modifier mod = {};
    mod.type = 64;
    float cleft[12] = {};

    float result = dispatch_release_modulator(64, &mod, cleft, 0.1f);
    REQUIRE(result == 0.5f);
}

TEST_CASE("dispatch_release_modulator returns 1.0 for unregistered user type", "[plugins]") {
    plugin_manager_init();

    Modifier mod = {};
    mod.type = 120;
    float cleft[12] = {};

    float result = dispatch_release_modulator(120, &mod, cleft, 0.1f);
    REQUIRE(result == 1.0f);
}

TEST_CASE("plugin_load loads sample plugin", "[plugins]") {
    plugin_manager_init();

    // Пробуем загрузить тестовый плагин
    int registered = plugin_load("plugins/example_ca_plugin.so");
    if (registered <= 0) {
        WARN("Sample plugin not found — skipping load test");
        return;
    }

    REQUIRE(registered == 1);

    // Проверяем что функция модификатора зарегистрирована (тип 64)
    REQUIRE(modifier_current_table[64] != nullptr);

    // Проверяем информацию о плагине
    REQUIRE(plugin_get_count() == 1);
    const PluginInfo* p = plugin_get(0);
    REQUIRE(p != nullptr);
    REQUIRE(p->modifier_count >= 1);
    REQUIRE(p->modifiers[0].id == 64);
}

TEST_CASE("plugin_modifier_name lookup", "[plugins]") {
    plugin_manager_init();

    int registered = plugin_load("plugins/example_ca_plugin.so");
    if (registered <= 0) {
        WARN("Sample plugin not found — skipping name test");
        return;
    }

    const char* name = plugin_modifier_name(64);
    REQUIRE(name != nullptr);
    REQUIRE(strlen(name) > 0);

    // Неизвестный модификатор
    REQUIRE(plugin_modifier_name(127) == nullptr);
}

// Guard #118: сплит диспетчера — dispatch_receptor_current покрывает ВСЕ 56
// постсинаптических MOD_NT_RECEPTOR_* (не падает в default → 0 на GPU).
TEST_CASE("dispatch_receptor_current resolves all 56 receptors (not default)", "[receptor-dispatch]") {
    init_biological_library();

    Segment seg;
    memset(&seg, 0, sizeof(seg));
    seg.segment_type = 1;
    seg.radius = 5.0f;
    seg.length = 10.0f;
    seg.V_m = -65.0f;
    seg.intra_ions[0] = 0.015f;
    seg.intra_ions[1] = 0.140f;
    seg.intra_ions[2] = 0.00005f;
    seg.intra_ions[3] = 0.005f;
    seg.extra_ions[0] = 0.140f;
    seg.extra_ions[1] = 0.005f;
    seg.extra_ions[2] = 0.0012f;
    seg.extra_ions[3] = 0.130f;
    for (int n = 0; n < NT_COUNT; n++) seg_neuro_nt(&seg, n) = 1.0f;

    Modifier mod;
    memset(&mod, 0, sizeof(mod));
    mod.density = 1.0f;
    mod.state[7] = 4.0f * PI * seg.radius * seg.radius;

    static const uint8_t receptors[] = {
        // Ионотропные (10)
        MOD_NT_RECEPTOR_AMPA, MOD_NT_RECEPTOR_NMDA, MOD_NT_RECEPTOR_NMDA_2B,
        MOD_NT_RECEPTOR_KAINATE, MOD_NT_RECEPTOR_GABAA, MOD_NT_RECEPTOR_GLYCINE,
        MOD_NT_RECEPTOR_NICOTINIC, MOD_NT_RECEPTOR_5HT3, MOD_NT_RECEPTOR_P2X,
        MOD_NT_RECEPTOR_TRPV1,
        // Метаботропные Gi/o (24)
        MOD_NT_RECEPTOR_GABAB, MOD_NT_RECEPTOR_5HT1A, MOD_NT_RECEPTOR_5HT1B,
        MOD_NT_RECEPTOR_5HT1D, MOD_NT_RECEPTOR_5HT1F, MOD_NT_RECEPTOR_D2,
        MOD_NT_RECEPTOR_D3, MOD_NT_RECEPTOR_D4, MOD_NT_RECEPTOR_M2,
        MOD_NT_RECEPTOR_M4, MOD_NT_RECEPTOR_A1, MOD_NT_RECEPTOR_A3,
        MOD_NT_RECEPTOR_MGLUR2, MOD_NT_RECEPTOR_MGLUR3, MOD_NT_RECEPTOR_MGLUR4,
        MOD_NT_RECEPTOR_MGLUR6, MOD_NT_RECEPTOR_MGLUR7, MOD_NT_RECEPTOR_MGLUR8,
        MOD_NT_RECEPTOR_ALPHA2, MOD_NT_RECEPTOR_CB1, MOD_NT_RECEPTOR_CB2,
        MOD_NT_RECEPTOR_H3, MOD_NT_RECEPTOR_MT1, MOD_NT_RECEPTOR_MT2,
        // Метаботропные Gs (11)
        MOD_NT_RECEPTOR_5HT4, MOD_NT_RECEPTOR_5HT6, MOD_NT_RECEPTOR_5HT7,
        MOD_NT_RECEPTOR_D1, MOD_NT_RECEPTOR_D5, MOD_NT_RECEPTOR_A2A,
        MOD_NT_RECEPTOR_A2B, MOD_NT_RECEPTOR_BETA1, MOD_NT_RECEPTOR_BETA2,
        MOD_NT_RECEPTOR_H2, MOD_NT_RECEPTOR_TAAR1,
        // Метаботропные Gq/11 (11)
        MOD_NT_RECEPTOR_5HT2A, MOD_NT_RECEPTOR_5HT2B, MOD_NT_RECEPTOR_5HT2C,
        MOD_NT_RECEPTOR_ALPHA1A, MOD_NT_RECEPTOR_ALPHA1B, MOD_NT_RECEPTOR_M1,
        MOD_NT_RECEPTOR_M3, MOD_NT_RECEPTOR_M5, MOD_NT_RECEPTOR_MGLUR1,
        MOD_NT_RECEPTOR_MGLUR5, MOD_NT_RECEPTOR_H1,
    };
    static const int N = (int)(sizeof(receptors) / sizeof(receptors[0]));
    REQUIRE(N == 56);

    int builtins = 0;
    for (int i = 0; i < N; i++) {
        uint8_t t = receptors[i];
        INFO("receptor type " << (int)t);
        REQUIRE(biological_library[t] != nullptr);  // все 56 — built-in
        builtins++;

        mod.type = t;
        ModifierFunc saved = modifier_current_table[t];
        modifier_current_table[t] = nullptr;
        // Свежие копии: *_current мутирует state[] и ионы → прямой вызов не должен
        // искажать диспетчерский (бит-в-бит только на идентичных входах).
        Segment seg_direct = seg;
        Modifier mod_direct = mod;
        double direct = biological_library[t](&mod_direct, &seg_direct, 0.1f, &g_soa);
        Segment seg_dispatch = seg;
        Modifier mod_dispatch = mod;
        double via_dispatch = dispatch_receptor_current(t, &mod_dispatch, &seg_dispatch, 0.1f, &g_soa);
        modifier_current_table[t] = saved;

        // dispatch case вызывает ту же *_current → бит-в-бит; default дал бы 0.
        if (std::isnan(direct)) CHECK(std::isnan(via_dispatch));
        else CHECK(via_dispatch == direct);
    }
    REQUIRE(builtins == 56);
}
