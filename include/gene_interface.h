// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.
//
// Динамическая регистрация генов: таблицы правил + register API (зеркало modifier_interface.h).

#pragma once
#include "types.h"

// Регистрация (extern "C" для dlopen — как register_modifier_current).
extern "C" void register_gene_rule(const GeneRule* r);
extern "C" void register_gene_mod_map(const GeneModMap* m);

// Сумма входов одного правила: offset + Σ weight·resolve(input).
// nfat — локальный фактор из homeo_states_ (не поле Nucleus).
float gene_rule_sum(const GeneRule* r, const Nucleus* nc, float nfat);

// Регистрация builtin-набора (68 генов + gene_to_mod). Fallback в ядре.
void gene_builtin_register(void);

// Применить фазу 1 (генная регуляция) к ядру: activity += (Σw·input+offset−activity)·(1−exp(−rate·dt)).
// rate — first-order rate (s⁻¹), dt — медленный шаг консолидации (с био-времени).
void run_gene_phase1(Nucleus* nc, float nfat, float dt_consol);

// protein из GeneModMap (комбинация генов): Σ weight·protein[gene].
float gene_mod_protein(const GeneModMap* m, const Nucleus* nc);
