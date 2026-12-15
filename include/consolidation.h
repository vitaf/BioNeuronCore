// Copyright (c) 2026 Фешин Виталий Александрович / Vitaly Alexandrovich Feshin.
// E-mail: feshin2004@mail.ru, vfeshin@mindcopy.ru. Тел.: +7(918)345-75-18.
// Краснодар, Россия / Krasnodar, Russia. Все права защищены. All rights reserved.
//
// Консолидация/реконсолидация (двухстадийная память) — фоновый поток структурной пластичности.
// Запускается при старте симуляции, работает параллельно с шагами 1-4.
// Читает segments/synapses/nuclei без блокировок, пишет ConsolidationEvent в очередь.
// Симуляционный поток применяет события на шаге 5.

#pragma once
#include "types.h"
#include <atomic>
#include <mutex>
#include <thread>

// ── Структура для кэширования V_m-паттерна (детекция reactivation) ──────
#define REACTIVATION_WINDOW 1000  // тиков истории V_m для сравнения паттернов
#define REACTIVATION_CORR_THRESHOLD 0.7f

typedef struct {
    float    v_m_history[REACTIVATION_WINDOW];  // кольцевой буфер V_m сомы
    uint32_t head;                              // текущая позиция записи
    uint32_t count;                             // количество записанных отсчётов
} ReactivationBuffer;

// ── Гомеостатическая интринсивная пластичность (само-юстировка) ──────
// Прототип (#98/задача A): setpoint по Ca²⁺ (LeMasson 1993) + NFAT-ветка (гипоактивность).
// Временно живёт параллельным массивом в ConsolidationThread (НЕ сериализуется в .bion).
// Миграция потом: свернуть в хвост struct Nucleus (BION v15).
#define HOMEOSTATIC_MAX_MODS 4          // прототип: HCN + запас
#define HOMEOSTATIC_CA_AVG_ALPHA   0.0005f  // EMA Ca²⁺ (τ ~ 2000 тиков = 0.2 с при dt=0.1 мс)
#define HOMEOSTATIC_NFAT_GAIN      0.05f    // µM: ошибка setpoint → NFAT-драйв
#define HOMEOSTATIC_NFAT_TAU_S     300.0f   // NFAT-транслокация τ ≈ 5 мин (LeMasson 1993 / O'Leary 2014)
#define HOMEOSTATIC_NFAT_HCN_GAIN  0.5f     // вклад NFAT в транскрипцию HCN (ген-правило GENE_HCN1)
#define HOMEOSTATIC_PROTEIN_RATE_S 0.003f   // трансляция белка: first-order rate (s⁻¹), τ ≈ 333 с
#define HOMEOSTATIC_K              0.5f     // density = baseline·(1 + K·(protein − protein0))

typedef struct {
    float    ca_target;                             // setpoint (µM), заполняет Studio
    uint8_t  mod_type[HOMEOSTATIC_MAX_MODS];        // модификаторы под гомеостазом
    float    baseline_density[HOMEOSTATIC_MAX_MODS];// литературная плотность
    float    protein0[HOMEOSTATIC_MAX_MODS];        // опорный protein_level
    uint8_t  mod_count;                             // сколько модификаторов заполнено
    uint8_t  _pad[3];
    float    ca_avg;                                // EMA Ca²⁺ сомы (µM), считает Core
    float    nfat_level;                            // 0..1, считает Core
} HomeostaticState;

class ConsolidationThread {
public:
    ConsolidationThread();
    ~ConsolidationThread();

    // Вызывается при старте симуляции
    void start(Segment* segments, uint32_t* num_segments_ptr, uint32_t max_segments,
               IntraConnection* connections, uint32_t* num_connections_ptr, uint32_t max_connections,
               Synapse* synapses, uint32_t* num_synapses_ptr, uint32_t max_synapses,
               Neuron* neurons, uint32_t num_neurons,
               Nucleus* nuclei, uint32_t num_nuclei,
               uint64_t* tick_counter);

    void stop();
    bool isRunning() const { return running_.load(); }

    // Потокобезопасное применение ожидающих событий к данным симуляции
    // Вызывается из simulation_host.cpp на шаге 5.
    // Возвращает количество применённых событий.
    // Events whose apply_tick is later than current_tick stay queued (compacted
    // to the front) for a later call; the default UINT64_MAX applies every
    // queued event, as before.
    uint32_t applyPendingEvents(Segment* segments, uint32_t* num_segments_ptr, uint32_t max_segments,
                                IntraConnection* connections, uint32_t* num_connections_ptr, uint32_t max_connections,
                                Synapse* synapses, uint32_t* num_synapses_ptr, uint32_t max_synapses,
                                uint64_t current_tick = UINT64_MAX);

    // Конфигурация
    void setGlobalInterval(uint32_t ticks);  // 0 = OFF
    uint32_t getGlobalInterval() const { return global_interval_.load(); }
    void setConsolidationDt(float dt_consol_sec);  // медленный шаг (с) за цикл — развязан от электрического dt
    float getConsolidationDt() const { return dt_consol_sec_.load(); }
    uint32_t getPendingEventCount() const { return event_count_.load(); }

    // Для Studio: снимок ядра нейрона
    bool getNucleusSnapshot(uint32_t neuron_idx, Nucleus* out) const;
    bool setNucleus(uint32_t neuron_idx, const Nucleus* data);  // запись ядра из Studio

    // Сома→Nucleus связь (вызывается каждый тик из simulation_host.cpp шаг 2.5b)
    void updateNucleusFromSoma(Segment* segments, Neuron* neurons,
                                Nucleus* nuclei, uint32_t num_neurons);

    // ── Гомеостатическая само-юстировка (прототип, runtime-конфигурация) ──
    void setHomeoTarget(uint32_t neuron_idx, float ca_target);
    void addHomeoMod(uint32_t neuron_idx, uint8_t mod_type, float baseline, float protein0);
    bool getHomeoState(uint32_t neuron_idx, float* ca_avg, float* nfat_level) const;

    // Потокобезопасная копия protein_level (чтение из simulation-потока, шаг 3).
    bool getProteinLevel(uint32_t neuron_idx, float* out_levels /*[GENE_COUNT]*/) const;

    // Поставить событие в очередь (для тестов топологии).
    bool enqueueEvent(const ConsolidationEvent& evt);

    // Топология роста/элиминации отростков: tip-сегменты (MOD_GROWTH_CONE) → события.
    void emitTopologyEvents(uint64_t tick);

private:
    void threadLoop();

    // Один цикл консолидации: ген→белок→структура
    void runConsolidationCycle(uint64_t current_tick);

    // ── Читаемые указатели (устанавливаются один раз при start) ──────
    Segment*          segments_ = nullptr;
    IntraConnection*  connections_ = nullptr;
    Synapse*          synapses_ = nullptr;
    Neuron*           neurons_ = nullptr;
    Nucleus*          nuclei_ = nullptr;
    uint32_t*         num_segments_ptr_ = nullptr;
    uint32_t          max_segments_ = 0;
    uint32_t*         num_connections_ptr_ = nullptr;
    uint32_t          max_connections_ = 0;
    uint32_t*         num_synapses_ptr_ = nullptr;
    uint32_t          max_synapses_ = 0;
    uint32_t          num_neurons_ = 0;
    uint32_t          num_nuclei_ = 0;
    uint64_t*         tick_counter_ = nullptr;
    uint32_t          next_segment_id_ = 0;  // скан-максимум + 1 при start()

    // ── Поток ────────────────────────────────────────────────────────
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<uint32_t> global_interval_{10000};
    std::atomic<float> dt_consol_sec_{1.0f};   // медленный шаг консолидации (с био-времени за цикл)

    // ── Очередь событий (producer: consolidation, consumer: simulation) ──
    std::mutex event_mutex_;
    ConsolidationEvent pending_events_[MAX_CONSOL_EVENTS];
    std::atomic<uint32_t> event_count_{0};

    // ── Снимки ядер для Studio (double-buffered, mutex) ──────────────
    mutable std::mutex nucleus_mutex_;
    Nucleus* nucleus_snapshot_ = nullptr;

    // ── Буферы реактивации для реконсолидации ────────────────────────
    ReactivationBuffer* reactivation_buffers_ = nullptr;

    // ── Гомеостатическая само-юстировка (прототип) ───────────────────
    HomeostaticState* homeo_states_ = nullptr;   // [num_nuclei], выделяется в start()
    bool homeoLookup(uint32_t n, uint8_t mod_type, float* baseline, float* protein0) const;
};
