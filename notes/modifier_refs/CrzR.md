# CrzR — corazonin-рецептор (личинка дрозофилы)

**MOD_CRZR (235)** · **Лиганд:** CRZ/corazonin (NT_CRZ, индекс 20)

## Рецептор
- **Ген/CG:** CrzR = CG10698.
- **Класс:** GPCR класс A (родопсин-подобный).
- **Сопряжение:** **Gq/11** → PLC → **IP3 + DAG → Ca²⁺** + PKC.

## Сигнальный путь (Core)
- `gq_signal(m, s, dt, st, NT_CRZ)` — Gαq-активация (state[0]) → пул `MOD_PLC_IP3_DAG`
  агрегирует → IP3 (→IP3R Ca²⁺-выброс) + DAG (→TRP/TRPL, PKC). return 0 (сигнальный).

## Роль у личинки
- Стресс-ответ, метаболизм, кормление. Локально модулирует возбудимость.

## Литература
- Park 2002 PNAS 99; Johnson 2003 PNAS 100:6198.

## Статус
✅ Рецептор создан (Gq → IP3/DAG). Тест: `test_neuropeptide_gpcr` (DAG растёт при CRZ).
