/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/*
 * Tests of csk.js against a simulated CSK6 in burn mode:
 *   node scripts/c62/studio/test_csk.js
 */
"use strict";
const fs = require("fs");
const path = require("path");
const crypto = require("crypto");
const K = require("./csk.js");

let fails = 0;
function ok(c, what) { if (!c) fails++; console.log((c ? "ok   " : "FAIL ") + what); }

const md5n = (b) => crypto.createHash("md5").update(b).digest("hex");
ok(K.md5(new Uint8Array(0)) === md5n(Buffer.alloc(0)), "md5 empty");
const rnd = crypto.randomBytes(200003);
ok(K.md5(rnd) === md5n(rnd), "md5 200 kB");

// Guards
const refuse = (a, n) => { try { K.checkWrite(a, n); return false; } catch (e) { return true; } };
ok(!refuse(0, 0x100000) && !refuse(0x100000, 0x1B0000), "0x0 and 0x100000 allowed");
ok(refuse(0x2B0000, 10) && refuse(0, 0x100001) && refuse(0x100000, 0x1B0001) &&
   refuse(0x1000, 10) && refuse(0x300000, 10), "everything else refused");

/* A CSK6: ROM, then the RAM loader once loaded. */
function fakeRadio(flash, opts) {
    opts = opts || {};
    let cb = null, rx = [];
    const st = {loader: false, ram: null, wbuf: null, waddr: 0, wseq: 0,
                busyOnce: opts.busyOnce, dropOnce: opts.dropOnce, log: []};
    const send = (op, data, value) => {
        const f = new Uint8Array(8 + data.length);
        f[0] = 1; f[1] = op; f[2] = data.length & 0xFF; f[3] = data.length >> 8;
        f.set(K.words(value || 0), 4); f.set(data, 8);
        setTimeout(() => cb(K.slipEncode(f)), 1);
    };
    const ok2 = (op, extra, value) => send(op, Uint8Array.from([0, 0, ...(extra || [])]), value);
    function handle(f) {
        const op = f[1], len = f[2] | (f[3] << 8), chk = f[4] | (f[5] << 8) | (f[6] << 16) | (f[7] << 24);
        const p = f.subarray(8, 8 + len);
        const w = (i) => (p[4 * i] | (p[4 * i + 1] << 8) | (p[4 * i + 2] << 16) | (p[4 * i + 3] << 24)) >>> 0;
        st.log.push(op);
        if (op === K.CMD.SYNC) { if (!opts.silentSyncs || st.log.filter((x) => x === 8).length > opts.silentSyncs) send(op, new Uint8Array(2)); return; }
        if (op === K.CMD.MEM_BEGIN) { st.ram = new Uint8Array(w(0)); return ok2(op); }
        if (op === K.CMD.MEM_DATA) {
            const d = p.subarray(16, 16 + w(0));
            if (K.checksum(d) !== chk) return send(op, Uint8Array.from([1, 7]));
            st.ram.set(d, w(1) * K.RAM_BLOCK); return ok2(op);
        }
        if (op === K.CMD.MEM_END) { st.loader = md5n(st.ram) === opts.burnerMd5; return ok2(op); }
        if (!st.loader) return send(op, Uint8Array.from([1, 5]));   // ROM: no flash commands
        if (op === K.CMD.CHANGE_BAUD) return ok2(op);
        if (op === K.CMD.READ_FLASH_ID) return ok2(op, [], 0x1640EF);  // 4 MB
        if (op === K.CMD.READ_CHIP_ID) return ok2(op, [1, 2, 3, 4, 5, 6, 7, 8]);
        if (op === K.CMD.READ_FLASH) {
            const a = w(0), n = w(1);
            if (st.dropOnce && a === 0x1000) { st.dropOnce = false; return; }
            return ok2(op, flash.subarray(a, a + n));
        }
        if (op === K.CMD.FLASH_MD5) {
            return ok2(op, Buffer.from(md5n(flash.subarray(w(0), w(0) + w(1))), "hex"));
        }
        if (op === K.CMD.FLASH_BEGIN) { st.waddr = w(3); st.wsize = w(0); return ok2(op); }
        if (op === K.CMD.FLASH_DATA) {
            const d = p.subarray(16, 16 + w(0));
            if (K.checksum(d) !== chk) return send(op, Uint8Array.from([1, 7]));
            if (st.busyOnce && w(1) === 2) { st.busyOnce = false; return send(op, Uint8Array.from([1, 0x0A])); }
            const a = st.waddr + w(1) * K.FLASH_BLOCK;
            if (a >= K.STORAGE) throw new Error("radio: write into storage!");
            flash.set(d, a); return ok2(op);
        }
        if (op === K.CMD.FLASH_END) return ok2(op);
        send(op, Uint8Array.from([1, 0xFF]));
    }
    return {
        st,
        onData(f) { cb = f; },
        async write(d) {
            for (const b of d) rx.push(b);
            for (;;) {
                const s = rx.indexOf(0xC0); if (s < 0) { rx = []; return; }
                const e = rx.indexOf(0xC0, s + 1); if (e < 0) return;
                const raw = rx.slice(s + 1, e); rx = rx.slice(e + 1);
                if (!raw.length) continue;
                const out = [];
                for (let i = 0; i < raw.length; i++) {
                    if (raw[i] === 0xDB) { i++; out.push(raw[i] === 0xDC ? 0xC0 : 0xDB); }
                    else out.push(raw[i]);
                }
                handle(Uint8Array.from(out));
            }
        },
    };
}

(async () => {
    // burner.js as the page loads it
    const src = fs.readFileSync(path.join(__dirname, "burner.js"), "utf8");
    const win = {}; new Function("window", src)(win);
    const burner = new Uint8Array(Buffer.from(win.CSK_BURNER, "base64"));
    const ref = path.join(require("os").homedir(), "cskburn/libcskburn_serial/burner_venus.bin");
    if (fs.existsSync(ref))
        ok(md5n(burner) === md5n(fs.readFileSync(ref)), "burner.js = burner_venus.bin");
    const flash = new Uint8Array(crypto.randomBytes(K.FLASH_SIZE));
    const storageBefore = Buffer.from(flash.subarray(K.STORAGE));
    const io = fakeRadio(flash, {burnerMd5: md5n(burner), silentSyncs: 5,
                                 busyOnce: true, dropOnce: true});
    const csk = new K.Csk(io);
    await csk.connect(burner, {waitMs: 5000});
    ok(io.st.loader, "loader sent intact (" + burner.length + " bytes)");
    const info = await csk.flashInfo();
    ok(info.size === 0x400000, "flash 4 MiB");
    ok((await csk.chipId()) === "0102030405060708", "chip id");
    const part = await csk.read(0, 0x4000);
    ok(Buffer.compare(Buffer.from(part), Buffer.from(flash.subarray(0, 0x4000))) === 0,
       "read 16 KiB, one lost reply retried");
    ok((await csk.md5(0, K.FLASH_SIZE)) === md5n(flash), "md5 of the whole flash");
    const zephyr = new Uint8Array(crypto.randomBytes(805060));
    const dsp = new Uint8Array(crypto.randomBytes(466832));
    await csk.write(K.DSP_ADDR, dsp);
    await csk.write(K.ZEPHYR_ADDR, zephyr);
    ok(md5n(flash.subarray(0, zephyr.length)) === md5n(zephyr) &&
       md5n(flash.subarray(K.DSP_ADDR, K.DSP_ADDR + dsp.length)) === md5n(dsp),
       "both images written and verified (one busy block retried)");
    ok(Buffer.compare(storageBefore, Buffer.from(flash.subarray(K.STORAGE))) === 0,
       "storage partition untouched");
    let refused = false;
    try { await csk.write(K.STORAGE, new Uint8Array(4096)); } catch (e) { refused = true; }
    ok(refused, "write at 0x2B0000 refused before any byte is sent");

    // Real files when present: the checks accept them
    const dir = process.argv[2];
    if (dir) {
        const z = fs.readFileSync(path.join(dir, "zephyr.bin"));
        const d = fs.readFileSync(path.join(dir, "dsp_firmware.bin"));
        ok(K.checkImage("zephyr", z).length === 0, "zephyr.bin passes the checks");
        ok(K.checkImage("dsp", d).length === 0, "dsp_firmware.bin passes the checks");
        ok(K.checkImage("zephyr", d).length > 0 && K.checkImage("dsp", z).length > 0,
           "swapped files are caught");
    }
    console.log(fails ? fails + " FAILED" : "all passed");
    process.exit(fails ? 1 : 0);
})().catch((e) => { console.log("FAIL " + e.stack); process.exit(1); });
