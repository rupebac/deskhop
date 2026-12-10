// SPDX-License-Identifier: GPL-3.0-only
#include "gaming_edge.h"
#include <assert.h>
#include <stdio.h>

static const output_t left_pc = {
    .pos = LEFT,
    .gaming_edge_window_ms = 1000,
    .gaming_edge_threshold = 20000,
    .gaming_edge_max_vertical = 2000,
    .gaming_edge_assist = 1,
    .gaming_edge_zone = 1000,
    .gaming_edge_push = 2000,
    .gaming_edge_scale_q8 = 256,
};

static void slow_push(void) {
    /* Small screen (scale 4096 = 2048 units wide), so the gesture needs 1.25 x 2048 = 2560 */
    output_t output = left_pc;
    output.gaming_edge_threshold = 800;
    output.gaming_edge_scale_q8 = 4096;
    output.gaming_edge_assist = 0;
    gaming_edge_state_t edge = {0};
    gaming_edge_reset(&edge);
    for (int i = 0; i < 80; i++) {
        uint64_t now = i * 50000;
        enum screen_pos_e direction = gaming_edge_update(&edge, &output, now, 200, 0, true, NULL);
        if (direction == RIGHT) {
            assert(now > output.gaming_edge_window_ms * 500);
            return;
        }
        assert(direction == NONE);
        assert(gaming_edge_update(&edge, &output, now + 25000, 0, 0, true, NULL) == NONE);
    }
    assert(0 && "steady horizontal push never fired");
}

static void pause_and_reverse(void) {
    output_t output = left_pc;
    output.gaming_edge_assist = 0;
    output.gaming_edge_scale_q8 = 4096;
    gaming_edge_state_t edge = {0};
    assert(gaming_edge_update(&edge, &output, 0, 15000, 0, true, NULL) == NONE);
    assert(gaming_edge_update(&edge, &output, 200000, -1000, 0, true, NULL) == NONE);
    assert(gaming_edge_update(&edge, &output, 250000, 10000, 0, true, NULL) == RIGHT);
}

static void diagonal(void) {
    gaming_edge_state_t edge = {.est_x = MAX_SCREEN_COORD};
    for (int i = 0; i < 50; i++) {
        int dy = i % 2 ? 3500 : -3500;
        assert(gaming_edge_update(&edge, &left_pc, i * 1000, 2000, dy, true, NULL) == NONE);
    }
    assert(edge.push > left_pc.gaming_edge_threshold && edge.pressure > left_pc.gaming_edge_push);
}

static void mid_screen_fallback(void) {
    /* Gesture alone (no assist), on a small screen so the configured threshold dominates */
    output_t output = left_pc;
    output.gaming_edge_assist = 0;
    output.gaming_edge_scale_q8 = 4096;
    gaming_edge_state_t edge = {0};
    gaming_edge_reset(&edge);
    assert(gaming_edge_update(&edge, &output, 0, 19999, 0, true, NULL) == NONE);
    assert(edge.pressure == 0);
    assert(gaming_edge_update(&edge, &output, 10, 2, 0, true, NULL) == RIGHT);
    assert(edge.last_fire == GAMING_FIRE_GESTURE);
}

/* Ordinary moves toward the other PC must not switch: less than 1.25 screens of push never fires
   the gesture, and travel before the estimated edge doesn't count as push at the edge */
static void ordinary_moves(void) {
    output_t output = left_pc;
    output.gaming_edge_zone = 0;
    gaming_edge_state_t edge = {0};
    gaming_edge_reset(&edge);

    /* Gesture: a third of a screen quickly is just a move (assist off to isolate it) */
    output.gaming_edge_assist = 0;
    assert(gaming_edge_update(&edge, &output, 0, 12000, 0, true, NULL) == NONE);
    assert(gaming_edge_update(&edge, &output, 1000, 12000, 0, true, NULL) == NONE);

    /* Edge push: only what goes past the estimated edge counts */
    output.gaming_edge_assist = 1;
    gaming_edge_reset(&edge);
    gaming_edge_anchor(&edge, 30000);
    assert(gaming_edge_update(&edge, &output, 0, 2000, 0, true, NULL) == NONE);    /* 32000, not there */
    assert(edge.pressure == 0);
    assert(gaming_edge_update(&edge, &output, 0, 2000, 0, true, NULL) == NONE);    /* 1233 past */
    assert(edge.pressure > 1200 && edge.pressure < 1300);
    assert(gaming_edge_update(&edge, &output, 0, 1000, 0, true, NULL) == RIGHT);   /* 2233 past */
    assert(edge.last_fire == GAMING_FIRE_ASSIST);
}

static void edge_assist(void) {
    output_t output = left_pc;
    output.pos = RIGHT;
    gaming_edge_state_t edge = {.est_x = 500};
    assert(gaming_edge_update(&edge, &output, 0, -1800, 0, true, NULL) == NONE);
    /* Backing off from the wall takes push away */
    assert(gaming_edge_update(&edge, &output, 0, 1100, 0, true, NULL) == NONE);
    assert(edge.pressure < 1000);
    /* 1100 from the edge, outside the 1000 tolerance: 900 past the edge isn't enough yet */
    assert(gaming_edge_update(&edge, &output, 0, -2000, 0, true, NULL) == NONE);
    assert(gaming_edge_update(&edge, &output, 0, -2000, 0, true, NULL) == LEFT);
    output.gaming_edge_assist = 0;
    assert(gaming_edge_update(&edge, &output, 1, -2000, 0, true, NULL) == NONE);
}

static void walls_and_guards(void) {
    output_t output = left_pc;
    output.gaming_edge_scale_q8 = 32;
    gaming_edge_state_t edge = {0};
    assert(gaming_edge_update(&edge, &output, 0, INT32_MAX, 0, false, NULL) == NONE);
    assert(edge.est_x == MAX_SCREEN_COORD && edge.push == 0 && edge.pressure == 0);
    assert(gaming_edge_update(&edge, &output, 1, INT32_MIN, 0, false, NULL) == NONE);
    assert(edge.est_x == MIN_SCREEN_COORD);
    for (int i = 0; i < 8; i++)
        gaming_edge_update(&edge, &output, 2 + i, 1, 0, false, NULL);
    assert(edge.est_x == 1);
    gaming_edge_switched(&edge, MAX_SCREEN_COORD, MAX_SCREEN_COORD / 2, 10);
    assert(gaming_edge_update(&edge, &output, 200009, 30000, 0, true, NULL) == NONE);
    assert(edge.push == 0 && edge.pressure == 0 && edge.vert == 0);
    assert(gaming_edge_update(&edge, &output, 200010, 2000, 0, true, NULL) == RIGHT);
}

static void decay_expiry(void) {
    output_t output = left_pc;
    gaming_edge_state_t edge = {0};
    gaming_edge_update(&edge, &output, 0, 100, -500, true, NULL);
    gaming_edge_update(&edge, &output, 5000001, 0, 0, true, NULL);
    assert(edge.push == 0 && edge.vert == 0);
    output.gaming_edge_window_ms = 0;
    gaming_edge_update(&edge, &output, 5000002, 100, 0, true, NULL);
    gaming_edge_update(&edge, &output, 5000003, -1, 0, true, NULL);
    assert(edge.push == 0);
}

static uint16_t measure(enum screen_pos_e side, int32_t dx, int32_t wobble) {
    output_t output = left_pc;
    output.pos = side;
    gaming_edge_state_t edge = {0};
    gaming_edge_start_calibration(&edge, 0);
    assert(gaming_edge_update(&edge, &output, 1000, dx, 0, true, NULL) == NONE);
    assert(gaming_edge_update(&edge, &output, 2000, wobble, 0, true, NULL) == NONE);
    return gaming_edge_finish_calibration(&edge, 3000);
}

static void calibration_math(void) {
    assert(measure(LEFT, 34767, -2000) == 256);
    assert(measure(RIGHT, -32767, 0) == 256);
    assert(measure(LEFT, 10000, 0) == 839);
    assert(measure(LEFT, 1, 0) == 4096);
    assert(measure(RIGHT, INT32_MIN, 0) == 32);
    assert(measure(LEFT, 1000, -1000) == 0);
    assert(measure(LEFT, -1000, 0) == 0);
}

static void calibration_timeout(void) {
    gaming_edge_state_t edge = {0};
    gaming_edge_start_calibration(&edge, 500);
    assert(gaming_edge_update(&edge, &left_pc, 1000, 50000, 0, true, NULL) == NONE);
    assert(gaming_edge_calibrating(&edge, 20000499));
    assert(!gaming_edge_calibrating(&edge, 20000500));
    assert(gaming_edge_finish_calibration(&edge, 20000500) == 0);
    assert(gaming_edge_update(&edge, &left_pc, 20000501, 50000, 0, true, NULL) == RIGHT);
    gaming_edge_start_calibration(&edge, 20001000);
    gaming_edge_switched(&edge, 0, MAX_SCREEN_COORD / 2, 20001100);
    assert(!gaming_edge_calibrating(&edge, 20001100));
}

static void host_hints(void) {
    output_t output = left_pc;
    gaming_edge_host_t mid = {.fresh = true};
    gaming_edge_host_t edge_hint = {.fresh = true, .at_edge = true};
    gaming_edge_host_t captured = {.fresh = true, .at_edge = true, .captured = true};

    /* Host says mid-screen: even a huge push never fires, the gesture is off */
    gaming_edge_state_t edge = {0};
    gaming_edge_reset(&edge);
    assert(gaming_edge_update(&edge, &output, 0, 40000, 0, true, &mid) == NONE);
    assert(!edge.in_zone);

    /* Host says at the edge: the small push fires even if the estimate is far away */
    gaming_edge_reset(&edge);
    gaming_edge_anchor(&edge, 0);
    assert(gaming_edge_update(&edge, &output, 0, 1500, 0, true, &edge_hint) == NONE);
    assert(edge.in_zone);
    assert(gaming_edge_update(&edge, &output, 1000, 600, 0, true, &edge_hint) == RIGHT);
    assert(edge.last_fire == GAMING_FIRE_HOST);

    /* Captured cursor never switches and drops progress */
    gaming_edge_reset(&edge);
    assert(gaming_edge_update(&edge, &output, 0, 40000, 0, true, &captured) == NONE);
    assert(edge.push == 0 && edge.pressure == 0);

    /* Stale or missing hint falls back to the estimate and gesture */
    gaming_edge_host_t stale = {.fresh = false, .captured = true};
    gaming_edge_reset(&edge);
    assert(gaming_edge_update(&edge, &output, 0, 25000, 0, true, &stale) == RIGHT);
    assert(edge.last_fire != GAMING_FIRE_HOST);

    /* Anchor clamps */
    gaming_edge_anchor(&edge, -5);
    assert(edge.est_x == MIN_SCREEN_COORD);
    gaming_edge_anchor(&edge, 99999);
    assert(edge.est_x == MAX_SCREEN_COORD);
}

static void fire_reasons(void) {
    output_t output = left_pc;
    gaming_edge_state_t edge = {.est_x = MAX_SCREEN_COORD};
    assert(gaming_edge_update(&edge, &output, 0, 2500, 0, true, NULL) == RIGHT);
    assert(edge.last_fire == GAMING_FIRE_ASSIST);
}

static int near(float a, float b) { return a > b - 0.001f && a < b + 0.001f; }

static void speed_curve(void) {
    float w[GAMING_EDGE_SPEED_KNOTS];
    gaming_edge_speed_weights(1.0f, w);  assert(near(w[0], 1) && near(w[1], 0) && near(w[2], 0));
    gaming_edge_speed_weights(0.1f, w);  assert(near(w[0], 1));
    gaming_edge_speed_weights(4.0f, w);  assert(near(w[1], 1));
    gaming_edge_speed_weights(16.0f, w); assert(near(w[2], 1));
    gaming_edge_speed_weights(99.0f, w); assert(near(w[2], 1));
    gaming_edge_speed_weights(2.0f, w);  assert(near(w[0], .5f) && near(w[1], .5f));
    gaming_edge_speed_weights(8.0f, w);  assert(near(w[1], .5f) && near(w[2], .5f));

    /* Slow reports use the slow scale, fast ones the fast scale */
    output_t output = left_pc;
    output.gaming_edge_scale_slow_q8 = 128;
    output.gaming_edge_scale_q8 = 256;
    output.gaming_edge_scale_fast_q8 = 512;
    output.gaming_edge_assist = 0;

    gaming_edge_state_t edge = {0};
    gaming_edge_reset(&edge);
    gaming_edge_anchor(&edge, 0);
    int32_t start = edge.est_x;
    gaming_edge_update(&edge, &output, 1000, 16, 0, false, NULL);           /* 1 count in 1 ms */
    assert(edge.est_x - start == 8);

    /* A sustained fast move (16 counts every ms) settles on the fast scale within ~10 ms */
    for (int i = 0; i < 60; i++) {
        start = edge.est_x;
        gaming_edge_update(&edge, &output, 2000 + i * 1000, 16 * 16, 0, false, NULL);
        if (edge.est_x >= MAX_SCREEN_COORD - 600)
            gaming_edge_anchor(&edge, 0), start = 0, gaming_edge_update(&edge, &output, 2000 + i * 1000 + 500, 0, 0, false, NULL);
    }
    gaming_edge_anchor(&edge, 0);
    start = edge.est_x;
    gaming_edge_update(&edge, &output, 62000, 16 * 16, 0, false, NULL);
    assert(edge.est_x - start >= 509 && edge.est_x - start <= 512);

    /* Unset slow/fast keep the old flat behaviour */
    output.gaming_edge_scale_slow_q8 = output.gaming_edge_scale_fast_q8 = 0;
    start = edge.est_x;
    gaming_edge_update(&edge, &output, 63000, 16 * 16, 0, false, NULL);
    assert(edge.est_x - start == 256);
}

/* Button and wheel reports (no movement) must not fake a speed spike on the next movement */
static void no_speed_spike(void) {
    output_t output = left_pc;
    gaming_edge_state_t edge = {0};
    gaming_edge_reset(&edge);

    for (int i = 1; i <= 50; i++)                                      /* 1 count every 8 ms: slow */
        gaming_edge_update(&edge, &output, i * 8000, 16, 0, false, NULL);
    float slow = edge.speed;
    assert(slow < 0.2f);

    gaming_edge_update(&edge, &output, 50 * 8000 + 7750, 0, 0, false, NULL);  /* click, no movement */
    gaming_edge_update(&edge, &output, 51 * 8000, 16, 0, false, NULL);         /* 0.25 ms later */
    assert(edge.speed < 0.2f);
    assert(edge.speed_weights[0] > 0.99f);
}

static void vertical_estimate(void) {
    output_t output = left_pc;
    gaming_edge_state_t edge = {0};
    gaming_edge_reset(&edge);
    assert(edge.est_y == MAX_SCREEN_COORD / 2);

    /* 16:10 screen (aspect 410/256 = 1.6): 100 counts down at medium speed (4 counts per ms) move
       100 * 16 units * 1.0 scale * 1.6 = 2562 */
    output.gaming_edge_scale_q8 = 256;
    gaming_edge_update(&edge, &output, 1000, 0, 4 * 16, false, NULL);
    edge.est_y = 10000;
    edge.fraction_y_q8 = 0;
    gaming_edge_track_y(&edge, &output, 100 * 16, 410);
    assert(edge.est_y == 10000 + 2562);

    /* Uncalibrated aspect falls back to 16:9 */
    edge.est_y = 10000;
    edge.fraction_y_q8 = 0;
    gaming_edge_track_y(&edge, &output, 100 * 16, 0);
    assert(edge.est_y == 10000 + 2843);

    /* Clamps at the top and bottom, and switching sets the arrival height */
    gaming_edge_track_y(&edge, &output, -1000000, 0);
    assert(edge.est_y == MIN_SCREEN_COORD);
    gaming_edge_switched(&edge, 0, 20000, 5000);
    assert(edge.est_x == 0 && edge.est_y == 20000);
    gaming_edge_anchor_y(&edge, 99999);
    assert(edge.est_y == MAX_SCREEN_COORD);
}

static void height_mapping(void) {
    const border_size_t full = {0, MAX_SCREEN_COORD};

    /* Taller side holds the other screen's span (the old upstream case, and this desk) */
    const border_size_t taller = {11989, 31963};
    assert(gaming_map_height(0, &full, &taller) == 11989);              /* other -> taller */
    assert(gaming_map_height(MAX_SCREEN_COORD, &full, &taller) == 31963);
    assert(gaming_map_height(16383, &full, &taller) == 21975);
    assert(gaming_map_height(11989, &taller, &full) == 0);              /* taller -> other */
    assert(gaming_map_height(31963, &taller, &full) == MAX_SCREEN_COORD);
    assert(gaming_map_height(5000, &taller, &full) == 0);               /* above it: clamps */
    assert(gaming_map_height(21975, &taller, &full) == 16381);   /* integer rounding, round trip within 2 */

    /* Same size, other screen mounted 25% lower: its span runs past our bottom */
    const border_size_t offset = {8192, 8192 + MAX_SCREEN_COORD};
    assert(gaming_map_height(0, &full, &offset) == 8192);
    assert(gaming_map_height(MAX_SCREEN_COORD, &full, &offset) == MAX_SCREEN_COORD);  /* clamps */
    assert(gaming_map_height(8192, &offset, &full) == 0);
    assert(gaming_map_height(MAX_SCREEN_COORD, &offset, &full) == MAX_SCREEN_COORD - 8192);

    /* Shorter side holding it: the other screen reaches beyond both ends */
    const border_size_t shorter = {-10000, MAX_SCREEN_COORD + 10000};
    assert(gaming_map_height(16383, &shorter, &full) == 16383);
    assert(gaming_map_height(0, &shorter, &full) == 6209);    /* 10000 / 52767 of the other screen */

    /* Identity and incomplete leave heights unchanged */
    assert(gaming_map_height(1234, &full, &full) == 1234);
    const border_size_t partial = {5000, BORDER_INCOMPLETE};
    assert(gaming_map_height(1234, &full, &partial) == 1234);
    assert(gaming_map_height(1234, &partial, &taller) == 1234);

    /* The hotkey and older configs can leave in-range marks on both outputs. */
    const border_size_t old_other = {3000, 30000};
    assert(gaming_map_height(0, &old_other, &taller) == 11989);
    assert(gaming_map_height(31963, &taller, &old_other) == MAX_SCREEN_COORD);

    /* The full signed config field must be safe even outside a realistic measurement. */
    const border_size_t extreme = {INT32_MIN + 1, INT32_MAX};
    assert(gaming_map_height(0, &extreme, &full) == 16383);
    assert(gaming_map_height(MAX_SCREEN_COORD, &full, &extreme) == MAX_SCREEN_COORD);
}

#define RUN(test) do { test(); puts("PASS " #test); } while (0)

int main(void) {
    RUN(slow_push);
    RUN(pause_and_reverse);
    RUN(diagonal);
    RUN(mid_screen_fallback);
    RUN(ordinary_moves);
    RUN(edge_assist);
    RUN(walls_and_guards);
    RUN(decay_expiry);
    RUN(calibration_math);
    RUN(calibration_timeout);
    RUN(host_hints);
    RUN(fire_reasons);
    RUN(speed_curve);
    RUN(vertical_estimate);
    RUN(no_speed_spike);
    RUN(height_mapping);
    return 0;
}
