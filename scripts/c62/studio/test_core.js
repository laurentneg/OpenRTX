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
const corr = C.radioFields().find((f) => f.key === "tx_freq_corr");
const v8 = new Uint8Array(C.VERSION_SIZES[8]);
corr.set(v8, -4);
ok(corr.get(v8) === -4, "signed value");
let threw = false;
try { corr.set(v8, 126); } catch (e) { threw = true; }
ok(threw, "out of range refused");

// Bitfields sharing a byte
const style = C.radioFields().find((f) => f.key === "header_set");
const resume = C.radioFields().find((f) => f.key === "scan_resume");
const carrier = C.radioFields().find((f) => f.key === "scan_carrier");
if (style.fits(cp.img)) {
style.set(cp.img, 1); resume.set(cp.img, 2); carrier.set(cp.img, 1);
ok(style.get(cp.img) === true && resume.get(cp.img) === 2 &&
   carrier.get(cp.img) === true, "bitfields of one byte");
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
{
    // Names: accents stay, one byte each; the rest gets a readable letter
    const t = C.Codeplug.blank();
    t.create(0);
    const named = (n) => { t.setName(0, n); return t.channel(0).name; };
    ok(named("Médoc Forêt") === "Médoc Forêt", "accents kept in a name");
    ok(named("Me\u0301doc") === "Médoc", "decomposed accent, one letter");
    ok(named("C\u0153ur l\u2019\u0160 \u20AC") === "Coeur l'S ?",
       "letters Latin-1 lacks");
    ok(named("\u0153".repeat(16)).length === 16, "name cut to 16 characters");
    ok(t.bankSlot("C\u0153ur") === t.bankSlot("C\u0153ur"),
       "a bank label found again");
}
cp.setFreqs(61, 145600000, 145000000);
cp.setBandwidth(61, 2);
ok(cp.channel(61).bw === 2 && cp.csvRow(61).Mode === "NFM" &&
   cp.csvRow(61).Bandwidth === "6.25", "FM 6.25 kHz, NFM in the CSV");
cp.setBandwidth(61, 1);
ok(cp.csvRow(61).Mode === "FM" && cp.csvRow(61).Bandwidth === "",
   "FM 25 kHz");
cp.setBandwidth(61, 0);
ok(cp.csvRow(61).Mode === "NFM" && cp.csvRow(61).Bandwidth === "",
   "FM 12.5 kHz");
let badBw = false;
try { cp.setBandwidth(61, 3); } catch (e) { badBw = true; }
ok(badBw && cp.channel(61).bw === 0, "unknown bandwidth refused");
cp.setTone(61, "tx", C.TONES.indexOf(88.5));
cp.setTone(61, "rx", C.TONES.indexOf(88.5));
cp.setIdentity(61, 2);
cp.setSkip(61, true);
cp.setBanks(61, "Relais;Local");
c = cp.channel(61);
ok(c.txTone === 8 && c.rxTone === 8 && c.bw === 0, "FM tones");
ok(c.identity === 2 && c.skip === "S" && c.banks === "Relais;Local",
   "identity, skip, banks");
{
    const t = C.Codeplug.blank();
    const p = C.chOff(0);
    const hex = () => Buffer.from(t.ch.slice(p + 89, p + 94)).toString("hex");
    t.create(0, 145500000);
    t.setDcs(0, "tx", "025I");
    ok(hex() === "00000081b6" && t.channel(0).txDcs === "025I" &&
       t.channel(0).txTone === -1 && t.channel(0).rxDcs === "",
       "DCS on TX: the bytes of core/fm_tone.c");
    t.setTone(0, "rx", 8);
    let r = t.csvRow(0);
    ok(r.Tone === "Cross" && r.CrossMode === "DTCS->Tone" &&
       r.DtcsCode === "025" && r.DtcsPolarity === "RN" &&
       r.cToneFreq === "88.5", "DCS on TX, CTCSS on RX in the CSV");
    t.setDcs(0, "rx", "025N");
    r = t.csvRow(0);
    ok(r.Tone === "DTCS" && r.CrossMode === "" && r.DtcsPolarity === "RN",
       "DCS on both sides in the CSV");
    let bad = false;
    try { t.setDcs(0, "rx", "024N"); } catch (e) { bad = true; }
    ok(bad && t.channel(0).rxDcs === "025N", "unknown DCS code refused");
    t.setTone(0, "tx", 8);
    ok(t.channel(0).txTone === 8 && t.channel(0).txDcs === "",
       "CTCSS takes the place of DCS");
    t.setTone(0, "tx", -1);
    ok(t.channel(0).txTone === -1 && t.channel(0).txDcs === "", "no tone");
    t.setMode(0, "M17");
    t.setMode(0, "FM");
    ok(t.channel(0).rxDcs === "" && hex() === "0000000000",
       "M17 and back: no stale DCS");
    t.ch.set([0x24, 0x24, 0x00, 0x0f, 0x00], p + 89);
    ok(t.channel(0).rxDcs === "" && t.channel(0).txDcs === "",
       "bytes of older firmware are no DCS");
}
cp.setBandwidth(61, 2);
cp.setPower(61, 500);

if (cp.hasDv()) {
    cp.create(62, 439000000);
    cp.setMode(62, "DMR");
    const tg = C.channelFields(62).find(([f]) => f.key === "dmr_tg")[0];
    tg.set(cp.ch, 208);
    C.dmrFlagsSet(cp.ch, 62, 3, 1, false);
    const fl = C.dmrFlagsGet(cp.ch, 62);
    ok(tg.get(cp.ch) === 208 && fl.cc === 3 && fl.ts === 1 && !fl.priv,
       "DMR channel");
    const nac = C.channelFields(62).find(([f]) => f.key === "p25_nac")[0];
    ok(nac.get(cp.ch) === C.NAC_DEFAULT, "NAC 0 shown as the default");
    C.put16(cp.ch, C.dvOff(62) + 2, 0x1234);
    ok(nac.get(cp.ch) === C.NAC_DEFAULT, "NAC past 12 bits = default");
    nac.set(cp.ch, "293");
    ok(nac.get(cp.ch) === "293", "NAC 293 is 293 only");
    nac.set(cp.ch, C.NAC_DEFAULT);
    ok(C.u16(cp.ch, C.dvOff(62) + 2) === 0, "default = 0");
    // C4FM data type: Data FR (1) no longer offered, read as DN
    cp.setMode(62, "YSF");
    const dt = C.channelFields(62).find(([f]) => f.key === "ysf_dt")[0];
    const dtAt = C.dvOff(62) + 9;
    ok(dt.options.join(",") === "V/D-1,DN,VW", "C4FM types: no Data FR");
    cp.ch[dtAt] = 1;
    ok(dt.get(cp.ch) === 1, "stored Data FR shown as DN");
    dt.set(cp.ch, 2);
    ok(cp.ch[dtAt] === 3, "VW written as 3");
    dt.set(cp.ch, 0);
    ok(cp.ch[dtAt] === 0 && dt.get(cp.ch) === 0, "V/D-1 written as 0");
    dt.set(cp.ch, 1);
    ok(cp.ch[dtAt] === 2, "DN written as 2");
    cp.setMode(62, "NXDN");
    C.put16(cp.ch, C.dvOff(62) + 2, 1234);  // source ID
    cp.setMode(62, "P25");
    ok(C.u16(cp.ch, C.dvOff(62) + 2) === 0,
       "NXDN -> P25: default NAC, not the NXDN ID");
    nac.set(cp.ch, "2A5");
    cp.setMode(62, "P25");
    ok(nac.get(cp.ch).toUpperCase() === "2A5", "P25 -> P25 keeps the NAC");
    // Each mode keeps its talkgroup (core/chan_dst.c)
    const at = C.chOff(62) + 48;
    const p25 = C.channelFields(62).find(([f]) => f.key === "p25_tg")[0];
    cp.setMode(62, "DMR");
    tg.set(cp.ch, 2080);
    cp.ch[at] = 0xD5; cp.ch[at + 1] = 2;
    C.put32(cp.ch, at + 8, 10200);
    cp.setMode(62, "P25");
    ok(p25.get(cp.ch) === 10200, "DMR -> P25: the P25 talkgroup");
    cp.setMode(62, "FM");
    cp.setMode(62, "DMR");
    ok(tg.get(cp.ch) === 2080, "P25 -> FM -> DMR: the DMR talkgroup");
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
{
    // What the radio's menus set since: shortcuts, spectrum, DMR
    const t = C.Codeplug.blank();
    t.img = new Uint8Array(C.VERSION_SIZES[8]);
    C.put16(t.img, 4, 8);
    const at = (o) => o < 90 ? 8 + o : 11428 - 90 + o;
    const all = C.radioFields().concat(C.keyFields(), C.digitalFields());
    const by = (k) => all.find((f) => f.key === k);
    const DMR = 10780;
    // Never set: what the radio takes by default
    for (const [k, v] of [["spec_bins", 2], ["spec_jump", 15],
                          ["dmr_rpt_timing", 10], ["dmr_ts_gate", 0],
                          ["dmr_hold", 2], ["dmr_other_ts", 0],
                          ["mic_noise", 0], ["tone_burst", 0],
                          ["spec_view", 0], ["key1", 0], ["key9", 0]])
        ok(by(k).get(t.img) === v, k + " default");
    const zero = t.img.slice();
    for (const f of all) f.set(t.img, f.get(t.img));
    ok(Buffer.compare(Buffer.from(zero), Buffer.from(t.img)) === 0,
       "defaults written back move no byte");
    // As key_action_set(): keys 1 to 9 but 5 take actions 1 to 8
    C.KEY_DIGITS.forEach((d, n) => by("key" + d).set(t.img, n + 1));
    ok(Buffer.from(t.img.slice(at(112), at(118))).toString("hex") ===
       "813010857120", "shortcuts packed as the radio does");
    C.KEY_DIGITS.forEach((d, n) =>
        ok(by("key" + d).get(t.img) === n + 1, "shortcut " + d));
    ok(t.img[at(118)] === 0, "the shortcuts stay in their bytes");
    by("dmr_hold").set(t.img, 8);
    by("dmr_other_ts").set(t.img, 1);
    ok(t.img[at(118)] === (63 | 0x40), "reply hold off, other TS hidden");
    ok(by("key9").get(t.img) === 8, "the last shortcut kept");
    by("dmr_rpt_timing").set(t.img, 0);
    by("dmr_ts_gate").set(t.img, 15);
    ok(t.img[DMR + 6] === 1 && t.img[DMR + 7] === 15, "timing and gate");
    by("spec_view").set(t.img, 2);
    by("mic_noise").set(t.img, 1);
    ok(t.img[at(104)] === 0x50, "spectrum view, mic noise");
    by("tone_burst").set(t.img, 3);
    by("kbd_timer").set(t.img, 6);
    ok(t.img[at(89)] === 0x36, "tone burst beside the keypad light");

    // The radio's own callsign and DMR ID follow the default identity
    C.put32(t.img, DMR, 2080001);
    t.ownFollowIdentity();
    ok(C.u32(t.img, DMR) === 2080001 && !t.identitiesValid(),
       "no identities: the radio's own stay");
    t.ids = new Uint8Array(456);
    t.ids[385] = 1;
    t.ids[384] = 1;
    t.ids[48 + 26] = 1;
    Buffer.from("F4TEST").copy(t.ids, 48 + 12);
    C.put32(t.ids, 48 + 28, 2081234);
    t.ownFollowIdentity();
    ok(C.u32(t.img, DMR) === 2081234 && by("callsign").get(t.img) ===
       "F4TEST", "own values follow the default identity");
    C.put32(t.ids, 48 + 28, 0);
    t.ownFollowIdentity();
    ok(C.u32(t.img, DMR) === 2081234, "an identity without ID keeps it");
    // A radio ID of 0 would cost the contacts at the next start
    C.put32(t.img, DMR, 0);
    t.dmrIdGuard();
    ok(C.u32(t.img, DMR) === 0, "no contacts: nothing to keep");
    C.put32(t.img, DMR + 8, 208);
    t.dmrIdGuard();
    ok(C.u32(t.img, DMR) === 1, "contacts: never a radio ID of 0");
}

// Swap keeps everything
const s60 = cp.csvRow(60), s61 = cp.csvRow(61);
cp.swap(60, 61);
ok(cp.csvRow(60).Name === s61.Name && cp.csvRow(61).Name === s60.Name &&
   cp.csvRow(60).Banks === "Relais;Local" &&
   cp.csvRow(61).Banks === s60.Banks,
   "swap");
cp.swap(60, 61);

// Move: channels in the way shift to the first free slot, towards the
// one moved, with their identity, Skip and banks
{
    const m = C.Codeplug.blank();
    const put = (i, n) => { m.create(i, 145500000 + i * 12500);
                            m.setName(i, n); };
    const row = () => {
        const o = [];
        for (let i = 0; i < C.CH_MAX; i++) {
            const x = m.channel(i);
            if (x) o.push((i + 1) + x.name + (x.identity || "") +
                          (x.skip === "S" ? "s" : "") + x.banks);
        }
        return o.join(" ");
    };
    for (const [i, n] of [[0, "A"], [1, "B"], [2, "C"], [4, "E"]]) put(i, n);
    put(299, "Z");
    m.setIdentity(1, 2); m.setSkip(1, true); m.setBanks(1, "X");
    m.setBanks(299, "Y");
    const o = 11428 - 90;
    C.put16(m.img, 298, 1);             // VFO A on B
    if (m.img.length > o + 108) { m.img[o + 106] = 0x81;
                                  C.put16(m.img, o + 107, 299); }
    const start = row();
    m.move(299, 0);
    ok(row() === "1ZY 2A 3B2sX 4C 5E", "300 -> 1 shifts to the free slot: " +
       row());
    ok(C.u16(m.img, 298) === 2, "VFO A stays on its channel");
    m.move(0, 299);
    ok(row() === "2A 3B2sX 4C 5E 300ZY", "1 -> 300, a free slot: " + row());
    m.move(1, 3);
    ok(row() === "2B2sX 3C 4A 5E 300ZY", "2 -> 4 shifts down: " + row());
    m.move(4, 1);
    ok(row() === "2E 3B2sX 4C 5A 300ZY", "5 -> 2 shifts up: " + row());
    ok(m.makeRoom(2) && row() === "2E 4B2sX 5C 6A 300ZY",
       "room at 3 for a new channel: " + row());
    m.move(3, 511);
    ok(row() === "2E 5C 6A 300ZY 512B2sX", "4 -> 512: " + row());
    ok(C.u16(m.img, 298) === 511, "VFO A followed every move");
    m.img[301] = 1;
    m.move(511, 0);
    ok(C.u16(m.img, 298) === 511, "bank on: the rank is left alone");
    m.img[301] = 0;
    const back = new C.Codeplug(m.seal());
    ok(back.exportCsv() === m.exportCsv(), "moves survive the seal");
    for (let i = 0; i < C.CH_MAX; i++) if (!m.used(i)) put(i, "f");
    ok(!m.makeRoom(3) && m.count() === C.CH_MAX, "full: no room");
    m.move(511, 0);
    ok(m.count() === C.CH_MAX, "full: a move loses nothing");
}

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

// 32 banks: the first ten where they were, the others at the end, left
// out of the area while empty; roaming channels and the single GSSI
{
    const t = C.Codeplug.blank();
    const len = (p) => C.u16(p, C.SL_OFF + 8);
    t.create(0, 390000000); t.setMode(0, "T"); t.setFreqs(0, 390e6, 380e6);
    t.create(1, 391000000); t.setMode(1, "T"); t.setName(1, "Groupe");
    t.create(2, 145500000);
    t.setBanks(0, "B1;B2;B3;B4;B5;B6;B7;B8;B9;B10");
    ok(len(t.seal()) === 1216, "ten banks: the area older firmware reads");
    t.setBanks(499, "");
    t.create(499, 145000000);
    t.setBanks(499, "B32");
    t.setBanks(0, "B1;B11");
    t.setBanks(2, "B1");
    const p = t.seal();
    ok(len(p) === 2888 && C.bankOff(10) === 1216, "banks past the tenth");
    const u = new C.Codeplug(p);
    ok(u.channel(499).banks === "B32" && u.channel(0).banks === "B1;B11",
       "read back");
    const b11 = u.bankSlot("B11");
    ok(!u.setRoam(1, u.bankSlot("B32")), "no TETRA channel in the bank");
    ok(u.setRoam(1, b11) && u.channel(1).roam === b11 &&
       u.channel(1).rx === 390e6 && u.channel(1).tx === 380e6 &&
       u.channel(1).name === "Groupe", "roaming channel on its first site");
    ok(C.gssiSet(u.ch, 1, 1234567) && u.channel(1).gssi === 1234567 &&
       u.ch[C.chOff(1) + 14] === b11 + 1 && u.ch[C.chOff(1) + 15] === 0xB5 &&
       C.u32(u.ch, C.chOff(1) + 64) === 1234567, "single GSSI, bytes");
    const csv = u.exportCsv();
    const v = new C.Codeplug(u.seal());
    v.importCsv(csv);
    ok(v.exportCsv() === csv && v.roamLabel(1) === "B11" &&
       v.channel(1).gssi === 1234567, "both in the CSV");
    u.setMode(1, "FM");
    ok(u.channel(1).roam === -1, "not in FM");
    let threw = false;
    try { for (let k = 0; k < 40; k++) t.bankSlot("N" + k); }
    catch (e) { threw = true; }
    ok(threw && t.bankLabels().length === 32, "32 banks at most");
}

// 512 channels: past the 64 of the storage image, in the channel area;
// channels 1-64 also in the image for older firmware; banks and Skip of
// channels past 128 in the "more" bits of the scan lists area
{
    const cp5 = new C.Codeplug(sealed2);
    cp5.create(299, 446006250);
    cp5.setName(299, "PMR 1");
    cp5.setIdentity(299, 3);
    cp5.setSkip(299, true);
    cp5.setBanks(299, "PMR");
    cp5.create(511, 145500000);
    cp5.setName(511, "LAST");
    cp5.setName(1, "SECOND");
    if (!cp5.used(1)) cp5.create(1), cp5.setName(1, "SECOND");
    const p5 = cp5.seal();
    const ca = C.readChanArea(p5);
    ok(ca && ca.recs[299] && ca.recs[511] && ca.recs[299][152] === 3,
       "channel area written");
    const cp6 = new C.Codeplug(p5);
    const c = cp6.channel(299);
    ok(c && c.name === "PMR 1" && c.identity === 3 && c.skip === "S" &&
       c.banks === "PMR" && cp6.channel(511).name === "LAST",
       "channels 300 and 512 read back");
    ok(cp6.sl.length === C.SL_AREA && C.isSkip(cp6.sl, 299),
       "skip of channel 300 in the scan lists area");
    ok(cp6.count() === cp5.count(),
       "same channel count (" + cp6.count() + ")");
    // The storage image keeps channels 1-64
    const img = C.bestImage(p5);
    ok(img[C.CH_USED + 1] === 1 &&
       Buffer.from(img.subarray(C.CHANNELS + C.CH_SIZE + 16,
                                C.CHANNELS + C.CH_SIZE + 22)).toString() ===
       "SECOND", "channel 2 also in the storage image");
    // Sequences go up on each seal
    const p7 = new C.Codeplug(p5).seal();
    ok(C.readChanArea(p7).seqs.every((q, g) => q === ca.seqs[g] + 1),
       "area sequences + 1");
}

if (outdir) {
    fs.writeFileSync(path.join(outdir, "js_edit.bin"), sealed2);
    fs.writeFileSync(path.join(outdir, "js_edit.csv"), csv);
}

// OCPL against a simulated radio
function fakeRadio(part, appArea, chanArea) {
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
                    const p = new Uint8Array(chanArea ? 29 : appArea ? 21
                                             : 11);
                    p[0] = 3; C.put32(p, 1, C.PART_SIZE); C.put16(p, 5, 4096);
                    C.put16(p, 7, 0x10000); C.put16(p, 9, 1024);
                    if (appArea) {
                        C.put32(p, 11, 0x80000000); C.put32(p, 15, appArea.length);
                        p[19] = 8; p[20] = 1;
                    }
                    if (chanArea) {
                        C.put32(p, 21, C.CH_AREA_OFF);
                        C.put32(p, 25, C.CH_AREA_SIZE);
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
    // An older firmware first: no channel area, 64 KiB only
    const radio = sealed.slice();
    radio.fill(0xFF, C.CH_AREA_OFF, C.CH_AREA_OFF + C.CH_AREA_SIZE);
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

    // 512-channel firmware: the hello gives the channel area, read and
    // written after the 64 KiB
    const io3 = fakeRadio(radio, null, true);
    const link3 = new C.Ocpl(io3);
    const hi3 = await link3.open();
    ok(hi3.chanArea && hi3.chanArea.off === C.CH_AREA_OFF &&
       hi3.chanArea.size === C.CH_AREA_SIZE, "hello gives the channel area");
    const cp8 = new C.Codeplug(radio.slice());
    cp8.create(400, 430000000);
    cp8.setName(400, "AREA");
    const out8 = cp8.seal();
    await link3.writeRange(0, out8.subarray(0, hi3.span));
    await link3.writeRange(C.CH_AREA_OFF, out8.subarray(
        C.CH_AREA_OFF, C.CH_AREA_OFF + C.CH_AREA_SIZE));
    await link3.commit();
    const back = new Uint8Array(C.PART_SIZE).fill(0xFF);
    back.set(await link3.readRange(0, hi3.span));
    back.set(await link3.readRange(C.CH_AREA_OFF, C.CH_AREA_SIZE),
             C.CH_AREA_OFF);
    const cp9 = new C.Codeplug(back);
    ok(cp9.channel(400) && cp9.channel(400).name === "AREA" &&
       cp9.channel(0).name === "VIA OCPL", "channel 401 through the link");

    // A saved .bin with the contacts: the channels after them stay
    const db = new C.ContactsDb([]);
    const old = back.slice(), whole = back.slice();
    old.fill(0xFF, C.DB_JOURNAL_OFF);       // what the page did before
    ok(!new C.Codeplug(old).used(400), "channel 401 needs the area");
    db.putInto(whole);
    const cp10 = new C.Codeplug(whole);
    ok(cp10.count() === cp9.count() && cp10.channel(400).name === "AREA",
       "contacts put in a partition keep all channels");
    ok(C.ContactsDb.fromPartition(whole) !== null, "and are read back");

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
