// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Host-test stand-in for the Pico SDK's hardware/gpio.h
#ifndef FAKE_HARDWARE_GPIO_H
#define FAKE_HARDWARE_GPIO_H

#include "pico/types.h"

#define FAKE_NUM_GPIOS 48

typedef enum {
    GPIO_FUNC_SIO = 5,
    GPIO_FUNC_PIO0 = 6,
    GPIO_FUNC_I2C = 3,
    GPIO_FUNC_NULL = 0x1f,
} gpio_function_t;

void gpio_init(uint gpio);
void gpio_pull_up(uint gpio);
void gpio_set_function(uint gpio, gpio_function_t fn);

#endif
