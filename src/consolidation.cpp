// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.
//
// Реализация потока консолидации/реконсолидации.
// Моделирует: ген→белок→структурная пластичность с биологическими временами.

#include "consolidation.h"
#include "kernel_dispatch.h"
#include "gene_interface.h"
#include "modifier_helpers.h"
#include <cstring>
#include <cmath>

namespace {

// Reserves the next slot of the pending-event queue and zeroes it.
// The caller must hold event_mutex_. Returns nullptr when the queue is full,
// so event_count_ never exceeds MAX_CONSOL_EVENTS (the old fetch_add kept
// counting past the end of the array even when the slot was skipped).
ConsolidationEvent* reserve_event_slot(ConsolidationEvent* events,
                                       std::atomic<uint32_t>& count) {
    const uint32_t idx = count.load(std::memory_order_relaxed);
    if (idx >= MAX_CONSOL_EVENTS) return nullptr;
    ConsolidationEvent* evt = &events[idx];
    memset(evt, 0, sizeof(*evt));
    count.store(idx + 1, std::memory_order_release);
    return evt;
}

}  // namespace

ConsolidationThread::ConsolidationThread() {}

ConsolidationThread::~ConsolidationThread() {
    stop();
    delete[] nucleus_snapshot_;
    delete[] reactivation_buffers_;
    delete[] homeo_states_;
}

void ConsolidationThread::start(Segment* segments, uint32_t* num_segments_ptr, uint32_t max_segments,
                                 IntraConnection* connections, uint32_t* num_connections_ptr, uint32_t max_connections,
                                 Synapse* synapses, uint32_t* num_synapses_ptr, uint32_t max_synapses,
                                 Neuron* neurons, uint32_t num_neurons,
                                 Nucleus* nuclei, uint32_t num_nuclei,
                                 uint64_t* tick_counter) {
    if (running_.load()) return;
    if (!nuclei || num_nuclei == 0) return;  // нечего консолидировать

    segments_ = segments;
    connections_ = connections;
    synapses_ = synapses;
    neurons_ = neurons;
    nuclei_ = nuclei;
    num_segments_ptr_ = num_segments_ptr;
    max_segments_ = max_segments;
    num_connections_ptr_ = num_connections_ptr;
    max_connections_ = max_connections;
    num_synapses_ptr_ = num_synapses_ptr;
    max_synapses_ = max_synapses;
    num_neurons_ = num_neurons;
    num_nuclei_ = num_nuclei;
    tick_counter_ = tick_counter;
    event_count_.store(0);

    // скан-максимум id сегментов (для уникальных id новых сегментов при росте)
    next_segment_id_ = 1;
    if (segments && num_segments_ptr) {
        for (uint32_t i = 0; i < *num_segments_ptr; i++)
            if (segments[i].id >= next_segment_id_) next_segment_id_ = segments[i].id + 1;
    }

    // Инициализировать разреженный пул генов (если ещё пуст)
    for (uint32_t n = 0; n < num_nuclei; n++)
        if (nuclei[n].gene_count == 0)
            gene_pool_init(&nuclei[n]);

    // Снимки ядер для Studio
    delete[] nucleus_snapshot_;
    nucleus_snapshot_ = new (std::nothrow) Nucleus[num_nuclei];
    if (nucleus_snapshot_)
        memcpy(nucleus_snapshot_, nuclei, num_nuclei * sizeof(Nucleus));

    // Буферы реактивации
    delete[] reactivation_buffers_;
    reactivation_buffers_ = new (std::nothrow) ReactivationBuffer[num_neurons];
    if (reactivation_buffers_)
        memset(reactivation_buffers_, 0, num_neurons * sizeof(ReactivationBuffer));

    // Гомеостатическая само-юстировка (прототип)
    delete[] homeo_states_;
    homeo_states_ = new (std::nothrow) HomeostaticState[num_nuclei];
    if (homeo_states_)
        memset(homeo_states_, 0, num_nuclei * sizeof(HomeostaticState));

    running_.store(true);
    thread_ = std::thread(&ConsolidationThread::threadLoop, this);
}

void ConsolidationThread::stop() {
    running_.store(false);
    if (thread_.joinable()) thread_.join();
}

void ConsolidationThread::setGlobalInterval(uint32_t ticks) {
    global_interval_.store(ticks);
}

void ConsolidationThread::setConsolidationDt(float dt_consol_sec) {
    if (dt_consol_sec > 0.0f) dt_consol_sec_.store(dt_consol_sec);
}

bool ConsolidationThread::getNucleusSnapshot(uint32_t neuron_idx, Nucleus* out) const {
    if (!out) return false;
    std::lock_guard<std::mutex> lock(nucleus_mutex_);
    if (!nucleus_snapshot_ || neuron_idx >= num_nuclei_) return false;
    *out = nucleus_snapshot_[neuron_idx];
    return true;
}

bool ConsolidationThread::setNucleus(uint32_t neuron_idx, const Nucleus* data) {
    if (!data || !nuclei_ || !nucleus_snapshot_ || neuron_idx >= num_nuclei_) return false;
    std::lock_guard<std::mutex> lock(nucleus_mutex_);
    nuclei_[neuron_idx] = *data;
    nucleus_snapshot_[neuron_idx] = *data;  // синхронизируем снапшот сразу
    return true;
}

// ── Гомеостатическая само-юстировка (прототип) ─────────────────────────
void ConsolidationThread::setHomeoTarget(uint32_t neuron_idx, float ca_target) {
    std::lock_guard<std::mutex> lock(nucleus_mutex_);
    if (!homeo_states_ || neuron_idx >= num_nuclei_) return;
    homeo_states_[neuron_idx].ca_target = ca_target;
}

void ConsolidationThread::addHomeoMod(uint32_t neuron_idx, uint8_t mod_type, float baseline, float protein0) {
    std::lock_guard<std::mutex> lock(nucleus_mutex_);
    if (!homeo_states_ || neuron_idx >= num_nuclei_) return;
    HomeostaticState* hs = &homeo_states_[neuron_idx];
    if (hs->mod_count >= HOMEOSTATIC_MAX_MODS) return;
    hs->mod_type[hs->mod_count] = mod_type;
    hs->baseline_density[hs->mod_count] = baseline;
    hs->protein0[hs->mod_count] = protein0;
    hs->mod_count++;
}

bool ConsolidationThread::getHomeoState(uint32_t neuron_idx, float* ca_avg, float* nfat_level) const {
    std::lock_guard<std::mutex> lock(nucleus_mutex_);
    if (!homeo_states_ || neuron_idx >= num_nuclei_) return false;
    if (ca_avg) *ca_avg = homeo_states_[neuron_idx].ca_avg;
    if (nfat_level) *nfat_level = homeo_states_[neuron_idx].nfat_level;
    return true;
}

bool ConsolidationThread::getProteinLevel(uint32_t neuron_idx, float* out_levels) const {
    std::lock_guard<std::mutex> lock(nucleus_mutex_);
    if (!out_levels || !nuclei_ || neuron_idx >= num_nuclei_) return false;
    memset(out_levels, 0, GENE_COUNT * sizeof(float));
    const Nucleus* nc = &nuclei_[neuron_idx];
    for (uint16_t i = 0; i < nc->gene_count; i++)
        if (nuc_gene(nc, i).id < GENE_COUNT)
            out_levels[nuc_gene(nc, i).id] = nuc_gene(nc, i).protein;
    return true;
}

// Внутренний lookup — вызывается ТОЛЬКО из runConsolidationCycle (уже под nucleus_mutex_).
bool ConsolidationThread::homeoLookup(uint32_t n, uint8_t mod_type, float* baseline, float* protein0) const {
    if (!homeo_states_ || n >= num_nuclei_) return false;
    HomeostaticState* hs = &homeo_states_[n];
    for (uint8_t i = 0; i < hs->mod_count; i++) {
        if (hs->mod_type[i] == mod_type) {
            if (baseline) *baseline = hs->baseline_density[i];
            if (protein0) *protein0 = hs->protein0[i];
            return true;
        }
    }
    return false;
}

void ConsolidationThread::updateNucleusFromSoma(Segment* segments, Neuron* neurons,
                                                  Nucleus* nuclei, uint32_t num_neurons) {
    std::lock_guard<std::mutex> lock(nucleus_mutex_);
    if (!segments || !neurons || !nuclei) return;
    for (uint32_t n = 0; n < num_neurons; n++) {
        if (!nuclei[n].enabled) continue;
        uint32_t soma_idx = neurons[n].segment_start + neurons[n].soma_index;
        if (soma_idx >= *num_segments_ptr_) continue;
        Segment* soma = &segments[soma_idx];

        // Кэш: сигнальные состояния из соматических модификаторов
        for (uint8_t j = 0; j < soma->modifier_count; j++) {
            Modifier* mod = &seg_modifier(soma, j);
            switch (mod->type) {
                case MOD_NB_CREB_TRANSCRIPTION:
                    nuclei[n].pcreb_level = mod->state[0];
                    break;
                case MOD_MAPK_ERK:
                    nuclei[n].erk_level = mod->state[3];  // pERK_nuclear
                    break;
                case MOD_IKK_NFKB:
                    nuclei[n].nfkb_level = mod->state[3]; // pNFkB_nuclear
                    break;
                case MOD_MTORC1:
                    nuclei[n].mtorc1_level = mod->state[0];
                    break;
            }
        }
        // Ca²⁺→CREB: прямой Ca²⁺-зависимый вход (intrinsic homeostasis)
        // CREB активируется при Ca²⁺ > 0.1μM, насыщается при >1μM
        float Ca_uM = soma->intra_ions[ION_CA] * 1000.0f;
        // Гомеостатический сенсор: медленное среднее Ca²⁺ (LeMasson 1993, EMA)
        if (homeo_states_)
            homeo_states_[n].ca_avg += (Ca_uM - homeo_states_[n].ca_avg) * HOMEOSTATIC_CA_AVG_ALPHA;
        float ca_drive = Ca_uM * Ca_uM / (Ca_uM * Ca_uM + 0.25f + 1e-9f); // Hill n=2, Kd=0.5μM
        if (ca_drive > nuclei[n].pcreb_level)
            nuclei[n].pcreb_level += (ca_drive - nuclei[n].pcreb_level) * 0.1f;
        else
            nuclei[n].pcreb_level += (ca_drive - nuclei[n].pcreb_level) * 0.01f; // медленный спад

        nuclei[n].amino_acid_level = soma->ATP_level / 5.0f;
        if (nuclei[n].amino_acid_level > 1.0f) nuclei[n].amino_acid_level = 1.0f;
        if (nuclei[n].amino_acid_level < 0.0f) nuclei[n].amino_acid_level = 0.0f;

        // Реактивация: пишем V_m сомы в кольцевой буфер
        if (reactivation_buffers_) {
            ReactivationBuffer* rb = &reactivation_buffers_[n];
            rb->v_m_history[rb->head] = soma->V_m;
            rb->head = (rb->head + 1) % REACTIVATION_WINDOW;
            if (rb->count < REACTIVATION_WINDOW) rb->count++;
        }
    }
}

uint32_t ConsolidationThread::applyPendingEvents(Segment* segments, uint32_t* num_segments_ptr, uint32_t max_segments,
                                                   IntraConnection* connections, uint32_t* num_connections_ptr, uint32_t max_connections,
                                                   Synapse* synapses, uint32_t* num_synapses_ptr, uint32_t max_synapses,
                                                   uint64_t current_tick) {
    uint32_t num_segments = *num_segments_ptr;
    (void)connections; (void)num_connections_ptr; (void)max_connections; (void)max_segments;  // до Task 4 (вставка сегментов)
    // Lock-free hint only: an empty queue is skipped without taking the lock.
    // A stale zero merely postpones the events to the next tick; the count
    // that drives the loop below is re-read under event_mutex_.
    if (event_count_.load(std::memory_order_acquire) == 0) return 0;

    std::lock_guard<std::mutex> lock(event_mutex_);
    uint32_t count = event_count_.load(std::memory_order_relaxed);
    if (count > MAX_CONSOL_EVENTS) count = MAX_CONSOL_EVENTS;

    uint32_t applied = 0;
    uint32_t kept = 0;  // events not due yet, compacted to the queue front

    for (uint32_t i = 0; i < count; i++) {
        ConsolidationEvent* evt = &pending_events_[i];

        if (evt->apply_tick > current_tick) {
            if (kept != i) pending_events_[kept] = *evt;
            kept++;
            continue;
        }

        switch (evt->event_type) {
            case CONSOL_EVENT_DIAMETER_CHANGE: {
                if (evt->segment_a < num_segments) {
                    float new_r = segments[evt->segment_a].radius + evt->param1;
                    if (new_r < 0.1f) new_r = 0.1f;
                    if (new_r > 100.0f) new_r = 100.0f;
                    segments[evt->segment_a].radius = new_r;
                    applied++;
                }
                break;
            }
            case CONSOL_EVENT_RECEPTOR_CHANGE: {
                // param1 = delta_density, param2 = receptor_type
                // Ищем синапсы где post_segment == segment_b
                for (uint32_t s = 0; s < *num_synapses_ptr; s++) {
                    if (synapses[s].id == 0) continue; // tombstone
                    if (synapses[s].post_segment == evt->segment_b) {
                        uint8_t rtype = (uint8_t)evt->param2;
                        for (uint8_t j = 0; j < synapses[s].post_receptor_count; j++) {
                            if (synapses[s].post_receptors[j].type == rtype) {
                                float new_d = synapses[s].post_receptors[j].density + evt->param1;
                                if (new_d < 0.0f) new_d = 0.0f;
                                if (new_d > 1.0f) new_d = 1.0f;
                                synapses[s].post_receptors[j].density = new_d;
                                break;
                            }
                        }
                        applied++;
                        break; // один синапс на пост-сегмент
                    }
                }
                break;
            }
            case CONSOL_EVENT_DELETE_SYNAPSE: {
                for (uint32_t s = 0; s < *num_synapses_ptr; s++) {
                    if (synapses[s].id == 0) continue;
                    if (synapses[s].pre_segment == evt->segment_a &&
                        synapses[s].post_segment == evt->segment_b) {
                        synapses[s].id = 0; // tombstone
                        applied++;
                        break;
                    }
                }
                break;
            }
            case CONSOL_EVENT_NEW_SYNAPSE: {
                // Ищем свободный слот (tombstone или за пределами num_synapses)
                bool found = false;
                for (uint32_t s = 0; s < *num_synapses_ptr; s++) {
                    if (synapses[s].id == 0) {
                        // Переиспользуем tombstone
                        synapses[s].id = (uint32_t)((*num_synapses_ptr + 1) * 1000 + s);
                        synapses[s].pre_segment = evt->segment_a;
                        synapses[s].post_segment = evt->segment_b;
                        synapses[s].type = SYNAPSE_TYPE_CHEMICAL;
                        synapses[s].weight = evt->param1;
                        synapses[s].pre_area = evt->param3;
                        synapses[s].post_area = evt->param2;
                        synapses[s].delay = 1.0f;
                        synapses[s].release_probability = 0.5f;
                        synapses[s].tau_clearance = 100.0f;
                        // Silent синапс (NMDA-only, без AMPAR) — пробуждение в spine_plasticity_step
                        synapses[s].post_receptor_count = 1;
                        synapses[s].post_receptors[0].type = MOD_NT_RECEPTOR_NMDA;
                        synapses[s].post_receptors[0].density = 1.0f;
                        synapses[s].weight = 0.0f;  // silent: AMPAR ещё не встроен
                        // Микродомены (как у существующих синапсов): пре-бутон + пост-шипик
                        synapses[s].bouton_Ca = 0.0f;
                        synapses[s].spine_Ca = 0.0f;
                        synapses[s].spine_camkii = 0.0f;
                        synapses[s].spine_calcineurin = 0.0f;
                        synapses[s].RRP = 0.0f;
                        synapses[s].RRP_max = 10.0f;
                        synapses[s].RRP_recovery = 0.02f;
                        synapses[s].facilitation = 0.0f;
                        synapses[s].depression = 0.0f;
                        synapses[s].refractory = 0;
                        memset(g_nt_storage + synapses[s].nt_offset, 0, g_nt_count * sizeof(float));
                        found = true;
                        applied++;
                        break;
                    }
                }
                if (!found && *num_synapses_ptr < max_synapses) {
                    uint32_t idx = (*num_synapses_ptr)++;
                    synapses[idx].id = (uint32_t)((*num_synapses_ptr) * 1000 + idx);
                    synapses[idx].pre_segment = evt->segment_a;
                    synapses[idx].post_segment = evt->segment_b;
                    synapses[idx].type = SYNAPSE_TYPE_CHEMICAL;
                    synapses[idx].weight = evt->param1;
                    synapses[idx].pre_area = evt->param3;
                    synapses[idx].post_area = evt->param2;
                    synapses[idx].delay = 1.0f;
                    synapses[idx].release_probability = 0.5f;
                    synapses[idx].tau_clearance = 100.0f;
                    synapses[idx].post_receptor_count = 1;
                    synapses[idx].post_receptors[0].type = MOD_NT_RECEPTOR_NMDA;
                    synapses[idx].post_receptors[0].density = 1.0f;
                    synapses[idx].weight = 0.0f;  // silent: AMPAR ещё не встроен
                    // Микродомены (как у существующих синапсов): пре-бутон + пост-шипик
                    synapses[idx].bouton_Ca = 0.0f;
                    synapses[idx].spine_Ca = 0.0f;
                    synapses[idx].spine_camkii = 0.0f;
                    synapses[idx].spine_calcineurin = 0.0f;
                    synapses[idx].RRP = 0.0f;
                    synapses[idx].RRP_max = 10.0f;
                    synapses[idx].RRP_recovery = 0.02f;
                    synapses[idx].facilitation = 0.0f;
                    synapses[idx].depression = 0.0f;
                    synapses[idx].refractory = 0;
                    memset(g_nt_storage + synapses[idx].nt_offset, 0, g_nt_count * sizeof(float));
                    applied++;
                }
                break;
            }
            case CONSOL_EVENT_MODIFIER_DENSITY: {
                // param1 = modifier_type, param2 = new_density
                uint8_t mtype = (uint8_t)evt->param1;
                float new_density = evt->param2;
                if (new_density < 0.001f) new_density = 0.001f;
                if (new_density > 10000.0f) new_density = 10000.0f;  // литературные плотности до ~4000 (Nav AIS), было 5 — обрезало HCN(120)

                // Обновляем плотность на всех сегментах нейрона, имеющих этот модификатор
                for (uint32_t s = 0; s < num_segments; s++) {
                    if (segments[s].neuron_id != evt->neuron_id) continue;
                    for (uint8_t j = 0; j < segments[s].modifier_count; j++) {
                        if (seg_modifier(&segments[s], j).type == mtype) {
                            seg_modifier(&segments[s], j).density = new_density;
                            applied++;
                            break;
                        }
                    }
                }
                break;
            }
            case CONSOL_EVENT_NEW_SEGMENT: {
                uint32_t parent = evt->segment_a;
                if (parent >= num_segments) break;
                if (segments[parent].reserved1[0] != 0) break;  // tombstone
                if (*num_segments_ptr >= max_segments) break;
                uint32_t child = (*num_segments_ptr)++;
                Segment* s = &segments[child];
                memset(s, 0, sizeof(Segment));
                s->id = next_segment_id_++;
                s->neuron_id = evt->neuron_id;
                s->position = segments[parent].position;
                s->direction = segments[parent].direction;
                s->length = (evt->param1 > 0.0f) ? evt->param1 : segments[parent].length;
                s->radius = (evt->param2 > 0.0f) ? evt->param2 : segments[parent].radius;
                s->V_m = segments[parent].V_m;
                // Наследуем ионный состав от родителя (нейрит непрерывен) — иначе GHK-каналы
                // нового сегмента видят нулевые ионы → NaN. Микродомены/буферы остаются 0.
                for (int k = 0; k < ION_COUNT; k++) {
                    s->intra_ions[k] = segments[parent].intra_ions[k];
                    s->extra_ions[k] = segments[parent].extra_ions[k];
                }
                for (int k = 0; k < NT_COUNT; k++)
                    seg_intra_nt(s, k) = seg_intra_nt(&segments[parent], k);
                if (connections && num_connections_ptr && *num_connections_ptr < max_connections) {
                    uint32_t c = (*num_connections_ptr)++;
                    connections[c].segment_a = parent;
                    connections[c].segment_b = child;
                    connections[c].is_intracellular = 1;
                    if (segments[parent].intra_connection_count < MAX_INTRACONNECTIONS_PER_SEGMENT)
                        segments[parent].intra_connection_ids[segments[parent].intra_connection_count++] = c;
                    if (s->intra_connection_count < MAX_INTRACONNECTIONS_PER_SEGMENT)
                        s->intra_connection_ids[s->intra_connection_count++] = c;
                }
                applied++;
                break;
            }
            case CONSOL_EVENT_REMOVE_SEGMENT: {
                uint32_t a = evt->segment_a;
                if (a >= num_segments) break;
                segments[a].reserved1[0] = 1;  // tombstone
                if (connections && num_connections_ptr) {
                    for (uint32_t c = 0; c < *num_connections_ptr; c++) {
                        if (connections[c].segment_a == a || connections[c].segment_b == a)
                            connections[c].segment_a = connections[c].segment_b = UINT32_MAX;  // tombstone
                    }
                }
                applied++;
                break;
            }
        }
    }

    event_count_.store(kept, std::memory_order_release);
    return applied;
}

bool ConsolidationThread::enqueueEvent(const ConsolidationEvent& evt) {
    std::lock_guard<std::mutex> lock(event_mutex_);
    ConsolidationEvent* slot = reserve_event_slot(pending_events_, event_count_);
    if (!slot) return false;
    *slot = evt;
    return true;
}

// Топология: tip-сегмент (MOD_GROWTH_CONE) с length>SEG_MAX → NEW_SEGMENT; length<SEG_MIN → REMOVE_SEGMENT.
void ConsolidationThread::emitTopologyEvents(uint64_t tick) {
    if (!segments_ || !num_segments_ptr_) return;
    for (uint32_t i = 0; i < *num_segments_ptr_; i++) {
        Segment* s = &segments_[i];
        if (s->reserved1[0] != 0) continue;
        bool is_tip = false;
        for (uint8_t j = 0; j < s->modifier_count; j++)
            if (seg_modifier(s, j).type == MOD_GROWTH_CONE) { is_tip = true; break; }
        if (!is_tip) continue;
        ConsolidationEvent evt{};
        if (s->length > GROWTH_CONE_SEG_MAX) {
            evt.event_type = CONSOL_EVENT_NEW_SEGMENT;
            evt.neuron_id = s->neuron_id;
            evt.segment_a = i;
            evt.param1 = GROWTH_CONE_TIP_LEN;
            evt.param2 = s->radius;
            evt.apply_tick = tick + 10;
            enqueueEvent(evt);
            s->length = GROWTH_CONE_TIP_LEN;
        } else if (s->length < GROWTH_CONE_SEG_MIN) {
            evt.event_type = CONSOL_EVENT_REMOVE_SEGMENT;
            evt.neuron_id = s->neuron_id;
            evt.segment_a = i;
            evt.apply_tick = tick + 10;
            enqueueEvent(evt);
        }
    }
}

void ConsolidationThread::threadLoop() {
    uint64_t last_check_tick = 0;

    while (running_.load()) {
        uint64_t current_tick = tick_counter_ ? *tick_counter_ : 0;
        uint32_t interval = global_interval_.load();
        if (interval == 0) {
            // Консолидация отключена — спим
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            continue;
        }

        // Догоняем все пропущенные циклы — детерминированно по тикам, а не по wall-clock.
        while (last_check_tick + interval <= current_tick && running_.load()) {
            last_check_tick += interval;
            runConsolidationCycle(last_check_tick);

            // Обновить снимок ядер для Studio
            if (nucleus_snapshot_ && nuclei_) {
                std::lock_guard<std::mutex> lock(nucleus_mutex_);
                memcpy(nucleus_snapshot_, nuclei_, num_nuclei_ * sizeof(Nucleus));
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

void ConsolidationThread::runConsolidationCycle(uint64_t current_tick) {
    std::lock_guard<std::mutex> nucleus_lock(nucleus_mutex_);
    static bool genes_registered = false;
    if (!genes_registered) { gene_builtin_register(); genes_registered = true; }
    if (!segments_ || !synapses_ || !neurons_ || !nuclei_ || !num_synapses_ptr_) return;
    uint32_t n_syn = *num_synapses_ptr_;
    const float dt_consol = dt_consol_sec_.load();  // медленный шаг (с био-времени) за этот цикл

    // ── Фаза 1: обновление генной активности из сигналов ────────────
    for (uint32_t n = 0; n < num_nuclei_; n++) {
        Nucleus* nc = &nuclei_[n];
        if (!nc->enabled) continue;
        uint32_t interval = nc->consolidation_interval_ticks;
        if (interval == 0) interval = global_interval_.load();
        if (nc->last_consolidation_tick + interval > current_tick) continue;
        nc->last_consolidation_tick = (uint32_t)current_tick;

        // Гомеостатическая само-юстировка: NFAT-ветка (гипоактивность → ↑возбудимость).
        // Ca_avg < Ca_target → кальциневрин дефосфорилирует NFAT → ядерная транслокация.
        float nfat = 0.0f;
        if (homeo_states_) {
            HomeostaticState* hs = &homeo_states_[n];
            if (hs->ca_target > 0.0f) {
                float err = hs->ca_target - hs->ca_avg;          // >0 = гипоактивность
                float nfat_target = err > 0.0f ? fminf(err / HOMEOSTATIC_NFAT_GAIN, 1.0f) : 0.0f;
                float nfat_alpha = 1.0f - expf(-dt_consol / HOMEOSTATIC_NFAT_TAU_S);
                hs->nfat_level += (nfat_target - hs->nfat_level) * nfat_alpha;
                nfat = hs->nfat_level;
            }
        }

        // Генная сеть (фаза 1) — интерпретатор декларативных правил (gene_builtin)
        run_gene_phase1(nc, nfat, dt_consol);
    }

    // ── Фаза 2: трансляция ген→белок ────────────────────────────────
    for (uint32_t n = 0; n < num_nuclei_; n++) {
        Nucleus* nc = &nuclei_[n];
        if (!nc->enabled) continue;
        float synth_rate = nc->protein_synthesis_rate;
        if (synth_rate < 0.001f) synth_rate = 0.001f;

        float prot_alpha = 1.0f - expf(-HOMEOSTATIC_PROTEIN_RATE_S * synth_rate * dt_consol);
        for (int g = 0; g < GENE_COUNT; g++) {
            GENE_PROT(nc, g) += (GENE_ACT(nc, g) - GENE_PROT(nc, g)) * prot_alpha;
            if (GENE_PROT(nc, g) < 0.0f) GENE_PROT(nc, g) = 0.0f;
            if (GENE_PROT(nc, g) > 1.0f) GENE_PROT(nc, g) = 1.0f;
        }

        // Читаем translation_rate из соматического PROTEIN_SYNTH
        uint32_t soma_idx = neurons_[n].segment_start + neurons_[n].soma_index;
        if (soma_idx < *num_segments_ptr_) {
            Segment* soma = &segments_[soma_idx];
            for (uint8_t j = 0; j < soma->modifier_count; j++) {
                if (seg_modifier(soma, j).type == MOD_PROTEIN_SYNTH) {
                    nc->protein_synthesis_rate = seg_modifier(soma, j).state[0];
                }
                // Передаём amino_acid_level в MTORC1
                if (seg_modifier(soma, j).type == MOD_MTORC1) {
                    seg_modifier(soma, j).state[3] = nc->amino_acid_level;
                }
            }
        }
    }

    // ── Protein→synapse mapping (BION v7): protein levels → RRP параметры ──
    // Био: трансляция белков (Munc13-1, SYT1, CPLX1) меняет везикулярную динамику.
    // Выполняется ПОСЛЕ Phase 2 (protein_level[] обновлён) и ДО Phase 3 (структурные решения).
    // Этот проход автоматически работает для CPU/GPU/daemon — все пути читают поля Synapse.
    if (synapses_ && num_synapses_ptr_ && segments_) {
        uint32_t n_syn = *num_synapses_ptr_;
        for (uint32_t s = 0; s < n_syn; s++) {
            Synapse* syn = &synapses_[s];
            if (syn->id == 0) continue; // tombstone
            if (!syn->post_receptor_count) continue; // gap junction
            uint32_t pre_seg = syn->pre_segment;
            if (pre_seg < *num_segments_ptr_) {
                uint32_t pre_nid = segments_[pre_seg].neuron_id;
                if (pre_nid < num_nuclei_) {
                    float pl[GENE_COUNT];
                    for (int g = 0; g < GENE_COUNT; g++) {
                        float* p = gene_protein_slot(&nuclei_[pre_nid], g);
                        pl[g] = p ? *p : 0.0f;
                    }
                    rrp_apply_protein_mapping(syn, pl);
                }
            }
        }
    }

    // ── Фаза 3: структурные решения ─────────────────────────────────
    // unique_lock: released before phase 3e, whose enqueueEvent() takes
    // event_mutex_ itself (std::mutex is not recursive).
    std::unique_lock<std::mutex> event_lock(event_mutex_);
    if (event_count_.load() >= MAX_CONSOL_EVENTS - 10) return; // почти заполнена

    for (uint32_t n = 0; n < num_nuclei_; n++) {
        Nucleus* nc = &nuclei_[n];
        if (!nc->enabled) continue;
        int events_for_this_neuron = 0;

        // ── 3a: Элиминация синапсов (LTD + дестабилизация адгезии MMP9) ──
        // Био: кальциневрин (LTD) помечает слабый синапс; MMP9 (протеаза) расщепляет
        // neuroligin → P_adhere падает → синапс «отклеивается» и удаляется.
        float mmp9 = GENE_PROT(nc, GENE_MMP9);
        float nlgn = GENE_PROT(nc, GENE_NEUROLIGIN) + GENE_PROT(nc, GENE_NLGN1);
        float p_detach = mmp9 * (1.0f - nlgn);  // 0..1: расщепление адгезии
        for (uint32_t s = 0; s < n_syn && event_count_.load() < MAX_CONSOL_EVENTS; s++) {
            if (synapses_[s].id == 0) continue;
            Synapse* syn = &synapses_[s];
            if (syn->post_segment >= *num_segments_ptr_) continue;
            Segment* post = &segments_[syn->post_segment];
            if (post->neuron_id != nc->neuron_id) continue;

            float calcineurin = 0.0f;
            for (uint8_t j = 0; j < post->modifier_count; j++)
                if (seg_modifier(post, j).type == MOD_CALCINEURIN)
                    calcineurin = seg_modifier(post, j).state[0];

            if (calcineurin > 0.3f && syn->weight < 0.05f && p_detach > 0.3f) {
                ConsolidationEvent* evt = reserve_event_slot(pending_events_, event_count_);
                if (evt) {
                    evt->event_type = CONSOL_EVENT_DELETE_SYNAPSE;
                    evt->neuron_id = nc->neuron_id;
                    evt->segment_a = syn->pre_segment;
                    evt->segment_b = syn->post_segment;
                    evt->apply_tick = current_tick + 100;
                    events_for_this_neuron++;
                }
                break; // не более 1 удаления за цикл
            }
        }

        // ── 3b: Новые синапсы (synaptogenesis) ──────────────────────
        if (GENE_PROT(nc, GENE_ARC) > 0.6f &&
            GENE_PROT(nc, GENE_PSD95) > 0.5f &&
            GENE_PROT(nc, GENE_MMP9) > 0.3f &&
            GENE_PROT(nc, GENE_BDNF) > 0.5f &&
            events_for_this_neuron == 0) {

            // Найти партнёра по АДГЕЗИИ: P_contact = P_proximity(d)·P_adhere([neurexin]_pre·[neuroligin]_post)
            uint32_t soma_idx = neurons_[n].segment_start + neurons_[n].soma_index;
            float best_P = 0.01f;   // минимальная вероятность контакта
            uint32_t best_seg = UINT32_MAX;
            uint32_t best_post_seg = soma_idx;
            // пост-нейрон = текущее ядро: его neuroligin (общий + NLGN1)
            float nlgn_post = GENE_PROT(nc, GENE_NEUROLIGIN) + GENE_PROT(nc, GENE_NLGN1);

            for (uint32_t i = 0; i < *num_segments_ptr_; i++) {
                if (segments_[i].neuron_id == nc->neuron_id) continue;
                uint32_t pre_nid = segments_[i].neuron_id;
                float nrxn_pre = pre_nid < num_nuclei_ ? GENE_PROT(&nuclei_[pre_nid], GENE_NEUREXIN) : 0.0f;

                float dx = segments_[i].position.x - segments_[soma_idx].position.x;
                float dy = segments_[i].position.y - segments_[soma_idx].position.y;
                float dz = segments_[i].position.z - segments_[soma_idx].position.z;
                float dist = sqrtf(dx*dx + dy*dy + dz*dz);

                float P_prox = expf(-(dist*dist) / (2.0f * ADHESION_REACH_UM * ADHESION_REACH_UM));
                float P_adh  = 1.0f - expf(-ADHESION_AREA_UM2 * ADHESION_K2D * nrxn_pre * nlgn_post);
                float P_contact = P_prox * P_adh;

                if (P_contact > best_P && dist > 0.1f) {
                    bool already_connected = false;
                    for (uint32_t s = 0; s < n_syn; s++) {
                        if (synapses_[s].id != 0 &&
                            synapses_[s].pre_segment == i &&
                            synapses_[s].post_segment == soma_idx) {
                            already_connected = true; break;
                        }
                    }
                    if (!already_connected) { best_P = P_contact; best_seg = i; }
                }
            }

            if (best_seg != UINT32_MAX) {
                ConsolidationEvent* evt = reserve_event_slot(pending_events_, event_count_);
                if (evt) {
                    evt->event_type = CONSOL_EVENT_NEW_SYNAPSE;
                    evt->neuron_id = nc->neuron_id;
                    evt->segment_a = best_seg;
                    evt->segment_b = best_post_seg;
                    evt->param1 = 0.1f;  // weight
                    evt->param2 = 0.1f;  // post_area
                    evt->param3 = 0.1f;  // pre_area
                    evt->apply_tick = current_tick + 100;
                }
            }
        }

        // ── 3c: Изменение диаметра (Cofilin/F-actin) ────────────────
        float F_actin = 0.5f; // default
        uint32_t soma_idx = neurons_[n].segment_start + neurons_[n].soma_index;
        if (soma_idx < *num_segments_ptr_) {
            for (uint8_t j = 0; j < segments_[soma_idx].modifier_count; j++)
                if (seg_modifier(&segments_[soma_idx], j).type == MOD_COFILIN)
                    F_actin = seg_modifier(&segments_[soma_idx], j).state[3];
        }

        float cofilin_protein = GENE_PROT(nc, GENE_COFILIN);
        float delta_r = (F_actin - 0.5f) * 0.02f * segments_[soma_idx].radius * cofilin_protein;
        if (delta_r > 0.2f * segments_[soma_idx].radius)
            delta_r = 0.2f * segments_[soma_idx].radius;
        if (delta_r < -0.2f * segments_[soma_idx].radius)
            delta_r = -0.2f * segments_[soma_idx].radius;

        if (fabsf(delta_r) > 0.001f) {
            // Применяем к соме и дендритам нейрона (вариант B: фильтр neuron_id, не сплошность)
            for (uint32_t i = 0; i < *num_segments_ptr_; i++) {
                if (segments_[i].neuron_id != nc->neuron_id) continue;
                ConsolidationEvent* evt = reserve_event_slot(pending_events_, event_count_);
                if (!evt) break;  // queue full
                evt->event_type = CONSOL_EVENT_DIAMETER_CHANGE;
                evt->neuron_id = nc->neuron_id;
                evt->segment_a = i;
                evt->param1 = delta_r;
                evt->apply_tick = current_tick + 100;
            }
        }

        // ── 3d: Изменение плотности AMPA-рецепторов ─────────────────
        float gluR_change = (GENE_PROT(nc, GENE_GLUR1) + GENE_PROT(nc, GENE_GLUR2)) * 0.5f;
        gluR_change = (gluR_change - 0.5f) * 0.01f; // ±0.5%

        if (fabsf(gluR_change) > 0.0005f) {
            for (uint32_t s = 0; s < n_syn && event_count_.load() < MAX_CONSOL_EVENTS; s++) {
                if (synapses_[s].id == 0) continue;
                if (synapses_[s].post_segment >= *num_segments_ptr_) continue;
                if (segments_[synapses_[s].post_segment].neuron_id != nc->neuron_id) continue;

                ConsolidationEvent* evt = reserve_event_slot(pending_events_, event_count_);
                if (evt) {
                    evt->event_type = CONSOL_EVENT_RECEPTOR_CHANGE;
                    evt->neuron_id = nc->neuron_id;
                    evt->segment_b = synapses_[s].post_segment;
                    evt->param1 = gluR_change;
                    evt->param2 = MOD_NT_RECEPTOR_AMPA;
                    evt->apply_tick = current_tick + 100;
                }
                break; // один синапс за цикл
            }
        }

        // ── Генная экспрессия → плотность ионных каналов (фаза 2) ────
        // GeneModMap: protein_level (комбинация генов) → modifier.density.
        // Core НЕ строит сети: density меняется ТОЛЬКО у каналов под гомеостазом
        // (core_add_homeo_mod → homeoLookup), иначе protein пишется напрямую в density
        // и уничтожает литературные плотности (HCN 120→0 → Ca²⁺ runaway 103µM).
        for (uint16_t i = 0; i < nc->gene_count; i++) {
            uint16_t g = nuc_gene(nc, i).id;
            if (g >= MAX_GENES) continue;
            const GeneModMap* m = &gene_mod_map[g];
            if (m->mod_type == 0) continue;

            float baseline = 0.0f, p0 = 0.0f;
            if (!homeoLookup(n, (uint8_t)m->mod_type, &baseline, &p0)) continue;

            float protein = gene_mod_protein(m, nc);
            float target_density = baseline * (1.0f + HOMEOSTATIC_K * (protein - p0));

            if (event_count_.load() >= MAX_CONSOL_EVENTS - 10) break;

            ConsolidationEvent* evt = reserve_event_slot(pending_events_, event_count_);
            if (!evt) break;  // queue full
            evt->event_type = CONSOL_EVENT_MODIFIER_DENSITY;
            evt->neuron_id = nc->neuron_id;
            evt->param1 = (float)m->mod_type;
            evt->param2 = target_density;
            evt->apply_tick = current_tick + 200;
        }
    }

    // Фаза 3e: топология роста/элиминации отростков (tip-сегменты → события)
    event_lock.unlock();
    emitTopologyEvents(current_tick);
}
