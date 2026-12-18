/*
 * Copyright (c) 2026 Custom ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 *
 * Pure integer fixed-point (Q14) 2D rotation core for event-stream pointing
 * inputs (e.g. ZMK Input Processor).
 *
 * Design highlights:
 *  1. Decomposes any signed degree angle into:
 *       angle = quad * 90 deg + rem_deg,  where rem_deg in [-44, +45].
 *     The 90-degree multiple is applied immediately with zero latency via
 *     axis swap + sign inversion, so 0/90/180/270 deg are 100% exact and
 *     delay-free.
 *  2. The residual angle rem_deg in [-44, +45] keeps |cos(rem)| >= 0.707 and
 *     is computed in Q14 fixed-point (scale = 16384, max error < 0.000031)
 *     without FPU or libm.
 *  3. Linear flux-conserving accumulation with nearest-integer rounding:
 *     each X or Y event contributes once to (acc_x, acc_y), emits the nearest
 *     integer count for its output axis, and carries the signed remainder
 *     (|rem| <= 0.5 count) forward. This eliminates slow-movement dead zones
 *     and guarantees zero cumulative drift.
 *  4. Automatic state reset on angle change (e.g. layer switch between cursor
 *     and scroll), axis-pair change, or idle timeout.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define XY_ROT_SCALE_BITS 14
#define XY_ROT_SCALE (1 << XY_ROT_SCALE_BITS)       /* 16384 */
#define XY_ROT_HALF_SCALE (XY_ROT_SCALE / 2)        /* 8192  */

/* Exact Q14 lookup tables for 0..45 degrees: round(sin/cos(deg) * 16384) */
static const int16_t xy_rot_sin_q14[46] = {
    0,     286,   572,   857,   1143,  1428,  1713,  1997,  2280,  2563,
    2845,  3126,  3406,  3686,  3964,  4240,  4516,  4790,  5063,  5334,
    5604,  5872,  6138,  6402,  6664,  6924,  7182,  7438,  7692,  7943,
    8192,  8438,  8682,  8923,  9162,  9397,  9630,  9860,  10087, 10311,
    10531, 10749, 10963, 11174, 11381, 11585,
};

static const int16_t xy_rot_cos_q14[46] = {
    16384, 16382, 16374, 16362, 16344, 16322, 16294, 16262, 16225, 16182,
    16135, 16083, 16026, 15964, 15897, 15826, 15749, 15668, 15582, 15491,
    15396, 15296, 15191, 15082, 14968, 14849, 14726, 14598, 14466, 14330,
    14189, 14044, 13894, 13741, 13583, 13421, 13255, 13085, 12911, 12733,
    12551, 12365, 12176, 11982, 11786, 11585,
};

struct xy_rotate_slot {
    int64_t acc_x;
    int64_t acc_y;
    int64_t last_event_ms;
    int16_t last_angle_norm;
    uint8_t last_pair_idx;
    bool initialized;
};

struct xy_rotate_result {
    bool out_is_x;
    int16_t out_value;
};

static inline int16_t xy_rot_normalize_deg(int32_t angle_deg) {
    int32_t norm = angle_deg % 360;
    if (norm < 0) {
        norm += 360;
    }
    return (int16_t)norm;
}

static inline void xy_rot_decompose_deg(int16_t norm_deg, uint8_t *quad, int8_t *rem_deg) {
    /* Map [0, 359] -> quad in {0,1,2,3}, rem_deg in [-44, +45] */
    uint8_t q = (uint8_t)(((norm_deg + 44) / 90) % 4);
    int32_t base = (int32_t)q * 90;
    int32_t rem = (int32_t)norm_deg - base;

    if (rem > 180) {
        rem -= 360;
    } else if (rem < -180) {
        rem += 360;
    }

    *quad = q;
    *rem_deg = (int8_t)rem;
}

static inline int64_t xy_rot_round_div_q14(int64_t num) {
    if (num >= 0) {
        return (num + XY_ROT_HALF_SCALE) / XY_ROT_SCALE;
    }
    return (num - XY_ROT_HALF_SCALE) / XY_ROT_SCALE;
}

static inline int16_t xy_rot_clamp_i16(int64_t v) {
    if (v > INT16_MAX) {
        return INT16_MAX;
    }
    if (v < INT16_MIN) {
        return INT16_MIN;
    }
    return (int16_t)v;
}

static inline void xy_rot_reset_slot(struct xy_rotate_slot *slot, int16_t norm_deg,
                                     uint8_t pair_idx, int64_t now_ms) {
    slot->acc_x = 0;
    slot->acc_y = 0;
    slot->last_angle_norm = norm_deg;
    slot->last_pair_idx = pair_idx;
    slot->last_event_ms = now_ms;
    slot->initialized = true;
}

/*
 * Process one relative axis event through the 2D rotation matrix.
 *
 * Screen coordinates: +X = right, +Y = down.
 * Rotation matrix for clockwise angle theta:
 *   x' = x * cos(theta) - y * sin(theta)
 *   y' = x * sin(theta) + y * cos(theta)
 */
static inline struct xy_rotate_result xy_rot_process_axis(struct xy_rotate_slot *slot,
                                                          bool in_is_x, int32_t in_value,
                                                          int32_t angle_deg, uint8_t pair_idx,
                                                          int64_t now_ms, uint32_t idle_reset_ms) {
    int16_t norm = xy_rot_normalize_deg(angle_deg);

    if (!slot->initialized || slot->last_angle_norm != norm || slot->last_pair_idx != pair_idx ||
        (idle_reset_ms > 0U && (now_ms - slot->last_event_ms) >= (int64_t)idle_reset_ms)) {
        xy_rot_reset_slot(slot, norm, pair_idx, now_ms);
    }

    uint8_t quad = 0;
    int8_t rem_deg = 0;
    xy_rot_decompose_deg(norm, &quad, &rem_deg);

    /* Step 1: exact zero-latency 90-degree multiple rotation */
    bool mapped_is_x = in_is_x;
    int64_t mapped_val = (int64_t)in_value;

    switch (quad) {
    case 0: /* 0 deg: (x, y) -> (x, y) */
        break;
    case 1: /* 90 deg CW: (x, y) -> (-y, x) */
        mapped_is_x = !in_is_x;
        if (!in_is_x) {
            mapped_val = -mapped_val;
        }
        break;
    case 2: /* 180 deg: (x, y) -> (-x, -y) */
        mapped_val = -mapped_val;
        break;
    case 3: /* 270 deg CW (-90 deg): (x, y) -> (y, -x) */
        mapped_is_x = !in_is_x;
        if (in_is_x) {
            mapped_val = -mapped_val;
        }
        break;
    default:
        break;
    }

    struct xy_rotate_result res = {
        .out_is_x = mapped_is_x,
        .out_value = 0,
    };

    /* Fast path: exact 0 / 90 / 180 / 270 degrees (zero latency, zero rounding error) */
    if (rem_deg == 0) {
        if (in_value != 0) {
            slot->last_event_ms = now_ms;
        }
        res.out_value = xy_rot_clamp_i16(mapped_val);
        return res;
    }

    /* Step 2: residual fine rotation in [-44, +45] degrees using Q14 fixed-point */
    int32_t abs_rem = (rem_deg < 0) ? -rem_deg : rem_deg;
    int64_t cos_q = (int64_t)xy_rot_cos_q14[abs_rem];
    int64_t sin_q = (rem_deg < 0) ? -(int64_t)xy_rot_sin_q14[abs_rem]
                                  : (int64_t)xy_rot_sin_q14[abs_rem];

    int64_t out_q = 0;
    if (mapped_is_x) {
        slot->acc_x += mapped_val * cos_q;
        slot->acc_y += mapped_val * sin_q;
        out_q = xy_rot_round_div_q14(slot->acc_x);
        slot->acc_x -= out_q * XY_ROT_SCALE;
    } else {
        slot->acc_x -= mapped_val * sin_q;
        slot->acc_y += mapped_val * cos_q;
        out_q = xy_rot_round_div_q14(slot->acc_y);
        slot->acc_y -= out_q * XY_ROT_SCALE;
    }

    if (in_value != 0 || out_q != 0) {
        slot->last_event_ms = now_ms;
    }

    res.out_value = xy_rot_clamp_i16(out_q);
    return res;
}
