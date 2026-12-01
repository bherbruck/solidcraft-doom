// SolidCraft screen backend for doomgeneric.
//
// Copyright (C) 2026 Tangency Labs
//
// This program is free software; you can redistribute it and/or modify it under the terms of the
// GNU General Public License as published by the Free Software Foundation; either version 2 of
// the License, or (at your option) any later version. See COPYING.
//
// The host calls `start` once and then `tick` 35 times a second. Each tick feeds the keys to
// Doom, runs one pass of the Doom loop and returns the picture it drew. Doom's clock is the
// host's `now-ms`, pushed forward by Doom's own sleeps, so a tick never waits on real time.

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "screen_plugin.h"
#include "doomgeneric.h"
#include "doomkeys.h"
#include "d_event.h"
#include "vfs.h"

extern boolean menuactive;  // m_menu.c

// The bundled Freedoom Phase 1 IWAD, zlib-compressed (freedoom_data.c).
extern const unsigned char freedoom_z[];
extern const unsigned int freedoom_z_len;
extern const unsigned int freedoom_wad_len;

size_t tinfl_decompress_mem_to_mem(void *out, size_t out_len, const void *src, size_t src_len,
                                   int flags);
#define TINFL_FLAG_PARSE_ZLIB_HEADER 1
#define TINFL_DECOMPRESS_MEM_TO_MEM_FAILED ((size_t)(-1))

// ---------------------------------------------------------------------------------------------
// Logging

void dc_log(int level, const char *msg, size_t len) {
    screen_plugin_string_t s = {(uint8_t *)msg, len};
    craft_plugin_log_log((craft_plugin_log_level_t)level, &s);
}

static void dc_logf(int level, const char *fmt, const char *arg) {
    char buf[512];
    int n = snprintf(buf, sizeof buf, fmt, arg);
    if (n < 0) return;
    if ((size_t)n >= sizeof buf) n = sizeof buf - 1;
    dc_log(level, buf, (size_t)n);
}

// ---------------------------------------------------------------------------------------------
// Clock

static uint64_t clock_ms;  // Doom's clock: host time, pushed forward by Doom's sleeps.

uint64_t dc_clock_ms(void) { return clock_ms; }

void DG_SleepMs(uint32_t ms) { clock_ms += ms; }

uint32_t DG_GetTicksMs(void) { return (uint32_t)clock_ms; }

// ---------------------------------------------------------------------------------------------
// Keys

#define KEYQ_LEN 256
static struct {
    unsigned char key;
    unsigned char pressed;
} keyq[KEYQ_LEN];
static unsigned keyq_head, keyq_tail;

static void key_push(int pressed, unsigned char key) {
    if (keyq_tail - keyq_head >= KEYQ_LEN) return;  // full: drop, never block
    keyq[keyq_tail % KEYQ_LEN].key = key;
    keyq[keyq_tail % KEYQ_LEN].pressed = (unsigned char)pressed;
    keyq_tail++;
}

int DG_GetKey(int *pressed, unsigned char *key) {
    if (keyq_head == keyq_tail) return 0;
    *key = keyq[keyq_head % KEYQ_LEN].key;
    *pressed = keyq[keyq_head % KEYQ_LEN].pressed;
    keyq_head++;
    return 1;
}

static int code_is(const screen_plugin_string_t *s, const char *name) {
    size_t n = strlen(name);
    return s->len == n && memcmp(s->ptr, name, n) == 0;
}

// The Doom key for a KeyboardEvent.code. `in_menu`: the menu (or a message) is up, so letters,
// space and punctuation type themselves instead of moving the player.
static unsigned char doom_key(const screen_plugin_string_t *code, int in_menu) {
    if (code->len == 4 && memcmp(code->ptr, "Key", 3) == 0) {
        unsigned char c = code->ptr[3];
        if (c < 'A' || c > 'Z') return 0;
        if (!in_menu) {
            switch (c) {
                case 'W': return KEY_UPARROW;
                case 'S': return KEY_DOWNARROW;
                case 'A': return KEY_STRAFE_L;
                case 'D': return KEY_STRAFE_R;
                case 'E': return KEY_USE;
                case 'P': return KEY_PAUSE;
            }
        }
        return (unsigned char)(c - 'A' + 'a');
    }
    if (code->len == 6 && memcmp(code->ptr, "Digit", 5) == 0) {
        unsigned char c = code->ptr[5];
        return (c >= '0' && c <= '9') ? c : 0;
    }
    if (code->len >= 2 && code->ptr[0] == 'F' && code->len <= 3) {
        int n = 0;
        for (size_t i = 1; i < code->len; i++) {
            if (code->ptr[i] < '0' || code->ptr[i] > '9') return 0;
            n = n * 10 + (code->ptr[i] - '0');
        }
        static const unsigned char fkeys[12] = {KEY_F1, KEY_F2, KEY_F3, KEY_F4,  KEY_F5,  KEY_F6,
                                                KEY_F7, KEY_F8, KEY_F9, KEY_F10, KEY_F11, KEY_F12};
        return (n >= 1 && n <= 12) ? fkeys[n - 1] : 0;
    }
    if (code_is(code, "ArrowUp")) return KEY_UPARROW;
    if (code_is(code, "ArrowDown")) return KEY_DOWNARROW;
    if (code_is(code, "ArrowLeft")) return KEY_LEFTARROW;
    if (code_is(code, "ArrowRight")) return KEY_RIGHTARROW;
    if (code_is(code, "Enter") || code_is(code, "NumpadEnter")) return KEY_ENTER;
    // Escape belongs to the host, so Backquote opens and closes Doom's menu.
    if (code_is(code, "Backquote")) return KEY_ESCAPE;
    if (code_is(code, "Tab")) return KEY_TAB;
    if (code_is(code, "Backspace")) return KEY_BACKSPACE;
    if (code_is(code, "Space")) return in_menu ? ' ' : KEY_USE;
    if (code_is(code, "ControlLeft") || code_is(code, "ControlRight")) return KEY_FIRE;
    if (code_is(code, "ShiftLeft") || code_is(code, "ShiftRight")) return KEY_RSHIFT;
    if (code_is(code, "AltLeft") || code_is(code, "AltRight")) return KEY_RALT;
    if (code_is(code, "Minus")) return KEY_MINUS;
    if (code_is(code, "Equal")) return KEY_EQUALS;
    if (code_is(code, "Comma")) return in_menu ? ',' : KEY_STRAFE_L;
    if (code_is(code, "Period")) return in_menu ? '.' : KEY_STRAFE_R;
    if (code_is(code, "Slash")) return '/';
    if (code_is(code, "Pause")) return KEY_PAUSE;
    return 0;
}

// Keys held now, by code, with the Doom key their press sent: a release sends the same key
// even if the menu opened or closed in between.
#define HELD_MAX 32
static struct {
    char code[24];
    unsigned char key;
} held[HELD_MAX];
static int held_n;

static void on_key(const screen_plugin_string_t *code, int down) {
    if (code->len == 0 || code->len >= sizeof held[0].code) return;
    int i;
    for (i = 0; i < held_n; i++) {
        if (strlen(held[i].code) == code->len && memcmp(held[i].code, code->ptr, code->len) == 0)
            break;
    }
    if (down) {
        if (i < held_n) return;  // auto-repeat: Doom tracks held keys itself
        unsigned char key = doom_key(code, menuactive);
        if (!key || held_n == HELD_MAX) return;
        memcpy(held[held_n].code, code->ptr, code->len);
        held[held_n].code[code->len] = 0;
        held[held_n].key = key;
        held_n++;
        key_push(1, key);
    } else {
        if (i == held_n) return;
        key_push(0, held[i].key);
        held[i] = held[--held_n];
    }
}

static int mouse_buttons;

static void post_mouse(void) {
    event_t ev = {0};
    ev.type = ev_mouse;
    ev.data1 = mouse_buttons;
    D_PostEvent(&ev);
}

// ---------------------------------------------------------------------------------------------
// Frames

static uint8_t *frame_rgba;  // last picture Doom drew, RGBA
static int frame_new;

void DG_Init(void) {}

void DG_DrawFrame(void) {
    if (!frame_rgba) frame_rgba = malloc(DOOMGENERIC_RESX * DOOMGENERIC_RESY * 4);
    if (!frame_rgba) return;
    const uint32_t *in = (const uint32_t *)DG_ScreenBuffer;
    uint8_t *out = frame_rgba;
    for (int i = 0; i < DOOMGENERIC_RESX * DOOMGENERIC_RESY; i++) {
        uint32_t p = in[i];
        out[0] = (uint8_t)(p >> 16);
        out[1] = (uint8_t)(p >> 8);
        out[2] = (uint8_t)p;
        out[3] = 255;
        out += 4;
    }
    frame_new = 1;
}

void DG_SetWindowTitle(const char *title) { (void)title; }

// ---------------------------------------------------------------------------------------------
// Exports

static void set_error(exports_craft_plugin_screen_provider_plugin_error_t *err, uint8_t tag,
                      const char *msg) {
    memset(err, 0, sizeof *err);
    err->tag = tag;
    size_t n = strlen(msg);
    uint8_t *p = malloc(n ? n : 1);
    if (p) memcpy(p, msg, n);
    // Every string-carrying case of plugin-error that we use keeps its string first.
    err->val.trap.ptr = p;
    err->val.trap.len = p ? n : 0;
}

static int started;

extern void __wasm_call_ctors(void);

// Reads the whole picked file through `source.read`. Returns NULL with `msg` set on failure.
static uint8_t *read_user_file(uint64_t size, const char **msg) {
    if (size < 12) {
        *msg = "That file is too small to be a WAD.";
        return NULL;
    }
    if (size > 192u * 1024 * 1024) {
        *msg = "That WAD is larger than 192 MiB, which Doom here can't load.";
        return NULL;
    }
    uint8_t *buf = malloc((size_t)size);
    if (!buf) {
        *msg = "Not enough memory to load that WAD.";
        return NULL;
    }
    uint64_t off = 0;
    screen_plugin_string_t path = {(uint8_t *)"", 0};
    while (off < size) {
        uint64_t want64 = size - off;
        uint32_t want = want64 > (1u << 20) ? (1u << 20) : (uint32_t)want64;
        screen_plugin_list_u8_t got;
        craft_plugin_source_plugin_error_t e;
        if (!craft_plugin_source_read(&path, off, want, &got, &e)) {
            craft_plugin_types_plugin_error_free(&e);
            free(buf);
            *msg = "Could not read the WAD file.";
            return NULL;
        }
        if (got.len == 0) {
            screen_plugin_list_u8_free(&got);
            break;
        }
        size_t n = got.len > size - off ? (size_t)(size - off) : got.len;
        memcpy(buf + off, got.ptr, n);
        off += n;
        screen_plugin_list_u8_free(&got);
    }
    if (off != size) {
        free(buf);
        *msg = "The WAD file ended early.";
        return NULL;
    }
    return buf;
}

static uint8_t *unpack_freedoom(void) {
    uint8_t *wad = malloc(freedoom_wad_len);
    if (!wad) return NULL;
    size_t n = tinfl_decompress_mem_to_mem(wad, freedoom_wad_len, freedoom_z, freedoom_z_len,
                                           TINFL_FLAG_PARSE_ZLIB_HEADER);
    if (n != freedoom_wad_len) {
        free(wad);
        return NULL;
    }
    return wad;
}

bool exports_craft_plugin_screen_provider_start(
    exports_craft_plugin_screen_provider_file_info_t *maybe_file,
    exports_craft_plugin_screen_provider_plugin_error_t *err) {
    if (started) {
        if (maybe_file) exports_craft_plugin_screen_provider_file_info_free(maybe_file);
        set_error(err, CRAFT_PLUGIN_TYPES_PLUGIN_ERROR_TRAP, "Doom was already started.");
        return false;
    }
    started = 1;
    // Linked without a C runtime entry (--no-entry), so run the constructors here, once.
    __wasm_call_ctors();

    static char *argv[8];
    int argc = 0;
    argv[argc++] = "doom";

    uint8_t *user = NULL;
    uint64_t user_size = 0;
    int user_is_pwad = 0;
    if (maybe_file) {
        const char *msg = NULL;
        user_size = maybe_file->size;
        user = read_user_file(user_size, &msg);
        exports_craft_plugin_screen_provider_file_info_free(maybe_file);
        if (!user) {
            set_error(err, CRAFT_PLUGIN_TYPES_PLUGIN_ERROR_UNSUPPORTED, msg);
            return false;
        }
        if (memcmp(user, "IWAD", 4) == 0) {
            user_is_pwad = 0;
        } else if (memcmp(user, "PWAD", 4) == 0) {
            user_is_pwad = 1;
        } else {
            free(user);
            set_error(err, CRAFT_PLUGIN_TYPES_PLUGIN_ERROR_UNSUPPORTED,
                      "That file is not a Doom WAD (it does not start with IWAD or PWAD).");
            return false;
        }
    }

    if (user && !user_is_pwad) {
        // The user's IWAD. Doom works out which game it is from the lumps inside, so the name
        // only has to look like an IWAD it does not know.
        vfs_add_readonly("user.wad", user, (size_t)user_size);
        argv[argc++] = "-iwad";
        argv[argc++] = "user.wad";
    } else {
        uint8_t *wad = unpack_freedoom();
        if (!wad) {
            set_error(err, CRAFT_PLUGIN_TYPES_PLUGIN_ERROR_TRAP,
                      "Could not unpack the bundled Freedoom WAD.");
            return false;
        }
        vfs_add_readonly("freedoom1.wad", wad, freedoom_wad_len);
        argv[argc++] = "-iwad";
        argv[argc++] = "freedoom1.wad";
        if (user) {
            // A PWAD (a mod or map set) loads on top of Freedoom.
            vfs_add_readonly("user.wad", user, (size_t)user_size);
            argv[argc++] = "-file";
            argv[argc++] = "user.wad";
        }
    }
    argv[argc] = NULL;

    doomgeneric_Create(argc, argv);
    dc_logf(1, "%s", "Doom started.");
    return true;
}

bool exports_craft_plugin_screen_provider_tick(
    uint64_t now_ms, exports_craft_plugin_screen_provider_list_input_t *input,
    exports_craft_plugin_screen_provider_option_frame_t *ret,
    exports_craft_plugin_screen_provider_plugin_error_t *err) {
    if (!started) {
        exports_craft_plugin_screen_provider_list_input_free(input);
        set_error(err, CRAFT_PLUGIN_TYPES_PLUGIN_ERROR_TRAP, "tick before start");
        return false;
    }

    for (size_t i = 0; i < input->len; i++) {
        exports_craft_plugin_screen_provider_input_t *in = &input->ptr[i];
        switch (in->tag) {
            case EXPORTS_CRAFT_PLUGIN_SCREEN_PROVIDER_INPUT_KEY_DOWN:
                on_key(&in->val.key_down, 1);
                break;
            case EXPORTS_CRAFT_PLUGIN_SCREEN_PROVIDER_INPUT_KEY_UP:
                on_key(&in->val.key_up, 0);
                break;
            case EXPORTS_CRAFT_PLUGIN_SCREEN_PROVIDER_INPUT_POINTER_DOWN:
            case EXPORTS_CRAFT_PLUGIN_SCREEN_PROVIDER_INPUT_POINTER_UP: {
                // The primary button fires (Doom's mouse button 1). Pointer motion is not used:
                // the pointer is not captured, so turning with it would fight the app.
                int b = in->tag == EXPORTS_CRAFT_PLUGIN_SCREEN_PROVIDER_INPUT_POINTER_DOWN
                            ? in->val.pointer_down
                            : in->val.pointer_up;
                if (b != 0) break;
                int bit = 1;
                if (in->tag == EXPORTS_CRAFT_PLUGIN_SCREEN_PROVIDER_INPUT_POINTER_DOWN)
                    mouse_buttons |= bit;
                else
                    mouse_buttons &= ~bit;
                post_mouse();
                break;
            }
            case EXPORTS_CRAFT_PLUGIN_SCREEN_PROVIDER_INPUT_FOCUS:
                if (!in->val.focus) {
                    // The host releases held keys first; drop any we still think are held.
                    while (held_n > 0) key_push(0, held[--held_n].key);
                    if (mouse_buttons) {
                        mouse_buttons = 0;
                        post_mouse();
                    }
                }
                break;
            default:
                break;
        }
    }
    exports_craft_plugin_screen_provider_list_input_free(input);

    if (now_ms > clock_ms) clock_ms = now_ms;
    frame_new = 0;
    doomgeneric_Tick();

    if (!frame_new) {
        ret->is_some = false;
        return true;
    }
    size_t n = DOOMGENERIC_RESX * DOOMGENERIC_RESY * 4;
    uint8_t *copy = malloc(n);
    if (!copy) {
        ret->is_some = false;
        return true;
    }
    memcpy(copy, frame_rgba, n);
    ret->is_some = true;
    ret->val.width = DOOMGENERIC_RESX;
    ret->val.height = DOOMGENERIC_RESY;
    ret->val.rgba.ptr = copy;
    ret->val.rgba.len = n;
    return true;
}
