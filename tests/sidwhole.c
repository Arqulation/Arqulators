/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The SID again, always a cycle at a time, for sidtest.c
#define SID_WHOLE
#define sidPower wholePower
#define sidReset wholeReset
#define sidSetModel wholeSetModel
#define sidRead wholeRead
#define sidWrite wholeWrite
#define sidRun wholeRun
#define sidLoaded wholeLoaded
#include "sid.c"
