/*
 * Copyright (c) 2026 Custom ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT zmk_input_processor_xy_rotate

#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/dt-bindings/input/input-event-codes.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <drivers/input_processor.h>

#include "xy_rotate_core.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

struct xy_rotate_config {
    uint8_t type;
    uint32_t idle_reset_ms;
    size_t codes_len;
    const uint16_t *x_codes;
    const uint16_t *y_codes;
};

struct xy_rotate_data {
    struct xy_rotate_slot slots[CONFIG_ZMK_INPUT_PROCESSOR_XY_ROTATE_MAX_SLOTS];
};

static int find_code_idx(uint16_t code, const uint16_t *list, size_t len) {
    for (size_t i = 0; i < len; i++) {
        if (list[i] == code) {
            return (int)i;
        }
    }
    return -ENODEV;
}

static int xy_rot_handle_event(const struct device *dev, struct input_event *event,
                               uint32_t param1, uint32_t param2,
                               struct zmk_input_processor_state *state) {
    ARG_UNUSED(param2);

    const struct xy_rotate_config *cfg = dev->config;
    struct xy_rotate_data *data = dev->data;

    if (event->type != cfg->type) {
        return ZMK_INPUT_PROC_CONTINUE;
    }

    bool in_is_x = false;
    int idx = find_code_idx(event->code, cfg->x_codes, cfg->codes_len);
    if (idx >= 0) {
        in_is_x = true;
    } else {
        idx = find_code_idx(event->code, cfg->y_codes, cfg->codes_len);
        if (idx < 0) {
            return ZMK_INPUT_PROC_CONTINUE;
        }
    }

    size_t slot_idx = 0;
    if (state != NULL && state->input_device_index < ARRAY_SIZE(data->slots)) {
        slot_idx = state->input_device_index;
    }

    /* param1 carries the signed degree angle as 32-bit two's complement */
    int32_t angle_deg = (int32_t)param1;
    int32_t in_val = event->value;
    int64_t now_ms = k_uptime_get();

    struct xy_rotate_result res = xy_rot_process_axis(&data->slots[slot_idx], in_is_x, in_val,
                                                      angle_deg, (uint8_t)idx, now_ms,
                                                      cfg->idle_reset_ms);

    event->code = res.out_is_x ? cfg->x_codes[idx] : cfg->y_codes[idx];
    event->value = res.out_value;

    LOG_DBG("xy_rotate[%u] deg=%d in(%c)=%d -> out(%c)=%d", (unsigned int)slot_idx,
            (int)angle_deg, in_is_x ? 'X' : 'Y', (int)in_val, res.out_is_x ? 'X' : 'Y',
            (int)res.out_value);

    return ZMK_INPUT_PROC_CONTINUE;
}

static struct zmk_input_processor_driver_api xy_rot_driver_api = {
    .handle_event = xy_rot_handle_event,
};

static int xy_rot_init(const struct device *dev) {
    struct xy_rotate_data *data = dev->data;

    memset(data, 0, sizeof(*data));
    return 0;
}

#define XY_ROT_INST(n)                                                                             \
    static const uint16_t xy_rot_x_codes_##n[] = DT_INST_PROP(n, x_codes);                         \
    static const uint16_t xy_rot_y_codes_##n[] = DT_INST_PROP(n, y_codes);                         \
    BUILD_ASSERT(ARRAY_SIZE(xy_rot_x_codes_##n) == ARRAY_SIZE(xy_rot_y_codes_##n),                 \
                 "x-codes and y-codes must have the same length");                                 \
    static const struct xy_rotate_config xy_rot_config_##n = {                                     \
        .type = DT_INST_PROP_OR(n, type, INPUT_EV_REL),                                            \
        .idle_reset_ms = DT_INST_PROP_OR(n, idle_reset_ms, 200),                                   \
        .codes_len = DT_INST_PROP_LEN(n, x_codes),                                                 \
        .x_codes = xy_rot_x_codes_##n,                                                             \
        .y_codes = xy_rot_y_codes_##n,                                                             \
    };                                                                                             \
    static struct xy_rotate_data xy_rot_data_##n;                                                  \
    DEVICE_DT_INST_DEFINE(n, &xy_rot_init, NULL, &xy_rot_data_##n, &xy_rot_config_##n,             \
                          POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &xy_rot_driver_api);

DT_INST_FOREACH_STATUS_OKAY(XY_ROT_INST)
