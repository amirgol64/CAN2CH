#include "gateway.h"

#include <string.h>

#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "can1_twai.h"
#include "config.h"
#include "filter.h"
#include "ring.h"
#include "stats.h"
#include "xl2515.h"

#define CAN1_TASK_PRIO 20
#define CAN2_TASK_PRIO 19
#define CAN1_TX_TASK_PRIO 18
#define RT_CORE 1
#define TX_TIMEOUT_US 100000 /* give up on a frame a bus cannot send */
#define HEALTH_PERIOD_US 100000

static const char *TAG = "gateway";

gateway_counters_t g_counters;

static ring_t s_ring12;          /* CAN1 receive task -> CAN2 task */
static ring_t s_ring21;          /* CAN2 task -> CAN1 transmit task */
static QueueHandle_t s_inject2;  /* test frames for CAN2 */
static TaskHandle_t s_can1_task;
static TaskHandle_t s_can2_task;
static TaskHandle_t s_can1_tx_task;
static SemaphoreHandle_t s_started;
static atomic_bool s_reconf1;
static atomic_bool s_reconf2;
static atomic_bool s_forwarding;
static atomic_bool s_can1_listen_only; /* CAN1 cannot transmit: CAN2 -> CAN1 is off */

/*
 * Timed unblock. s_unlock_key packs the trigger as bus << 30 | ext << 29 | id,
 * so the receive tasks read it in one load; it is set even while the feature
 * is off, so the trigger's presence is always tracked. s_unlock_seen is when
 * the trigger last arrived (0 = not seen since it was set). While the window
 * is open, s_unlock_until holds its end; 0 means closed. All times are on a
 * millisecond clock that wraps every 49 days.
 */
static atomic_uint s_unlock_key;
static atomic_bool s_unlock_on;
static atomic_uint s_unlock_ms;
static atomic_uint s_unlock_gap;
static atomic_uint s_unlock_seen;
static atomic_uint s_unlock_until;

static atomic_uint s_queue_peak[2];
static atomic_uint s_can2_state; /* index into k_can2_states */
static atomic_uint s_can2_tec, s_can2_rec, s_can2_xtal;
static int s_detected_xtal; /* CAN2 task only: measured once, then reused */
static const char *const k_can2_states[] = {"absent", "active", "warning", "passive", "bus-off"};
enum { C2_ABSENT, C2_ACTIVE, C2_WARNING, C2_PASSIVE, C2_BUSOFF };

/* ---------------- timed unblock ---------------- */

static inline uint32_t unlock_key(int bus, uint32_t id, bool ext)
{
    return ((uint32_t)bus << 30) | (ext ? (1u << 29) : 0u) | (id & CAN_EXT_ID_MAX);
}

static inline uint32_t clock_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/*
 * A trigger frame arrived. Only its appearance opens the window: the first
 * frame after the trigger was silent for the re-arm time (or never seen).
 * Frames that keep coming leave the window alone, so it closes on time even
 * while the trigger is still being sent.
 */
static void unlock_trigger(void)
{
    uint32_t now = clock_ms();
    uint32_t last = atomic_exchange(&s_unlock_seen, now ? now : 1u);
    if (last != 0 && now - last <= atomic_load_explicit(&s_unlock_gap, memory_order_relaxed)) {
        return; /* still present */
    }
    if (atomic_load_explicit(&s_unlock_on, memory_order_relaxed)) {
        uint32_t until = now + atomic_load_explicit(&s_unlock_ms, memory_order_relaxed);
        atomic_store(&s_unlock_until, until ? until : 1u);
        atomic_fetch_add_explicit(&g_counters.unlock_triggers, 1, memory_order_relaxed);
    }
}

bool gateway_unlock_present(void)
{
    uint32_t last = atomic_load(&s_unlock_seen);
    return last != 0 && clock_ms() - last <= atomic_load(&s_unlock_gap);
}

uint32_t gateway_unlock_remaining_ms(void)
{
    uint32_t until = atomic_load(&s_unlock_until);
    if (until == 0) {
        return 0;
    }
    int32_t left = (int32_t)(until - clock_ms());
    if (left > 0) {
        return (uint32_t)left;
    }
    /*
     * Expired: mark it closed, so a window from long ago cannot look open
     * again when the clock wraps. Leave it if a trigger has just reopened it.
     */
    atomic_compare_exchange_strong(&s_unlock_until, &until, 0u);
    return 0;
}

static void apply_unlock(void)
{
    atomic_store(&s_unlock_ms, g_cfg.unlock_ms);
    atomic_store(&s_unlock_gap, g_cfg.unlock_gap_ms);
    uint32_t key = unlock_key(g_cfg.unlock_bus, g_cfg.unlock_id, g_cfg.unlock_ext);
    if (atomic_exchange(&s_unlock_key, key) != key) {
        atomic_store(&s_unlock_seen, 0u); /* a new trigger has not been seen yet */
    }
    /*
     * Presence is tracked while the feature is off too, so switching it on
     * while the trigger is already arriving does not open the window.
     */
    atomic_store(&s_unlock_on, g_cfg.unlock_enabled);
    if (!g_cfg.unlock_enabled) {
        atomic_store(&s_unlock_until, 0u); /* switching it off closes an open window */
    }
}

/* ---------------- routing, shared by both directions ---------------- */

/*
 * Filter a received frame and queue it for the other bus. Called by the
 * receiving task only (the single producer of that direction's ring).
 * Never waits: reception must not stall.
 */
static void route(int dir, const can_frame_t *f)
{
    gateway_dir_counters_t *c = &g_counters.dir[dir];
    ring_t *ring = (dir == GW_DIR_1TO2) ? &s_ring12 : &s_ring21;
    TaskHandle_t consumer = (dir == GW_DIR_1TO2) ? s_can2_task : s_can1_tx_task;
    bool ext = (f->flags & CAN_FLAG_EXT) != 0;

    /* Checked first, so the trigger frame that opens the window passes the blocklist. */
    if (atomic_load_explicit(&s_unlock_key, memory_order_relaxed) ==
        unlock_key(dir == GW_DIR_1TO2 ? 1 : 2, f->id, ext)) {
        unlock_trigger();
    }

    bool blocked = false;
    if (!atomic_load_explicit(&s_forwarding, memory_order_relaxed) ||
        (dir == GW_DIR_2TO1 && atomic_load_explicit(&s_can1_listen_only, memory_order_relaxed))) {
        atomic_fetch_add_explicit(&c->not_forwarded, 1, memory_order_relaxed);
    } else if ((blocked = filter_blocked(f->id, ext)) && gateway_unlock_remaining_ms() == 0) {
        atomic_fetch_add_explicit(&c->blocked, 1, memory_order_relaxed);
    } else if (ring_push(ring, f)) {
        atomic_fetch_add_explicit(&c->forwarded, 1, memory_order_relaxed);
        if (blocked) {
            atomic_fetch_add_explicit(&c->unlocked, 1, memory_order_relaxed);
        }
        xTaskNotifyGive(consumer);
        unsigned depth = ring_count(ring);
        if (depth > atomic_load_explicit(&s_queue_peak[dir], memory_order_relaxed)) {
            atomic_store_explicit(&s_queue_peak[dir], depth, memory_order_relaxed);
        }
    } else {
        atomic_fetch_add_explicit(&c->dropped, 1, memory_order_relaxed);
    }
}

/* ---------------- CAN1: receive, filter, queue ---------------- */

static void can1_task(void *arg)
{
    can1_start(g_cfg.bitrate1, g_cfg.listen_only1);
    xSemaphoreGive(s_started);
    esp_task_wdt_add(NULL);

    can_frame_t f;
    unsigned n = 0;
    int64_t last_retry = 0;
    for (;;) {
        esp_task_wdt_reset();
        if (atomic_exchange(&s_reconf1, false)) {
            can1_stop();
            can1_start(g_cfg.bitrate1, g_cfg.listen_only1);
        } else if (!can1_running()) {
            /* The driver failed to start: keep trying rather than stay deaf. */
            int64_t now = esp_timer_get_time();
            if (now - last_retry > 1000000) {
                last_retry = now;
                can1_start(g_cfg.bitrate1, g_cfg.listen_only1);
            }
        }
        if (!can1_receive(&f, pdMS_TO_TICKS(20))) {
            can1_poll_alerts();
            continue;
        }
        atomic_fetch_add_explicit(&g_counters.can1_rx, 1, memory_order_relaxed);
        atomic_fetch_add_explicit(&g_counters.bits[0], can_frame_bits(&f), memory_order_relaxed);
        stats_update(0, &f);
        route(GW_DIR_1TO2, &f);

        if ((++n & 0x0F) == 0) {
            can1_sample_queue();
            if ((n & 0x3F) == 0) {
                can1_poll_alerts();
            }
        }
    }
}

/* ---------------- CAN1: send what CAN2 received ---------------- */

static void can1_tx_discard_queue(void)
{
    unsigned n = ring_flush(&s_ring21);
    if (n) {
        atomic_fetch_add(&g_counters.dir[GW_DIR_2TO1].dropped, n);
    }
}

static void can1_tx_task(void *arg)
{
    esp_task_wdt_add(NULL);
    can_frame_t f;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
        esp_task_wdt_reset();

        /* The ring keeps CAN2 arrival order; the driver queue keeps it too. */
        while (ring_pop(&s_ring21, &f)) {
            int64_t start = esp_timer_get_time();
            esp_err_t err;
            /*
             * Wait in short steps, so the driver lock is never held long
             * and the watchdog is fed, until the frame is accepted or CAN1
             * has made no room for TX_TIMEOUT_US.
             */
            while ((err = can1_transmit_wait(&f, pdMS_TO_TICKS(10))) == ESP_ERR_TIMEOUT &&
                   esp_timer_get_time() - start < TX_TIMEOUT_US) {
                esp_task_wdt_reset();
            }
            if (err == ESP_OK) {
                atomic_fetch_add_explicit(&g_counters.can1_tx, 1, memory_order_relaxed);
                atomic_fetch_add_explicit(&g_counters.bits[0], can_frame_bits(&f), memory_order_relaxed);
                continue;
            }
            /*
             * CAN1 is not sending: nothing acknowledges (unplugged, wrong
             * bitrate), bus-off, restarting or listen-only. Drop what is
             * stale rather than send it late.
             */
            unsigned stale = (err == ESP_ERR_TIMEOUT) ? can1_clear_tx_queue() : 0;
            atomic_fetch_add(&g_counters.can1_tx_fail, 1 + stale);
            can1_tx_discard_queue();
            break;
        }
    }
}

/* ---------------- CAN2: transmit in order, receive and forward ---------------- */

static void can2_discard_queue(void)
{
    unsigned n = ring_flush(&s_ring12);
    if (n) {
        atomic_fetch_add(&g_counters.dir[GW_DIR_1TO2].dropped, n);
    }
}

static void can2_received(const can_frame_t *f)
{
    atomic_fetch_add_explicit(&g_counters.can2_rx, 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&g_counters.bits[1], can_frame_bits(f), memory_order_relaxed);
    stats_update(1, f);
    route(GW_DIR_2TO1, f);
}

static bool can2_bringup(void)
{
    atomic_store(&s_can2_state, C2_ABSENT);
    if (!xl2515_reset()) {
        return false;
    }
    int xtal = g_cfg.xtal_mhz;
    if (xtal == 0) {
        /*
         * Measure only once per boot. A restart after a fault then uses the
         * same value, and a measurement disturbed by other work on this core
         * cannot change the bit timing mid-operation.
         */
        if (s_detected_xtal == 0) {
            s_detected_xtal = xl2515_detect_xtal();
            if (s_detected_xtal == 0) {
                s_detected_xtal = 16;
                ESP_LOGW(TAG, "assuming a 16 MHz crystal on the XL2515");
            }
        }
        xtal = s_detected_xtal;
    }
    atomic_store(&s_can2_xtal, (unsigned)xtal);
    if (!xl2515_start((uint32_t)xtal * 1000000u, g_cfg.bitrate2)) {
        return false;
    }
    ESP_LOGI(TAG, "CAN2 started at %u kbit/s (%d MHz crystal)", g_cfg.bitrate2, xtal);
    atomic_store(&s_can2_state, C2_ACTIVE);
    return true;
}

static void can2_task(void *arg)
{
    esp_task_wdt_add(NULL);
    esp_err_t err = xl2515_init(xTaskGetCurrentTaskHandle());
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "XL2515 SPI setup failed: %s", esp_err_to_name(err));
        for (;;) { /* stay alive: CAN1 keeps notifying this task */
            esp_task_wdt_reset();
            can2_discard_queue();
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }

    bool up = can2_bringup();
    bool tx_busy = false;
    int64_t tx_start = 0;
    int64_t last_health = 0;
    can_frame_t f;

    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(tx_busy ? 2 : 10));
        esp_task_wdt_reset();

        if (atomic_exchange(&s_reconf2, false)) {
            s_detected_xtal = 0; /* settings changed: measure again */
            up = false;
        }
        if (!up) {
            up = can2_bringup();
            tx_busy = false;
            if (!up) {
                can2_discard_queue();
                while (xQueueReceive(s_inject2, &f, 0)) {
                }
                vTaskDelay(pdMS_TO_TICKS(500));
                continue;
            }
        }

        bool work;
        do {
            work = false;
            int64_t now = esp_timer_get_time();

            if (xl2515_int_active()) {
                uint8_t intf, eflg;
                xl2515_read_flags(&intf, &eflg);
                if (intf & XL_INT_RX0) {
                    xl2515_read_rx(0, &f);
                    can2_received(&f);
                    work = true;
                }
                if (intf & XL_INT_RX1) {
                    xl2515_read_rx(1, &f);
                    can2_received(&f);
                    work = true;
                }
                if (intf & XL_INT_TX0) {
                    xl2515_clear_intf(XL_INT_TX0);
                    if (tx_busy) {
                        tx_busy = false;
                        atomic_fetch_add_explicit(&g_counters.can2_tx, 1, memory_order_relaxed);
                    }
                    work = true;
                }
                uint8_t other = intf & (XL_INT_ERR | XL_INT_MERR | XL_INT_WAK | XL_INT_TX1 | XL_INT_TX2);
                if (other) {
                    if (eflg & (XL_EFLG_RX0OVR | XL_EFLG_RX1OVR)) {
                        atomic_fetch_add(&g_counters.can2_rx_ovf, 1);
                        xl2515_clear_eflg(XL_EFLG_RX0OVR | XL_EFLG_RX1OVR);
                    }
                    if (eflg & XL_EFLG_TXBO) {
                        /* The chip rejoins the bus by itself; drop what is stale. */
                        atomic_fetch_add(&g_counters.can2_busoff, 1);
                        ESP_LOGW(TAG, "CAN2 bus-off");
                        if (tx_busy) {
                            xl2515_abort_tx0();
                            tx_busy = false;
                            atomic_fetch_add(&g_counters.can2_tx_fail, 1);
                        }
                        can2_discard_queue();
                    }
                    xl2515_clear_intf(other);
                    work = true;
                }
            }

            if (tx_busy && now - tx_start > TX_TIMEOUT_US) {
                /* Nothing is acknowledging on CAN2 (unplugged, wrong bitrate). */
                xl2515_abort_tx0();
                xl2515_clear_intf(XL_INT_TX0);
                tx_busy = false;
                atomic_fetch_add(&g_counters.can2_tx_fail, 1);
                can2_discard_queue();
            }

            /*
             * Only TXB0 is used, and the next frame is loaded when the
             * previous one has gone out, so CAN1 arrival order is kept.
             */
            if (!tx_busy && (xQueueReceive(s_inject2, &f, 0) || ring_pop(&s_ring12, &f))) {
                xl2515_send_tx0(&f);
                atomic_fetch_add_explicit(&g_counters.bits[1], can_frame_bits(&f), memory_order_relaxed);
                tx_busy = true;
                tx_start = now;
                work = true;
            }
        } while (work);

        int64_t now = esp_timer_get_time();
        if (now - last_health > HEALTH_PERIOD_US) {
            last_health = now;
            uint8_t tec, rec, eflg;
            xl2515_read_errors(&tec, &rec, &eflg);
            atomic_store(&s_can2_tec, tec);
            atomic_store(&s_can2_rec, rec);
            unsigned state = C2_ACTIVE;
            if (eflg & XL_EFLG_TXBO) {
                state = C2_BUSOFF;
            } else if (eflg & (XL_EFLG_TXEP | XL_EFLG_RXEP)) {
                state = C2_PASSIVE;
            } else if (eflg & XL_EFLG_EWARN) {
                state = C2_WARNING;
            }
            atomic_store(&s_can2_state, state);
            if (!xl2515_in_normal_mode()) {
                ESP_LOGW(TAG, "XL2515 left normal mode, restarting it");
                up = false;
            }
        }
    }
}

/* ---------------- public ---------------- */

bool gateway_start(void)
{
    atomic_store(&s_forwarding, g_cfg.forwarding);
    atomic_store(&s_can1_listen_only, g_cfg.listen_only1);
    apply_unlock();
    s_inject2 = xQueueCreate(16, sizeof(can_frame_t));
    s_started = xSemaphoreCreateBinary();
    /* Consumers first, so their handles exist before the producers notify them. */
    xTaskCreatePinnedToCore(can1_tx_task, "can1_tx", 4096, NULL, CAN1_TX_TASK_PRIO, &s_can1_tx_task, RT_CORE);
    xTaskCreatePinnedToCore(can2_task, "can2", 4096, NULL, CAN2_TASK_PRIO, &s_can2_task, RT_CORE);
    xTaskCreatePinnedToCore(can1_task, "can1_rx", 4096, NULL, CAN1_TASK_PRIO, &s_can1_task, RT_CORE);
    xSemaphoreTake(s_started, pdMS_TO_TICKS(3000));
    return can1_running();
}

void gateway_get_can2_status(can2_status_t *st)
{
    st->state = k_can2_states[atomic_load(&s_can2_state)];
    st->tec = (uint8_t)atomic_load(&s_can2_tec);
    st->rec = (uint8_t)atomic_load(&s_can2_rec);
    st->xtal_mhz = (uint8_t)atomic_load(&s_can2_xtal);
}

unsigned gateway_queue_depth(int dir)
{
    return ring_count(dir == GW_DIR_1TO2 ? &s_ring12 : &s_ring21);
}

unsigned gateway_queue_peak(int dir)
{
    return atomic_load(&s_queue_peak[dir == GW_DIR_1TO2 ? 0 : 1]);
}

unsigned gateway_queue_size(void)
{
    return RING_SIZE;
}

void gateway_reset_peaks(void)
{
    atomic_store(&s_queue_peak[0], 0);
    atomic_store(&s_queue_peak[1], 0);
    can1_reset_peak();
}

bool gateway_dir_2to1_possible(void)
{
    return !atomic_load(&s_can1_listen_only);
}

bool gateway_set_bus1(uint16_t kbps, bool listen_only)
{
    if (!config_bitrate_valid(kbps)) {
        return false;
    }
    if (g_cfg.bitrate1 != kbps || g_cfg.listen_only1 != listen_only) {
        g_cfg.bitrate1 = kbps;
        g_cfg.listen_only1 = listen_only;
        atomic_store(&s_can1_listen_only, listen_only);
        atomic_store(&s_reconf1, true);
        config_mark_dirty();
    }
    return true;
}

bool gateway_set_bus2(uint16_t kbps, uint8_t xtal_mhz)
{
    if (!config_bitrate_valid(kbps) || !config_xtal_valid(xtal_mhz)) {
        return false;
    }
    if (g_cfg.bitrate2 != kbps || g_cfg.xtal_mhz != xtal_mhz) {
        g_cfg.bitrate2 = kbps;
        g_cfg.xtal_mhz = xtal_mhz;
        atomic_store(&s_reconf2, true);
        if (s_can2_task) {
            xTaskNotifyGive(s_can2_task);
        }
        config_mark_dirty();
    }
    return true;
}

void gateway_set_forwarding(bool enabled)
{
    if (g_cfg.forwarding != enabled) {
        g_cfg.forwarding = enabled;
        config_mark_dirty();
    }
    atomic_store(&s_forwarding, enabled);
}

bool gateway_set_unlock(const config_t *next)
{
    if (!config_unlock_valid(next->unlock_bus, next->unlock_id, next->unlock_ext,
                             (long)next->unlock_ms, (long)next->unlock_gap_ms)) {
        return false;
    }
    if (g_cfg.unlock_enabled != next->unlock_enabled || g_cfg.unlock_bus != next->unlock_bus ||
        g_cfg.unlock_id != next->unlock_id || g_cfg.unlock_ext != next->unlock_ext ||
        g_cfg.unlock_ms != next->unlock_ms || g_cfg.unlock_gap_ms != next->unlock_gap_ms) {
        g_cfg.unlock_enabled = next->unlock_enabled;
        g_cfg.unlock_bus = next->unlock_bus;
        g_cfg.unlock_id = next->unlock_id;
        g_cfg.unlock_ext = next->unlock_ext;
        g_cfg.unlock_ms = next->unlock_ms;
        g_cfg.unlock_gap_ms = next->unlock_gap_ms;
        config_mark_dirty();
    }
    apply_unlock();
    return true;
}

void gateway_apply_config(void)
{
    atomic_store(&s_forwarding, g_cfg.forwarding);
    apply_unlock();
    atomic_store(&s_can1_listen_only, g_cfg.listen_only1);
    atomic_store(&s_reconf1, true);
    atomic_store(&s_reconf2, true);
    if (s_can2_task) {
        xTaskNotifyGive(s_can2_task);
    }
}

esp_err_t gateway_send(int bus, const can_frame_t *f)
{
    if (bus == 1) {
        esp_err_t err = can1_transmit(f);
        if (err == ESP_OK) {
            atomic_fetch_add(&g_counters.can1_tx, 1);
            atomic_fetch_add(&g_counters.bits[0], can_frame_bits(f));
        }
        return err;
    }
    if (bus == 2) {
        if (atomic_load(&s_can2_state) == C2_ABSENT) {
            return ESP_ERR_INVALID_STATE;
        }
        if (!xQueueSend(s_inject2, f, 0)) {
            return ESP_ERR_TIMEOUT;
        }
        xTaskNotifyGive(s_can2_task);
        return ESP_OK;
    }
    return ESP_ERR_INVALID_ARG;
}
