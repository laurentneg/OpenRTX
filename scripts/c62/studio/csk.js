/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/*
 * C62 Studio flasher: the serial burning protocol of cskburn
 * (https://github.com/LISTENAI/cskburn, Apache-2.0) for the CSK6 of the
 * Retevis C62, in the browser. SLIP frames, the ROM's RAM loader
 * (burner_venus.bin from cskburn), then flash read, write and MD5.
 *
 * The radio must be in burn mode (off, lower side key held, power on).
 * Writes are refused anywhere but the two firmware images: zephyr.bin
 * at 0x0 (up to 0x100000) and dsp_firmware.bin at 0x100000 (up to
 * 0x2B0000). The storage partition at 0x2B0000 and above (codeplug,
 * contacts, calibration of the unit) is never written.
 */
(function (root) {
"use strict";

const END = 0xC0, ESC = 0xDB, ESC_END = 0xDC, ESC_ESC = 0xDD;

const CMD = {
    FLASH_BEGIN: 0x02, FLASH_DATA: 0x03, FLASH_END: 0x04,
    MEM_BEGIN: 0x05, MEM_END: 0x06, MEM_DATA: 0x07, SYNC: 0x08,
    READ_FLASH: 0x0E, CHANGE_BAUD: 0x0F, FLASH_MD5: 0x13,
    READ_FLASH_ID: 0xF3, READ_CHIP_ID: 0xF4,
};

const BAUD = 115200;
const RAM_BLOCK = 2048;
const FLASH_BLOCK = 4096;
const READ_SIZE = 64;
const FLASH_SIZE = 0x400000;
const STORAGE = 0x2B0000;
const ZEPHYR_ADDR = 0x0;
const DSP_ADDR = 0x100000;
const APPS_ADDR = 0x1C0000;   // app slots after the DSP image (c62.dts)
const BURNER_LOAD = 0x0;      // CSK6 (venus) in cskburn's core.c

class CskError extends Error {}

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

function u32(b, o) {
    return (b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (b[o + 3] << 24)) >>> 0;
}

function words(...vals) {
    const out = new Uint8Array(4 * vals.length);
    vals.forEach((v, i) => {
        v = v >>> 0;
        out[4 * i] = v & 0xFF; out[4 * i + 1] = (v >>> 8) & 0xFF;
        out[4 * i + 2] = (v >>> 16) & 0xFF; out[4 * i + 3] = v >>> 24;
    });
    return out;
}

function slipEncode(data) {
    const out = [END];
    for (const b of data) {
        if (b === END) out.push(ESC, ESC_END);
        else if (b === ESC) out.push(ESC, ESC_ESC);
        else out.push(b);
    }
    out.push(END);
    return Uint8Array.from(out);
}

/* cskburn's data checksum: XOR of the bytes, seeded with 0xEF. */
function checksum(data) {
    let s = 0xEF;
    for (const b of data) s ^= b;
    return s;
}

/*
 * The only writes allowed: zephyr.bin at 0x0, dsp_firmware.bin at
 * 0x100000, both ending before the storage partition.
 */
function checkWrite(addr, len) {
    const ok = (addr === ZEPHYR_ADDR && len > 0 && len <= DSP_ADDR) ||
        (addr === DSP_ADDR && len > 0 && addr + len <= APPS_ADDR);
    if (!ok)
        throw new CskError("écriture refusée en 0x" + addr.toString(16) +
                           " (" + len + " octets) : seuls 0x0 et 0x100000 " +
                           "(768 Kio au plus, les apps suivent) sont " +
                           "permis, jamais à partir de 0x2B0000");
}

/* Sanity checks of the two images; returns a list of problems. */
function checkImage(kind, data) {
    const bad = [];
    if (kind === "zephyr") {
        if (data.length > DSP_ADDR)
            bad.push("plus de 1 Mio : ce n'est pas zephyr.bin");
        const sp = u32(data, 0), reset = u32(data, 4);
        if ((reset & 0xFF000000) !== 0x18000000 || !(reset & 1) ||
                sp === 0 || sp === 0xFFFFFFFF)
            bad.push("pas de table de vecteurs CSK6 au début (reset " +
                     "0x" + reset.toString(16) + ")");
    } else {
        if (data.length > APPS_ADDR - DSP_ADDR)
            bad.push("trop grand pour 0x100000-0x1C0000 (les apps suivent)");
        if (!(data[0] === 0x06 && data[1] === 0x11 && data[28] === 0x4F &&
              data[29] === 0x42))
            bad.push("en-tête DSP absent : ce n'est pas dsp_firmware.bin");
    }
    if (data.length < 1024) bad.push("fichier trop petit");
    return bad;
}

/*
 * cskburn over a transport { write(Uint8Array) -> Promise, onData(cb) }.
 */
class Csk {
    constructor(io) {
        this.io = io;
        this.buf = [];
        this.wake = null;
        this.loaderRunning = false;
        io.onData((d) => {
            for (const b of d) this.buf.push(b);
            if (this.wake) { const w = this.wake; this.wake = null; w(); }
        });
    }

    /* One SLIP frame from the buffer, or null. */
    take() {
        const b = this.buf;
        for (;;) {
            const s = b.indexOf(END);
            if (s < 0) { b.length = 0; return null; }
            if (s) b.splice(0, s);
            const e = b.indexOf(END, 1);
            if (e < 0) return null;
            if (e === 1) { b.splice(0, 1); continue; }   // END END
            const raw = b.splice(0, e + 1);
            const out = [];
            for (let i = 1; i < raw.length - 1; i++) {
                if (raw[i] === ESC) {
                    i++;
                    out.push(raw[i] === ESC_END ? END : ESC);
                } else out.push(raw[i]);
            }
            return Uint8Array.from(out);
        }
    }

    async waitFrame(op, timeout) {
        const deadline = Date.now() + timeout;
        for (;;) {
            let f;
            while ((f = this.take())) {
                if (f.length >= 8 && f[0] === 0x01 && f[1] === op) return f;
            }
            const left = deadline - Date.now();
            if (left <= 0) return null;
            await new Promise((res) => { this.wake = res; setTimeout(res, left); });
            this.wake = null;
        }
    }

    /* A command; resolves to {value, data} or null on timeout. */
    async command(op, payload, chk, timeout) {
        this.buf.length = 0;
        payload = payload || new Uint8Array(0);
        const req = new Uint8Array(8 + payload.length);
        req[0] = 0x00; req[1] = op;
        req[2] = payload.length & 0xFF; req[3] = payload.length >> 8;
        req.set(words(chk || 0), 4);
        req.set(payload, 8);
        await this.io.write(slipEncode(req));
        const f = await this.waitFrame(op, timeout);
        if (!f) return null;
        const size = f[2] | (f[3] << 8);
        if (size > f.length - 8) throw new CskError("réponse tronquée");
        return {value: u32(f, 4), data: f.subarray(8, 8 + size)};
    }

    /* Command answered with status bytes (status, error) first. */
    async check(op, payload, chk, timeout, what) {
        const r = await this.command(op, payload, chk, timeout);
        if (!r) throw new CskError(what + " : pas de réponse");
        if (r.data.length < 2) throw new CskError(what + " : réponse courte");
        if (r.data[0] !== 0)
            throw new CskError(what + " : erreur 0x" +
                               r.data[1].toString(16) + " (état 0x" +
                               r.data[0].toString(16) + ")");
        return r;
    }

    async sync(timeout) {
        const p = new Uint8Array(36).fill(0x55);
        p.set([0x07, 0x07, 0x12, 0x20], 0);
        const deadline = Date.now() + timeout;
        do {
            if (await this.command(CMD.SYNC, p, 0, 100)) return true;
        } while (Date.now() < deadline);
        return false;
    }

    /*
     * Wait for the ROM (radio in burn mode), then load and start the RAM
     * loader. cancelled() is polled while waiting.
     */
    async connect(burner, opts) {
        opts = opts || {};
        const deadline = Date.now() + (opts.waitMs || 60000);
        for (;;) {
            if (await this.sync(500)) break;
            if (opts.cancelled && opts.cancelled())
                throw new CskError("annulé");
            if (Date.now() > deadline)
                throw new CskError("le poste ne répond pas : est-il en " +
                                   "mode burn ?");
        }
        if (opts.status) opts.status("Chargement du chargeur en RAM…");
        const blocks = Math.ceil(burner.length / RAM_BLOCK);
        await this.check(CMD.MEM_BEGIN, words(burner.length, blocks,
                                              RAM_BLOCK, BURNER_LOAD),
                         0, 200, "début du chargeur");
        for (let i = 0; i < blocks; i++) {
            const d = burner.subarray(i * RAM_BLOCK, (i + 1) * RAM_BLOCK);
            const p = new Uint8Array(16 + d.length);
            p.set(words(d.length, i, 0, 0));
            p.set(d, 16);
            await this.check(CMD.MEM_DATA, p, checksum(d), 500,
                             "bloc " + i + " du chargeur");
            if (opts.progress) opts.progress(i + 1, blocks);
        }
        await this.check(CMD.MEM_END, words(0, BURNER_LOAD), 0, 200,
                         "démarrage du chargeur");
        await sleep(500);
        this.loaderRunning = true;
        if (!await this.sync(2000))
            throw new CskError("le chargeur ne répond pas");
        // cskburn asks for the baud rate even when it does not change
        await this.check(CMD.CHANGE_BAUD, words(BAUD, BAUD), 0, 1000,
                         "vitesse");
        await sleep(200);
        if (!await this.sync(2000))
            throw new CskError("synchro perdue après le chargeur");
    }

    async flashInfo() {
        const r = await this.check(CMD.READ_FLASH_ID, null, 0, 200,
                                   "identifiant de la flash");
        const id = r.value & 0xFFFFFF;
        const cap = (r.value >>> 16) & 0xFF;
        if (!id || id === 0xFFFFFF || !cap || cap > 31)
            throw new CskError("flash non détectée");
        return {id: id, size: Math.pow(2, cap)};
    }

    async chipId() {
        const r = await this.check(CMD.READ_CHIP_ID, null, 0, 200,
                                   "identifiant de la puce");
        return [...r.data.subarray(2, 10)].map((x) =>
            x.toString(16).padStart(2, "0")).join("").toUpperCase();
    }

    async read(addr, size, progress, cancelled) {
        const out = new Uint8Array(size);
        for (let off = 0; off < size; off += READ_SIZE) {
            const n = Math.min(READ_SIZE, size - off);
            let r = null;
            for (let t = 0; t < 3 && !r; t++) {
                r = await this.command(CMD.READ_FLASH, words(addr + off, n),
                                       0, 1000);
            }
            if (!r) throw new CskError("lecture à 0x" +
                                       (addr + off).toString(16) +
                                       " : pas de réponse");
            if (r.data[0] !== 0 || r.data.length !== 2 + n)
                throw new CskError("lecture à 0x" +
                                   (addr + off).toString(16) + " refusée");
            out.set(r.data.subarray(2), off);
            if (progress && ((off / READ_SIZE) % 64 === 0 || off + n >= size))
                progress(off + n, size);
            if (cancelled && cancelled()) throw new CskError("annulé");
        }
        return out;
    }

    async md5(addr, size) {
        const mb = Math.max(1, Math.ceil(size / 0x100000));
        const r = await this.check(CMD.FLASH_MD5, words(addr, size, 0, 0), 0,
                                   1000 * mb + 500, "MD5");
        if (r.data.length < 18) throw new CskError("MD5 : réponse courte");
        return hex(r.data.subarray(2, 18));
    }

    /* Write an image (the flash erases itself on CSK6), then check its
     * MD5 on the radio. */
    async write(addr, data, progress) {
        checkWrite(addr, data.length);
        const blocks = Math.ceil(data.length / FLASH_BLOCK);
        await this.check(CMD.FLASH_BEGIN, words(data.length, blocks,
                                                FLASH_BLOCK, addr),
                         0, 200, "début d'écriture");
        for (let i = 0; i < blocks; i++) {
            const d = data.subarray(i * FLASH_BLOCK, (i + 1) * FLASH_BLOCK);
            const p = new Uint8Array(16 + d.length);
            p.set(words(d.length, i, 0, 0));
            p.set(d, 16);
            let done = false, last = null;
            for (let t = 0; t < 3 && !done; t++) {
                const r = await this.command(CMD.FLASH_DATA, p, checksum(d),
                                             1000);
                if (!r) continue;                      // timeout: again
                if (r.data[0] === 0) { done = true; break; }
                last = r.data[1];
                if (last === 0x0A) { await sleep(250); continue; }  // busy
                break;
            }
            if (!done)
                throw new CskError("bloc " + i + " en 0x" +
                                   (addr + i * FLASH_BLOCK).toString(16) +
                                   " non écrit" + (last !== null ? " (erreur 0x" +
                                   last.toString(16) + ")" : ""));
            if (progress) progress(Math.min((i + 1) * FLASH_BLOCK,
                                            data.length), data.length);
        }
        await this.check(CMD.FLASH_END, words(0xFF), 0, 2000, "fin d'écriture");
        const want = md5(data), got = await this.md5(addr, data.length);
        if (want !== got)
            throw new CskError("vérification MD5 en 0x" + addr.toString(16) +
                               " : " + got + " au lieu de " + want);
        return got;
    }
}

function hex(b) {
    return [...b].map((x) => x.toString(16).padStart(2, "0")).join("");
}

// ------------------------------------------------------------ MD5

const MD5_S = [7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
               5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
               4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
               6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21];
const MD5_K = [];
for (let i = 0; i < 64; i++)
    MD5_K[i] = Math.floor(Math.abs(Math.sin(i + 1)) * 4294967296) >>> 0;

function md5(data) {
    const n = data.length;
    const total = Math.ceil((n + 9) / 64) * 64;
    const m = new Uint8Array(total);
    m.set(data);
    m[n] = 0x80;
    const bits = n * 8;
    for (let i = 0; i < 8; i++)
        m[total - 8 + i] = Math.floor(bits / Math.pow(2, 8 * i)) & 0xFF;
    let a0 = 0x67452301, b0 = 0xEFCDAB89, c0 = 0x98BADCFE, d0 = 0x10325476;
    const w = new Uint32Array(16);
    for (let o = 0; o < total; o += 64) {
        for (let i = 0; i < 16; i++) w[i] = u32(m, o + 4 * i);
        let a = a0, b = b0, c = c0, d = d0;
        for (let i = 0; i < 64; i++) {
            let f, g;
            if (i < 16) { f = (b & c) | (~b & d); g = i; }
            else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
            else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) & 15; }
            else { f = c ^ (b | ~d); g = (7 * i) & 15; }
            const t = d;
            d = c;
            c = b;
            const x = (a + f + MD5_K[i] + w[g]) >>> 0;
            b = (b + ((x << MD5_S[i]) | (x >>> (32 - MD5_S[i])))) >>> 0;
            a = t;
        }
        a0 = (a0 + a) >>> 0; b0 = (b0 + b) >>> 0;
        c0 = (c0 + c) >>> 0; d0 = (d0 + d) >>> 0;
    }
    return hex(words(a0, b0, c0, d0));
}

const api = {Csk, CskError, checkWrite, checkImage, md5, slipEncode, checksum,
             words, CMD, FLASH_SIZE, STORAGE, ZEPHYR_ADDR, DSP_ADDR,
             READ_SIZE, FLASH_BLOCK, RAM_BLOCK};
if (typeof module !== "undefined" && module.exports) module.exports = api;
else root.CSK = api;
})(typeof window !== "undefined" ? window : this);
