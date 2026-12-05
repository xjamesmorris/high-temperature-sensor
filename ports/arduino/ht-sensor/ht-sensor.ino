// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// ht-sensor on an Arduino core. The firmware is the ht-sensor library at the
// top of the repository (src/); the board support is in hal_arduino.cpp.
// Build it with ports/arduino/Makefile (see the README).

#include "app.h"

void setup() {
    app_setup();
}

void loop() {
    app_loop();
}
