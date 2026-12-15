# GluRIIA — NMJ постсинаптический глутаматный рецептор дрозофилы (тип 220)

**Подопытный:** Drosophila melanogaster (личинка, нервно-мышечный синапс NMJ).
**Роль:** постсинаптический рецептор на МЫШЦЕ (не на aCC_MN). aCC_MN пресинаптический:
Cav2.1 → выброс глутамата → GluRIIA на мышечной клетке. Нужен для фазы 4 (мышцы).

## Параметры

| Параметр | Значение | Источник |
|---|---|---|
| γ | **150 пС** (140–170) | Chang/Ciani/Kidokoro 1994, J Physiol 476:1 (эмбр. миотубы, макс. ~195) |
| P_Ca/P_Na | **9.55** | Chang 1994 |
| P_Mg/P_Na | 2.31 | Chang 1994 |
| P_Cl/P_Na | <0.04 | Chang 1994 |
| E_rev | ≈0 мВ (катионный) | — |
| τ_deactivation | **191 мс** (GluRIIA медленная; GluRIIB ~2 мс) | DiAntonio 1999, J Neurosci 19:3023 (PMID 10191319) |
| EC50 глутамата | нет надёжных данных | гомомер плохо экспрессируется (нужны GluRIIC/D/E) |

## Реализация

Ионотропный катионный рецептор через `ionotropic_ghk_current` (как AMPA, но Ca²⁺-проницаемый +
медленная деактивация). P-нормировка: P_Na:P_K:P_Ca = 1:1:9.55 → 0.09/0.09/0.82.

`units.h`: GLURIIA_GAMMA_PS=150, P_NA=0.09, P_K=0.09, P_CA=0.82, EC50_REL=0.5 (аналог),
TAU_RISE=1 мс, TAU_DECAY=191 мс.

## Источники
- Chang H, Ciani S, Kidokoro Y 1994, J Physiol 476:1 (PMID —).
- DiAntonio A et al. 1999, J Neurosci 19:3023 (PMID 10191319).
- Petersen SA et al. 1997 (GluRIIA/GluRIIB состав NMJ).
