# para (DmNav) — Na⁺ канал дрозофилы (типы 217 NaT + 219 NaP)

**Подопытный:** Drosophila melanogaster (личинка, aCC/MN1-Ib).
**Источник модели:** Günay, Sieling, Dharmar, Lin, Wolfram, Marley, Baines, Prinz 2015,
PLoS Comput Biol 11(5):e1004189 (ModelDB 152028). Гейтинг выкачан из
`NeuroML2/isopotential_NeuroML2/Na.channel.nml` (метка «Na channel from O'Dowd and Aldrich (1988)»)
и `NaP.channel.nml` («NaP from DmNav10 of WHL oocyte #1»).

## Гейтинг (NeuroML2 → формулы)

`sigmoidOffsetTimeCourse` = `τ(V) = offset + rate/(1+exp(−(V−midpoint)/scale))`.

### MOD_PARA_NA (217) — transient Na⁺, m³h
| Гейт | steadyState (m_inf/h_inf) | timeCourse (τ) |
|---|---|---|
| m (³) | V½=−29.13, k=8.922 | offset 3.861, rate −3.434, mid −51.35, scale 5.98 → τ∈[0.43, 3.86] мс |
| h (¹) | V½=−40, k=−6.048 (инактивация) | offset 2.834, rate −2.371, mid −21.9, scale 2.641 → τ∈[0.46, 2.83] мс |

`open_prob = m³·h`. GHK Na (γ·density, ghk_monovalent).

### MOD_PARA_NAP (219) — persistent Na⁺ (DmNav10), m¹ без h
| Гейт | steadyState | timeCourse |
|---|---|---|
| m (¹) | V½=−48.77, k=3.68 | τ=1 мс (fixed) |

`open_prob = m`. Без инактивации (в Günay DmNav10 — персистентный режим).

## γ (проводимость одиночного канала)

**γ = 18 пС — VGSC-АНАЛОГ (пометка «нет данных»).** Прямого single-channel unitary-измерения
именно для *para* в литературе НЕТ (O'Dowd & Aldrich 1988 — whole-cell, не unitary). Обоснование
аналога (диапазон VGSC 10–20 пС):
- Sigworth & Neher 1980, Nature 287:447 — первые одиночные Na-каналы 18–20 пС (PMID 6253802).
- Hille 2001, Ion Channels (3rd ed.) — мышечный Na ~19 пС, диапазон 15–25 пС.
- Ben-Shalom 2017, Biol Psychiatry 82:224 — Nav1.2 ~20.8 пС (fluctuation, PMID 28256214).
- Magee & Johnston 1995 — дендрит CA1 15 пС.

## Плотность (density = G·10/(γ·Po))

| Ток | G (Günay) | γ | Po | density |
|---|---|---|---|---|
| I_NaT | 240 мС/см² | 18 | 1.0 (макс-нормировка) | **133.3 кан/µm²** |
| I_NaP | 0.11 мС/см² | 18 | 1.0 | **0.061 кан/µm²** |

## Калибровка покоя (важно)

Фаза 1 использовала суррогаты с мисматчем: `NAP_TADPOLE` (Po=0.016) в ~62× слабее честного
para NaP (Po=1). Честный NaP даёт реальный покойный Na-вход (Günay Table C: Po_NaP(−55)≈0.155).
В паре с K2P-leak (0.038 мС/см²) покой aCC ≈ −60 мВ достигается K2P=0.32 + NALCN=0.0035
(конститутивный Na-вход) — см. `neuron_library.h` `Drosophila::aCC_MN()`.

## Источники
- Günay et al. 2015, PMC4433181 (ModelDB 152028).
- O'Dowd DK, Aldrich RW 1988, J Neurosci 8(10):3633–3643 (DOI 10.1523/jneurosci.08-10-03633.1988).
- Sigworth & Neher 1980, Nature 287:447 (PMID 6253802).
- Hille 2001, Ion Channels of Excitable Membranes, 3rd ed.
- Ben-Shalom 2017, Biol Psychiatry 82:224 (PMID 28256214).
