// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Host-test stand-in for the Pico SDK's hardware/watchdog.h
#ifndef FAKE_HARDWARE_WATCHDOG_H
#define FAKE_HARDWARE_WATCHDOG_H

#include "pico/types.h"

bool watchdog_enable_caused_reboot(void);
void watchdog_enable(uint32_t delay_ms, bool pause_on_debug);
void watchdog_update(void);
void watchdog_disable(void);

#endif
