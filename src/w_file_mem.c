// WAD files served straight from memory.
//
// Copyright (C) 2026 Tangency Labs
// GPL-2.0-or-later; see COPYING.
//
// The WADs live in the in-memory file system (vfs.c). This class hands Doom the bytes in place
// as a "mapped" file, so lumps are read without copying.

#include <string.h>

#include "w_file.h"
#include "z_zone.h"
#include "vfs.h"

extern wad_file_class_t mem_wad_file;

static wad_file_t *W_Mem_OpenFile(char *path) {
    size_t len;
    const uint8_t *data = vfs_mapped(path, &len);
    if (!data) return NULL;
    wad_file_t *result = Z_Malloc(sizeof(wad_file_t), PU_STATIC, 0);
    result->file_class = &mem_wad_file;
    result->mapped = (byte *)data;
    result->length = (unsigned int)len;
    return result;
}

static void W_Mem_CloseFile(wad_file_t *wad) { Z_Free(wad); }

static size_t W_Mem_Read(wad_file_t *wad, unsigned int offset, void *buffer, size_t buffer_len) {
    if (offset >= wad->length) return 0;
    size_t n = wad->length - offset;
    if (n > buffer_len) n = buffer_len;
    memcpy(buffer, wad->mapped + offset, n);
    return n;
}

wad_file_class_t mem_wad_file = {
    W_Mem_OpenFile,
    W_Mem_CloseFile,
    W_Mem_Read,
};
