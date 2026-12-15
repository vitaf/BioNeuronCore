// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.
//
// Динамическая регистрация нейромедиаторов: имя → индекс + молекулярная масса (Да).
// Зеркало gene_interface.h: NT добавляются через register_neurotransmitter() без смены
// версии BION (сами концентрации живут в SoA-буфере nt_storage, Task 2-3).

#pragma once
#include "types.h"

// Регистрация (extern "C" для dlopen — как register_gene_rule). Возвращает индекс NT.
extern "C" int register_neurotransmitter(const char* name, float molecular_mass);

// Имя/масса/число зарегистрированных NT (host-side таблица, НЕ POD).
const char* nt_name(int idx);
float nt_mass(int idx);
int nt_total_count(void);

// Регистрация builtin-набора (15 NT). Идемпотентна.
void nt_registry_init(void);

// Вернуть g_nt_storage на static fallback (после bion_unload, чтобы ручные сегменты не падали).
void nt_storage_reset(void);

// Обнулить static fallback (без изменения g_nt_storage/g_nt_count) — чистый старт тика для ручных сегментов.
void nt_storage_clear_fallback(void);

// Вернуть g_mod_storage на static fallback (после bion_unload, чтобы ручные сегменты не падали).
void mod_storage_reset(void);

// Вернуть g_gene_storage на static fallback (после bion_unload).
void gene_storage_reset(void);

// Гарантировать ёмкость динамического fallback (realloc при росте) — для legacy v3-v14/ручных сетей.
void mod_storage_ensure(size_t n);
void gene_storage_ensure(size_t n);
void nt_storage_ensure(size_t n);

// Синхронизировать host-контекст SoAStorage (g_soa) с глобалами g_*_storage/g_nt_count.
void soa_storage_sync(void);
