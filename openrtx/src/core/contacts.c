/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifdef CONFIG_CONTACTS_DB

#include <ctype.h>
#include <string.h>
#include "core/contacts.h"
#include "core/crc.h"
#include "interfaces/contacts_store.h"

/*
 * Image and journal formats: see scripts/c62_contacts.py, which builds the
 * image and reads both back.
 */
#define DB_VERSION 1u
#define DB_HDR_SIZE 32u
#define DB_FLAG_INDEX 0x0001u

#define BANK_SIZE 0x2000u
#define BANK_HDR 16u
#define ENTRY_SIZE 48u
#define ENTRY_MAGIC 0xC5u
#define BANK_ENTRIES ((BANK_SIZE - BANK_HDR) / ENTRY_SIZE)

enum { OP_PUT = 1, OP_DEL = 2 };

typedef struct __attribute__((packed))
{
    uint32_t id;
    uint8_t mode;
    uint8_t flags;
    char call[CONTACT_CALL_LEN];
    char name[CONTACT_NAME_LEN];
    char city[CONTACT_CITY_LEN];
} rec_t;

typedef struct __attribute__((packed))
{
    uint8_t magic;
    uint8_t op;
    uint16_t crc;
    rec_t rec;
    uint8_t spare[2];
} entry_t;

typedef struct __attribute__((packed))
{
    char magic[4];
    uint16_t version;
    uint16_t rec_size;
    uint32_t count;
    uint32_t rec_off;
    uint32_t idx_off;
    uint16_t flags;
    uint16_t spare;
    uint32_t crc;
    uint32_t spare2;
} db_hdr_t;

typedef struct __attribute__((packed))
{
    char magic[4];
    uint32_t gen;
    uint8_t spare[8];
} bank_hdr_t;

_Static_assert(sizeof(rec_t) == 42, "contact record is 42 bytes");
_Static_assert(sizeof(entry_t) == ENTRY_SIZE, "journal entry is 48 bytes");
_Static_assert(sizeof(db_hdr_t) == DB_HDR_SIZE, "image header is 32 bytes");
_Static_assert(sizeof(bank_hdr_t) == BANK_HDR, "bank header is 16 bytes");
_Static_assert(CONTACTS_OVERLAY_MAX < BANK_ENTRIES,
               "a compacted overlay fits in one bank");

/*
 * One contact added, edited or deleted on the radio. img_pos is the
 * position in the callsign index of the imported contact it replaces or
 * deletes, -1 for none, IN_IMAGE when the image has no index.
 */
typedef struct
{
    rec_t rec;
    uint8_t op;
    int32_t img_pos;
} overlay_t;

#define IN_IMAGE (-2)

static bool ready;
static uint32_t img_count;
static uint32_t img_rec_off;
static uint32_t img_idx_off;
static bool img_index;

static overlay_t ov[CONTACTS_OVERLAY_MAX];
static uint32_t ov_n;

static bool bank_ready;
static uint32_t bank_cur;
static uint32_t bank_gen;
static uint32_t bank_used;

static uint8_t sel_ov[CONTACTS_OVERLAY_MAX];
static uint32_t sel_nov;
static int32_t sel_hidden[CONTACTS_OVERLAY_MAX];
static uint32_t sel_nhidden;
static uint32_t sel_lb;
static uint32_t sel_ub;

static uint32_t crc32_update(uint32_t crc, const uint8_t *p, size_t len)
{
    static const uint32_t nib[16] = {
        0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac,
        0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
        0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c,
    };

    for (size_t i = 0; i < len; i++) {
        crc ^= p[i];
        crc = (crc >> 4) ^ nib[crc & 0x0F];
        crc = (crc >> 4) ^ nib[crc & 0x0F];
    }

    return crc;
}

static void fieldIn(char *dst, size_t size, const char *src, bool upper)
{
    size_t n = 0;

    memset(dst, 0, size);
    while (src != NULL && *src == ' ')
        src++;
    for (; src != NULL && *src != '\0' && n < size; src++) {
        char ch = *src;
        if ((unsigned char)ch < 0x20 || (unsigned char)ch > 0x7E)
            continue;
        dst[n++] = upper ? (char)toupper((unsigned char)ch) : ch;
    }
    while (n > 0 && dst[n - 1] == ' ')
        dst[--n] = '\0';
}

static void fieldOut(char *dst, const char *src, size_t len)
{
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static void toRec(rec_t *r, const dbContact_t *c)
{
    r->id = c->id;
    r->mode = c->mode;
    r->flags = c->flags;
    fieldIn(r->call, sizeof(r->call), c->call, true);
    fieldIn(r->name, sizeof(r->name), c->name, false);
    fieldIn(r->city, sizeof(r->city), c->city, false);
}

static void toContact(dbContact_t *c, const rec_t *r)
{
    c->id = r->id;
    c->mode = r->mode;
    c->flags = r->flags;
    fieldOut(c->call, r->call, sizeof(r->call));
    fieldOut(c->name, r->name, sizeof(r->name));
    fieldOut(c->city, r->city, sizeof(r->city));
}

static bool sameKey(const rec_t *a, const rec_t *b)
{
    if (a->mode != b->mode || a->id != b->id)
        return false;
    if (a->id != 0)
        return true;
    return memcmp(a->call, b->call, sizeof(a->call)) == 0;
}

/* Image order: mode, id, callsign. */
static int keyCmp(const rec_t *a, const rec_t *b)
{
    if (a->mode != b->mode)
        return a->mode < b->mode ? -1 : 1;
    if (a->id != b->id)
        return a->id < b->id ? -1 : 1;
    if (a->id != 0)
        return 0;
    return memcmp(a->call, b->call, sizeof(a->call));
}

static bool imgRecord(uint32_t n, rec_t *r)
{
    if (n >= img_count)
        return false;
    return contacts_storeRead(CONTACTS_IMAGE, img_rec_off + n * sizeof(*r),
                              r, sizeof(*r)) == 0;
}

static bool idxRecord(uint32_t pos, uint32_t *n, rec_t *r)
{
    uint16_t v;

    if (pos >= img_count)
        return false;
    if (contacts_storeRead(CONTACTS_IMAGE, img_idx_off + pos * 2u, &v,
                           sizeof(v)) != 0)
        return false;
    if (n != NULL)
        *n = v;
    return imgRecord(v, r);
}

/* Record number of the imported contact with this key, -1 if none. */
static int32_t imgFind(const rec_t *key)
{
    uint32_t lo = 0, hi = img_count;
    rec_t r;

    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (!imgRecord(mid, &r))
            return -1;
        if (keyCmp(&r, key) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }

    if (lo < img_count && imgRecord(lo, &r) && keyCmp(&r, key) == 0)
        return (int32_t)lo;

    return -1;
}

/* First index position whose callsign is not below the prefix. */
static uint32_t idxLower(const char *prefix, size_t len, bool past)
{
    uint32_t lo = 0, hi = img_count;
    rec_t r;

    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (!idxRecord(mid, NULL, &r))
            return img_count;
        int c = memcmp(r.call, prefix, len);
        if (c < 0 || (past && c == 0))
            lo = mid + 1;
        else
            hi = mid;
    }

    return lo;
}

/* Index position of record n, -1 if not found. */
static int32_t idxPosOf(uint32_t n, const rec_t *r)
{
    uint32_t pos = idxLower(r->call, sizeof(r->call), false);
    uint32_t got;
    rec_t x;

    for (; idxRecord(pos, &got, &x); pos++) {
        if (memcmp(x.call, r->call, sizeof(x.call)) != 0)
            break;
        if (got == n)
            return (int32_t)pos;
    }

    return -1;
}

static int32_t imgPos(const rec_t *key)
{
    int32_t n = imgFind(key);

    if (n < 0)
        return -1;
    if (!img_index)
        return IN_IMAGE;

    rec_t r;
    if (!imgRecord((uint32_t)n, &r))
        return -1;

    return idxPosOf((uint32_t)n, &r);
}

static int32_t ovFind(const rec_t *key)
{
    for (uint32_t i = 0; i < ov_n; i++)
        if (sameKey(&ov[i].rec, key))
            return (int32_t)i;

    return -1;
}

/* Whether applying the operation needs a new overlay slot. */
static bool ovNeedsSlot(uint8_t op, const rec_t *r)
{
    if (ovFind(r) >= 0)
        return false;
    if (op == OP_PUT)
        return true;

    return imgFind(r) >= 0;
}

static int ovApply(uint8_t op, const rec_t *r)
{
    int32_t i = ovFind(r);

    if (op == OP_PUT) {
        if (i >= 0) {
            ov[i].rec = *r;
            ov[i].op = OP_PUT;
            return 0;
        }
        if (ov_n >= CONTACTS_OVERLAY_MAX)
            return -1;
        ov[ov_n].rec = *r;
        ov[ov_n].op = OP_PUT;
        ov[ov_n].img_pos = imgPos(r);
        ov_n++;
        return 0;
    }

    int32_t pos = (i >= 0) ? ov[i].img_pos : imgPos(r);
    if (pos == -1) {
        // Only the radio had it: forget it.
        if (i >= 0) {
            ov[i] = ov[ov_n - 1];
            ov_n--;
        }
        return 0;
    }

    if (i < 0) {
        if (ov_n >= CONTACTS_OVERLAY_MAX)
            return -1;
        i = (int32_t)ov_n++;
        ov[i].img_pos = pos;
    }
    ov[i].rec = *r;
    ov[i].op = OP_DEL;
    return 0;
}

static uint32_t bankOff(uint32_t bank)
{
    return bank * BANK_SIZE;
}

static int journalWrite(uint32_t bank, uint32_t slot, uint8_t op,
                        const rec_t *r)
{
    entry_t e;
    uint8_t buf[1 + sizeof(rec_t)];

    buf[0] = op;
    memcpy(&buf[1], r, sizeof(*r));
    memset(&e, 0xFF, sizeof(e));
    e.magic = ENTRY_MAGIC;
    e.op = op;
    e.crc = crc_ccitt(buf, sizeof(buf));
    e.rec = *r;

    return contacts_storeWrite(bankOff(bank) + BANK_HDR + slot * ENTRY_SIZE,
                               &e, sizeof(e));
}

static int bankHeader(uint32_t bank, uint32_t gen)
{
    bank_hdr_t h;

    memset(&h, 0xFF, sizeof(h));
    memcpy(h.magic, "OCJ1", 4);
    h.gen = gen;

    return contacts_storeWrite(bankOff(bank), &h, sizeof(h));
}

/*
 * Write the overlay into the other bank, its header last so that a reset
 * halfway leaves the old bank in charge, then erase the old bank.
 */
static int journalCompact(void)
{
    uint32_t next = 1 - bank_cur;

    if (contacts_storeErase(bankOff(next), BANK_SIZE) != 0)
        return -1;

    for (uint32_t i = 0; i < ov_n; i++)
        if (journalWrite(next, i, ov[i].op, &ov[i].rec) != 0)
            return -1;

    if (bankHeader(next, bank_gen + 1) != 0)
        return -1;

    (void)contacts_storeErase(bankOff(bank_cur), BANK_SIZE);
    bank_cur = next;
    bank_gen++;
    bank_used = ov_n;
    return 0;
}

static int journalAppend(uint8_t op, const rec_t *r)
{
    if (!bank_ready) {
        if (contacts_storeErase(bankOff(0), BANK_SIZE) != 0)
            return -1;
        if (bankHeader(0, 1) != 0)
            return -1;
        bank_ready = true;
        bank_cur = 0;
        bank_gen = 1;
        bank_used = 0;
    }

    // Compaction already wrote the overlay, this change included.
    if (bank_used >= BANK_ENTRIES)
        return journalCompact();

    if (journalWrite(bank_cur, bank_used, op, r) != 0)
        return -1;

    bank_used++;
    return 0;
}

static void journalLoad(void)
{
    uint32_t size = contacts_storeSize(CONTACTS_JOURNAL);

    bank_ready = false;
    if (size < 2 * BANK_SIZE)
        return;

    for (uint32_t b = 0; b < 2; b++) {
        bank_hdr_t h;
        if (contacts_storeRead(CONTACTS_JOURNAL, bankOff(b), &h,
                               sizeof(h)) != 0)
            continue;
        if (memcmp(h.magic, "OCJ1", 4) != 0 || h.gen == 0xFFFFFFFF)
            continue;
        if (!bank_ready || h.gen > bank_gen) {
            bank_ready = true;
            bank_cur = b;
            bank_gen = h.gen;
        }
    }

    if (!bank_ready)
        return;

    for (bank_used = 0; bank_used < BANK_ENTRIES; bank_used++) {
        entry_t e;
        uint8_t buf[1 + sizeof(rec_t)];
        uint32_t off = bankOff(bank_cur) + BANK_HDR + bank_used * ENTRY_SIZE;

        if (contacts_storeRead(CONTACTS_JOURNAL, off, &e, sizeof(e)) != 0)
            break;
        if (e.magic != ENTRY_MAGIC)
            break;

        buf[0] = e.op;
        memcpy(&buf[1], &e.rec, sizeof(e.rec));
        if (e.crc != crc_ccitt(buf, sizeof(buf)))
            continue;
        if (e.op == OP_PUT || e.op == OP_DEL)
            (void)ovApply(e.op, &e.rec);
    }
}

static bool imageLoad(void)
{
    db_hdr_t h;
    uint32_t size = contacts_storeSize(CONTACTS_IMAGE);

    if (size < sizeof(h))
        return false;
    if (contacts_storeRead(CONTACTS_IMAGE, 0, &h, sizeof(h)) != 0)
        return false;
    if (memcmp(h.magic, "OCDB", 4) != 0 || h.version != DB_VERSION ||
        h.rec_size != sizeof(rec_t) || h.count > size / sizeof(rec_t))
        return false;

    uint32_t end = h.rec_off + h.count * sizeof(rec_t);
    bool index = (h.flags & DB_FLAG_INDEX) != 0;
    if (index) {
        if (h.count > 0xFFFF || h.idx_off < end)
            return false;
        end = h.idx_off + h.count * 2u;
    }
    if (h.rec_off < sizeof(h) || end > size || end < h.rec_off)
        return false;

    uint32_t crc = 0xFFFFFFFF;
    uint8_t buf[256];
    for (uint32_t off = sizeof(h); off < end;) {
        uint32_t n = end - off;
        if (n > sizeof(buf))
            n = sizeof(buf);
        if (contacts_storeRead(CONTACTS_IMAGE, off, buf, n) != 0)
            return false;
        crc = crc32_update(crc, buf, n);
        off += n;
    }
    if ((crc ^ 0xFFFFFFFF) != h.crc)
        return false;

    img_count = h.count;
    img_rec_off = h.rec_off;
    img_idx_off = h.idx_off;
    img_index = index;
    return true;
}

void contacts_init(void)
{
    if (ready)
        return;

    ready = true;
    img_count = 0;
    ov_n = 0;
    if (!imageLoad())
        img_count = 0;
    journalLoad();
    contacts_select("");
}

void contacts_reload(void)
{
    ready = false;
    contacts_init();
}

uint32_t contacts_imported(void)
{
    contacts_init();
    return img_count;
}

uint32_t contacts_edited(void)
{
    contacts_init();
    return ov_n;
}

bool contacts_findById(uint8_t mode, uint32_t id, dbContact_t *c)
{
    contacts_init();
    if (id == 0)
        return false;

    for (uint8_t m = 0; m < CONTACT_MODES; m++) {
        if (mode != CONTACT_ANY_MODE && m != mode)
            continue;

        rec_t key;
        memset(&key, 0, sizeof(key));
        key.mode = m;
        key.id = id;

        int32_t i = ovFind(&key);
        if (i >= 0) {
            if (ov[i].op == OP_PUT) {
                toContact(c, &ov[i].rec);
                return true;
            }
            continue;
        }

        int32_t n = imgFind(&key);
        rec_t r;
        if (n >= 0 && imgRecord((uint32_t)n, &r)) {
            toContact(c, &r);
            return true;
        }
    }

    return false;
}

bool contacts_findByCall(uint8_t mode, const char *call, dbContact_t *c)
{
    char key[CONTACT_CALL_LEN];
    bool found = false;

    contacts_init();
    fieldIn(key, sizeof(key), call, true);
    if (key[0] == '\0')
        return false;

    for (uint32_t i = 0; i < ov_n; i++) {
        if (ov[i].op != OP_PUT ||
            memcmp(ov[i].rec.call, key, sizeof(key)) != 0)
            continue;
        if (mode == CONTACT_ANY_MODE || ov[i].rec.mode == mode) {
            toContact(c, &ov[i].rec);
            return true;
        }
        if (!found) {
            toContact(c, &ov[i].rec);
            found = true;
        }
    }

    if (!img_index)
        return found;

    rec_t r;
    for (uint32_t pos = idxLower(key, sizeof(key), false);
         idxRecord(pos, NULL, &r); pos++) {
        if (memcmp(r.call, key, sizeof(key)) != 0)
            break;
        if (ovFind(&r) >= 0)
            continue;
        if (mode == CONTACT_ANY_MODE || r.mode == mode) {
            toContact(c, &r);
            return true;
        }
        if (!found) {
            toContact(c, &r);
            found = true;
        }
    }

    return found;
}

uint32_t contacts_select(const char *prefix)
{
    char key[CONTACT_CALL_LEN];
    size_t len;

    contacts_init();
    fieldIn(key, sizeof(key), prefix, true);
    len = strnlen(key, sizeof(key));

    // Contacts of the radio matching the prefix, in callsign order.
    sel_nov = 0;
    for (uint32_t i = 0; i < ov_n; i++) {
        if (ov[i].op != OP_PUT || memcmp(ov[i].rec.call, key, len) != 0)
            continue;
        uint32_t j = sel_nov++;
        while (j > 0 &&
               memcmp(ov[sel_ov[j - 1]].rec.call, ov[i].rec.call,
                      CONTACT_CALL_LEN) > 0) {
            sel_ov[j] = sel_ov[j - 1];
            j--;
        }
        sel_ov[j] = (uint8_t)i;
    }

    sel_lb = sel_ub = 0;
    sel_nhidden = 0;
    if (img_index) {
        sel_lb = (len == 0) ? 0 : idxLower(key, len, false);
        sel_ub = (len == 0) ? img_count : idxLower(key, len, true);

        // Imported contacts the radio replaced or deleted, sorted.
        for (uint32_t i = 0; i < ov_n; i++) {
            int32_t p = ov[i].img_pos;
            if (p < (int32_t)sel_lb || p >= (int32_t)sel_ub)
                continue;
            uint32_t j = sel_nhidden++;
            while (j > 0 && sel_hidden[j - 1] > p) {
                sel_hidden[j] = sel_hidden[j - 1];
                j--;
            }
            sel_hidden[j] = p;
        }
    }

    return sel_nov + (sel_ub - sel_lb) - sel_nhidden;
}

bool contacts_selected(uint32_t pos, dbContact_t *c)
{
    contacts_init();

    if (pos < sel_nov) {
        toContact(c, &ov[sel_ov[pos]].rec);
        return true;
    }

    uint32_t j = sel_lb + (pos - sel_nov);
    for (uint32_t i = 0; i < sel_nhidden; i++) {
        if ((uint32_t)sel_hidden[i] <= j)
            j++;
        else
            break;
    }
    if (j >= sel_ub)
        return false;

    rec_t r;
    if (!idxRecord(j, NULL, &r))
        return false;

    toContact(c, &r);
    return true;
}

int contacts_save(const dbContact_t *c, const dbContact_t *old)
{
    rec_t r, o;
    bool moved = false;
    uint32_t need;

    contacts_init();
    toRec(&r, c);
    if (r.id == 0 && r.call[0] == '\0')
        return -1;

    if (old != NULL) {
        toRec(&o, old);
        moved = !sameKey(&o, &r);
    }

    need = ovNeedsSlot(OP_PUT, &r) ? 1 : 0;
    if (moved && ovNeedsSlot(OP_DEL, &o))
        need++;
    if (ov_n + need > CONTACTS_OVERLAY_MAX)
        return -1;

    if (moved) {
        (void)ovApply(OP_DEL, &o);
        if (journalAppend(OP_DEL, &o) != 0)
            return -1;
    }

    (void)ovApply(OP_PUT, &r);
    return journalAppend(OP_PUT, &r);
}

int contacts_delete(const dbContact_t *c)
{
    rec_t r;

    contacts_init();
    toRec(&r, c);
    if (ovNeedsSlot(OP_DEL, &r) && ov_n >= CONTACTS_OVERLAY_MAX)
        return -1;

    (void)ovApply(OP_DEL, &r);
    return journalAppend(OP_DEL, &r);
}

const char *contacts_modeName(uint8_t mode)
{
    static const char *const names[CONTACT_MODES] = {
        "DMR", "NXDN", "dPMR", "C4FM", "DSTR", "M17", "TETR",
    };

    return mode < CONTACT_MODES ? names[mode] : "?";
}

#endif /* CONFIG_CONTACTS_DB */
