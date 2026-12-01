// In-memory files for Doom: the WADs, its config and its savegames.
//
// Copyright (C) 2026 Tangency Labs
// GPL-2.0-or-later; see COPYING.

#ifndef DC_VFS_H
#define DC_VFS_H

#include <stddef.h>
#include <stdint.h>

// Adds a read-only file that uses `data` in place (never copied or freed).
void vfs_add_readonly(const char *name, const uint8_t *data, size_t len);

// The bytes of a read-only file, for mapping a WAD in place; NULL when there is none.
const uint8_t *vfs_mapped(const char *name, size_t *len);

void dc_log(int level, const char *msg, size_t len);
uint64_t dc_clock_ms(void);

#endif
