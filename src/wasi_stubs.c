// The WASI calls wasi-libc makes, answered inside the module.
//
// Copyright (C) 2026 Tangency Labs
// GPL-2.0-or-later; see COPYING.
//
// The host links only craft:plugin imports, so nothing may import wasi_snapshot_preview1.
// wasi-libc calls each WASI function through an undefined symbol named
// `__imported_wasi_snapshot_preview1_<name>`; defining those symbols here makes the linker use
// these definitions instead of importing them.
//
// Files live in memory: the WADs (read-only, used in place), Doom's config and its savegames
// (kept for as long as the screen runs). There is one preopened directory, "/", at fd 3.
// stdout and stderr go to the host's log, a line at a time.

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "vfs.h"

#define E_SUCCESS 0
#define E_BADF 8
#define E_EXIST 20
#define E_INVAL 28
#define E_ISDIR 31
#define E_NOENT 44
#define E_NOSYS 52
#define E_NOTDIR 54
#define E_NOTSUP 58

#define FT_DIRECTORY 3
#define FT_REGULAR 4
#define FT_CHARACTER 2

#define O_CREAT 1
#define O_DIRECTORY 2
#define O_EXCL 4
#define O_TRUNC 8
#define FDFLAG_APPEND 1

#define WASI_IMPL(name) __attribute__((used)) int32_t __imported_wasi_snapshot_preview1_##name

typedef struct {
    char *name;
    uint8_t *data;
    size_t len, cap;
    int readonly;
    int is_dir;
} vfile;

#define MAX_FILES 128
static vfile files[MAX_FILES];
static int nfiles;

typedef struct {
    int used;
    int file;  // index in files, or -1 for the root directory
    uint64_t pos;
    int append;
} vfd;

#define FIRST_FD 4
#define MAX_FDS 64
static vfd fds[MAX_FDS];

static uint8_t *mem(int32_t p) { return (uint8_t *)(uintptr_t)(uint32_t)p; }
static void put32(int32_t p, uint32_t v) { memcpy(mem(p), &v, 4); }
static void put64(int32_t p, uint64_t v) { memcpy(mem(p), &v, 8); }
static uint32_t get32(int32_t p) {
    uint32_t v;
    memcpy(&v, mem(p), 4);
    return v;
}

// "a/./b//c" and "./x" and "/x" all name the same file as the plain relative path.
static char *norm_path(const char *p, size_t len) {
    char *out = malloc(len + 1);
    if (!out) return NULL;
    size_t o = 0, i = 0;
    while (i < len) {
        while (i < len && p[i] == '/') i++;
        size_t s = i;
        while (i < len && p[i] != '/') i++;
        size_t n = i - s;
        if (n == 0 || (n == 1 && p[s] == '.')) continue;
        if (o) out[o++] = '/';
        memcpy(out + o, p + s, n);
        o += n;
    }
    out[o] = 0;
    return out;
}

static int find_file(const char *name) {
    for (int i = 0; i < nfiles; i++)
        if (files[i].name && strcmp(files[i].name, name) == 0) return i;
    return -1;
}

static int new_file(char *name) {
    for (int i = 0; i < nfiles; i++)
        if (!files[i].name) {
            memset(&files[i], 0, sizeof files[i]);
            files[i].name = name;
            return i;
        }
    if (nfiles == MAX_FILES) return -1;
    memset(&files[nfiles], 0, sizeof files[nfiles]);
    files[nfiles].name = name;
    return nfiles++;
}

void vfs_add_readonly(const char *name, const uint8_t *data, size_t len) {
    char *n = norm_path(name, strlen(name));
    if (!n) return;
    int i = new_file(n);
    if (i < 0) return;
    files[i].data = (uint8_t *)data;
    files[i].len = files[i].cap = len;
    files[i].readonly = 1;
}

const uint8_t *vfs_mapped(const char *name, size_t *len) {
    char *n = norm_path(name, strlen(name));
    if (!n) return NULL;
    int i = find_file(n);
    free(n);
    if (i < 0 || !files[i].readonly) return NULL;
    *len = files[i].len;
    return files[i].data;
}

static vfd *get_fd(int32_t fd) {
    if (fd < FIRST_FD || fd >= FIRST_FD + MAX_FDS) return NULL;
    vfd *f = &fds[fd - FIRST_FD];
    return f->used ? f : NULL;
}

static int ensure_cap(vfile *f, size_t want) {
    if (want <= f->cap) return 1;
    size_t cap = f->cap ? f->cap : 256;
    while (cap < want) cap *= 2;
    uint8_t *d = realloc(f->data, cap);
    if (!d) return 0;
    memset(d + f->cap, 0, cap - f->cap);
    f->data = d;
    f->cap = cap;
    return 1;
}

// ---------------------------------------------------------------------------------------------
// stdout / stderr

static char linebuf[2][512];
static size_t linelen[2];

static void flush_line(int which) {
    if (linelen[which]) dc_log(which ? 3 : 1, linebuf[which], linelen[which]);
    linelen[which] = 0;
}

static void out_bytes(int which, const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (p[i] == '\n') {
            flush_line(which);
        } else {
            if (linelen[which] == sizeof linebuf[0]) flush_line(which);
            linebuf[which][linelen[which]++] = (char)p[i];
        }
    }
}

// ---------------------------------------------------------------------------------------------
// The WASI functions

WASI_IMPL(fd_write)(int32_t fd, int32_t iovs, int32_t iovs_len, int32_t nwritten) {
    size_t total = 0;
    if (fd == 1 || fd == 2) {
        for (int32_t i = 0; i < iovs_len; i++) {
            uint32_t buf = get32(iovs + 8 * i), len = get32(iovs + 8 * i + 4);
            out_bytes(fd - 1, mem((int32_t)buf), len);
            total += len;
        }
        put32(nwritten, (uint32_t)total);
        return E_SUCCESS;
    }
    vfd *d = get_fd(fd);
    if (!d) return E_BADF;
    if (d->file < 0) return E_ISDIR;
    vfile *f = &files[d->file];
    if (f->readonly) return E_BADF;
    if (d->append) d->pos = f->len;
    for (int32_t i = 0; i < iovs_len; i++) {
        uint32_t buf = get32(iovs + 8 * i), len = get32(iovs + 8 * i + 4);
        if (!ensure_cap(f, d->pos + len)) return 48;  // ENOMEM
        memcpy(f->data + d->pos, mem((int32_t)buf), len);
        d->pos += len;
        if (d->pos > f->len) f->len = d->pos;
        total += len;
    }
    put32(nwritten, (uint32_t)total);
    return E_SUCCESS;
}

static int32_t do_read(int32_t fd, int32_t iovs, int32_t iovs_len, int32_t nread, int64_t at,
                       int use_at) {
    if (fd == 0) {
        put32(nread, 0);
        return E_SUCCESS;
    }
    vfd *d = get_fd(fd);
    if (!d) return E_BADF;
    if (d->file < 0) return E_ISDIR;
    vfile *f = &files[d->file];
    uint64_t pos = use_at ? (uint64_t)at : d->pos;
    size_t total = 0;
    for (int32_t i = 0; i < iovs_len; i++) {
        uint32_t buf = get32(iovs + 8 * i), len = get32(iovs + 8 * i + 4);
        size_t avail = pos < f->len ? f->len - pos : 0;
        size_t n = len < avail ? len : avail;
        memcpy(mem((int32_t)buf), f->data + pos, n);
        pos += n;
        total += n;
        if (n < len) break;
    }
    if (!use_at) d->pos = pos;
    put32(nread, (uint32_t)total);
    return E_SUCCESS;
}

WASI_IMPL(fd_read)(int32_t fd, int32_t iovs, int32_t iovs_len, int32_t nread) {
    return do_read(fd, iovs, iovs_len, nread, 0, 0);
}

WASI_IMPL(fd_pread)(int32_t fd, int32_t iovs, int32_t iovs_len, int64_t off, int32_t nread) {
    return do_read(fd, iovs, iovs_len, nread, off, 1);
}

WASI_IMPL(fd_seek)(int32_t fd, int64_t off, int32_t whence, int32_t newoff) {
    vfd *d = get_fd(fd);
    if (!d) return fd <= 2 ? 70 /* ESPIPE */ : E_BADF;
    if (d->file < 0) return E_ISDIR;
    int64_t base = whence == 0 ? 0 : whence == 1 ? (int64_t)d->pos : (int64_t)files[d->file].len;
    if (whence < 0 || whence > 2) return E_INVAL;
    int64_t p = base + off;
    if (p < 0) return E_INVAL;
    d->pos = (uint64_t)p;
    put64(newoff, d->pos);
    return E_SUCCESS;
}

WASI_IMPL(fd_tell)(int32_t fd, int32_t out) {
    vfd *d = get_fd(fd);
    if (!d) return E_BADF;
    put64(out, d->pos);
    return E_SUCCESS;
}

WASI_IMPL(fd_close)(int32_t fd) {
    if (fd <= 3) return E_SUCCESS;
    vfd *d = get_fd(fd);
    if (!d) return E_BADF;
    d->used = 0;
    return E_SUCCESS;
}

WASI_IMPL(fd_sync)(int32_t fd) { (void)fd; return E_SUCCESS; }
WASI_IMPL(fd_datasync)(int32_t fd) { (void)fd; return E_SUCCESS; }

static void fill_fdstat(int32_t out, uint8_t filetype) {
    memset(mem(out), 0, 24);
    mem(out)[0] = filetype;
    put64(out + 8, ~(uint64_t)0);
    put64(out + 16, ~(uint64_t)0);
}

WASI_IMPL(fd_fdstat_get)(int32_t fd, int32_t out) {
    if (fd >= 0 && fd <= 2) {
        fill_fdstat(out, FT_CHARACTER);
        return E_SUCCESS;
    }
    if (fd == 3) {
        fill_fdstat(out, FT_DIRECTORY);
        return E_SUCCESS;
    }
    vfd *d = get_fd(fd);
    if (!d) return E_BADF;
    fill_fdstat(out, d->file < 0 || files[d->file].is_dir ? FT_DIRECTORY : FT_REGULAR);
    if (d->append) mem(out)[2] = FDFLAG_APPEND;
    return E_SUCCESS;
}

WASI_IMPL(fd_fdstat_set_flags)(int32_t fd, int32_t flags) {
    vfd *d = get_fd(fd);
    if (!d) return fd <= 3 ? E_SUCCESS : E_BADF;
    d->append = flags & FDFLAG_APPEND;
    return E_SUCCESS;
}

static void fill_filestat(int32_t out, uint8_t filetype, uint64_t size, uint64_t ino) {
    memset(mem(out), 0, 64);
    put64(out + 8, ino);
    mem(out)[16] = filetype;
    put64(out + 24, 1);
    put64(out + 32, size);
    uint64_t ns = dc_clock_ms() * 1000000ull;
    put64(out + 40, ns);
    put64(out + 48, ns);
    put64(out + 56, ns);
}

WASI_IMPL(fd_filestat_get)(int32_t fd, int32_t out) {
    if (fd >= 0 && fd <= 2) {
        fill_filestat(out, FT_CHARACTER, 0, (uint64_t)fd + 1);
        return E_SUCCESS;
    }
    if (fd == 3) {
        fill_filestat(out, FT_DIRECTORY, 0, 4);
        return E_SUCCESS;
    }
    vfd *d = get_fd(fd);
    if (!d) return E_BADF;
    if (d->file < 0) {
        fill_filestat(out, FT_DIRECTORY, 0, 4);
    } else {
        vfile *f = &files[d->file];
        fill_filestat(out, f->is_dir ? FT_DIRECTORY : FT_REGULAR, f->len, (uint64_t)d->file + 16);
    }
    return E_SUCCESS;
}

WASI_IMPL(fd_filestat_set_size)(int32_t fd, int64_t size) {
    vfd *d = get_fd(fd);
    if (!d || d->file < 0) return E_BADF;
    vfile *f = &files[d->file];
    if (f->readonly || size < 0) return E_INVAL;
    if (!ensure_cap(f, (size_t)size)) return 48;
    if ((size_t)size > f->len) memset(f->data + f->len, 0, (size_t)size - f->len);
    f->len = (size_t)size;
    return E_SUCCESS;
}

WASI_IMPL(fd_prestat_get)(int32_t fd, int32_t out) {
    if (fd != 3) return E_BADF;
    memset(mem(out), 0, 8);
    put32(out + 4, 1);  // tag 0 (dir), name length 1
    return E_SUCCESS;
}

WASI_IMPL(fd_prestat_dir_name)(int32_t fd, int32_t path, int32_t len) {
    if (fd != 3) return E_BADF;
    if (len < 1) return E_INVAL;
    mem(path)[0] = '/';
    return E_SUCCESS;
}

static int alloc_fd(int file) {
    for (int i = 0; i < MAX_FDS; i++)
        if (!fds[i].used) {
            memset(&fds[i], 0, sizeof fds[i]);
            fds[i].used = 1;
            fds[i].file = file;
            return FIRST_FD + i;
        }
    return -1;
}

WASI_IMPL(path_open)(int32_t dirfd, int32_t dirflags, int32_t path, int32_t path_len,
                       int32_t oflags, int64_t rights_base, int64_t rights_inh, int32_t fdflags,
                       int32_t out_fd) {
    (void)dirflags;
    (void)rights_base;
    (void)rights_inh;
    if (dirfd != 3) return E_BADF;
    char *name = norm_path((const char *)mem(path), (size_t)path_len);
    if (!name) return 48;
    if (name[0] == 0) {  // the root itself
        free(name);
        int fd = alloc_fd(-1);
        if (fd < 0) return 33;  // EMFILE
        put32(out_fd, (uint32_t)fd);
        return E_SUCCESS;
    }
    int i = find_file(name);
    if (i >= 0) {
        free(name);
        if ((oflags & O_CREAT) && (oflags & O_EXCL)) return E_EXIST;
        if ((oflags & O_DIRECTORY) && !files[i].is_dir) return E_NOTDIR;
        if (oflags & O_TRUNC) {
            if (files[i].readonly) return 63;  // EPERM; writes to a read-only file fail later
            files[i].len = 0;
        }
    } else {
        if (!(oflags & O_CREAT)) {
            free(name);
            return E_NOENT;
        }
        i = new_file(name);
        if (i < 0) {
            free(name);
            return 51;  // ENOSPC
        }
    }
    int fd = alloc_fd(i);
    if (fd < 0) return 33;
    fds[fd - FIRST_FD].append = fdflags & FDFLAG_APPEND;
    put32(out_fd, (uint32_t)fd);
    return E_SUCCESS;
}

WASI_IMPL(path_filestat_get)(int32_t dirfd, int32_t flags, int32_t path, int32_t path_len,
                               int32_t out) {
    (void)flags;
    if (dirfd != 3) return E_BADF;
    char *name = norm_path((const char *)mem(path), (size_t)path_len);
    if (!name) return 48;
    if (name[0] == 0) {
        free(name);
        fill_filestat(out, FT_DIRECTORY, 0, 4);
        return E_SUCCESS;
    }
    int i = find_file(name);
    free(name);
    if (i < 0) return E_NOENT;
    fill_filestat(out, files[i].is_dir ? FT_DIRECTORY : FT_REGULAR, files[i].len, (uint64_t)i + 16);
    return E_SUCCESS;
}

WASI_IMPL(path_create_directory)(int32_t dirfd, int32_t path, int32_t path_len) {
    if (dirfd != 3) return E_BADF;
    char *name = norm_path((const char *)mem(path), (size_t)path_len);
    if (!name) return 48;
    if (name[0] == 0 || find_file(name) >= 0) {
        free(name);
        return E_EXIST;
    }
    int i = new_file(name);
    if (i < 0) {
        free(name);
        return 51;
    }
    files[i].is_dir = 1;
    return E_SUCCESS;
}

static void drop_file(int i) {
    for (int k = 0; k < MAX_FDS; k++)
        if (fds[k].used && fds[k].file == i) fds[k].used = 0;
    free(files[i].name);
    if (!files[i].readonly) free(files[i].data);
    memset(&files[i], 0, sizeof files[i]);
}

WASI_IMPL(path_unlink_file)(int32_t dirfd, int32_t path, int32_t path_len) {
    if (dirfd != 3) return E_BADF;
    char *name = norm_path((const char *)mem(path), (size_t)path_len);
    if (!name) return 48;
    int i = find_file(name);
    free(name);
    if (i < 0) return E_NOENT;
    if (files[i].is_dir) return E_ISDIR;
    if (files[i].readonly) return 63;
    drop_file(i);
    return E_SUCCESS;
}

WASI_IMPL(path_remove_directory)(int32_t dirfd, int32_t path, int32_t path_len) {
    if (dirfd != 3) return E_BADF;
    char *name = norm_path((const char *)mem(path), (size_t)path_len);
    if (!name) return 48;
    int i = find_file(name);
    free(name);
    if (i < 0) return E_NOENT;
    if (!files[i].is_dir) return E_NOTDIR;
    drop_file(i);
    return E_SUCCESS;
}

WASI_IMPL(path_rename)(int32_t fd1, int32_t p1, int32_t l1, int32_t fd2, int32_t p2,
                         int32_t l2) {
    if (fd1 != 3 || fd2 != 3) return E_BADF;
    char *a = norm_path((const char *)mem(p1), (size_t)l1);
    char *b = norm_path((const char *)mem(p2), (size_t)l2);
    if (!a || !b) {
        free(a);
        free(b);
        return 48;
    }
    int i = find_file(a);
    free(a);
    if (i < 0) {
        free(b);
        return E_NOENT;
    }
    if (files[i].readonly) {
        free(b);
        return 63;
    }
    int j = find_file(b);
    if (j == i) {
        free(b);
        return E_SUCCESS;
    }
    if (j >= 0) drop_file(j);
    free(files[i].name);
    files[i].name = b;
    return E_SUCCESS;
}

WASI_IMPL(fd_readdir)(int32_t fd, int32_t buf, int32_t len, int64_t cookie, int32_t used) {
    (void)fd;
    (void)buf;
    (void)len;
    (void)cookie;
    put32(used, 0);  // an empty listing
    return E_SUCCESS;
}

WASI_IMPL(environ_sizes_get)(int32_t count, int32_t size) {
    put32(count, 0);
    put32(size, 0);
    return E_SUCCESS;
}
WASI_IMPL(environ_get)(int32_t env, int32_t buf) {
    (void)env;
    (void)buf;
    return E_SUCCESS;
}
WASI_IMPL(args_sizes_get)(int32_t count, int32_t size) {
    put32(count, 0);
    put32(size, 0);
    return E_SUCCESS;
}
WASI_IMPL(args_get)(int32_t argv, int32_t buf) {
    (void)argv;
    (void)buf;
    return E_SUCCESS;
}

WASI_IMPL(clock_time_get)(int32_t id, int64_t precision, int32_t out) {
    (void)id;
    (void)precision;
    put64(out, dc_clock_ms() * 1000000ull);
    return E_SUCCESS;
}
WASI_IMPL(clock_res_get)(int32_t id, int32_t out) {
    (void)id;
    put64(out, 1000000ull);
    return E_SUCCESS;
}

WASI_IMPL(random_get)(int32_t buf, int32_t len) {
    static uint32_t s = 0x9e3779b9u;
    for (int32_t i = 0; i < len; i++) {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        mem(buf)[i] = (uint8_t)s;
    }
    return E_SUCCESS;
}

WASI_IMPL(sched_yield)(void) { return E_SUCCESS; }

WASI_IMPL(poll_oneoff)(int32_t in, int32_t out, int32_t n, int32_t nevents) {
    (void)in;
    (void)out;
    (void)n;
    put32(nevents, 0);
    return E_NOTSUP;
}

__attribute__((used, noreturn)) void __imported_wasi_snapshot_preview1_proc_exit(int32_t code) {
    flush_line(0);
    flush_line(1);
    static const char msg[] = "Doom stopped (exit). Close and reopen the screen to play again.";
    dc_log(code ? 3 : 1, msg, sizeof msg - 1);
    (void)code;
    __builtin_trap();
}
