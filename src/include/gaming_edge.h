// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <stdbool.h>
#include "screen.h"

#define GAMING_EDGE_COOLDOWN_MS 200

/* Screen width / height used while an output's aspect isn't calibrated: 16:9 in Q8 */
#define GAMING_EDGE_DEFAULT_ASPECT_Q8 455

/* The anywhere-on-screen gesture needs at least this many screen widths of push */
#define GAMING_GESTURE_SCREENS 1.25f

/* Gaming mode sends raw mouse counts to the host, so the edge estimate integrates raw counts too:
   DeskHop's own acceleration, speed and slow-mouse mode never reach the host and must not skew it.
   The fixed factor keeps the units close to the previous scaled ones (default speed is 16). */
#define GAMING_EDGE_UNITS_PER_COUNT 16

/* Hosts accelerate the pointer: fast moves cover more screen per count. The estimate scale is a
   curve through three speeds (counts per ms, log spaced), interpolated in log(speed). */
#define GAMING_EDGE_SPEED_KNOTS 3
#define GAMING_EDGE_SPEED_SLOW  1.0f  /* counts per ms */
#define GAMING_EDGE_SPEED_MID   4.0f
#define GAMING_EDGE_SPEED_FAST  16.0f

/* Hosts accelerate on a smoothed speed, not one USB report: per-report speed jitters with 1 ms
   frame timing. A short exponential average follows that (and the fit uses the same weights). */
#define GAMING_EDGE_SPEED_SMOOTH_MS 10.0f

/* What a host-side helper (companion app, or the config page in full screen) reports about the
   real cursor. Only meaningful while fresh and for the active output. */
typedef struct {
    bool fresh;    // A recent hint exists for the active output
    bool at_edge;  // The cursor sits on the edge facing the other PC
    bool captured; // A game or app captured/hid the cursor, never switch
} gaming_edge_host_t;

/* Which rule fired the last switch decision, reported through telemetry */
enum gaming_edge_fire_e {
    GAMING_FIRE_NONE    = 0,
    GAMING_FIRE_GESTURE = 1, // Large push anywhere on screen
    GAMING_FIRE_ASSIST  = 2, // Small push while the estimate is near the facing edge
    GAMING_FIRE_HOST    = 3, // Small push while the host says the cursor is at the edge
};

typedef struct {
    int32_t est_x;
    int16_t fraction_q8;
    int32_t est_y;          // Vertical estimate, for the height the cursor arrives at on the other PC
    int16_t fraction_y_q8;
    float push;
    float pressure;
    float vert;
    uint64_t last_report_us;
    uint64_t cooldown_until_us;
    uint64_t calibration_until_us;
    int64_t calibration_travel;
    float speed_weights[GAMING_EDGE_SPEED_KNOTS]; // How the last report split over slow/mid/fast
    float speed;              // Smoothed speed, counts per ms
    uint64_t last_motion_us;  // Last report with movement (button/wheel reports don't count)
    bool in_zone;     // Last update was inside the facing-edge zone (estimate or host)
    uint8_t last_fire; // gaming_edge_fire_e of the last decision that returned a direction
} gaming_edge_state_t;

bool gaming_edge_calibrating(const gaming_edge_state_t *edge, uint64_t now_us);
void gaming_edge_start_calibration(gaming_edge_state_t *edge, uint64_t now_us);
/* A zero result means the measurement was invalid or expired. */
uint16_t gaming_edge_finish_calibration(gaming_edge_state_t *edge, uint64_t now_us);

void gaming_edge_reset(gaming_edge_state_t *edge);
void gaming_edge_switched(gaming_edge_state_t *edge, int32_t entry_x, int32_t entry_y, uint64_t now_us);

/* Follow the cursor height: the same speed-aware scale as horizontally (pointer acceleration is
   the same both ways), times the screen's width/height (Q8, 0 = 16:9). Call after gaming_edge_update. */
void gaming_edge_track_y(gaming_edge_state_t *edge, const output_t *output, int32_t dy, uint16_t aspect_q8);
void gaming_edge_anchor_y(gaming_edge_state_t *edge, int32_t y);
/* Split a report's speed (counts per ms) over the slow/mid/fast scale points, weights sum to 1 */
void gaming_edge_speed_weights(float speed, float weights[GAMING_EDGE_SPEED_KNOTS]);

/* Height y on the output with border `from` mapped to the output with border `to` (borders as in
   border_size_t: whichever is not identity describes the other screen in its own coordinates) */
int32_t gaming_map_height(int32_t y, const border_size_t *from, const border_size_t *to);

/* Re-anchor the estimate to a position the host reported */
void gaming_edge_anchor(gaming_edge_state_t *edge, int32_t x);

/* host may be NULL. With a fresh host hint, the host decides where the edge is: the small push
   applies only when it says the cursor is at the edge, the anywhere-on-screen gesture is off,
   and a captured cursor never switches. */
enum screen_pos_e gaming_edge_update(gaming_edge_state_t *edge, const output_t *output,
                                     uint64_t now_us, int32_t dx, int32_t dy, bool can_switch,
                                     const gaming_edge_host_t *host);
