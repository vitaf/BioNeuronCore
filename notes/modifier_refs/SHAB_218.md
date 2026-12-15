# Shab (Kv2) — медленный delayed-rectifier K⁺ дрозофилы (тип 218, I_Ks)

**Подопытный:** Drosophila melanogaster (личинка, aCC/MN1-Ib).
**Источник модели:** Günay et al. 2015, PLoS Comput Biol 11(5):e1004189 (ModelDB 152028).
Гейтинг выкачан из `NeuroML2/isopotential_NeuroML2/Ks.channel.nml` («Slow K channel»;
статья прямо пишет «The Ks current (likely **Shab**)»).

## Гейтинг (m⁴, без инактивации)

| Гейт | steadyState (m_inf) | timeCourse (τ) |
|---|---|---|
| m (⁴) | V½=−12.85, k=19.91 | offset 2.03, rate 1.96, mid 29.83, scale −3.32 → τ(V)=2.03+1.96/(1+exp((V−29.83)/3.32)), τ∈[2.03, 3.99] мс |

`open_prob = m⁴`. **Без h-гейта** — в Günay Ks неинактивирующий на мс-шкале спайка
(реальная медленная Shab-инактивация τ~0.4–3 с, Carrillo 2013, на масштабе ПД пренебрежима).

## γ (проводимость одиночного канала)

**γ = 11 пС** — Tsunoda & Salkoff 1995, J Neurosci 15(3):1741–1754 (PMID 7891132):
«An 11 pS slowly inactivating channel… may be encoded by the Shab gene» (сома эмбриональных
нейронов D. melanogaster, методом исключения). Оговорка: идентичность Shab не прямым
клонированием; точные T/[K⁺] в доступном тексте не указаны.

## Плотность (density = G·10/(γ·Po))

| Ток | G (Günay) | γ | Po | density |
|---|---|---|---|---|
| I_Ks | 850 мС/см² | 11 | 1.0 (макс-нормировка, m⁴→1) | **772.7 кан/µm²** |

## Источники
- Günay et al. 2015, PMC4433181 (ModelDB 152028).
- Tsunoda S, Salkoff L 1995, J Neurosci 15(3):1741–1754 (PMID 7891132).
- Carrillo et al. 2013, Channels (PMC3667890) — медленная двухкомпонентная инактивация Shab.
