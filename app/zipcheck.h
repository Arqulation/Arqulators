/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

#ifndef ZIPCHECK_H
#define ZIPCHECK_H

#include <stdbool.h>
#include <stddef.h>

// Whether data, read from path (archive#file), differs from what its .zip says of it. False for any other file.
bool zipDamaged(const char* path, const void* data, size_t size);

#endif
