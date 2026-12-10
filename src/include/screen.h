/*
 * This file is part of DeskHop (https://github.com/hrvach/deskhop).
 * Copyright (c) 2025 Hrvoje Cavrak
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, version 3.
 *
 * See the file LICENSE for the full license text.
 */
#pragma once

#include <stdint.h>


/*==============================================================================
 *  Constants
 *==============================================================================*/

#define MAX_SCREEN_COORD 32767
#define MIN_SCREEN_COORD 0

/*==============================================================================
 *  Data Structures
 *==============================================================================*/

enum screen_pos_e {
    NONE   = 0,
    LEFT   = 1,
    RIGHT  = 2,
    MIDDLE = 3,
};

/* Where the OTHER output's screen top and bottom are, in this output's 0..32767 height. They may
   lie outside 0..32767 when the other screen reaches higher or lower than this one. One output
   holds the alignment; the other keeps 0..32767 (identity). BORDER_INCOMPLETE marks an edge that
   still has to be measured from the other PC. */
typedef struct {
    int top;
    int bottom;
} border_size_t;

#define BORDER_INCOMPLETE INT32_MIN

typedef struct {
    uint8_t mode;
    uint8_t only_if_inactive;
    uint64_t idle_time_us;
    uint64_t max_time_us;
} screensaver_t;

typedef struct {
    uint32_t number;           // Number of this output (e.g. OUTPUT_A = 0 etc)
    uint32_t screen_count;     // How many monitors per output (e.g. Output A is Windows with 3 monitors)
    uint32_t screen_index;     // Current active screen
    int32_t speed_x;           // Mouse speed per output, in direction X
    int32_t speed_y;           // Mouse speed per output, in direction Y
    border_size_t border;      // Screen border size/offset to keep cursor at same height when switching
    uint8_t os;                // Operating system on this output
    uint8_t pos;               // Screen position on this output
    uint8_t mouse_park_pos;    // Where the mouse goes after switch
    screensaver_t screensaver; // Screensaver parameters for this output
    
    // Gaming mode edge switching per output (except enabled flag which is global)
    uint32_t gaming_edge_threshold;
    uint32_t gaming_edge_window_ms;     // Decay time constant in milliseconds
    uint32_t gaming_edge_max_vertical;  // Vertical allowance before adding half the horizontal push
    uint16_t gaming_edge_scale_q8;      // Estimated screen coordinates per scaled mouse unit, Q8, at medium speed
    uint16_t gaming_edge_scale_slow_q8; // Same at slow speed, 0 = same as medium (models host acceleration)
    uint16_t gaming_edge_scale_fast_q8; // Same at fast speed, 0 = same as medium
    uint16_t gaming_edge_zone;          // Distance from the facing edge in screen coordinates
    uint16_t gaming_edge_push;          // Push required inside the zone, in scaled mouse units
    uint8_t gaming_edge_assist;
} output_t;
