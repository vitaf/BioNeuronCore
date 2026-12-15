# ПЛАН: универсальный механизм ионов + неподвижный анион A⁻

**Дата:** 2026-09-11
**Цель:** дать BION возможность добавлять ионы любого заряда без переписывания структур,
и добавить 6-й ион A⁻ (неподвижный внутриклеточный макроанион, z=−1, D=0) для
электронейтральности заряд-флюкса (ΣzC=0) — фикс остаточной бифуркации покоя MN.

## Мотивация
- Заряд-флюкс `I_np = Σ z·flux` в неэлектронейтральной модели (ΣzC=+151 мМ) не зануляется
  и усиливает float-флуктуации → осцилляция I_np на порядки → бифуркация покоя (−56.5/−61).
- Фикс: A⁻ ≈ 151 мМ компенсирует катионы (K 140 + Na 15) → ΣzC=0 → заряд-флюкс консервативен.
- «Универсальность» нужна только в физике (заряд-флюкс/диффузия), а не в 393 хардкодах
  `ION_NA/ION_K` в модификаторах (это ссылки на стандартные ионы 0–4, индексы не меняются).

## Дизайн
- `ION_MAX = 8` — физический максимум слотов (запас на будущее).
- `ION_COUNT = 6` — активное число (Na,K,Ca,Cl,Mg,A). Индексы стандартных НЕ меняются.
- `IonInfo { name, z, D }` — таблица метаданных (заряд, диффузия). Заряд-флюкс/диффузия
  берут `z`,`D` из таблицы по индексу, а не из хардкода `NP_Z_*`/`DIFF_*`.
- A⁻: `ION_A = 5`, z=−1, D=0 → `flux_A=0` автоматически, но входит в ΣzC.

## Шаги (порядок)

### Шаг 1 — types.h (ядро структуры)
- `#define ION_MAX 8`, `#define ION_COUNT 6`, `#define ION_A 5`.
- `Segment.intra_ions[ION_MAX]`, `extra_ions[ION_MAX]` (было `[ION_COUNT]`).
- `Voxel.ions[ION_MAX]`.
- `IonInfo` struct + `ION_INFO[ION_MAX]` таблица (name/z/D).
- `static_assert(sizeof(Segment) == 1728)` (было 1704; +3 слота ×2 массива ×4 байта = +24).

### Шаг 2 — run_tick_common.h (константы физики)
- Убрать/обойти хардкод `NP_Z_*`, `DIFF_*` → заменить на обращение к `ION_INFO[i]` в diffusion.
- (Или временно: `NP_Z_A=-1, DIFF_A=0` и расширить массивы — затем таблица.)

### Шаг 3 — diffusion_kernel.h (заряд-флюкс/диффузия)
- `np_z[ION_COUNT]`, `diff_coeff[ION_COUNT]` — взять из `ION_INFO` (не `NP_Z_*`/`DIFF_*`).
- A⁻ (z=−1, D=0) → flux=0, но в ΣzC (электронейтральность).
- `solve_phi_e` — `σ_e = Σ z²·D·c_extra` тоже из таблицы (A⁻ внеклетки нет, c_extra=0).

### Шаг 4 — bion_format.h (сериализация + миграция)
- BION версия v10 → v11.
- `BION_SEGMENT_SIZE_V10 = 1704` (для миграции).
- Миграция v10→v11: старый сегмент читается (1704), A⁻ = 0 (init_ions задаст 151 при сборке сети).
- `bion_read_segments` — добавить ветку для 1704 (как существующие 1692/1696).
- `bion_migrate_segment_v10` (копирует поля, `intra_ions[5]=0`).

### Шаг 5 — serialization (BioNeuronStudio/src/bion_format.h + serialization.cpp)
- `BionSegment.intra_ions[ION_MAX]`, `extra_ions[ION_MAX]` (или [6]).
- `static_assert` / размеры Studio-структур синхронизировать (SegmentSnapshot не POD, только bion-структуры).
- `SaveNetwork`/`LoadNetwork` — писать/читать ION_MAX (или ION_COUNT) слотов.

### Шаг 6 — GPU (kernels_cuda.cu, kernels_part*.sycl)
- `static_assert(sizeof(Segment)==1704)` → 1728 (gpu_backend_cuda.cu:42, types.h:644).
- diffusion-ядра: `np_z`/`diff_coeff` → 6 слотов (A⁻ z=−1, D=0).

### Шаг 7 — init_ions (cpg_config.h + blueprint_assembly)
- `intra_ions[ION_A] = 151.0f`, `extra_ions[ION_A] = 0.0f` (внеклетки A⁻ нет).

### Шаг 8 — тесты
- `daemon_state.h:63` (SEGMENT_SIZE 988 — устарело, обновить/удалить).
- `test_*` sizeof-константы (grep `sizeof(Segment)` / 1704).
- `test_diffusion`, `test_simulation_host`, `test_bion` — прогнать.

### Шаг 9 — проверка
- Бифуркация покоя MN: nostim 8/8 −61 (ΣzC=0).
- Спайк через AIS Nav1.2 сохранён.
- `ctest` Core зелёный; `sim_debug_network` CPG-тесты.

## Границы (НЕ трогать)
- 393 хардкода `ION_NA/ION_K/...` в модификаторах (индексы 0–4 неизменны).
- `Modifier`, `Synapse`, `#pragma pack(1)`, порядок шагов run_tick, версия формата (кроме bump v11).
- `state[7]` scratchpad.

## Риски
- `sizeof(Segment)` меняется → все static_assert (3 места) + Studio bion-структуры + GPU.
- Миграция v10→v11 должна заполнить A⁻=0 у старых .bion (иначе мусор).
- Если ION_MAX=8, но сериализуем только ION_COUNT=6 — нужен консистентный `file_sz_segment`.

## Примечание по универсальности
Полный отказ от хардкода индексов (переписать 393 места) — отдельная большая задача, НЕ в этом
плане. Здесь универсальность = «добавить ион = строка в IonInfo + ION_COUNT++», а стандартные
ионы остаются по индексам 0–4 для совместимости.
