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
        .est_y = MAX_SCREEN_COORD / 2,
        .cooldown_until_us = edge->cooldown_until_us,
    };
}

void gaming_edge_switched(gaming_edge_state_t *edge, int32_t entry_x, int32_t entry_y, uint64_t now_us) {
    *edge = (gaming_edge_state_t){
        .est_x = entry_x,
        .est_y = entry_y,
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

void gaming_edge_speed_weights(float speed, float weights[GAMING_EDGE_SPEED_KNOTS]) {
    /* log2 of the knots is 0, 2 and 4 */
    float l = log2f(fmaxf(speed, 0.001f) / GAMING_EDGE_SPEED_SLOW);
    weights[0] = weights[1] = weights[2] = 0;

    if (l <= 0) {
        weights[0] = 1;
    } else if (l >= 4) {
        weights[2] = 1;
    } else if (l < 2) {
        weights[1] = l / 2;
        weights[0] = 1 - weights[1];
    } else {
        weights[2] = (l - 2) / 2;
        weights[1] = 1 - weights[2];
    }
}

/* Estimate scale for this report: the configured curve at the report's speed */
static float scale_at_speed(const output_t *output, const float weights[GAMING_EDGE_SPEED_KNOTS]) {
    float mid  = output->gaming_edge_scale_q8;
    float slow = output->gaming_edge_scale_slow_q8 ? output->gaming_edge_scale_slow_q8 : mid;
    float fast = output->gaming_edge_scale_fast_q8 ? output->gaming_edge_scale_fast_q8 : mid;
    return weights[0] * slow + weights[1] * mid + weights[2] * fast;
}

/* Move the estimate, returning the movement (in dx units) it couldn't make because it hit a wall.
   That overflow is the estimated push into the wall: the host cursor stops there too. */
static float estimate_position(gaming_edge_state_t *edge, int32_t dx, float scale_q8) {
    /* Carry sub-coordinate motion between reports, including at low calibrated scales. */
    int64_t wanted = edge->est_x * 256 + edge->fraction_q8 + (int64_t)lroundf((float)dx * scale_q8);
    int64_t x_q8 = wanted;
    if (x_q8 < MIN_SCREEN_COORD * 256)
        x_q8 = MIN_SCREEN_COORD * 256;
    if (x_q8 > MAX_SCREEN_COORD * 256)
        x_q8 = MAX_SCREEN_COORD * 256;
    edge->est_x = x_q8 / 256;
    edge->fraction_q8 = x_q8 % 256;

    return scale_q8 > 0 ? (float)(wanted - x_q8) / scale_q8 : 0;
}

static int32_t clamp_coord(int64_t v) {
    return v < MIN_SCREEN_COORD ? MIN_SCREEN_COORD : v > MAX_SCREEN_COORD ? MAX_SCREEN_COORD : (int32_t)v;
}

void gaming_edge_anchor_y(gaming_edge_state_t *edge, int32_t y) {
    edge->est_y = clamp_coord(y);
    edge->fraction_y_q8 = 0;
}

void gaming_edge_track_y(gaming_edge_state_t *edge, const output_t *output, int32_t dy, uint16_t aspect_q8) {
    float aspect = (aspect_q8 ? aspect_q8 : GAMING_EDGE_DEFAULT_ASPECT_Q8) / 256.0f;
    float scale  = scale_at_speed(output, edge->speed_weights) * aspect;
    int64_t y_q8 = (int64_t)edge->est_y * 256 + edge->fraction_y_q8 + (int64_t)lroundf((float)dy * scale);

    /* Clamping at the top and bottom is the re-sync, like the walls horizontally */
    if (y_q8 < MIN_SCREEN_COORD * 256)
        y_q8 = MIN_SCREEN_COORD * 256;
    if (y_q8 > MAX_SCREEN_COORD * 256)
        y_q8 = MAX_SCREEN_COORD * 256;
    edge->est_y = y_q8 / 256;
    edge->fraction_y_q8 = y_q8 % 256;
}

static bool border_is_incomplete(const border_size_t *border) {
    return border->top == BORDER_INCOMPLETE || border->bottom == BORDER_INCOMPLETE;
}

int32_t gaming_map_height(int32_t y, const border_size_t *from, const border_size_t *to) {
    if (border_is_incomplete(from) || border_is_incomplete(to))
        return clamp_coord(y);

    const int64_t from_span = (int64_t)from->bottom - from->top;
    const int64_t to_span = (int64_t)to->bottom - to->top;
    const bool from_extended = from_span > 0 && (from->top < MIN_SCREEN_COORD || from->bottom > MAX_SCREEN_COORD);
    const bool to_extended = to_span > 0 && (to->top < MIN_SCREEN_COORD || to->bottom > MAX_SCREEN_COORD);

    /* A signed range belongs to the output with the offset calibration. Older configurations
       could have in-range marks on both outputs, in which case the shorter span wins. */
    if (from_extended != to_extended) {
        if (from_extended)
            return clamp_coord(((int64_t)y - from->top) * MAX_SCREEN_COORD / from_span);
        return clamp_coord(to->top + to_span * clamp_coord(y) / MAX_SCREEN_COORD);
    }

    const int64_t from_size = from_span > 0 ? from_span : MAX_SCREEN_COORD;
    const int64_t to_size = to_span > 0 ? to_span : MAX_SCREEN_COORD;
    if (from_size < to_size)
        return clamp_coord(((int64_t)y - from->top) * MAX_SCREEN_COORD / from_size);
    if (to_size < from_size)
        return clamp_coord(to->top + to_size * clamp_coord(y) / MAX_SCREEN_COORD);
    return clamp_coord(y);
}

/* Raw movement units for one full screen width at medium speed */
static float screen_units(const output_t *output) {
    return output->gaming_edge_scale_q8 ? (float)MAX_SCREEN_COORD * 256 / output->gaming_edge_scale_q8 : 0;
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

    /* Speed in counts per ms, like the host sees it (dx/dy are counts x GAMING_EDGE_UNITS_PER_COUNT).
       Button and wheel reports carry no movement: they must not shorten the next report's interval,
       which would fake a speed spike. */
    if (dx || dy) {
        uint64_t motion_dt_us = now_us - edge->last_motion_us;
        edge->last_motion_us = now_us;

        float dt_ms   = fmaxf((float)motion_dt_us / 1000.0f, 0.25f);
        float counts  = hypotf((float)dx, (float)dy) / GAMING_EDGE_UNITS_PER_COUNT;
        float instant = counts / dt_ms;

        /* After a pause the first report starts fresh, otherwise average over ~10 ms */
        float alpha = dt_ms >= 5 * GAMING_EDGE_SPEED_SMOOTH_MS ? 1.0f : 1.0f - expf(-dt_ms / GAMING_EDGE_SPEED_SMOOTH_MS);
        edge->speed += alpha * (instant - edge->speed);
        gaming_edge_speed_weights(edge->speed, edge->speed_weights);
    }

    /* Where the estimate was before this report, for the edge zone */
    bool toward_right = output->pos == LEFT;
    int32_t distance = toward_right ? MAX_SCREEN_COORD - edge->est_x : edge->est_x - MIN_SCREEN_COORD;
    float overflow = estimate_position(edge, dx, scale_at_speed(output, edge->speed_weights));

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

    /* Push at the edge. With a host hint, the host says where the edge is and all movement toward it
       counts. Otherwise only movement past the estimated edge counts (the estimate's overflow), or
       all of it if the estimate was already within the zone (a tolerance, 0 by default): counting
       ordinary travel inside a wide zone made it switch before the cursor reached the edge. */
    bool in_zone;
    float edge_push;
    if (host_fresh) {
        in_zone   = host->at_edge;
        edge_push = toward;
    } else {
        bool tolerance = distance <= output->gaming_edge_zone;
        float over = toward_right ? overflow : -overflow;
        in_zone   = output->gaming_edge_assist && (tolerance || over > 0);
        edge_push = tolerance ? toward : fmaxf(0, over);
    }
    edge->in_zone = in_zone;
    edge->pressure = in_zone ? fmaxf(0, edge->pressure * decay + edge_push) : 0;

    /* The anywhere-on-screen gesture must exceed more than a screen width of push: shorter pushes
       are ordinary moves, and nobody pushes that far without reaching the wall */
    float gesture_threshold = fmaxf(output->gaming_edge_threshold, GAMING_GESTURE_SCREENS * screen_units(output));

    bool zone_push = in_zone && edge->pressure >= output->gaming_edge_push;
    bool gesture = !host_fresh && edge->push >= gesture_threshold;
    bool vertical_ok = edge->vert <= output->gaming_edge_max_vertical + edge->push / 2;
    if (edge->push > 0 && (zone_push || gesture) && vertical_ok) {
        edge->last_fire = zone_push ? (host_fresh ? GAMING_FIRE_HOST : GAMING_FIRE_ASSIST) : GAMING_FIRE_GESTURE;
        clear_push(edge);
        return toward_right ? RIGHT : LEFT;
    }
    return NONE;
}
