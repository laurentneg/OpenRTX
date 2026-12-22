/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/*
 * Tests of c62core.js, in Node:
 *   node scripts/c62/studio/test_core.js [dump.bin] [outdir]
 * Without a dump, a blank codeplug is used. With outdir, the files the
 * Python cross-check reads (test_studio.py) are written there.
 */
"use strict";
const fs = require("fs");
const path = require("path");
const C = require("./c62core.js");

let fails = 0;
function ok(cond, what) {
    if (!cond) { fails++; console.log("FAIL " + what); }
    else console.log("ok   " + what);
}

const dump = process.argv[2];
const outdir = process.argv[3];
const cp = dump ? C.Codeplug.fromBlob(new Uint8Array(fs.readFileSync(dump)))
    : C.Codeplug.blank();
ok(cp.img !== null, "codeplug parsed, version " + cp.version());

// Frame and CRC: same as c62_codeplug.frame(ord("H"))
const h = C.frame(0x48);
ok(Buffer.from(h).toString("hex") === "aa55480000" +
   (() => { const c = C.crcCcitt([0x48, 0, 0]);
            return ((c & 0xFF).toString(16).padStart(2, "0") +
                    (c >> 8).toString(16).padStart(2, "0")); })(),
   "frame H");

// Unchanged seal: the bytes Python's _seal_part makes
const sealed = cp.seal();
if (outdir) {
    fs.writeFileSync(path.join(outdir, "js_seal.bin"), sealed);
    fs.writeFileSync(path.join(outdir, "js.csv"), cp.exportCsv());
}
const again = new C.Codeplug(sealed);
ok(Buffer.compare(Buffer.from(again.img), Buffer.from(cp.img)) === 0,
   "sealed image reads back the same");

// Field round trip: every settings field written with its own value
// changes nothing; a change sticks and the rest stays.
const before = cp.img.slice();
for (const f of C.radioFields().concat(C.digitalFields())) {
    if (!f.fits(cp.img)) continue;
    ok(f.set(cp.img, f.get(cp.img)) === false, "same value " + f.key);
}
ok(Buffer.compare(Buffer.from(before), Buffer.from(cp.img)) === 0,
   "no byte moved");

const cs = C.radioFields()[0];
cs.set(cp.img, "F4TEST");
ok(cs.get(cp.img) === "F4TEST", "callsign set");
const tz = C.radioFields().find((f) => f.key === "tz");
tz.set(cp.img, -4);
ok(tz.get(cp.img) === -4, "signed tz");
let threw = false;
try { tz.set(cp.img, 99); } catch (e) { threw = true; }
ok(threw, "out of range refused");

// Bitfields sharing a byte
const style = C.radioFields().find((f) => f.key === "header_set");
const resume = C.radioFields().find((f) => f.key === "scan_resume");
const range = C.radioFields().find((f) => f.key === "scan_range");
if (style.fits(cp.img)) {
style.set(cp.img, 1); resume.set(cp.img, 2); range.set(cp.img, 1);
ok(style.get(cp.img) === 1 && resume.get(cp.img) === 2 &&
   range.get(cp.img) === 1, "bitfields of one byte");
}

// Channels
cp.create(60, 433500000);
cp.setName(60, "TEST M17");
cp.setMode(60, "M17");
cp.setCan(60, 7);
cp.setModule(60, "B");
cp.setPower(60, 2500);
cp.setFreqs(60, 433500000, 431900000);
let c = cp.channel(60);
ok(c.name === "TEST M17" && c.mode === "M17" && c.can === 7 &&
   c.module === "B" && c.power === 2500 && c.tx === 431900000,
   "M17 channel");

cp.create(61, 145600000);
cp.setName(61, "RPT FM");
cp.setFreqs(61, 145600000, 145000000);
cp.setNarrow(61, true);
cp.setTone(61, "tx", C.TONES.indexOf(88.5));
cp.setTone(61, "rx", C.TONES.indexOf(88.5));
cp.setIdentity(61, 2);
cp.setSkip(61, true);
cp.setBanks(61, "Relais;Local");
c = cp.channel(61);
ok(c.txTone === 8 && c.rxTone === 8 && c.narrow, "FM tones");
ok(c.identity === 2 && c.skip === "S" && c.banks === "Relais;Local",
   "identity, skip, banks");

if (cp.hasDv()) {
    cp.create(62, 439000000);
    cp.setMode(62, "DMR");
    const tg = C.channelFields(62).find(([f]) => f.key === "dmr_tg")[0];
    tg.set(cp.img, 208);
    C.dmrFlagsSet(cp.img, 62, 3, 1, false);
    const fl = C.dmrFlagsGet(cp.img, 62);
    ok(tg.get(cp.img) === 208 && fl.cc === 3 && fl.ts === 1 && !fl.priv,
       "DMR channel");
    const nac = C.channelFields(62).find(([f]) => f.key === "p25_nac")[0];
    ok(nac.get(cp.img) === C.NAC_DEFAULT, "NAC 0 shown as the default");
    C.put16(cp.img, C.CH_DV + 62 * C.CH_DV_SIZE + 2, 0x1234);
    ok(nac.get(cp.img) === C.NAC_DEFAULT, "NAC past 12 bits = default");
    nac.set(cp.img, "293");
    ok(nac.get(cp.img) === "293", "NAC 293 is 293 only");
    nac.set(cp.img, C.NAC_DEFAULT);
    ok(C.u16(cp.img, C.CH_DV + 62 * C.CH_DV_SIZE + 2) === 0, "default = 0");
    // C4FM data type: Data FR (1) no longer offered, read as DN
    cp.setMode(62, "YSF");
    const dt = C.channelFields(62).find(([f]) => f.key === "ysf_dt")[0];
    const dtAt = C.CH_DV + 62 * C.CH_DV_SIZE + 9;
    ok(dt.options.join(",") === "V/D-1,DN,VW", "C4FM types: no Data FR");
    cp.img[dtAt] = 1;
    ok(dt.get(cp.img) === 1, "stored Data FR shown as DN");
    dt.set(cp.img, 2);
    ok(cp.img[dtAt] === 3, "VW written as 3");
    dt.set(cp.img, 0);
    ok(cp.img[dtAt] === 0 && dt.get(cp.img) === 0, "V/D-1 written as 0");
    dt.set(cp.img, 1);
    ok(cp.img[dtAt] === 2, "DN written as 2");
    cp.setMode(62, "NXDN");
    C.put16(cp.img, C.CH_DV + 62 * C.CH_DV_SIZE + 2, 1234);  // source ID
    cp.setMode(62, "P25");
    ok(C.u16(cp.img, C.CH_DV + 62 * C.CH_DV_SIZE + 2) === 0,
       "NXDN -> P25: default NAC, not the NXDN ID");
    nac.set(cp.img, "2A5");
    cp.setMode(62, "P25");
    ok(nac.get(cp.img).toUpperCase() === "2A5", "P25 -> P25 keeps the NAC");
    // Each mode keeps its talkgroup (core/chan_dst.c)
    const at = C.CHANNELS + 62 * C.CH_SIZE + 48;
    const p25 = C.channelFields(62).find(([f]) => f.key === "p25_tg")[0];
    cp.setMode(62, "DMR");
    tg.set(cp.img, 2080);
    cp.img[at] = 0xD5; cp.img[at + 1] = 2;
    C.put32(cp.img, at + 8, 10200);
    cp.setMode(62, "P25");
    ok(p25.get(cp.img) === 10200, "DMR -> P25: the P25 talkgroup");
    cp.setMode(62, "FM");
    cp.setMode(62, "DMR");
    ok(tg.get(cp.img) === 2080, "P25 -> FM -> DMR: the DMR talkgroup");
}
{
    // Settings appended to version 8
    const by = (l, k) => l.find((f) => f.key === k);
    const rf = C.radioFields(), df = C.digitalFields();
    const set = [["tx_freq_corr", 105, -50], ["mic_gain_fm", 109, -3],
                 ["mic_gain_dig", 110, 12], ["spec_sql", 111, -95]];
    const t = 11428 - 90;
    if (by(rf, "spec_sql").fits(cp.img)) {
        for (const [k, o, v] of set) {
            const old = by(rf, k).get(cp.img);
            by(rf, k).set(cp.img, v);
            ok((cp.img[t + o] << 24 >> 24) === v &&
               by(rf, k).get(cp.img) === v, k);
            by(rf, k).set(cp.img, old);
        }
        const ts = by(df, "dmr_moni_ts"), was = cp.img[t + 94];
        cp.img[t + 94] = 1;
        ok(ts.get(cp.img) === false, "Moni TS: an old slot reads off");
        ts.set(cp.img, true);
        ok(cp.img[t + 94] === 3 && ts.get(cp.img), "Moni TS on is 3");
        cp.img[t + 94] = was;
    }
}

// Swap keeps everything
const s60 = cp.csvRow(60), s61 = cp.csvRow(61);
cp.swap(60, 61);
ok(cp.csvRow(60).Name === s61.Name && cp.csvRow(61).Name === s60.Name &&
   cp.csvRow(60).Banks === "Relais;Local" && cp.csvRow(61).Banks === "",
   "swap");
cp.swap(60, 61);

// Identities table and banks table
const idt = C.TABLES.find((t) => t.key === "identities");
const r0 = idt.cols(0);
r0[0].set(cp.ids, true);
r0[1].set(cp.ids, "Maison");
r0[2].set(cp.ids, "F4TEST");
ok(r0[2].get(cp.ids) === "F4TEST", "identity table");
const rl = C.TABLES.find((t) => t.key === "dmr_lists").cols(0);
if (rl[1].fits(cp.img)) {
    rl[1].set(cp.img, "1;5;32");
    ok(rl[1].get(cp.img) === "1;5;32", "mask with bit 32");
}

// Roaming of a bank: byte 11, the two nibbles apart; a bank saved
// before roaming (byte 11 zero) reads Off and -110 dBm
if (cp.sl) {
    const bk = C.TABLES.find((t) => t.key === "banks").cols(0);
    const roam = bk.find((f) => f.key === "roam");
    const weak = bk.find((f) => f.key === "roam_weak");
    const o = roam.off;
    const was = cp.sl[o];
    cp.sl[o] = 0;
    ok(roam.get(cp.sl) === 0 && weak.get(cp.sl) === 2, "old bank: no roaming");
    roam.set(cp.sl, 2);     /* "30 s" */
    weak.set(cp.sl, 1);     /* "-115" */
    ok(cp.sl[o] === 0x31, "roaming 30 s, -115 dBm in byte 11");
    roam.set(cp.sl, 0);
    ok(cp.sl[o] === 0x30 && weak.get(cp.sl) === 1, "roaming off keeps level");
    cp.sl[o] = was;
}

// CSV round trip
const csv = cp.exportCsv();
const sealed2 = cp.seal();
const cp2 = new C.Codeplug(sealed2);
ok(cp2.exportCsv() === csv, "CSV after seal");
const n = cp2.importCsv(csv);
ok(cp2.exportCsv() === csv, "CSV import then export (" + n + " rows)");

if (outdir) {
    fs.writeFileSync(path.join(outdir, "js_edit.bin"), sealed2);
    fs.writeFileSync(path.join(outdir, "js_edit.csv"), csv);
}

// OCPL against a simulated radio
function fakeRadio(part, appArea) {
    let cb = null, buf = new Uint8Array(0), woke = false;
    const sent = [];
    const reply = (cmd, pay) => setTimeout(() => cb(C.frame(cmd, pay)), 1);
    const io = {
        onData(f) { cb = f; },
        async write(d) {
            const x = new Uint8Array(buf.length + d.length);
            x.set(buf); x.set(d, buf.length); buf = x;
            for (;;) {
                let i = -1;
                for (let k = 0; k + 1 < buf.length; k++)
                    if (buf[k] === 0xAA && buf[k + 1] === 0x55) { i = k; break; }
                if (i < 0) { if (buf.length > 200) woke = true; buf = buf.slice(-1); return; }
                buf = buf.slice(i);
                if (buf.length < 7) return;
                const plen = buf[3] | (buf[4] << 8);
                if (buf.length < 7 + plen) return;
                const cmd = buf[2], pay = buf.slice(5, 5 + plen);
                buf = buf.slice(7 + plen);
                sent.push(String.fromCharCode(cmd));
                if (cmd === 0x48 && woke) {
                    const p = new Uint8Array(appArea ? 21 : 11);
                    p[0] = 3; C.put32(p, 1, C.PART_SIZE); C.put16(p, 5, 4096);
                    C.put16(p, 7, 0x10000); C.put16(p, 9, 1024);
                    if (appArea) {
                        C.put32(p, 11, 0x80000000); C.put32(p, 15, appArea.length);
                        p[19] = 8; p[20] = 1;
                    }
                    reply(0x68, p);
                } else if ((cmd === 0x52 || cmd === 0x57) && appArea &&
                           C.u32(pay, 0) >= 0x80000000) {
                    const off = C.u32(pay, 0) - 0x80000000;
                    if (cmd === 0x52) {
                        const len = C.u16(pay, 4), p = new Uint8Array(4 + len);
                        C.put32(p, 0, off + 0x80000000);
                        p.set(appArea.subarray(off, off + len), 4);
                        reply(0x72, p);
                    } else {
                        appArea.set(pay.subarray(4), off);
                        const p = new Uint8Array(6);
                        C.put32(p, 0, off + 0x80000000);
                        C.put16(p, 4, pay.length - 4);
                        reply(0x77, p);
                    }
                } else if (cmd === 0x52) {
                    const off = C.u32(pay, 0), len = C.u16(pay, 4);
                    const p = new Uint8Array(4 + len);
                    C.put32(p, 0, off); p.set(part.subarray(off, off + len), 4);
                    // drop the first read once: the retry must cover it
                    if (off === 0x2000 && !io.dropped) { io.dropped = true; return; }
                    reply(0x72, p);
                } else if (cmd === 0x57) {
                    const off = C.u32(pay, 0);
                    part.set(pay.subarray(4), off);
                    const p = new Uint8Array(6);
                    C.put32(p, 0, off); C.put16(p, 4, pay.length - 4);
                    reply(0x77, p);
                } else if (cmd === 0x43) reply(0x63);
                else if (cmd === 0x51) reply(0x71);
            }
        },
    };
    io.sent = sent;
    return io;
}

(async () => {
    const radio = sealed.slice();
    const io = fakeRadio(radio);
    const link = new C.Ocpl(io);
    const hi = await link.open();
    ok(hi.version === 3 && hi.span === 0x10000, "hello v3");
    const got = await link.readRange(0, hi.span);
    ok(Buffer.compare(Buffer.from(got), Buffer.from(radio.subarray(0, hi.span)))
       === 0, "read 64 KiB with one dropped reply");
    const full = new Uint8Array(C.PART_SIZE).fill(0xFF);
    full.set(got);
    const cp3 = new C.Codeplug(full);
    cp3.setName(0, "VIA OCPL");
    if (!cp3.used(0)) cp3.create(0, 145500000), cp3.setName(0, "VIA OCPL");
    const out = cp3.seal();
    await link.writeRange(0, out.subarray(0, hi.span));
    await link.commit();
    const cp4 = new C.Codeplug(radio);
    ok(cp4.channel(0).name === "VIA OCPL", "write 64 KiB then commit");
    ok(io.sent.includes("C"), "commit sent");

    // Apps: a made-up image, installed, listed, removed
    const img = new Uint8Array(512);
    C.put32(img, 0, C.APP_MAGIC); C.put16(img, 4, C.APP_ABI);
    C.put16(img, 6, 84); C.put32(img, 8, img.length);
    C.put32(img, 16, 0x303A0000); C.put32(img, 20, 0x303A0000 + 512);
    C.put32(img, 24, 0x303A0000 + 2048); C.put32(img, 28, 5);
    C.put32(img, 36, 0x303A0000 + 100);
    img.set(Buffer.from("POCSAG"), 40); img.set(Buffer.from("1.0"), 56);
    C.put32(img, 12, C.appCrc(img));
    const ai = C.appInfo(img, true);
    ok(ai && !ai.bad.length && ai.name === "POCSAG" && ai.ram === 2048,
       "app header parsed");
    const broken = img.slice(); broken[300] ^= 1;
    ok(C.appInfo(broken, true).bad.includes("CRC faux"), "app CRC checked");
    const area = new Uint8Array(8 * 0x8000).fill(0xFF);
    const before = radio.slice();
    const io2 = fakeRadio(radio, area);
    const link2 = new C.Ocpl(io2);
    const hi2 = await link2.open();
    ok(hi2.apps && hi2.apps.slotSize === 0x8000, "hello gives the app slots");
    let list = await C.readApps(link2);
    ok(list.length === 8 && list.every((x) => x === null), "8 free slots");
    await C.writeApp(link2, 2, img);
    list = await C.readApps(link2);
    ok(list[2] && list[2].name === "POCSAG" && !list[2].bad.length &&
       list.filter(Boolean).length === 1, "app installed in slot 3");
    await C.eraseApp(link2, 2);
    list = await C.readApps(link2);
    ok(list.every((x) => x === null), "app removed");
    ok(Buffer.compare(Buffer.from(before), Buffer.from(radio)) === 0,
       "codeplug untouched by the apps");
    let refused = false;
    try { await C.readApps(link); } catch (e) { refused = true; }
    ok(refused, "old firmware: no app slots");
    console.log(fails ? fails + " FAILED" : "all passed");
    process.exit(fails ? 1 : 0);
})();
