// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The ht-sensor firmware, for a port's main() or Arduino setup()/loop()

#ifndef HT_APP_H
#define HT_APP_H

#ifdef __cplusplus
extern "C" {
#endif

// Boot: set up the hardware, show the banner and print the status. Returns
// after the banner time, ready for the first app_loop().
void app_setup(void);

// Wait for the next whole second, then read the sensor, log if due and update
// the OLED. Call it forever.
void app_loop(void);

#ifdef __cplusplus
}
#endif

#endif
