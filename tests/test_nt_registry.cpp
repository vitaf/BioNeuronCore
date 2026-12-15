// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.
//
// Тест динамической регистрации нейромедиаторов (register_neurotransmitter).

#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>
#include "nt_registry.h"
#include <cstring>

TEST_CASE("NT registry: builtin + dynamic registration", "[nt_registry]") {
    nt_registry_init();
    REQUIRE(nt_total_count() == 31);  // 15 + октопамин + тирамин + 14 нейропептидов
    REQUIRE(std::strcmp(nt_name(0), "glutamate") == 0);
    REQUIRE(nt_mass(0) == Approx(147.0f));
    REQUIRE(std::strcmp(nt_name(14), "capsaicin") == 0);
    REQUIRE(std::strcmp(nt_name(15), "octopamine") == 0);
    REQUIRE(nt_mass(15) == Approx(153.0f));
    REQUIRE(std::strcmp(nt_name(16), "tyramine") == 0);
    REQUIRE(nt_mass(16) == Approx(137.0f));

    // Динамическое добавление нового NT (БЕЗ смены sizeof(Segment)/BION)
    int custom = register_neurotransmitter("custom_nt", 100.0f);
    REQUIRE(custom == 31);
    REQUIRE(nt_total_count() == 32);
    REQUIRE(std::strcmp(nt_name(custom), "custom_nt") == 0);

    // Идемпотентность init.
    nt_registry_init();
    REQUIRE(nt_total_count() == 32);
}

TEST_CASE("NT registry: нейропептиды личинки дрозофилы (14)", "[nt_registry]") {
    nt_registry_init();
    REQUIRE(nt_total_count() >= 31);  // базовые 17 (15 + октопамин + тирамин) + 14 пептидов

    REQUIRE(std::strcmp(nt_name(17), "NPF") == 0);
    REQUIRE(std::strcmp(nt_name(18), "Dms") == 0);
    REQUIRE(std::strcmp(nt_name(19), "Hugin-PK") == 0);
    REQUIRE(std::strcmp(nt_name(20), "CRZ") == 0);
    REQUIRE(std::strcmp(nt_name(21), "CAPA-1") == 0);
    REQUIRE(std::strcmp(nt_name(22), "CAPA-2") == 0);
    REQUIRE(std::strcmp(nt_name(23), "DH44") == 0);
    REQUIRE(std::strcmp(nt_name(24), "DH31") == 0);
    REQUIRE(std::strcmp(nt_name(25), "DILP2") == 0);
    REQUIRE(std::strcmp(nt_name(26), "DILP3") == 0);
    REQUIRE(std::strcmp(nt_name(27), "DILP5") == 0);
    REQUIRE(std::strcmp(nt_name(28), "PTTH") == 0);
    REQUIRE(std::strcmp(nt_name(29), "EH") == 0);
    REQUIRE(std::strcmp(nt_name(30), "ITP") == 0);

    // Пептиды — крупные молекулы (>1 кДа), отличимы от малых NT (~100-500 Да).
    // Массы приблизительные (по последовательности/гомологии); точные — в справочниках Фазы 1.
    for (int i = 17; i <= 30; i++) {
        REQUIRE(nt_mass(i) > 1000.0f);
        REQUIRE(nt_mass(i) < 20000.0f);
    }
}
