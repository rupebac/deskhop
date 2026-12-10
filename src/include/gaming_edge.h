// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <stdbool.h>
#include "screen.h"

#define GAMING_EDGE_COOLDOWN_MS 200

typedef struct {
    int32_t est_x;
    int16_t fraction_q8;
    float push;
    float pressure;
    float vert;
    uint64_t last_report_us;
    uint64_t cooldown_until_us;
    uint64_t calibration_until_us;
    int64_t calibration_travel;
} gaming_edge_state_t;

bool gaming_edge_calibrating(const gaming_edge_state_t *edge, uint64_t now_us);
void gaming_edge_start_calibration(gaming_edge_state_t *edge, uint64_t now_us);
/* A zero result means the measurement was invalid or expired. */
uint16_t gaming_edge_finish_calibration(gaming_edge_state_t *edge, uint64_t now_us);

void gaming_edge_reset(gaming_edge_state_t *edge);
void gaming_edge_switched(gaming_edge_state_t *edge, int32_t entry_x, uint64_t now_us);
enum screen_pos_e gaming_edge_update(gaming_edge_state_t *edge, const output_t *output,
                                     uint64_t now_us, int32_t dx, int32_t dy, bool can_switch);
