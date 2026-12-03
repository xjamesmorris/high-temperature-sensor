// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Host-test stand-in for the Pico SDK's pico/binary_info.h: binary info is
// dropped. The extern declaration soaks up the ';' after each bi_decl().
#ifndef FAKE_PICO_BINARY_INFO_H
#define FAKE_PICO_BINARY_INFO_H

#define bi_decl(x) extern int fake_bi_decl_unused

#endif
