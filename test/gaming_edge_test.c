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
    output_t output = left_pc;
    output.gaming_edge_threshold = 800;
    gaming_edge_state_t edge = {0};
    gaming_edge_reset(&edge);
    for (int i = 0; i < 80; i++) {
        uint64_t now = i * 50000;
        enum screen_pos_e direction = gaming_edge_update(&edge, &output, now, 50, 0, true);
        if (direction == RIGHT) {
            assert(now > output.gaming_edge_window_ms * 1000);
            return;
        }
        assert(direction == NONE);
        assert(gaming_edge_update(&edge, &output, now + 25000, 0, 0, true) == NONE);
    }
    assert(0 && "steady horizontal push never fired");
}

static void pause_and_reverse(void) {
    output_t output = left_pc;
    output.gaming_edge_assist = 0;
    gaming_edge_state_t edge = {0};
    assert(gaming_edge_update(&edge, &output, 0, 15000, 0, true) == NONE);
    assert(gaming_edge_update(&edge, &output, 200000, -1000, 0, true) == NONE);
    assert(gaming_edge_update(&edge, &output, 250000, 10000, 0, true) == RIGHT);
}

static void diagonal(void) {
    gaming_edge_state_t edge = {.est_x = MAX_SCREEN_COORD};
    for (int i = 0; i < 50; i++) {
        int dy = i % 2 ? 3500 : -3500;
        assert(gaming_edge_update(&edge, &left_pc, i * 1000, 2000, dy, true) == NONE);
    }
    assert(edge.push > left_pc.gaming_edge_threshold && edge.pressure > left_pc.gaming_edge_push);
}

static void mid_screen_fallback(void) {
    output_t output = left_pc;
    output.gaming_edge_scale_q8 = 32;
    gaming_edge_state_t edge = {0};
    gaming_edge_reset(&edge);
    assert(edge.est_x == 16383);
    assert(gaming_edge_update(&edge, &output, 0, 19999, 0, true) == NONE);
    assert(edge.pressure == 0);
    assert(gaming_edge_update(&edge, &output, 10, 2, 0, true) == RIGHT);
    assert(edge.est_x < MAX_SCREEN_COORD - output.gaming_edge_zone);
}

static void edge_assist(void) {
    output_t output = left_pc;
    output.pos = RIGHT;
    gaming_edge_state_t edge = {.est_x = 500};
    assert(gaming_edge_update(&edge, &output, 0, -1800, 0, true) == NONE);
    assert(gaming_edge_update(&edge, &output, 0, 1100, 0, true) == NONE);
    assert(edge.pressure == 0);
    assert(gaming_edge_update(&edge, &output, 0, -2000, 0, true) == LEFT);
    output.gaming_edge_assist = 0;
    assert(gaming_edge_update(&edge, &output, 1, -2000, 0, true) == NONE);
}

static void walls_and_guards(void) {
    output_t output = left_pc;
    output.gaming_edge_scale_q8 = 32;
    gaming_edge_state_t edge = {0};
    assert(gaming_edge_update(&edge, &output, 0, INT32_MAX, 0, false) == NONE);
    assert(edge.est_x == MAX_SCREEN_COORD && edge.push == 0 && edge.pressure == 0);
    assert(gaming_edge_update(&edge, &output, 1, INT32_MIN, 0, false) == NONE);
    assert(edge.est_x == MIN_SCREEN_COORD);
    for (int i = 0; i < 8; i++)
        gaming_edge_update(&edge, &output, 2 + i, 1, 0, false);
    assert(edge.est_x == 1);
    gaming_edge_switched(&edge, MAX_SCREEN_COORD, 10);
    assert(gaming_edge_update(&edge, &output, 200009, 30000, 0, true) == NONE);
    assert(edge.push == 0 && edge.pressure == 0 && edge.vert == 0);
    assert(gaming_edge_update(&edge, &output, 200010, 2000, 0, true) == RIGHT);
}

static void decay_expiry(void) {
    output_t output = left_pc;
    gaming_edge_state_t edge = {0};
    gaming_edge_update(&edge, &output, 0, 100, -500, true);
    gaming_edge_update(&edge, &output, 5000001, 0, 0, true);
    assert(edge.push == 0 && edge.vert == 0);
    output.gaming_edge_window_ms = 0;
    gaming_edge_update(&edge, &output, 5000002, 100, 0, true);
    gaming_edge_update(&edge, &output, 5000003, -1, 0, true);
    assert(edge.push == 0);
}

#define RUN(test) do { test(); puts("PASS " #test); } while (0)

int main(void) {
    RUN(slow_push);
    RUN(pause_and_reverse);
    RUN(diagonal);
    RUN(mid_screen_fallback);
    RUN(edge_assist);
    RUN(walls_and_guards);
    RUN(decay_expiry);
    return 0;
}
