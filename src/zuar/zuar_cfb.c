/* See zuar_cfb.h. No R headers.
 *
 * References are to [MS-CFB] v20240423:
 *   2.2    the header
 *   2.3    sector numbers and the special values above MAXREGSECT
 *   2.4    the FAT, 2.5 the DIFAT and its sectors past the header's 109
 *          entries
 *   2.6    the directory: 2.6.1 names, 2.6.2 the root entry, 2.6.3 sizes,
 *          2.6.4 the red-black tree of a storage's children
 *   2.3, 2.6.2 again for the mini-FAT and the mini stream, which lives in
 *          the root entry's chain
 *
 * Deliberately stricter than some readers, as zuxlsx's cfb.c was: a sector
 * the bytes do not wholly hold is unreadable (a truncated last sector is
 * not padded); a directory entry reached twice, through a sibling or child
 * id, is malformed rather than skipped, since the tree is then no tree; a
 * stream's bytes must lie inside the mini stream's declared size or its
 * own chain, and its declared size inside the file.
 */
#if !defined(_WIN32)
/* fseeko() and ftello(), with a 64-bit off_t on 32-bit Linux. */
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#endif

#include "zuar_cfb.h"
#include "zuar_fs.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
typedef __int64 zuar_off;
#define zuar_fseek _fseeki64
#define zuar_ftell _ftelli64
#else
#include <sys/types.h>
typedef off_t zuar_off;
#define zuar_fseek fseeko
#define zuar_ftell ftello
#endif

/* 2.1, 2.3: the special sector numbers. */
#define MAXREGSECT 0xFFFFFFFAu
#define ENDOFCHAIN 0xFFFFFFFEu
#define FREESECT 0xFFFFFFFFu
#define NOSTREAM 0xFFFFFFFFu
/* 2.2: DIFAT entries in the header, the header's own size, the mini sector
 * size (shift 6) and the mini stream cutoff. */
#define HEADER_DIFAT 109u
#define HEADER_SIZE 512u
#define MINI 64u
#define CUTOFF 4096u
/* 2.6: a directory entry, and its object types. */
#define ENTRY 128u
#define TYPE_STORAGE 1u
#define TYPE_STREAM 2u
#define TYPE_ROOT 5u
/* Bytes read from the file per step of a stream: whole runs of adjacent
 * sectors, up to this. A multiple of both sector sizes. */
#define IO_BUF 65536u

struct zuar_cfb {
    const unsigned char *mem; /* the bytes of a memory file */
    FILE *file;               /* the open file of a path */
    uint64_t size;            /* bytes in the file */
    zuar_limits limits;
    int version;
    uint32_t ss;           /* sector size: 512 or 4096 */
    uint64_t n_sectors;    /* whole sectors after the header */
    uint32_t *fat;         /* the FAT, fat_len entries */
    size_t fat_len;
    uint32_t *minifat;     /* the mini-FAT, minifat_len entries */
    size_t minifat_len;
    unsigned char *dir;    /* the directory, n_dir entries of ENTRY bytes */
    size_t n_dir;
    uint32_t *mini_sectors; /* the mini stream's chain */
    size_t n_mini_sectors;
    uint64_t mini_size;    /* the root entry's size: the mini stream's */
    size_t n;
    zuar_cfb_entry *entries;
    /* Scratch, kept here so zuar_cfb_close() frees it whether or not a
     * stream returned. seen is one bit per sector or mini sector, all
     * clear between walks. */
    unsigned char *seen;
    uint32_t *chain;
    size_t chain_cap;
    unsigned char *buf; /* IO_BUF bytes */
    unsigned char *chunk;
    size_t chunk_cap;
};

static uint32_t rd16(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t rd32(const unsigned char *p)
{
    return rd16(p) | (rd16(p + 2) << 16);
}

static uint64_t rd64(const unsigned char *p)
{
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

/* Reads n bytes at ofs, all of them or none: bytes the file does not hold
 * are ZUAR_E_MALFORMED (the file points past its own end, or shrank since
 * it was opened); a failed seek or read is ZUAR_E_READ. */
static zuar_status read_at(zuar_cfb *c, uint64_t ofs, unsigned char *dst,
                           size_t n)
{
    size_t got;

    if (ofs > c->size || (uint64_t)n > c->size - ofs) {
        return ZUAR_E_MALFORMED;
    }
    if (n == 0) {
        return ZUAR_OK;
    }
    if (c->mem != NULL) {
        memcpy(dst, c->mem + ofs, n);
        return ZUAR_OK;
    }
    if (zuar_fseek(c->file, (zuar_off)ofs, SEEK_SET) != 0) {
        return ZUAR_E_READ;
    }
    got = fread(dst, 1, n, c->file);
    if (got != n) {
        return ferror(c->file) ? ZUAR_E_READ : ZUAR_E_MALFORMED;
    }
    return ZUAR_OK;
}

/* Sector s is a regular sector the file wholly holds. Sector 0 follows the
 * header, which takes one sector's worth of bytes: 512 in version 3, 4096
 * (mostly zeros) in version 4. */
static int sector_ok(const zuar_cfb *c, uint32_t s)
{
    return s <= MAXREGSECT && (uint64_t)s < c->n_sectors;
}

static uint64_t sector_ofs(const zuar_cfb *c, uint32_t s)
{
    return ((uint64_t)s + 1u) * c->ss;
}

static int seen_test_set(unsigned char *seen, uint32_t s)
{
    unsigned char bit = (unsigned char)(1u << (s % 8u));
    if (seen[s / 8u] & bit) {
        return 1;
    }
    seen[s / 8u] |= bit;
    return 0;
}

static void seen_clear(unsigned char *seen, const uint32_t *v, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        seen[v[i] / 8u] &= (unsigned char)~(1u << (v[i] % 8u));
    }
}

static zuar_status chain_room(zuar_cfb *c, size_t n)
{
    if (n > c->chain_cap) {
        size_t grown = c->chain_cap ? c->chain_cap : 64;
        uint32_t *p;
        while (grown < n) {
            grown *= 2;
        }
        if (grown > SIZE_MAX / sizeof *p) {
            return ZUAR_E_NOMEM;
        }
        p = realloc(c->chain, grown * sizeof *p);
        if (p == NULL) {
            return ZUAR_E_NOMEM;
        }
        c->chain = p;
        c->chain_cap = grown;
    }
    return ZUAR_OK;
}

/* Follows the FAT from start into c->chain, setting *n to the sectors
 * collected. want 0 means "to ENDOFCHAIN"; otherwise the walk stops once
 * it has that many, and a chain that ends sooner is malformed. A chain
 * never visits a sector twice, so one that does is malformed: checked
 * directly rather than by length, because a stream that needs twenty
 * sectors would otherwise read one sector twenty times without the walk
 * ever growing long (zuxlsx's rule). Every sector is checked before it is
 * used, as an index into the FAT or as a place in the file. */
static zuar_status fat_chain(zuar_cfb *c, uint32_t start, uint64_t want,
                             size_t *n)
{
    uint32_t s = start;
    size_t k = 0;
    zuar_status st = ZUAR_OK;

    *n = 0;
    if (want > c->n_sectors) {
        return ZUAR_E_MALFORMED;
    }
    while (want == 0 ? s != ENDOFCHAIN : (uint64_t)k < want) {
        if (!sector_ok(c, s) || (size_t)s >= c->fat_len) {
            st = ZUAR_E_MALFORMED;
            break;
        }
        if ((st = chain_room(c, k + 1)) != ZUAR_OK) {
            break;
        }
        if (seen_test_set(c->seen, s)) {
            st = ZUAR_E_MALFORMED;
            break;
        }
        c->chain[k++] = s;
        s = c->fat[s];
    }
    seen_clear(c->seen, c->chain, k);
    if (st == ZUAR_OK) {
        *n = k;
    }
    return st;
}

/* Reads the sectors of c->chain[0..n) into a new array of n * ss bytes. */
static zuar_status load_chain(zuar_cfb *c, size_t n, unsigned char **out)
{
    unsigned char *p;

    *out = NULL;
    if ((uint64_t)n * c->ss > SIZE_MAX) {
        return ZUAR_E_NOMEM;
    }
    p = malloc(n > 0 ? n * c->ss : 1u);
    if (p == NULL) {
        return ZUAR_E_NOMEM;
    }
    for (size_t i = 0; i < n; i++) {
        zuar_status st = read_at(c, sector_ofs(c, c->chain[i]),
                                 p + i * c->ss, c->ss);
        if (st != ZUAR_OK) {
            free(p);
            return st;
        }
    }
    *out = p;
    return ZUAR_OK;
}

/* A sector table (the FAT, the mini-FAT) as its little-endian entries. */
static zuar_status load_table(zuar_cfb *c, size_t n, uint32_t **out,
                              size_t *len)
{
    unsigned char *bytes;
    size_t per = c->ss / 4u;
    zuar_status st = load_chain(c, n, &bytes);

    *out = NULL;
    *len = 0;
    if (st != ZUAR_OK) {
        return st;
    }
    *out = malloc(n > 0 ? n * per * sizeof **out : 1u);
    if (*out == NULL) {
        free(bytes);
        return ZUAR_E_NOMEM;
    }
    for (size_t i = 0; i < n * per; i++) {
        (*out)[i] = rd32(bytes + i * 4u);
    }
    *len = n * per;
    free(bytes);
    return ZUAR_OK;
}

/* 2.6.3: a version 3 file may leave garbage in the size's high 32 bits,
 * and a reader must ignore it. */
static uint64_t entry_size(const zuar_cfb *c, const unsigned char *e)
{
    return c->version == 3 ? rd32(e + 0x78) : rd64(e + 0x78);
}

static const unsigned char *entry(const zuar_cfb *c, uint32_t id)
{
    return c->dir + (size_t)id * ENTRY;
}

/* 2.2 and 2.5: the header, the DIFAT and the FAT. */
static zuar_status load_header(zuar_cfb *c)
{
    static const unsigned char magic[8] = {0xd0, 0xcf, 0x11, 0xe0,
                                           0xa1, 0xb1, 0x1a, 0xe1};
    unsigned char h[HEADER_SIZE];
    uint32_t n_fat, n_difat, difat_next, per, *fat_secs = NULL;
    size_t k = 0;
    zuar_status st;

    if (c->size < HEADER_SIZE) {
        return ZUAR_E_MALFORMED;
    }
    if ((st = read_at(c, 0, h, HEADER_SIZE)) != ZUAR_OK) {
        return st;
    }
    if (memcmp(h, magic, sizeof magic) != 0 || rd16(h + 0x1C) != 0xFFFEu) {
        return ZUAR_E_MALFORMED;
    }
    /* Version 3 means 512-byte sectors, version 4 means 4096, and the
     * shift must agree; the mini sector shift and the cutoff are fixed. */
    c->version = (int)rd16(h + 0x1A);
    if (c->version == 3 && rd16(h + 0x1E) == 9u) {
        c->ss = 512u;
    } else if (c->version == 4 && rd16(h + 0x1E) == 12u) {
        c->ss = 4096u;
    } else {
        return ZUAR_E_MALFORMED;
    }
    if (rd16(h + 0x20) != 6u || rd32(h + 0x38) != CUTOFF ||
        c->size < c->ss) {
        return ZUAR_E_MALFORMED;
    }
    c->n_sectors = (c->size - c->ss) / c->ss;
    per = c->ss / 4u;

    /* The FAT's own sectors: 109 in the header, then DIFAT sectors, each
     * holding per - 1 more and, last, the next DIFAT sector. */
    n_fat = rd32(h + 0x2C);
    n_difat = rd32(h + 0x48);
    if ((uint64_t)n_fat > c->n_sectors || (uint64_t)n_difat > c->n_sectors) {
        return ZUAR_E_MALFORMED;
    }
    if ((st = chain_room(c, n_fat > 0 ? n_fat : 1u)) != ZUAR_OK) {
        return st;
    }
    fat_secs = c->chain;
    for (; k < n_fat && k < HEADER_DIFAT; k++) {
        fat_secs[k] = rd32(h + 0x4C + k * 4u);
    }
    difat_next = rd32(h + 0x44);
    for (uint32_t i = 0; i < n_difat && k < n_fat; i++) {
        if (!sector_ok(c, difat_next)) {
            return ZUAR_E_MALFORMED;
        }
        st = read_at(c, sector_ofs(c, difat_next), c->buf, c->ss);
        if (st != ZUAR_OK) {
            return st;
        }
        for (uint32_t j = 0; j + 1 < per && k < n_fat; j++) {
            fat_secs[k++] = rd32(c->buf + j * 4u);
        }
        difat_next = rd32(c->buf + (per - 1u) * 4u);
    }
    if (k != n_fat) {
        return ZUAR_E_MALFORMED;
    }
    for (k = 0; k < n_fat; k++) {
        if (!sector_ok(c, fat_secs[k])) {
            return ZUAR_E_MALFORMED;
        }
    }
    return load_table(c, n_fat, &c->fat, &c->fat_len);
}

/* The directory, the mini-FAT and the mini stream's chain. */
static zuar_status load_tables(zuar_cfb *c, const unsigned char *h)
{
    size_t n;
    unsigned char *dir;
    const unsigned char *root;
    uint32_t start;
    zuar_status st;

    st = fat_chain(c, rd32(h + 0x30), 0, &n);
    if (st != ZUAR_OK) {
        return st;
    }
    if (n == 0) {
        return ZUAR_E_MALFORMED;
    }
    if ((st = load_chain(c, n, &dir)) != ZUAR_OK) {
        return st;
    }
    c->dir = dir;
    c->n_dir = n * (c->ss / ENTRY);
    /* Ids are 32 bits, and NOSTREAM is one of them. */
    if ((uint64_t)c->n_dir >= NOSTREAM) {
        return ZUAR_E_MALFORMED;
    }
    root = entry(c, 0);
    if (root[0x42] != TYPE_ROOT) {
        return ZUAR_E_MALFORMED;
    }

    /* The mini-FAT. A file with no mini stream may say so with FREESECT
     * as well as ENDOFCHAIN. */
    start = rd32(h + 0x3C);
    if (start != FREESECT) {
        st = fat_chain(c, start, 0, &n);
        if (st == ZUAR_OK) {
            st = load_table(c, n, &c->minifat, &c->minifat_len);
        }
        if (st != ZUAR_OK) {
            return st;
        }
    }

    /* The mini stream: the root entry's chain, as long as its size says,
     * which the file must be able to hold. */
    c->mini_size = entry_size(c, root);
    if (c->mini_size > c->size) {
        return ZUAR_E_MALFORMED;
    }
    if (c->mini_size > 0) {
        st = fat_chain(c, rd32(root + 0x74),
                       (c->mini_size + c->ss - 1u) / c->ss, &n);
        if (st != ZUAR_OK) {
            return st;
        }
        c->mini_sectors = malloc(n * sizeof *c->mini_sectors);
        if (c->mini_sectors == NULL) {
            return ZUAR_E_NOMEM;
        }
        memcpy(c->mini_sectors, c->chain, n * sizeof *c->mini_sectors);
        c->n_mini_sectors = n;
    }
    return ZUAR_OK;
}

size_t zuar_utf16le_to_utf8(const unsigned char *s, size_t n, char *out)
{
    size_t i = 0, o = 0;

    while (i < n) {
        uint32_t u = rd16(s + 2u * i++), cp = u;
        if (u >= 0xD800u && u <= 0xDBFFu) {
            uint32_t lo = i < n ? rd16(s + 2u * i) : 0u;
            if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                cp = 0x10000u + ((u - 0xD800u) << 10) + (lo - 0xDC00u);
                i++;
            } else {
                cp = 0xFFFDu;
            }
        } else if (u >= 0xDC00u && u <= 0xDFFFu) {
            cp = 0xFFFDu;
        }
        if (cp < 0x80u) {
            out[o++] = (char)cp;
        } else if (cp < 0x800u) {
            out[o++] = (char)(0xC0u | (cp >> 6));
            out[o++] = (char)(0x80u | (cp & 0x3Fu));
        } else if (cp < 0x10000u) {
            out[o++] = (char)(0xE0u | (cp >> 12));
            out[o++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
            out[o++] = (char)(0x80u | (cp & 0x3Fu));
        } else {
            out[o++] = (char)(0xF0u | (cp >> 18));
            out[o++] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
            out[o++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
            out[o++] = (char)(0x80u | (cp & 0x3Fu));
        }
    }
    return o;
}

double zuar_filetime(uint64_t ft)
{
    /* Whole seconds and the rest apart, so no precision is lost to a
     * double holding the whole count. 11644473600 seconds separate 1601
     * from 1970. */
    uint64_t s = ft / 10000000u, f = ft % 10000000u;
    return ((double)s - 11644473600.0) + (double)f / 1e7;
}

/* 2.6.1: the name, as UTF-8 in out (at least 31 * 3 bytes). Its length
 * field counts bytes with the terminating NUL, at most 64 and even. An
 * empty name, a U+0000 inside it, or a "/" (which [MS-CFB] forbids, and
 * which would make two paths one) is ZUAR_E_NAME. */
static zuar_status entry_name(const unsigned char *e, char *out, size_t *n)
{
    uint32_t len = rd16(e + 0x40), units;

    if (len < 2u || len > 64u || len % 2u != 0u) {
        return ZUAR_E_MALFORMED;
    }
    units = len / 2u - 1u;
    if (units == 0u) {
        return ZUAR_E_NAME;
    }
    for (uint32_t i = 0; i < units; i++) {
        uint32_t u = rd16(e + 2u * i);
        if (u == 0u || u == '/') {
            return ZUAR_E_NAME;
        }
    }
    *n = zuar_utf16le_to_utf8(e, units, out);
    return ZUAR_OK;
}

/* The tree, walked in two passes. First every storage's children are
 * collected, each storage's red-black tree read in order with a stack of
 * its own: kids[kid_start[s] .. + kid_count[s]] are storage s's children.
 * Every id is checked against the directory before it is used and visited
 * at most once in the whole walk: one reached again, through any sibling
 * or child id, is malformed, so the walk ends however the ids loop. Then
 * the entries are made, each storage followed by its children, depth
 * first, again with a stack rather than recursion. */
typedef struct {
    uint32_t *kids, *kid_start, *kid_count, *stack, *queue;
    size_t *index; /* a storage's place in c->entries */
    unsigned char *visited;
} walk;

static void walk_free(walk *w)
{
    free(w->kids);
    free(w->kid_start);
    free(w->kid_count);
    free(w->stack);
    free(w->queue);
    free(w->index);
    free(w->visited);
}

static zuar_status collect(zuar_cfb *c, walk *w)
{
    size_t nk = 0, nq = 0;

    w->visited[0] = 1;
    w->queue[nq++] = 0;
    while (nq > 0) {
        uint32_t s = w->queue[--nq], cur;
        size_t top = 0;

        w->kid_start[s] = (uint32_t)nk;
        cur = rd32(entry(c, s) + 0x4C);
        for (;;) {
            while (cur != NOSTREAM) {
                uint32_t type;
                if ((size_t)cur >= c->n_dir || w->visited[cur]) {
                    return ZUAR_E_MALFORMED;
                }
                w->visited[cur] = 1;
                type = entry(c, cur)[0x42];
                if (type != TYPE_STORAGE && type != TYPE_STREAM) {
                    return ZUAR_E_MALFORMED;
                }
                w->stack[top++] = cur;
                cur = rd32(entry(c, cur) + 0x44);
            }
            if (top == 0) {
                break;
            }
            cur = w->stack[--top];
            w->kids[nk++] = cur;
            /* A stream's child id is not followed: a stream has none. */
            if (entry(c, cur)[0x42] == TYPE_STORAGE) {
                w->queue[nq++] = cur;
            }
            cur = rd32(entry(c, cur) + 0x48);
        }
        w->kid_count[s] = (uint32_t)(nk - w->kid_start[s]);
    }
    return ZUAR_OK;
}

static zuar_status add_entry(zuar_cfb *c, size_t *cap,
                             const zuar_cfb_entry *e)
{
    if (c->n == *cap) {
        size_t grown = *cap ? *cap * 2 : 16;
        zuar_cfb_entry *p;
        if (grown > SIZE_MAX / sizeof *p) {
            return ZUAR_E_NOMEM;
        }
        p = realloc(c->entries, grown * sizeof *p);
        if (p == NULL) {
            return ZUAR_E_NOMEM;
        }
        c->entries = p;
        *cap = grown;
    }
    c->entries[c->n++] = *e;
    return ZUAR_OK;
}

static zuar_status emit(zuar_cfb *c, walk *w)
{
    char root[31 * 3 + 1], comp[31 * 3 + 1];
    size_t root_len = 0, top = 0, cap = 0;
    double total = 0;
    zuar_status st;
    /* The stack holds (storage, next child) pairs. */
    uint32_t *frame = w->stack;
    uint32_t *pos = w->queue;

    if ((st = entry_name(entry(c, 0), root, &root_len)) != ZUAR_OK) {
        return st;
    }
    frame[top] = 0;
    pos[top++] = 0;
    while (top > 0) {
        uint32_t s = frame[top - 1], id;
        const unsigned char *e;
        const char *parent;
        size_t parent_len, comp_len = 0, len;
        zuar_cfb_entry out;

        if (pos[top - 1] == w->kid_count[s]) {
            top--;
            continue;
        }
        id = w->kids[w->kid_start[s] + pos[top - 1]++];
        e = entry(c, id);
        if ((st = entry_name(e, comp, &comp_len)) != ZUAR_OK) {
            return st;
        }
        if (s == 0) {
            parent = root;
            parent_len = root_len;
        } else {
            parent = c->entries[w->index[s]].name;
            parent_len = c->entries[w->index[s]].name_len;
        }
        if ((double)c->n + 1 > c->limits.max_entries) {
            return ZUAR_E_LIMIT_ENTRIES;
        }
        len = parent_len + 1 + comp_len;
        if ((double)len > c->limits.max_name) {
            return ZUAR_E_LIMIT_NAME;
        }
        memset(&out, 0, sizeof out);
        out.type = e[0x42] == TYPE_STORAGE ? ZUAR_TYPE_DIR : ZUAR_TYPE_FILE;
        out.size = out.type == ZUAR_TYPE_FILE ? entry_size(c, e) : 0;
        out.start = rd32(e + 0x74);
        out.has_mtime = rd64(e + 0x6C) != 0;
        out.mtime = out.has_mtime ? zuar_filetime(rd64(e + 0x6C)) : 0;
        /* Nothing is larger than the file it came out of; checked here so
         * the sum below counts only sizes a file can back. */
        if (out.size > c->size) {
            return ZUAR_E_MALFORMED;
        }
        total += (double)out.size;
        if (total > c->limits.max_total) {
            return ZUAR_E_LIMIT_TOTAL;
        }
        out.name = malloc(len + 1);
        if (out.name == NULL) {
            return ZUAR_E_NOMEM;
        }
        memcpy(out.name, parent, parent_len);
        out.name[parent_len] = '/';
        memcpy(out.name + parent_len + 1, comp, comp_len);
        out.name[len] = '\0';
        out.name_len = len;
        if ((st = add_entry(c, &cap, &out)) != ZUAR_OK) {
            free(out.name);
            return st;
        }
        if (out.type == ZUAR_TYPE_DIR && w->kid_count[id] > 0) {
            w->index[id] = c->n - 1;
            frame[top] = id;
            pos[top++] = 0;
        }
    }
    return ZUAR_OK;
}

static zuar_status load_tree(zuar_cfb *c)
{
    walk w;
    size_t n = c->n_dir;
    zuar_status st;

    memset(&w, 0, sizeof w);
    w.kids = malloc(n * sizeof *w.kids);
    w.kid_start = calloc(n, sizeof *w.kid_start);
    w.kid_count = calloc(n, sizeof *w.kid_count);
    w.stack = malloc((n + 1) * sizeof *w.stack);
    w.queue = malloc((n + 1) * sizeof *w.queue);
    w.index = calloc(n, sizeof *w.index);
    w.visited = calloc(n, 1);
    if (w.kids == NULL || w.kid_start == NULL || w.kid_count == NULL ||
        w.stack == NULL || w.queue == NULL || w.index == NULL ||
        w.visited == NULL) {
        walk_free(&w);
        return ZUAR_E_NOMEM;
    }
    st = collect(c, &w);
    if (st == ZUAR_OK) {
        st = emit(c, &w);
    }
    walk_free(&w);
    return st;
}

/* ---- ownership: no two streams share a sector (#53) --------------------
 *
 * The ZIP reader refuses overlapping members before anything is inflated
 * (design section 6, the "better zip bomb"); this is the same rule for a
 * Compound File, checked at open. Every regular sector belongs to at most
 * one of the directory's chain, the mini-FAT's, the mini stream's and the
 * streams of the cutoff or more; every mini sector to at most one stream
 * under the cutoff. A sector claimed twice is ZUAR_E_MALFORMED, so N
 * streams aliasing S bytes cannot hand over N x S. A stream's chain is
 * walked here only as far as its size needs and only while it holds:
 * a chain that leaves the file, loops on itself or ends early is still
 * refused when that stream is read (with nothing handed over), not here,
 * so listing such a file works as before. Each sector is visited at most
 * once in all, so the walk costs no more than the file's size. */
static int bit_test(const unsigned char *bits, uint64_t s)
{
    return (bits[s / 8u] >> (s % 8u)) & 1u;
}

static void bit_set(unsigned char *bits, uint64_t s)
{
    bits[s / 8u] |= (unsigned char)(1u << (s % 8u));
}

/* Claims c->chain[0..n) in owned: ZUAR_E_MALFORMED for one already
 * claimed. */
static zuar_status claim(const zuar_cfb *c, unsigned char *owned, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (bit_test(owned, c->chain[i])) {
            return ZUAR_E_MALFORMED;
        }
        bit_set(owned, c->chain[i]);
    }
    return ZUAR_OK;
}

/* A structure's chain (the directory's, the mini-FAT's), walked whole as
 * load_tables() walked it, claimed. */
static zuar_status claim_chain(zuar_cfb *c, unsigned char *owned,
                               uint32_t start, uint64_t want)
{
    size_t n = 0;
    zuar_status st = fat_chain(c, start, want, &n);
    return st != ZUAR_OK ? st : claim(c, owned, n);
}

/* The start of a stream's chain, as far as it holds and its size needs,
 * into c->chain: k sectors (mini sectors when mini), none twice. */
static zuar_status stream_walk(zuar_cfb *c, const zuar_cfb_entry *e,
                               int mini, size_t *k_out)
{
    uint64_t unit = mini ? MINI : c->ss;
    uint64_t want = (e->size + unit - 1u) / unit;
    uint32_t s = e->start;
    size_t k = 0;
    zuar_status st = ZUAR_OK;

    while ((uint64_t)k < want) {
        if (mini) {
            uint64_t take = e->size - (uint64_t)k * MINI;
            if (take > MINI) {
                take = MINI;
            }
            if ((uint64_t)s * MINI + take > c->mini_size) {
                break;
            }
        } else if (!sector_ok(c, s) || (size_t)s >= c->fat_len) {
            break;
        }
        if ((st = chain_room(c, k + 1)) != ZUAR_OK) {
            break;
        }
        if (seen_test_set(c->seen, s)) {
            break;
        }
        c->chain[k++] = s;
        if (mini) {
            if ((uint64_t)k == want || (size_t)s >= c->minifat_len) {
                break;
            }
            s = c->minifat[s];
        } else {
            s = c->fat[s];
        }
    }
    seen_clear(c->seen, c->chain, k);
    *k_out = k;
    return st;
}

static zuar_status check_owners(zuar_cfb *c, const unsigned char *h)
{
    unsigned char *owned = NULL, *owned_mini = NULL;
    uint64_t mini_count = c->mini_size / MINI + 1u;
    zuar_status st = ZUAR_OK;

    owned = calloc((size_t)(c->n_sectors / 8u + 1u), 1);
    owned_mini = calloc((size_t)(mini_count / 8u + 1u), 1);
    if (owned == NULL || owned_mini == NULL) {
        st = ZUAR_E_NOMEM;
    }
    if (st == ZUAR_OK) {
        st = claim_chain(c, owned, rd32(h + 0x30), 0);
    }
    if (st == ZUAR_OK && rd32(h + 0x3C) != FREESECT) {
        st = claim_chain(c, owned, rd32(h + 0x3C), 0);
    }
    for (size_t i = 0; st == ZUAR_OK && i < c->n_mini_sectors; i++) {
        if (bit_test(owned, c->mini_sectors[i])) {
            st = ZUAR_E_MALFORMED;
        } else {
            bit_set(owned, c->mini_sectors[i]);
        }
    }
    for (size_t i = 0; st == ZUAR_OK && i < c->n; i++) {
        const zuar_cfb_entry *e = &c->entries[i];
        int mini = e->size < CUTOFF;
        size_t k = 0;
        if (e->type != ZUAR_TYPE_FILE || e->size == 0) {
            continue;
        }
        st = stream_walk(c, e, mini, &k);
        if (st == ZUAR_OK) {
            st = claim(c, mini ? owned_mini : owned, k);
        }
    }
    free(owned);
    free(owned_mini);
    return st;
}

static zuar_status load(zuar_cfb *c)
{
    unsigned char h[HEADER_SIZE];
    uint64_t bits;
    zuar_status st;

    c->buf = malloc(IO_BUF);
    if (c->buf == NULL) {
        return ZUAR_E_NOMEM;
    }
    /* One bit per sector, enough for the mini stream's mini sectors too
     * (there are fewer than 8 per sector of the file, as the mini stream
     * is no larger than the file). Allocated once the size is known. */
    if (c->size >= HEADER_SIZE) {
        bits = c->size / MINI + 1u;
        if (bits / 8u + 1u > SIZE_MAX) {
            return ZUAR_E_NOMEM;
        }
        c->seen = calloc((size_t)(bits / 8u + 1u), 1);
        if (c->seen == NULL) {
            return ZUAR_E_NOMEM;
        }
    }
    if ((st = load_header(c)) != ZUAR_OK) {
        return st;
    }
    if ((st = read_at(c, 0, h, HEADER_SIZE)) != ZUAR_OK) {
        return st;
    }
    if ((st = load_tables(c, h)) != ZUAR_OK) {
        return st;
    }
    if ((st = load_tree(c)) != ZUAR_OK) {
        return st;
    }
    return check_owners(c, h);
}

zuar_status zuar_cfb_open(zuar_cfb **out, const unsigned char *mem,
                          size_t len, const char *path,
                          const zuar_limits *limits)
{
    zuar_cfb *c;
    zuar_status st;

    if (out != NULL) {
        *out = NULL;
    }
    if (out == NULL || limits == NULL ||
        (path == NULL && mem == NULL && len > 0)) {
        return ZUAR_E_ARG;
    }
    c = calloc(1, sizeof *c);
    if (c == NULL) {
        return ZUAR_E_NOMEM;
    }
    c->limits = *limits;
    if (path != NULL) {
        zuar_off end;
        errno = 0;
        c->file = zuar_fopen(path, "rb");
        if (c->file == NULL) {
            /* fopen() allocates; a failed allocation is not a missing
             * file. */
            int nomem = errno == ENOMEM;
            free(c);
            return nomem ? ZUAR_E_NOMEM : ZUAR_E_OPEN;
        }
        if (zuar_fseek(c->file, 0, SEEK_END) != 0 ||
            (end = zuar_ftell(c->file)) < 0) {
            zuar_cfb_close(c);
            return ZUAR_E_READ;
        }
        c->size = (uint64_t)end;
    } else {
        static const unsigned char none[1] = {0};
        c->mem = mem != NULL ? mem : none;
        c->size = len;
    }
    st = load(c);
    if (st != ZUAR_OK) {
        zuar_cfb_close(c);
        return st;
    }
    *out = c;
    return ZUAR_OK;
}

void zuar_cfb_close(zuar_cfb *c)
{
    if (c == NULL) {
        return;
    }
    if (c->entries != NULL) {
        for (size_t i = 0; i < c->n; i++) {
            free(c->entries[i].name);
        }
        free(c->entries);
    }
    if (c->file != NULL) {
        fclose(c->file);
    }
    free(c->fat);
    free(c->minifat);
    free(c->dir);
    free(c->mini_sectors);
    free(c->seen);
    free(c->chain);
    free(c->buf);
    free(c->chunk);
    free(c);
}

int zuar_cfb_version(const zuar_cfb *c)
{
    return c == NULL ? 0 : c->version;
}

size_t zuar_cfb_count(const zuar_cfb *c)
{
    return c == NULL ? 0 : c->n;
}

const zuar_cfb_entry *zuar_cfb_entry_at(const zuar_cfb *c, size_t i)
{
    return c == NULL || i >= c->n ? NULL : &c->entries[i];
}

static int ascii_upper(int ch)
{
    return ch >= 'a' && ch <= 'z' ? ch - 'a' + 'A' : ch;
}

static int same_folded(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (ascii_upper((unsigned char)a[i]) !=
            ascii_upper((unsigned char)b[i])) {
            return 0;
        }
    }
    return 1;
}

zuar_status zuar_cfb_find(const zuar_cfb *c, const char *name, size_t len,
                          size_t *index)
{
    size_t exact = 0, folded = 0;

    if (c == NULL || index == NULL || (name == NULL && len > 0)) {
        return ZUAR_E_ARG;
    }
    for (size_t i = 0; i < c->n; i++) {
        const zuar_cfb_entry *e = &c->entries[i];
        if (e->name_len != len) {
            continue;
        }
        if (memcmp(e->name, name, len) == 0 && exact++ == 0) {
            *index = i;
        }
        if (same_folded(e->name, name, len)) {
            folded++;
        }
    }
    return exact == 0 ? ZUAR_E_NO_MEMBER
                      : folded == 1 ? ZUAR_OK : ZUAR_E_DUPLICATE;
}

zuar_status zuar_cfb_check(const zuar_cfb *c, size_t index)
{
    if (c == NULL || index >= c->n) {
        return ZUAR_E_ARG;
    }
    if ((double)c->entries[index].size > c->limits.max_member) {
        return ZUAR_E_LIMIT_MEMBER;
    }
    return ZUAR_OK;
}

/* ---- stream ----------------------------------------------------------- */

/* The pieces handed to the sink. With a chunk, every piece but the last
 * is exactly chunk bytes; the buffer holds cap bytes, chunk or the
 * stream's size when that is smaller, and the last, short piece goes over
 * in out_flush() once every byte has been read. */
typedef struct {
    zuar_sink sink;
    void *ctx;
    unsigned char *buf; /* NULL when each piece goes straight to the sink */
    size_t chunk, cap, len;
    uint64_t delivered;
} out_queue;

static zuar_status out_put(out_queue *q, const unsigned char *p, size_t n)
{
    if (q->buf == NULL) {
        if (q->sink(q->ctx, p, n) != 0) {
            return ZUAR_E_SINK;
        }
        q->delivered += n;
        return ZUAR_OK;
    }
    while (n > 0) {
        size_t k = q->cap - q->len < n ? q->cap - q->len : n;
        if (k == 0) {
            /* More than the declared size: never written past the
             * buffer, though the chain walk makes it unreachable. */
            return ZUAR_E_MALFORMED;
        }
        memcpy(q->buf + q->len, p, k);
        q->len += k;
        p += k;
        n -= k;
        if (q->len == q->chunk) {
            if (q->sink(q->ctx, q->buf, q->len) != 0) {
                return ZUAR_E_SINK;
            }
            q->delivered += q->len;
            q->len = 0;
        }
    }
    return ZUAR_OK;
}

static zuar_status out_flush(out_queue *q)
{
    if (q->buf != NULL && q->len > 0) {
        if (q->sink(q->ctx, q->buf, q->len) != 0) {
            return ZUAR_E_SINK;
        }
        q->delivered += q->len;
        q->len = 0;
    }
    return ZUAR_OK;
}

/* A stream of at least the cutoff: its FAT chain, walked whole first, then
 * read in runs of adjacent sectors. */
static zuar_status read_regular(zuar_cfb *c, const zuar_cfb_entry *e,
                                out_queue *q)
{
    size_t n = 0, k = 0;
    uint64_t pos = 0;
    zuar_status st;

    st = fat_chain(c, e->start, (e->size + c->ss - 1u) / c->ss, &n);
    if (st != ZUAR_OK) {
        return st;
    }
    while (pos < e->size) {
        size_t run = 1, take;
        uint64_t left = e->size - pos;
        while (k + run < n &&
               (uint64_t)c->chain[k + run] == (uint64_t)c->chain[k] + run &&
               (run + 1) * c->ss <= IO_BUF) {
            run++;
        }
        take = left < (uint64_t)run * c->ss ? (size_t)left : run * c->ss;
        st = read_at(c, sector_ofs(c, c->chain[k]), c->buf, take);
        if (st == ZUAR_OK) {
            st = out_put(q, c->buf, take);
        }
        if (st != ZUAR_OK) {
            return st;
        }
        pos += take;
        k += run;
    }
    return ZUAR_OK;
}

/* A stream under the cutoff: its mini-FAT chain, walked whole first, each
 * mini sector inside the mini stream's declared size and visited once,
 * then read. A mini sector never straddles a regular one, since 64
 * divides both sector sizes. */
static zuar_status read_mini(zuar_cfb *c, const zuar_cfb_entry *e,
                             out_queue *q)
{
    uint64_t want = (e->size + MINI - 1u) / MINI;
    uint32_t m = e->start;
    size_t k = 0;
    zuar_status st = ZUAR_OK;

    /* Under the cutoff, so at most 64 mini sectors. */
    if ((st = chain_room(c, (size_t)want)) != ZUAR_OK) {
        return st;
    }
    for (; (uint64_t)k < want; k++) {
        uint64_t take = e->size - (uint64_t)k * MINI;
        if (take > MINI) {
            take = MINI;
        }
        if ((uint64_t)m * MINI + take > c->mini_size ||
            seen_test_set(c->seen, m)) {
            st = ZUAR_E_MALFORMED;
            break;
        }
        c->chain[k] = m;
        if ((uint64_t)k + 1 < want) {
            if ((size_t)m >= c->minifat_len) {
                k++;
                st = ZUAR_E_MALFORMED;
                break;
            }
            m = c->minifat[m];
        }
    }
    seen_clear(c->seen, c->chain, k);
    if (st != ZUAR_OK) {
        return st;
    }
    for (k = 0; (uint64_t)k < want; k++) {
        uint64_t at = (uint64_t)c->chain[k] * MINI;
        uint64_t take = e->size - (uint64_t)k * MINI;
        /* Inside the mini stream, so inside its chain (checked above). */
        uint32_t sector = c->mini_sectors[at / c->ss];
        if (take > MINI) {
            take = MINI;
        }
        st = read_at(c, sector_ofs(c, sector) + at % c->ss, c->buf,
                     (size_t)take);
        if (st == ZUAR_OK) {
            st = out_put(q, c->buf, (size_t)take);
        }
        if (st != ZUAR_OK) {
            return st;
        }
    }
    return ZUAR_OK;
}

zuar_status zuar_cfb_stream(zuar_cfb *c, size_t index, size_t chunk,
                            zuar_sink sink, void *ctx, uint64_t *delivered)
{
    const zuar_cfb_entry *e;
    out_queue q;
    zuar_status st;

    if (delivered != NULL) {
        *delivered = 0;
    }
    if (c == NULL || sink == NULL || delivered == NULL || index >= c->n) {
        return ZUAR_E_ARG;
    }
    if ((st = zuar_cfb_check(c, index)) != ZUAR_OK) {
        return st;
    }
    e = &c->entries[index];
    if (e->type != ZUAR_TYPE_FILE || e->size == 0) {
        return ZUAR_OK;
    }
    memset(&q, 0, sizeof q);
    q.sink = sink;
    q.ctx = ctx;
    if (chunk > 0) {
        q.chunk = chunk;
        q.cap = (uint64_t)chunk < e->size ? chunk : (size_t)e->size;
        if (q.cap > c->chunk_cap) {
            unsigned char *p = malloc(q.cap);
            if (p == NULL) {
                return ZUAR_E_NOMEM;
            }
            free(c->chunk);
            c->chunk = p;
            c->chunk_cap = q.cap;
        }
        q.buf = c->chunk;
    }
    st = e->size >= CUTOFF ? read_regular(c, e, &q) : read_mini(c, e, &q);
    if (st == ZUAR_OK) {
        st = out_flush(&q);
    }
    *delivered = q.delivered;
    return st;
}
