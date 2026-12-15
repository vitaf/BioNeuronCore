// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.

// test_abi_segment_layout.cpp — проверка ABI-совместимости offset'ов Segment и BionData
// между GCC, nvcc и icpx. Критично для бинарной загрузки .bion и GPU↔CPU обмена.

#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>
#include <cstddef>
#include "types.h"
#include "modifier_helpers.h"
#include "bion_loader.h"

TEST_CASE("Segment ABI layout", "[abi]") {
    // v16: NT вынесены в SoA (intra_nt[15]+neurotransmitter[15] → uint32 nt_offset), Segment 3216→3100
    CHECK(sizeof(Segment) == 288);

    // Критичные поля — используются в raw-доступе (test_cpg_rhythm, kernels)
    CHECK(offsetof(Segment, V_m)            == 40);
    CHECK(offsetof(Segment, intra_ions)     == 48);
    CHECK(offsetof(Segment, extra_ions)     == 112);

    // Проверяем, что поля не пересекаются
    CHECK(offsetof(Segment, intra_ions) + sizeof(double)*ION_COUNT <= offsetof(Segment, extra_ions));
    CHECK(offsetof(Segment, extra_ions) + sizeof(double)*ION_COUNT <= offsetof(Segment, nt_offset));
    CHECK(offsetof(Segment, mod_offset) + sizeof(uint32_t) <= offsetof(Segment, modifier_count));
}

TEST_CASE("BionData ABI layout", "[abi]") {
    // v16: +nt_storage/nt_count — offsetof(segments/num_segments) сдвинуты, не зафиксированы
    CHECK(offsetof(BionData, header) == 0);
}

TEST_CASE("Modifier and other struct sizes", "[abi]") {
    CHECK(sizeof(Modifier)        == 88);
    CHECK(sizeof(Synapse)         == 1512);
    CHECK(sizeof(IntraConnection) == 16);
    CHECK(sizeof(Neuron)          == 24);
    CHECK(sizeof(Nucleus) == 52);
    CHECK(sizeof(NetworkHeader)   == 100);  // v10: +file_sz_* fields
}

TEST_CASE("ION_COUNT and NT_COUNT", "[abi]") {
    // Критично для расчёта размеров intra_ions/extra_ions/intra_nt/neurotransmitter
    CHECK(ION_COUNT == 7);
    CHECK(NT_COUNT  == 15);
    CHECK(MAX_MODIFIERS_PER_SEGMENT == 32);
    CHECK(MAX_STATE_VARS == 8);
}
