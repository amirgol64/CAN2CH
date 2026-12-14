#pragma once

/*
 * The forwarding core. Frames are forwarded in both directions and the
 * same blocklist applies to each:
 *
 *   CAN1 receive task -> ring -> CAN2 task (transmits on the XL2515)
 *   CAN2 task (receives on the XL2515) -> ring -> CAN1 transmit task
 */

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#include "can_frame.h"
#include "config.h"

/* Forwarding directions, used to index gateway_counters_t.dir. */
enum { GW_DIR_1TO2 = 0, GW_DIR_2TO1 = 1 };

typedef struct {
    atomic_uint forwarded;     /* frames queued for the other bus */
    atomic_uint blocked;       /* frames stopped by the blocklist */
    atomic_uint not_forwarded; /* frames received while this direction was off */
    atomic_uint dropped;       /* frames lost: queue full or the other bus not sending */
    atomic_uint unlocked;      /* blocklisted frames forwarded while the unblock window was open
                                  (also counted in forwarded) */
} gateway_dir_counters_t;

typedef struct {
    atomic_uint can1_rx;      /* frames received on CAN1 */
    atomic_uint can1_tx;      /* frames handed to the CAN1 driver (forwarded and test) */
    atomic_uint can1_tx_fail; /* frames given up after CAN1 stopped sending */
    atomic_uint can2_tx;      /* frames sent on CAN2 */
    atomic_uint can2_tx_fail; /* transmissions given up after a timeout */
    atomic_uint can2_rx;      /* frames received on CAN2 */
    atomic_uint can2_rx_ovf;  /* CAN2 receive buffer overflows */
    atomic_uint can2_busoff;  /* CAN2 bus-off events */
    atomic_uint unlock_triggers; /* trigger frames received (timed unblock) */
    gateway_dir_counters_t dir[2];
    atomic_uint bits[2];      /* approximate bits seen per bus, for bus load */
} gateway_counters_t;

typedef struct {
    const char *state; /* "absent", "active", "warning", "passive", "bus-off" */
    uint8_t tec;
    uint8_t rec;
    uint8_t xtal_mhz; /* crystal frequency in use */
} can2_status_t;

extern gateway_counters_t g_counters;

/* Start the tasks on core 1. Returns once CAN1 has started (or failed). */
bool gateway_start(void);

void gateway_get_can2_status(can2_status_t *st);
/* Frames waiting to be sent in one direction (GW_DIR_*). */
unsigned gateway_queue_depth(int dir);
/* Most frames ever waiting in one direction. */
unsigned gateway_queue_peak(int dir);
/* Capacity of each direction's queue. */
unsigned gateway_queue_size(void);
/* Reset the high-water marks of all queues. */
void gateway_reset_peaks(void);

/* False while CAN1 is listen-only: frames from CAN2 cannot be sent on CAN1. */
bool gateway_dir_2to1_possible(void);

/*
 * Settings. Each updates g_cfg, applies the change to the running bus and
 * schedules a save. Returns false if a value is not valid.
 */
bool gateway_set_bus1(uint16_t kbps, bool listen_only);
bool gateway_set_bus2(uint16_t kbps, uint8_t xtal_mhz);
/* Master switch for both directions. */
void gateway_set_forwarding(bool enabled);
/*
 * Timed unblock (the unlock_* fields of *next): when the trigger ID appears
 * on its bus, the blocklist is suspended in both directions for unlock_ms,
 * once; it opens again only after the trigger was silent for unlock_gap_ms.
 * Disabling it closes an open window at once. Returns false if a value is
 * not valid.
 */
bool gateway_set_unlock(const config_t *next);
/* Time left in the unblock window, 0 when the blocklist applies. */
uint32_t gateway_unlock_remaining_ms(void);
/* The trigger ID has arrived within the last unlock_gap_ms. */
bool gateway_unlock_present(void);
/* Re-apply g_cfg to both buses (after a config import). */
void gateway_apply_config(void);

/* Send a test frame. bus: 1 or 2. */
esp_err_t gateway_send(int bus, const can_frame_t *f);
