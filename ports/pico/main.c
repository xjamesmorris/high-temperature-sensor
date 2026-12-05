// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// ht-sensor on a Raspberry Pi Pico 2: the board support is in hal_pico.c

#include "app.h"

int main(void) {
    app_setup();
    while (1) {
        app_loop();
    }
}
