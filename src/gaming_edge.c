// SPDX-License-Identifier: GPL-3.0-only
#include "gaming_edge.h"
#include <math.h>

static void clear_push(gaming_edge_state_t *edge) {
    edge->push = 0;
    edge->pressure = 0;
    edge->vert = 0;
}

bool gaming_edge_calibrating(const gaming_edge_state_t *edge, uint64_t now_us) {
    return now_us < edge->calibration_until_us;
}

void gaming_edge_start_calibration(gaming_edge_state_t *edge, uint64_t now_us) {
    clear_push(edge);
    edge->calibration_until_us = now_us + 20 * 1000000;
    edge->calibration_travel = 0;
}

uint16_t gaming_edge_finish_calibration(gaming_edge_state_t *edge, uint64_t now_us) {
    bool active = gaming_edge_calibrating(edge, now_us);
    int64_t travel = edge->calibration_travel;
    edge->calibration_until_us = 0;
    edge->calibration_travel = 0;
    if (!active || travel <= 0)
        return 0;

    int64_t scale = (MAX_SCREEN_COORD * 256 + travel / 2) / travel;
    if (scale < 32)
        return 32;
    if (scale > 4096)
        return 4096;
    return scale;
}

void gaming_edge_reset(gaming_edge_state_t *edge) {
    /* A mode toggle during a switch cooldown must still respect its deadline. */
    *edge = (gaming_edge_state_t){
        .est_x = MAX_SCREEN_COORD / 2,
        .cooldown_until_us = edge->cooldown_until_us,
    };
}

void gaming_edge_switched(gaming_edge_state_t *edge, int32_t entry_x, uint64_t now_us) {
    *edge = (gaming_edge_state_t){
        .est_x = entry_x,
        .last_report_us = now_us,
        .cooldown_until_us = now_us + GAMING_EDGE_COOLDOWN_MS * 1000,
    };
}

void gaming_edge_anchor(gaming_edge_state_t *edge, int32_t x) {
    if (x < MIN_SCREEN_COORD)
        x = MIN_SCREEN_COORD;
    if (x > MAX_SCREEN_COORD)
        x = MAX_SCREEN_COORD;
    edge->est_x = x;
    edge->fraction_q8 = 0;
}

static void estimate_position(gaming_edge_state_t *edge, int32_t dx, uint16_t scale_q8) {
    /* Carry sub-coordinate motion between reports, including at low calibrated scales. */
    int64_t x_q8 = edge->est_x * 256 + edge->fraction_q8 + (int64_t)dx * scale_q8;
    if (x_q8 < MIN_SCREEN_COORD * 256)
        x_q8 = MIN_SCREEN_COORD * 256;
    if (x_q8 > MAX_SCREEN_COORD * 256)
        x_q8 = MAX_SCREEN_COORD * 256;
    edge->est_x = x_q8 / 256;
    edge->fraction_q8 = x_q8 % 256;
}

static float decay_factor(uint64_t dt_us, uint32_t tau_ms) {
    uint64_t tau_us = (uint64_t)tau_ms * 1000;
    if (dt_us == 0)
        return 1.0f;
    if (dt_us > 5 * tau_us)
        return 0.0f;
    return expf(-(float)dt_us / (float)tau_us);
}

enum screen_pos_e gaming_edge_update(gaming_edge_state_t *edge, const output_t *output,
                                     uint64_t now_us, int32_t dx, int32_t dy, bool can_switch,
                                     const gaming_edge_host_t *host) {
    uint64_t dt_us = now_us - edge->last_report_us;
    edge->last_report_us = now_us;
    estimate_position(edge, dx, output->gaming_edge_scale_q8);

    bool toward_right = output->pos == LEFT;
    if (gaming_edge_calibrating(edge, now_us)) {
        edge->calibration_travel += toward_right ? (int64_t)dx : -(int64_t)dx;
        edge->in_zone = false;
        return NONE;
    }

    bool host_fresh = host && host->fresh;
    if (!can_switch || now_us < edge->cooldown_until_us || (host_fresh && host->captured)) {
        clear_push(edge);
        edge->in_zone = false;
        return NONE;
    }

    float toward = toward_right ? (float)dx : -(float)dx;
    float decay = decay_factor(dt_us, output->gaming_edge_window_ms);
    edge->push = fmaxf(0, edge->push * decay + toward);
    edge->vert = edge->vert * decay + fabsf((float)dy);

    bool in_zone;
    if (host_fresh) {
        in_zone = host->at_edge;
    } else {
        int32_t distance = toward_right ? MAX_SCREEN_COORD - edge->est_x : edge->est_x - MIN_SCREEN_COORD;
        in_zone = output->gaming_edge_assist && distance <= output->gaming_edge_zone;
    }
    edge->in_zone = in_zone;
    edge->pressure = in_zone ? fmaxf(0, edge->pressure * decay + toward) : 0;

    bool zone_push = in_zone && edge->pressure >= output->gaming_edge_push;
    bool gesture = !host_fresh && edge->push >= output->gaming_edge_threshold;
    bool vertical_ok = edge->vert <= output->gaming_edge_max_vertical + edge->push / 2;
    if (edge->push > 0 && (zone_push || gesture) && vertical_ok) {
        edge->last_fire = zone_push ? (host_fresh ? GAMING_FIRE_HOST : GAMING_FIRE_ASSIST) : GAMING_FIRE_GESTURE;
        clear_push(edge);
        return toward_right ? RIGHT : LEFT;
    }
    return NONE;
}
