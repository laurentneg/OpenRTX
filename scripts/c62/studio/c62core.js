/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/*
 * C62 Studio core: the storage partition layout (port of
 * scripts/c62_chirp.py and scripts/c62_fields.py) and the OCPL PC link
 * protocol (port of scripts/c62_codeplug.py). No DOM here, so Node can
 * run it for the tests (test_core.js).
 */
(function (root) {
"use strict";

const MAGIC = 0x584E504F;
const PART_OFF = 0x2B0000;
const PART_SIZE = 0xA0000;
const PAGE = 4096;
const CH_COUNT = 64;            // channels of the storage image (legacy)
const CH_MAX = 512;             // memory channels, in the channel area
const CH_SIZE = 100;
const HDR_SIZE = 16;
const VERSION_SIZES = {4: 7232, 5: 7348, 6: 10780, 7: 11428, 8: 11460};
const SLOTS_OFF = 0x4000;
const SLOT_SPAN = 12288;
const SLOTS_END = 0xA000;
const CH_DV = 7452;
const CH_DV_SIZE = 52;
// P25 NAC 0: any NAC heard, $293 sent
const NAC_DEFAULT = "Défaut (tous, TX 293)";
const ID_OFF = 0xC000;
const ID_MAGIC = [0x4F, 0x49, 0x44, 0x31];   // "OID1"
const ID_REC = 48;
const ID_MAX = 8;
const ID_TABLE = ID_REC * ID_MAX + 4;
const ID_AREA = ID_TABLE + CH_COUNT + 4;
const SL_OFF = 0xE000;
const SL_MAGIC = [0x4F, 0x53, 0x4C, 0x31];   // "OSL1"
const RANGES_SIZE = 388;
const BANK_REC = 28;
const BANK_MAX = 32;
const BANK_OLD = 10;            // where they always were; 11 to 32 after
const BANK_LABEL = 10;
const BANKS_OFF = RANGES_SIZE;
const SKIP_OFF = BANKS_OFF + BANK_REC * BANK_OLD;
const BANKS_FLAGS = SKIP_OFF + 16;
// The first 128 channels of each bank and of Skip there, as an older
// firmware wrote them; channels 128-511 after (scan_ranges_c62.c)
const SL_AREA_V1 = RANGES_SIZE + BANK_REC * BANK_OLD + 20;
const BANK_FIRST = 128;
const BANK_MORE = (CH_MAX - BANK_FIRST) / 8;
const MORE_OFF = SL_AREA_V1;
const MORE_SKIP = MORE_OFF + BANK_MORE * BANK_OLD;
// Banks 11 to 32, each with its 512 channels (scan_area_c62.h)
const MORE2_OFF = MORE_SKIP + BANK_MORE;
const BANK_REC2 = 12 + CH_MAX / 8;
const SL_AREA = MORE2_OFF + BANK_REC2 * (BANK_MAX - BANK_OLD);
/* Where the record of a bank starts: label, used, roaming, channels */
const bankOff = (slot) => slot < BANK_OLD ? BANKS_OFF + slot * BANK_REC
    : MORE2_OFF + (slot - BANK_OLD) * BANK_REC2;
// Channel area (platform/drivers/NVM/c62_chan_area.h): two 4 KiB pages
// for each group of 26 channels
const CH_AREA_OFF = 0x78000;
const CH_PER_PAGE = 26;
const CH_GROUPS = Math.ceil(CH_MAX / CH_PER_PAGE);
const CH_AREA_SIZE = CH_GROUPS * 2 * PAGE;
const CH_MAGIC = [0x4F, 0x43, 0x48, 0x31];   // "OCH1"
const CH_REC = CH_SIZE + 52 + 1;    // prefix, digital fields, identity
const CH_USED_BYTES = 4;
const CH_AREA_VERSION = 1;
const SETTINGS = 8;
const CH_USED = 768;
const CHANNELS = 832;
const CALLSIGN = SETTINGS + 6;
const CODEPLUG_SPAN = 0x10000;
// Channels the VFOs were left on (c62_storage.h; settings.dwMem)
const UI_INDEX = 298;           // side A, u16
const UI_BANK_ON = 301;         // side A's index is then a rank in a bank
const DW_MEM = 106;             // settings_t: side B, bit 7 written,
                                // bits 1-6 its bank + 1, 0 for none
const DW_MEM_INDEX = 107;       // u16

// The channels of a Codeplug (cp.ch): used flags, identities, prefixes
// and digital records of the 512 channels
const CB_ID = CH_MAX;
const CB_CH = 2 * CH_MAX;
const CB_DV = CB_CH + CH_MAX * CH_SIZE;
const CB_SIZE = CB_DV + CH_MAX * 52;
const usedOff = (i) => i;
const idOff = (i) => CB_ID + i;
const chOff = (i) => CB_CH + i * CH_SIZE;
const dvOff = (i) => CB_DV + i * 52;

// c62_fields.py
const SETTINGS_PREFIX = 90;
const SETTINGS_TAIL = 11428;
const TETRA_GROUPS = 304;
const TETRA_LISTS = 624;
const DV = 7232;
const DMR = 10780;
const TETRA_GROUP_MAX = 16;
const TETRA_LIST_MAX = 8;
const DMR_CONTACT_MAX = 32;
const DMR_LIST_MAX = 8;
const SCAN_RANGE_MAX = 16;

const OPEN_MODES = {FM: 1, DMR: 2, M17: 3, T: 4, AM: 5, DSTAR: 6, NXDN: 7,
                    DPMR: 8, USB: 9, LSB: 10, YSF: 11, AUTO: 12, P25: 15};
const OPEN_NAME = {};
for (const k in OPEN_MODES) OPEN_NAME[OPEN_MODES[k]] = k;
const MODE_LIST = ["FM", "AM", "USB", "LSB", "DMR", "M17", "T", "DSTAR",
                   "NXDN", "DPMR", "YSF", "P25", "AUTO"];
const MODE_LABEL = {FM: "FM", AM: "AM", USB: "USB", LSB: "LSB", DMR: "DMR",
                    M17: "M17", T: "TETRA", DSTAR: "D-STAR", NXDN: "NXDN",
                    DPMR: "dPMR", YSF: "C4FM", P25: "P25", AUTO: "Auto"};
const CHIRP_MODE = {AM: "AM", USB: "USB", LSB: "LSB", DMR: "DMR",
                    DSTAR: "DV", YSF: "DN", NXDN: "NXDN", P25: "P25",
                    AUTO: "Auto", M17: "DIG", T: "DIG", DPMR: "DIG"};
const FROM_CHIRP = {FM: "FM", NFM: "FM", WFM: "FM", AM: "AM", NAM: "AM",
                    USB: "USB", LSB: "LSB", DMR: "DMR", DV: "DSTAR",
                    DN: "YSF", NXDN: "NXDN", P25: "P25", AUTO: "AUTO"};
const TONES = [
    67.0, 69.3, 71.9, 74.4, 77.0, 79.7, 82.5, 85.4, 88.5, 91.5, 94.8,
    97.4, 100.0, 103.5, 107.2, 110.9, 114.8, 118.8, 123.0, 127.3, 131.8,
    136.5, 141.3, 146.2, 151.4, 156.7, 159.8, 162.2, 165.5, 167.9, 171.3,
    173.8, 177.3, 179.9, 183.5, 186.2, 189.9, 192.8, 196.6, 199.5, 203.5,
    206.5, 210.7, 218.1, 225.7, 229.1, 233.6, 241.8, 250.3, 254.1,
];
// DCS codes in the order the radio numbers them (core/fm_tone.c)
const DCS_CODES = [
    "023", "025", "026", "031", "032", "036", "043", "047", "051", "053",
    "054", "065", "071", "072", "073", "074", "114", "115", "116", "122",
    "125", "131", "132", "134", "143", "145", "152", "155", "156", "162",
    "165", "172", "174", "205", "212", "223", "225", "226", "243", "244",
    "245", "246", "251", "252", "255", "261", "263", "265", "266", "271",
    "274", "306", "311", "315", "325", "331", "332", "343", "346", "351",
    "356", "364", "365", "371", "411", "412", "413", "423", "431", "432",
    "445", "446", "452", "454", "455", "462", "464", "465", "466", "503",
    "506", "516", "523", "526", "532", "546", "565", "606", "612", "624",
    "627", "631", "632", "654", "662", "664", "703", "712", "723", "731",
    "732", "734", "743", "754",
];
// Bytes of the channel: CTCSS RX and TX, DCS RX and TX (bit 7: inverted),
// then a mark with one bit per side
const TONE_CTCSS = 89, TONE_DCS = 91, TONE_FLAGS = 93;
const DCS_MARK = 0xB4, DCS_MARK_MASK = 0xFC;
const TIMERS = ["Off", "5 s", "10 s", "15 s", "20 s", "25 s", "30 s",
                "1 min", "2 min", "3 min", "4 min", "5 min", "15 min",
                "30 min", "45 min", "1 h"];
// What a long press of a digit does, in the order the radio numbers them
// (core/key_actions.h): only ever append, as the firmware does
const KEY_ACTIONS = ["Aucune", "Double veille", "Reverse", "Mono", "Squelch",
                     "Pas", "Puissance", "Mode", "Largeur", "CTCSS/DCS",
                     "Tone burst", "Maintien double veille", "RX étendue",
                     "Affichage canal", "En-tête", "Luminosité",
                     "Lampe torche", "Close Call"];
const KEY_DIGITS = [1, 2, 3, 4, 6, 7, 8, 9];    // 5 opens the spectrum
// Seconds of the DMR reply hold the radio's menu offers, then off
const DMR_HOLDS = [2, 3, 5, 8, 10, 15, 20, 30];
const DMR_HOLD_OFF = 63;
const DMR_GATE_MAX = 30;
const span = (from, to) => Array.from({length: to - from + 1},
                                      (_x, k) => from + k);
const CSV_COLUMNS = ["Location", "Name", "Frequency", "Duplex", "Offset",
                     "Tone", "rToneFreq", "cToneFreq", "Mode", "Power",
                     "OpenMode", "Can", "Module", "Identity", "Skip",
                     "Banks", "Bandwidth", "Roaming", "Gssi", "DtcsCode",
                     "DtcsPolarity", "RxDtcsCode", "CrossMode"];
// FM bandwidth values of a channel; 3 is read as 25 kHz, as the radio does
const BW_NARROW = 0, BW_WIDE = 1, BW_625 = 2;

// ------------------------------------------------------------ helpers

function crcCcitt(data, start, end) {
    let crc = 0;
    start = start || 0;
    end = end === undefined ? data.length : end;
    for (let i = start; i < end; i++) {
        let x = ((crc >> 8) ^ data[i]) & 0xFF;
        x ^= x >> 4;
        crc = ((crc << 8) ^ (x << 12) ^ (x << 5) ^ x) & 0xFFFF;
    }
    return crc;
}

function u16(b, o) { return b[o] | (b[o + 1] << 8); }
function u32(b, o) {
    return (b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (b[o + 3] << 24)) >>> 0;
}
function put16(b, o, v) { b[o] = v & 0xFF; b[o + 1] = (v >> 8) & 0xFF; }
function put32(b, o, v) {
    v = v >>> 0;
    b[o] = v & 0xFF; b[o + 1] = (v >>> 8) & 0xFF;
    b[o + 2] = (v >>> 16) & 0xFF; b[o + 3] = (v >>> 24) & 0xFF;
}
function eqBytes(b, o, arr) {
    for (let i = 0; i < arr.length; i++) if (b[o + i] !== arr[i]) return false;
    return true;
}

function cstr(b, o, size) {
    let s = "";
    for (let i = 0; i < size; i++) {
        const c = b[o + i];
        if (c === 0) break;
        s += String.fromCharCode(c);
    }
    return s;
}

/*
 * Text as the radio keeps it, one Latin-1 byte per character. Accented
 * letters stay; what Latin-1 lacks becomes its base letter or "?".
 */
function radioText(text) {
    const out = String(text === undefined || text === null ? "" : text)
        .normalize("NFC")
        .replace(/[\u2018\u2019]/g, "'").replace(/[\u201C\u201D]/g, '"')
        .replace(/[\u2013\u2014]/g, "-").replace(/\u2026/g, "...")
        .replace(/\u00A0|\u202F/g, " ")
        .replace(/\u0153/g, "oe").replace(/\u0152/g, "OE");
    return [...out].map((c) => c <= "\u00FF" ? c
        : [...c.normalize("NFKD")].find((d) => d >= " " && d <= "~") || "?")
        .join("");
}

function putCstr(b, o, size, text) {
    text = radioText(text);
    const n = Math.min(size, text.length);
    for (let i = 0; i < size; i++)
        b[o + i] = i < n ? (text.charCodeAt(i) & 0xFF) : 0;
}

function concat(a, b) {
    const out = new Uint8Array(a.length + b.length);
    out.set(a, 0);
    out.set(b, a.length);
    return out;
}

// ------------------------------------------------------------ fields

const FMT = {B: [1, false], b: [1, true], H: [2, false], I: [4, false]};

/*
 * A value in one area ("img", "ids", "sl"), as in c62_fields.Field:
 * written back only when it changes, so unchanged bytes stay.
 */
class Field {
    constructor(key, label, area, off, kind, o) {
        o = o || {};
        this.key = key;
        this.label = label;
        this.area = area;
        this.off = off;
        this.kind = kind;
        this.fmt = o.fmt || "B";
        this.shift = o.shift || 0;
        this.lo = o.lo || 0;
        this.options = o.options || null;
        this.values = o.values || null;
        this.alias = o.alias || null;   // raw value read as another
        this.size = o.size || 0;
        this.padSpace = !!o.padSpace;
        this.def = o.def;
        this.zero = o.zero;
        this.on = o.on === undefined ? 1 : o.on; // raw value of a true bool
        const nbits = 8 * FMT[this.fmt][0];
        this.nbits = nbits;
        this.width = o.width === undefined ? nbits : o.width;
        if (o.hi !== undefined) this.hi = o.hi;
        else if (this.options) this.hi = this.options.length - 1;
        else this.hi = Math.pow(2, this.width) - 1;
    }

    fits(buf) {
        if (!buf) return false;
        const n = this.kind === "str" ? this.size : FMT[this.fmt][0];
        return this.off + n <= buf.length;
    }

    word(buf) {
        const o = this.off;
        switch (this.fmt) {
        case "B": return buf[o];
        case "b": return buf[o] > 127 ? buf[o] - 256 : buf[o];
        case "H": return u16(buf, o);
        default: return u32(buf, o);
        }
    }

    putWord(buf, v) {
        const o = this.off;
        switch (this.fmt) {
        case "B": case "b": buf[o] = v & 0xFF; break;
        case "H": put16(buf, o, v); break;
        default: put32(buf, o, v);
        }
    }

    raw(buf) {
        const w = this.word(buf);
        if (this.fmt === "b" || this.width >= this.nbits) return w;
        return Math.floor(w / Math.pow(2, this.shift)) %
               Math.pow(2, this.width);
    }

    putRaw(buf, value) {
        if (this.fmt === "b" || this.width >= this.nbits) {
            this.putWord(buf, value);
            return;
        }
        const w = this.word(buf);
        const mask = (((Math.pow(2, this.width) - 1) * Math.pow(2, this.shift))
                      >>> 0);
        const v = ((value * Math.pow(2, this.shift)) >>> 0) & mask;
        this.putWord(buf, ((w & ~mask) | v) >>> 0);
    }

    get(buf) {
        if (this.kind === "str") {
            let t = "";
            for (let i = 0; i < this.size; i++) {
                const c = buf[this.off + i];
                if (c === 0) break;
                t += (c >= 32 && c < 127) ? String.fromCharCode(c) : " ";
            }
            return this.padSpace ? t.replace(/ +$/, "") : t;
        }
        let raw = this.raw(buf);
        switch (this.kind) {
        case "bool":
            // on: the only value read as on, when not 1
            return this.on === 1 ? raw !== 0 : raw === this.on;
        case "list":
            if (this.alias && this.alias[raw] !== undefined)
                raw = this.alias[raw];
            if (this.values) {
                const i = this.values.indexOf(raw);
                return i < 0 ? 0 : i;
            }
            return Math.min(raw, this.options.length - 1);
        case "mask": {
            const out = [];
            for (let i = 0; i < this.width; i++)
                if (Math.floor(raw / Math.pow(2, i)) % 2) out.push(i + 1);
            return out.join(";");
        }
        case "hex":
            // zero: the label of 0, also shown for a value past hi
            if (this.zero !== undefined && (raw === 0 || raw > this.hi))
                return this.zero;
            if (raw === 0 && this.def !== undefined) raw = this.def;
            return raw.toString(16).toUpperCase()
                .padStart(Math.ceil(this.hi.toString(2).length / 4), "0");
        default:
            return this.alias && this.alias[raw] !== undefined
                ? this.alias[raw] : raw;
        }
    }

    /* Write value if it differs from what the bytes say. Throws on a
     * value out of range. */
    set(buf, value) {
        if (this.kind === "int" || this.kind === "list") {
            if (typeof value === "string" && value.trim() !== "")
                value = Number(value.trim());
        }
        if (this.get(buf) === value) return false;
        if (this.kind === "str") {
            let t = radioText(value).slice(0, this.size);
            if (this.padSpace) t = t.padEnd(this.size, " ");
            putCstr(buf, this.off, this.size, t);
            return true;
        }
        if (this.kind === "bool") {
            this.putRaw(buf, value ? this.on : 0);
        } else if (this.kind === "list") {
            const i = Number(value);
            this.putRaw(buf, this.values ? this.values[i] : i);
        } else if (this.kind === "mask") {
            let m = 0;
            for (let part of String(value).replace(/,/g, ";").split(";")) {
                part = part.trim();
                if (!part) continue;
                const n = Number(part);
                if (!Number.isInteger(n) || n < 1 || n > this.width)
                    throw new RangeError(this.label + " : " + part +
                                         " hors de 1.." + this.width);
                m += Math.pow(2, n - 1);
            }
            this.putRaw(buf, m);
        } else if (this.kind === "hex") {
            let t = String(value).trim().replace(/^\$/, "") || "0";
            if (this.zero !== undefined && t === this.zero) t = "0";
            if (!/^[0-9a-fA-F]+$/.test(t))
                throw new RangeError(this.label + " : " + value +
                                     " n'est pas hexadécimal");
            const v = parseInt(t, 16);
            if (v < this.lo || v > this.hi)
                throw new RangeError(this.label + " : hors plage");
            this.putRaw(buf, v);
        } else {
            const v = Number(value);
            if (!Number.isInteger(v) || v < this.lo || v > this.hi)
                throw new RangeError(this.label + " : " + value +
                                     " hors de " + this.lo + ".." + this.hi);
            this.putRaw(buf, v);
        }
        return true;
    }
}

function S(off) {
    return off < SETTINGS_PREFIX ? SETTINGS + off
        : SETTINGS_TAIL + off - SETTINGS_PREFIX;
}

function radioFields() {
    const F = (k, l, ar, o, kd, opt) => new Field(k, l, ar, o, kd, opt);
    return [
        F("callsign", "Indicatif", "img", S(6), "str", {size: 9}),
        F("brightness", "Luminosité (%)", "img", S(0), "int", {hi: 100}),
        F("sql", "Niveau de squelch", "img", S(2), "int", {hi: 15}),
        F("vox", "Niveau VOX", "img", S(3), "int", {hi: 15}),
        F("tz", "Décalage UTC (demi-heures)", "img", S(4), "int",
          {fmt: "b", lo: -24, hi: 28}),
        F("display_timer", "Minuterie rétroéclairage", "img", S(16), "list",
          {width: 4, options: TIMERS}),
        F("kbd_timer", "Minuterie éclairage clavier", "img", S(89), "list",
          {width: 4, options: TIMERS}),
        F("macro_latch", "Menu rapide verrouillé", "img", S(17), "bool",
          {shift: 4, width: 1}),
        F("battery_icon", "Batterie en icône", "img", S(29), "bool"),
        F("ch_display", "Affichage canal", "img", S(86), "list",
          {options: ["Fréquence", "Nom", "Nom + fréquence", "Numéro",
                     "Nom + numéro", "Nom + fréquence + numéro"]}),
        F("dual_watch", "Double veille", "img", S(87), "list",
          {options: ["Off", "Recv", "Disp"]}),
        F("dw_hold", "Maintien double veille", "img", S(88), "list",
          {options: ["0,5 s", "1 s", "2 s"]}),
        F("header", "En-tête", "img", S(92), "list",
          {options: ["Complet", "Compact"]}),
        F("header_set", "En-tête choisi (sinon compact)", "img", S(93),
          "bool", {shift: 2, width: 1}),
        F("scan_carrier", "Le scan s'arrête sur une porteuse", "img", S(93),
          "bool", {shift: 3, width: 1}),
        F("scan_resume", "Reprise du scan", "img", S(93), "list",
          {shift: 4, width: 2, options: ["5 s", "2 s", "Jamais"]}),
        F("scan_range", "Plage de scan VFO", "img", S(93), "list",
          {shift: 6, width: 2,
           options: ["VFO ±1 MHz", "VFO ±5 MHz", "Bande"]}),
        F("extended_rx", "RX étendue (18-620, 840-1300 MHz)", "img", S(17),
          "bool", {shift: 6, width: 1}),
        F("tx_freq_corr", "Correction de fréquence TX (x10 Hz)", "img",
          S(105), "int", {fmt: "b", lo: -125, hi: 125}),
        F("mic_gain_fm", "Gain micro FM (dB)", "img", S(109), "int",
          {fmt: "b", lo: -6, hi: 6}),
        F("mic_gain_dig", "Gain micro numérique (dB)", "img", S(110), "int",
          {fmt: "b", lo: -12, hi: 12}),
        F("spec_sql_on", "Barre de squelch du spectre", "img", S(104),
          "bool", {shift: 5, width: 1}),
        F("spec_sql", "Niveau de la barre de squelch (dBm, 0 = -100)", "img",
          S(111), "int", {fmt: "b", lo: -130, hi: 0}),
        F("mic_noise", "Réduction du bruit micro (numérique)", "img", S(104),
          "list", {shift: 6, width: 1, options: ["Oui", "Non"]}),
        F("tone_burst", "Tone burst (PTT + MONI)", "img", S(89), "list",
          {shift: 4, width: 3,
           options: ["1750 Hz", "2100 Hz", "1000 Hz", "1450 Hz"],
           alias: {4: 0, 5: 1, 6: 2, 7: 3}}),
        // 0 in these two: never set, the radio takes its default
        F("spec_bins", "Colonnes du spectre", "img", S(90), "list",
          {options: ["19", "39", "79", "159"], values: [19, 39, 79, 159],
           alias: {0: 79}}),
        F("spec_jump", "Saut du spectre (pas)", "img", S(91), "int",
          {lo: 2, hi: 50, alias: {0: 15}}),
        F("spec_view", "Vue du spectre", "img", S(104), "list",
          {shift: 3, width: 2, options: ["Spectre", "Cascade", "Les deux"],
           alias: {3: 0}}),
        F("vp_level", "Annonces vocales", "img", S(17), "list",
          {width: 3, options: ["Off", "Bip", "1", "2", "3"]}),
        F("vp_phonetic", "Épellation phonétique", "img", S(17), "bool",
          {shift: 3, width: 1}),
    ];
}

/* Settings > Key Shortcuts: 6 bits a key (core/key_actions.c). */
function keyFields() {
    return KEY_DIGITS.map((digit, n) => {
        const shift = (6 * n) % 8;
        return new Field("key" + digit, "Appui long sur " + digit, "img",
            S(112 + Math.floor(6 * n / 8)), "list",
            {fmt: shift <= 2 ? "B" : "H", shift: shift, width: 6,
             options: KEY_ACTIONS,
             // An action this list does not know reads as none
             values: span(0, KEY_ACTIONS.length - 1)});
    });
}

function digitalFields() {
    const F = (k, l, ar, o, kd, opt) => new Field(k, l, ar, o, kd, opt);
    return [
        F("m17_can", "M17 CAN", "img", S(16), "int", {shift: 4, width: 4}),
        F("m17_can_rx", "M17 vérifier le CAN en RX", "img", S(18), "bool"),
        F("m17_dest", "M17 destination", "img", S(19), "str", {size: 9}),
        F("m17_meta", "M17 texte meta", "img", S(31), "str", {size: 52}),
        F("tetra_afc_off", "TETRA correction de fréquence coupée", "img",
          S(17), "bool", {shift: 5, width: 1}),
        F("dstar_msg", "D-STAR message", "img", DV + 36, "str",
          {size: 20, padSpace: true}),
        F("dmr_id", "DMR ID radio", "img", DMR, "int",
          {fmt: "I", hi: 16777215}),
        F("dmr_moni_cc", "DMR Moni CC (tout code couleur)", "img", DMR + 4,
          "bool"),
        F("dmr_moni_tg", "DMR Moni TG (tout groupe)", "img", DMR + 5, "bool"),
        F("dmr_moni_ts", "DMR Moni TS (les deux timeslots)", "img", S(94),
          "bool", {on: 3}),
        F("dmr_rpt_timing", "DMR calage TX relais (Rpt timing)", "img",
          DMR + 6, "list",
          {options: span(0, 11).map((n) => 5 * n + " ms"),
           values: span(1, 12), alias: {0: 11}}),
        F("dmr_ts_gate", "DMR coupure dans l'autre timeslot (TS gate)", "img",
          DMR + 7, "list",
          {options: ["Off"].concat(span(0, DMR_GATE_MAX - 1)
                                       .map((n) => 2 * n + " ms")),
           values: span(0, DMR_GATE_MAX)}),
        F("dmr_hold", "DMR maintien de l'appel entendu (Reply hold)", "img",
          S(118), "list",
          {width: 6, options: DMR_HOLDS.map((n) => n + " s").concat("Off"),
           values: DMR_HOLDS.concat(DMR_HOLD_OFF),
           alias: Object.assign({0: 5}, ...span(31, 62).map(
               (n) => ({[n]: DMR_HOLD_OFF})))}),
        F("dmr_other_ts", "DMR afficher l'autre timeslot (Other TS)", "img",
          S(118), "list", {shift: 6, width: 1, options: ["Oui", "Non"]}),
        F("p25_nofollow", "P25 rester sur le canal de contrôle", "img",
          S(104), "bool", {shift: 0, width: 1}),
        F("p25_hide_enc", "P25 masquer les appels chiffrés", "img", S(104),
          "bool", {shift: 1, width: 1}),
        F("p25_listed", "P25 groupes listés seulement", "img", S(104), "bool",
          {shift: 2, width: 1}),
    ];
}

/* The radio's own callsign and DMR ID, from before the identities */
const OWN_KEYS = ["callsign", "dmr_id"];

/* Tables: one row per record, one column per field. */
const TABLES = [
    {key: "dmr_contacts", title: "Contacts DMR", area: "img",
     count: DMR_CONTACT_MAX, cols: (i) => {
        const o = DMR + 8 + 16 * i;
        return [
            new Field("id", "ID (0 = vide)", "img", o, "int",
                      {fmt: "I", width: 24, hi: 16777215}),
            new Field("priv", "Privé", "img", o, "bool",
                      {fmt: "I", shift: 31, width: 1}),
            new Field("name", "Nom", "img", o + 4, "str", {size: 12}),
        ];
    }},
    {key: "dmr_lists", title: "Listes RX DMR", area: "img",
     count: DMR_LIST_MAX, cols: (i) => {
        const o = DMR + 520 + 16 * i;
        return [
            new Field("name", "Nom", "img", o, "str", {size: 12}),
            new Field("mask", "Contacts (1;5;7)", "img", o + 12, "mask",
                      {fmt: "I"}),
        ];
    }},
    {key: "tetra_groups", title: "Groupes TETRA", area: "img",
     count: TETRA_GROUP_MAX, cols: (i) => {
        const o = TETRA_GROUPS + 20 * i;
        return [
            new Field("gssi", "GSSI (0 = vide)", "img", o, "int", {fmt: "I"}),
            new Field("name", "Nom", "img", o + 4, "str", {size: 15}),
        ];
    }},
    {key: "tetra_lists", title: "Listes de groupes TETRA", area: "img",
     count: TETRA_LIST_MAX, cols: (i) => {
        const o = TETRA_LISTS + 18 * i;
        return [
            new Field("name", "Nom", "img", o, "str", {size: 15}),
            new Field("mask", "Groupes (1;2;5)", "img", o + 16, "mask",
                      {fmt: "H"}),
        ];
    }},
    {key: "identities", title: "Identités", area: "ids", count: ID_MAX,
     cols: (i) => {
        const o = 48 * i;
        return [
            new Field("used", "Active", "ids", o + 26, "bool"),
            new Field("label", "Nom", "ids", o, "str", {size: 12}),
            new Field("call", "Indicatif", "ids", o + 12, "str", {size: 10}),
            new Field("sfx", "Suffixe D-STAR", "ids", o + 22, "str",
                      {size: 4}),
            new Field("dmr", "DMR ID", "ids", o + 28, "int",
                      {fmt: "I", hi: 16777215}),
            new Field("nxdn", "NXDN ID", "ids", o + 32, "int", {fmt: "H"}),
            new Field("dpmr", "dPMR ID", "ids", o + 36, "int",
                      {fmt: "I", hi: 16777215}),
            new Field("issi", "TETRA ISSI", "ids", o + 40, "int",
                      {fmt: "I", hi: 16777215}),
        ];
    },
     extra: () => [new Field("id_default", "Identité par défaut", "ids",
                             48 * 8, "list",
                             {options: ["1", "2", "3", "4", "5", "6", "7",
                                        "8"]})]},
    {key: "banks", title: "Banques", area: "sl", count: BANK_MAX,
     cols: (i) => {
        const o = bankOff(i);
        return [
            new Field("used", "Active", "sl", o + 10, "bool"),
            new Field("label", "Nom", "sl", o, "str", {size: 10}),
            // Byte 11 (scan_banks.h): roaming check, weak signal level
            new Field("roam", "Roaming", "sl", o + 11, "list",
                      {width: 4, options: ["Off", "15 s", "30 s", "60 s",
                                           "2 min"],
                       values: [0, 2, 1, 3, 4]}),
            new Field("roam_weak", "Signal faible (dBm)", "sl", o + 11,
                      "list", {shift: 4, width: 4,
                               options: ["-120", "-115", "-110", "-105",
                                         "-100"],
                               values: [4, 3, 0, 1, 2],
                               // Others: the default, as the radio reads
                               alias: Object.assign({}, ...span(5, 15).map(
                                   (n) => ({[n]: 0})))}),
        ];
    }},
    {key: "ranges", title: "Plages de scan", area: "sl",
     count: SCAN_RANGE_MAX, cols: (i) => {
        const o = 24 * i;
        return [
            new Field("used", "Active", "sl", o + 10, "bool"),
            new Field("label", "Nom", "sl", o, "str", {size: 10}),
            new Field("lo", "De (Hz)", "sl", o + 12, "int", {fmt: "I"}),
            new Field("hi", "À (Hz)", "sl", o + 16, "int", {fmt: "I"}),
            new Field("step", "Pas (Hz, 0 = VFO)", "sl", o + 20, "int",
                      {fmt: "I"}),
        ];
    },
     extra: () => {
        const opts = ["Aucune"];
        for (let n = 1; n <= SCAN_RANGE_MAX; n++) opts.push(String(n));
        return [new Field("sr_default", "Plage de scan VFO", "sl", 24 * 16,
                          "list", {options: opts})];
    }},
];

/* Digital fields of channel index, as [field, modes]. */
function channelFields(index) {
    const p = chOff(index);
    const d = dvOff(index);
    const F = (k, l, o, kd, opt) => new Field(k, l, "ch", o, kd, opt);
    const lists = ["Aucune"];
    for (let n = 1; n <= 8; n++) lists.push(String(n));
    return [
        [F("dmr_tg", "TG / ID", d + 48, "int", {fmt: "I", hi: 16777215}),
         ["DMR"]],
        [F("dmr_list", "Liste RX", d, "list", {options: lists}), ["DMR"]],
        [F("nxdn_ran", "RAN", d, "int", {hi: 63}), ["NXDN"]],
        [F("nxdn_bw", "Largeur", d + 1, "list",
           {shift: 6, width: 1, options: ["6,25 kHz", "12,5 kHz"]}),
         ["NXDN"]],
        [F("nxdn_dst", "TG / destination", d + 4, "int", {fmt: "H"}),
         ["NXDN"]],
        [F("ysf_rx", "DG-ID RX (0 = tous)", d + 6, "int", {hi: 99}),
         ["YSF"]],
        [F("ysf_tx", "DG-ID TX", d + 7, "int", {hi: 99}), ["YSF"]],
        [F("ysf_dest", "Destination", d + 10, "str",
           {size: 10, padSpace: true}), ["YSF"]],
        [F("ysf_dev", "Déviation", d + 8, "list",
           {options: ["Large", "Étroite"]}), ["YSF"]],
        // Data FR (1) carries no voice: no longer offered, read as DN
        [F("ysf_dt", "Type de données", d + 9, "list",
           {options: ["V/D-1", "DN", "VW"], values: [0, 2, 3],
            alias: {1: 2}}), ["YSF"]],
        [F("dstar_ur", "UR", d + 20, "str", {size: 8, padSpace: true}),
         ["DSTAR"]],
        [F("dstar_rpt1", "RPT1", d + 28, "str", {size: 8, padSpace: true}),
         ["DSTAR"]],
        [F("dstar_rpt2", "RPT2", d + 36, "str", {size: 8, padSpace: true}),
         ["DSTAR"]],
        [F("dpmr_called", "ID appelé", d + 48, "int",
           {fmt: "I", hi: 16777215}), ["DPMR"]],
        [F("tetra_issi", "ISSI", p + 94, "int", {fmt: "I", hi: 16777215}),
         ["T"]],
        [F("p25_nac", "NAC (hex ; F7E tous)", d + 2, "hex",
           {fmt: "H", hi: 0xFFF, zero: NAC_DEFAULT}), ["P25"]],
        [F("p25_tg", "Groupe", d + 48, "int", {fmt: "I", hi: 65535}),
         ["P25"]],
    ];
}

const CHAN_DST_MAGIC = 0xD5;
/* Where channel_t.mode_dst keeps the destination of these modes */
const CHAN_DST_SLOT = {2: 4, 15: 8, 8: 12};

/*
 * After the mode of a channel changed, as core/chan_dst.c: the talkgroup
 * of the mode left is kept, the one of the new mode comes back. A channel
 * the radio has not set up yet (no magic) is left to the radio.
 */
function chanDstFollow(img, index) {
    const p = chOff(index);
    const dst = p + 48;             // the description's first bytes
    const called = dvOff(index) + 48;
    if (img[dst] !== CHAN_DST_MAGIC || called + 4 > img.length) return;
    const mode = img[p], holder = img[dst + 1];
    if (mode === holder) return;
    if (CHAN_DST_SLOT[holder] !== undefined)
        put32(img, dst + CHAN_DST_SLOT[holder], u32(img, called));
    if (CHAN_DST_SLOT[mode] !== undefined)
        put32(img, called, u32(img, dst + CHAN_DST_SLOT[mode]));
    img[dst + 1] = mode;
}

/* As chan_dst_prepare(): a channel saved before the destinations. */
function chanDstPrepare(img, index) {
    const dst = chOff(index) + 48, mode = img[chOff(index)];
    if (img[dst] === CHAN_DST_MAGIC) return;
    const called = u32(img, dvOff(index) + 48);
    const own = CHAN_DST_SLOT[mode] !== undefined;
    for (const m of [2, 15, 8]) {
        let v = own && m !== mode ? 1 : called & 0xFFFFFF;
        if (m === 15 && (v === 0 || called > 0xFFFF)) v = 1;
        put32(img, dst + CHAN_DST_SLOT[m], v);
    }
    put32(img, dst + 16, 0);
    img[dst + 1] = mode;
    img[dst + 2] = img[dst + 3] = 0;
    img[dst] = CHAN_DST_MAGIC;
}

/* The one group a TETRA channel listens to, 0 for its list. */
function gssiGet(img, index) {
    const dst = chOff(index) + 48;
    const v = img[dst] === CHAN_DST_MAGIC ? u32(img, dst + 16) : 0;
    return v <= 0xFFFFFF ? v : 0;
}

function gssiSet(img, index, value) {
    if (!Number.isInteger(value) || value < 0 || value > 0xFFFFFF)
        throw new Error("GSSI 0-16777215");
    if (gssiGet(img, index) === value) return false;
    chanDstPrepare(img, index);
    put32(img, chOff(index) + 64, value);
    return true;
}

/* Roaming channel (core/roam_chan.h): the bank it follows, -1 when it
 * is a plain channel. Bytes 14 and 15 of the record. */
const ROAM_CHAN_MARK = 0xB5;
const ROAM_CHAN_MODES = [4];

function roamGet(img, index) {
    const p = chOff(index);
    if (img[p + 15] !== ROAM_CHAN_MARK || img[p + 14] < 1 ||
        img[p + 14] > BANK_MAX || !ROAM_CHAN_MODES.includes(img[p]))
        return -1;
    return img[p + 14] - 1;
}

function roamSet(img, index, slot) {
    if (roamGet(img, index) === slot) return false;
    const p = chOff(index);
    img[p + 14] = slot < 0 ? 0 : slot + 1;
    img[p + 15] = slot < 0 ? 0 : ROAM_CHAN_MARK;
    return true;
}

function dmrFlagsGet(img, index) {
    const f = img[dvOff(index) + 1];
    return {cc: (f & 0x80) ? (f & 15) : 1,
            ts: (f & 0xA0) === 0xA0 ? 1 : 2,
            priv: (f & 0x90) === 0x90};
}

function dmrFlagsSet(img, index, cc, ts, priv) {
    const cur = dmrFlagsGet(img, index);
    if (cur.cc === cc && cur.ts === ts && cur.priv === !!priv) return false;
    const off = dvOff(index) + 1;
    img[off] = 0x80 | (cc & 15) | (ts === 1 ? 0x20 : 0) |
               (priv ? 0x10 : 0) | (img[off] & 0x40);
    return true;
}

function tetraListGet(img, index) {
    const p = chOff(index);
    if (img[p + 98] || img[p + 99] === 0 || img[p + 99] > TETRA_LIST_MAX)
        return 0;
    return img[p + 99];
}

function tetraListSet(img, index, value) {
    if (tetraListGet(img, index) === value) return false;
    const p = chOff(index);
    img[p + 98] = value ? 0 : 1;
    img[p + 99] = value;
    return true;
}

// ------------------------------------------------------------ partition

function partitionBytes(blob) {
    if (blob.length >= PART_OFF + PART_SIZE)
        return blob.slice(PART_OFF, PART_OFF + PART_SIZE);
    if (blob.length >= HDR_SIZE + VERSION_SIZES[4]) {
        const part = new Uint8Array(PART_SIZE).fill(0xFF);
        part.set(blob.subarray(0, Math.min(blob.length, PART_SIZE)));
        return part;
    }
    throw new Error("fichier trop petit pour contenir un codeplug");
}

function parseSlot(part, off) {
    if (off + HDR_SIZE > part.length) return null;
    const magic = u32(part, off), seq = u32(part, off + 4);
    const ver = u16(part, off + 8), len = u16(part, off + 10);
    const crc = u16(part, off + 12);
    if (magic !== MAGIC || VERSION_SIZES[ver] !== len || seq === 0)
        return null;
    if (off + HDR_SIZE + len > part.length) return null;
    const img = part.slice(off + HDR_SIZE, off + HDR_SIZE + len);
    if (crcCcitt(img) !== crc) return null;
    if (crcCcitt(img, SETTINGS) !== u16(img, 6)) return null;
    if (u32(img, 0) !== MAGIC || u16(img, 4) !== ver) return null;
    return {seq: seq, img: img};
}

function bestImage(part) {
    let found = [];
    for (const off of [SLOTS_OFF, SLOTS_OFF + SLOT_SPAN]) {
        const s = parseSlot(part, off);
        if (s) found.push(s);
    }
    if (!found.length) {
        for (const off of [0, 8192]) {
            const s = parseSlot(part, off);
            if (s) found.push(s);
        }
    }
    if (!found.length) return null;
    found.sort((a, b) => a.seq - b.seq);
    return found[found.length - 1].img;
}

function readArea(part, base, magicBytes, minLen, maxLen) {
    let best = null;
    for (let page = 0; page < 2; page++) {
        const off = base + page * PAGE;
        if (off + HDR_SIZE > part.length) continue;
        if (!eqBytes(part, off, magicBytes)) continue;
        const seq = u32(part, off + 4), len = u16(part, off + 8);
        const crc = u16(part, off + 10);
        if (len < minLen || len > maxLen) continue;
        if (seq === 0 || seq === 0xFFFFFFFF) continue;
        if (off + HDR_SIZE + len > part.length) continue;
        const area = part.slice(off + HDR_SIZE, off + HDR_SIZE + len);
        if (crcCcitt(area) !== crc) continue;
        if (!best || seq > best.seq) {
            const full = new Uint8Array(maxLen);
            full.set(area);
            best = {seq: seq, area: full};
        }
    }
    return best;
}

function writeArea(part, base, magicBytes, area, seq) {
    const page = new Uint8Array(PAGE).fill(0xFF);
    page.set(magicBytes, 0);
    put32(page, 4, seq);
    put16(page, 8, area.length);
    put16(page, 10, crcCcitt(area));
    put32(page, 12, 0);
    page.set(area, HDR_SIZE);
    part.set(page, base);
    part.fill(0xFF, base + PAGE, base + 2 * PAGE);
}

// ------------------------------------------------------------ channel area

/* Channels in group g (the last one is shorter). */
function groupCount(g) {
    return Math.max(0, Math.min(CH_PER_PAGE, CH_MAX - g * CH_PER_PAGE));
}

/* {seq, body} of a valid page of group g, or null. */
function groupPage(part, g, page) {
    const off = CH_AREA_OFF + (g * 2 + page) * PAGE;
    if (off + PAGE > part.length || !eqBytes(part, off, CH_MAGIC))
        return null;
    const seq = u32(part, off + 4), n = groupCount(g);
    const len = u16(part, off + 12), crc = u16(part, off + 14);
    if (seq === 0 || seq === 0xFFFFFFFF || part[off + 8] !== g ||
        part[off + 9] !== n || part[off + 10] !== CH_REC ||
        part[off + 11] !== CH_AREA_VERSION ||
        len !== CH_USED_BYTES + n * CH_REC)
        return null;
    const body = part.slice(off + HDR_SIZE, off + HDR_SIZE + len);
    if (crcCcitt(body) !== crc) return null;
    return {seq: seq, body: body};
}

/*
 * The channel area: {recs, seqs}, recs[i] the 153-byte record of channel
 * i or null. null when group 0 was never written (the channels are then
 * still in the storage image).
 */
function readChanArea(part) {
    const recs = new Array(CH_MAX).fill(null);
    const seqs = new Array(CH_GROUPS).fill(0);
    let group0 = false;
    for (let g = 0; g < CH_GROUPS; g++) {
        const pages = [groupPage(part, g, 0), groupPage(part, g, 1)]
            .filter((x) => x);
        if (!pages.length) continue;
        pages.sort((a, b) => a.seq - b.seq);
        const best = pages[pages.length - 1];
        seqs[g] = best.seq;
        if (g === 0) group0 = true;
        for (let i = 0; i < groupCount(g); i++) {
            if (!(best.body[i >> 3] & (1 << (i & 7)))) continue;
            const o = CH_USED_BYTES + i * CH_REC;
            recs[g * CH_PER_PAGE + i] = best.body.slice(o, o + CH_REC);
        }
    }
    return group0 ? {recs: recs, seqs: seqs} : null;
}

/* Every group in its first page (next sequence), the second erased. */
function writeChanArea(part, ch, seqs) {
    for (let g = 0; g < CH_GROUPS; g++) {
        const n = groupCount(g);
        const body = new Uint8Array(CH_USED_BYTES + n * CH_REC);
        for (let i = 0; i < n; i++) {
            const c = g * CH_PER_PAGE + i;
            if (!ch[usedOff(c)]) continue;
            body[i >> 3] |= 1 << (i & 7);
            const o = CH_USED_BYTES + i * CH_REC;
            body.set(ch.subarray(chOff(c), chOff(c) + CH_SIZE), o);
            body.set(ch.subarray(dvOff(c), dvOff(c) + CH_DV_SIZE),
                     o + CH_SIZE);
            body[o + CH_REC - 1] = ch[idOff(c)];
        }
        let seq = seqs ? seqs[g] + 1 : 1;
        if (seq >= 0xFFFFFFFF) seq = 1;
        const off = CH_AREA_OFF + g * 2 * PAGE;
        const page = new Uint8Array(2 * PAGE).fill(0xFF);
        page.set(CH_MAGIC, 0);
        put32(page, 4, seq);
        page[8] = g;
        page[9] = n;
        page[10] = CH_REC;
        page[11] = CH_AREA_VERSION;
        put16(page, 12, body.length);
        put16(page, 14, crcCcitt(body));
        page.set(body, HDR_SIZE);
        part.set(page, off);
    }
}

/* The channels of a storage image (and of the identity area ids). */
function legacyChannels(img, ids) {
    const ch = new Uint8Array(CB_SIZE);
    const hasDv = img.length >= CH_DV + CH_COUNT * CH_DV_SIZE;
    for (let i = 0; i < CH_COUNT; i++) {
        if (!img[CH_USED + i]) continue;
        ch[usedOff(i)] = 1;
        const b = CHANNELS + i * CH_SIZE;
        ch.set(img.subarray(b, b + CH_SIZE), chOff(i));
        if (hasDv) {
            const d = CH_DV + i * CH_DV_SIZE;
            ch.set(img.subarray(d, d + CH_DV_SIZE), dvOff(i));
        }
        if (ids && ids[ID_TABLE + i] <= ID_MAX)
            ch[idOff(i)] = ids[ID_TABLE + i];
    }
    return ch;
}

/* The channels of the channel area. */
function areaChannels(recs) {
    const ch = new Uint8Array(CB_SIZE);
    recs.forEach((r, i) => {
        if (!r) return;
        ch[usedOff(i)] = 1;
        ch.set(r.subarray(0, CH_SIZE), chOff(i));
        ch.set(r.subarray(CH_SIZE, CH_SIZE + CH_DV_SIZE), dvOff(i));
        ch[idOff(i)] = r[CH_REC - 1];
    });
    return ch;
}

/* Channels 1-64 copied back to the storage image and the identity
 * area, so that an older firmware finds them. */
function mirrorLegacy(ch, img, ids) {
    const hasDv = img.length >= CH_DV + CH_COUNT * CH_DV_SIZE;
    for (let i = 0; i < CH_COUNT; i++) {
        img[CH_USED + i] = ch[usedOff(i)];
        img.set(ch.subarray(chOff(i), chOff(i) + CH_SIZE),
                CHANNELS + i * CH_SIZE);
        if (hasDv)
            img.set(ch.subarray(dvOff(i), dvOff(i) + CH_DV_SIZE),
                    CH_DV + i * CH_DV_SIZE);
        if (ids) ids[ID_TABLE + i] = ch[usedOff(i)] ? ch[idOff(i)] : 0;
    }
}

function bankBits(slot, ch) {
    if (ch < BANK_FIRST || slot >= BANK_OLD) return [bankOff(slot) + 12, ch];
    return [MORE_OFF + slot * BANK_MORE, ch - BANK_FIRST];
}

function clearBank(sl, slot) {
    const o = bankOff(slot);
    if (slot >= BANK_OLD) {
        sl.fill(0, o, o + BANK_REC2);
        return;
    }
    const m = MORE_OFF + slot * BANK_MORE;
    sl.fill(0, o, o + BANK_REC);
    sl.fill(0, m, m + BANK_MORE);
}

/* The area to write, as sl_length() of the firmware: without banks 11
 * to 32 while they are empty, so that an older firmware still reads it. */
function slStored(sl) {
    return sl.subarray(MORE2_OFF).some((x) => x) ? sl
        : sl.subarray(0, MORE2_OFF);
}

function skipBits(ch) {
    if (ch < BANK_FIRST) return [SKIP_OFF, ch];
    return [MORE_SKIP, ch - BANK_FIRST];
}

function bankHas(sl, slot, ch) {
    const [o, b] = bankBits(slot, ch);
    return sl[bankOff(slot) + BANK_LABEL] === 1 &&
        bitOf(sl, o, b);
}

function setBank(sl, slot, ch, on) {
    const [o, b] = bankBits(slot, ch);
    setBit(sl, o, b, on);
}

function isSkip(sl, ch) {
    const [o, b] = skipBits(ch);
    return bitOf(sl, o, b);
}

function setSkip(sl, ch, on) {
    const [o, b] = skipBits(ch);
    setBit(sl, o, b, on);
}

function blankImage() {
    const img = new Uint8Array(VERSION_SIZES[4]);
    put32(img, 0, MAGIC);
    put16(img, 4, 4);
    img[SETTINGS] = 100;
    img[SETTINGS + 1] = 255;
    img[SETTINGS + 2] = 4;
    putCstr(img, CALLSIGN, 10, "N0CALL");
    img[SETTINGS + 16] = 6;
    img[SETTINGS + 17] = 0x10;
    putCstr(img, SETTINGS + 31, 53, "OpenRTX");
    img[SETTINGS + 86] = 2;
    img[SETTINGS + 88] = 1;
    img[SETTINGS + 89] = 6;
    return img;
}

/*
 * A loaded codeplug: the partition, its newest image and the identity
 * and scan list areas (null when the radio never made them).
 */
class Codeplug {
    constructor(part) {
        this.part = part;
        this.img = bestImage(part);
        if (!this.img) throw new Error("aucun codeplug OpenRTX valide");
        const ids = readArea(part, ID_OFF, ID_MAGIC, ID_AREA, ID_AREA);
        this.ids = ids ? ids.area : null;
        this.idSeq = ids ? ids.seq : 0;
        const sl = readArea(part, SL_OFF, SL_MAGIC, RANGES_SIZE, SL_AREA);
        this.sl = sl ? sl.area : null;
        this.slSeq = sl ? sl.seq : 0;
        // The 512 channels: from the channel area, else the 64 of the
        // storage image (a radio not yet on the 512-channel firmware)
        const ca = readChanArea(part);
        this.ch = ca ? areaChannels(ca.recs)
            : legacyChannels(this.img, this.ids);
        this.chSeqs = ca ? ca.seqs : null;
    }

    static fromBlob(blob) { return new Codeplug(partitionBytes(blob)); }

    static blank() {
        const part = new Uint8Array(PART_SIZE).fill(0xFF);
        const cp = Object.create(Codeplug.prototype);
        cp.part = part;
        cp.img = blankImage();
        cp.ids = null; cp.idSeq = 0;
        cp.sl = null; cp.slSeq = 0;
        cp.ch = new Uint8Array(CB_SIZE);
        cp.chSeqs = null;
        return cp;
    }

    version() { return u16(this.img, 4); }
    hasDv() { return true; }        // every channel has its digital record
    area(name) {
        return name === "img" ? this.img : name === "ids" ? this.ids
            : name === "ch" ? this.ch : this.sl;
    }

    ensureIds() {
        if (!this.ids) this.ids = new Uint8Array(ID_AREA);
        return this.ids;
    }

    /* The radio has set its identities up (identityTable_t.flags): its
     * own callsign and DMR ID, from before, are then theirs. */
    identitiesValid() {
        return !!this.ids && (this.ids[ID_REC * ID_MAX + 1] & 1) !== 0;
    }

    /* The radio's own callsign and DMR ID follow the default identity,
     * as when it is edited on the radio (_ui_identityMirrorDefault()). */
    ownFollowIdentity() {
        if (!this.identitiesValid()) return;
        const n = this.ids[ID_REC * ID_MAX], o = ID_REC * n;
        if (n >= ID_MAX || this.ids[o + 26] !== 1) return;
        const call = cstr(this.ids, o + 12, 10).replace(/ +$/, "")
            .slice(0, 9);
        if (call && call[0] !== " ") putCstr(this.img, CALLSIGN, 10, call);
        const id = u32(this.ids, o + 28);
        if (id && DMR + 4 <= this.img.length) put32(this.img, DMR, id);
    }

    /* A radio ID of 0 makes the radio start with the DMR settings of a
     * new one, without the contacts and the RX lists (state_init()):
     * never send it with some. */
    dmrIdGuard() {
        const img = this.img;
        if (img.length < DMR + 648 || u32(img, DMR) !== 0 ||
            !img.subarray(DMR + 8, DMR + 648).some((x) => x)) return;
        this.ownFollowIdentity();
        if (u32(img, DMR) === 0) put32(img, DMR, 1);
    }

    ensureSl() {
        if (!this.sl) this.sl = new Uint8Array(SL_AREA);
        this.sl[BANKS_FLAGS] |= 1;
        return this.sl;
    }

    /* The partition to send: image sealed in the first slot (sequence
     * after the newest), the areas with their next sequence, the
     * channel area; channels 1-64 also in the image for older firmware. */
    seal() {
        const part = this.part.slice();
        let seq = 1;
        for (const off of [SLOTS_OFF, SLOTS_OFF + SLOT_SPAN]) {
            const s = parseSlot(part, off);
            if (s) seq = Math.max(seq, s.seq + 1);
        }
        mirrorLegacy(this.ch, this.img, this.ids);
        this.dmrIdGuard();
        if (this.ids) writeArea(part, ID_OFF, ID_MAGIC, this.ids,
                                this.idSeq + 1);
        if (this.sl) writeArea(part, SL_OFF, SL_MAGIC, slStored(this.sl),
                               this.slSeq + 1);
        writeChanArea(part, this.ch, this.chSeqs);
        const img = this.img;
        const ver = u16(img, 4);
        if (VERSION_SIZES[ver] !== img.length)
            throw new Error("image de version " + ver + " de " +
                            img.length + " octets");
        put16(img, 6, crcCcitt(img, SETTINGS));
        part.fill(0xFF, SLOTS_OFF, SLOTS_END);
        put32(part, SLOTS_OFF, MAGIC);
        put32(part, SLOTS_OFF + 4, seq);
        put16(part, SLOTS_OFF + 8, ver);
        put16(part, SLOTS_OFF + 10, img.length);
        put16(part, SLOTS_OFF + 12, crcCcitt(img));
        put16(part, SLOTS_OFF + 14, 0);
        part.set(img, SLOTS_OFF + HDR_SIZE);
        return part;
    }

    /* After a successful upload the sealed partition is the radio's. */
    adopt(part) {
        const cp = new Codeplug(part);
        Object.assign(this, cp);
    }

    // -- channels

    count() {
        let n = 0;
        for (let i = 0; i < CH_MAX; i++) if (this.used(i)) n++;
        return n;
    }

    /* Channels an older firmware keeps (the first 64). */
    legacyCount() {
        let n = 0;
        for (let i = 0; i < CH_COUNT; i++) if (this.used(i)) n++;
        return n;
    }

    used(i) { return this.ch[usedOff(i)] !== 0; }

    channel(i) {
        if (!this.used(i)) return null;
        const ch = this.ch, b = chOff(i);
        const flags = ch[b + 1];
        const rx = u32(ch, b + 6), tx = u32(ch, b + 10);
        const mode = OPEN_NAME[ch[b]] || "FM";
        // CTCSS: index in TONES or -1; DCS: "023N", "023I" or ""
        const t = (tx) => {
            const v = mode === "FM" ? toneGet(ch, b, tx) : null;
            return {ctcss: v && v.hz ? TONES.indexOf(v.hz) : -1,
                    dcs: v && v.code ? v.code + (v.inv ? "I" : "N") : ""};
        };
        const rxT = t(false), txT = t(true);
        const mod = (flags >> 3) & 0x1F;
        return {
            index: i,
            name: cstr(ch, b + 16, 32).slice(0, 16),
            rx: rx, tx: tx,
            mode: mode,
            bw: (flags & 3) === 3 ? BW_WIDE : flags & 3,
            power: u32(ch, b + 2),
            rxTone: rxT.ctcss, txTone: txT.ctcss,
            rxDcs: rxT.dcs, txDcs: txT.dcs,
            can: ch[b + 89] & 0x0F,
            module: (mod >= 1 && mod <= 26) ? String.fromCharCode(64 + mod)
                : "",
            identity: ch[idOff(i)] <= ID_MAX ? ch[idOff(i)] : 0,
            skip: this.skip(i),
            banks: this.banks(i),
            roam: roamGet(ch, i),
            gssi: mode === "T" ? gssiGet(ch, i) : 0,
        };
    }

    /* A new channel: zeroed, used, TETRA listens to all. */
    create(i, rx) {
        const ch = this.ch, b = chOff(i);
        ch.fill(0, b, b + CH_SIZE);
        ch.fill(0, dvOff(i), dvOff(i) + CH_DV_SIZE);
        ch[b] = OPEN_MODES.FM;
        ch[b + 1] = 1;
        put32(ch, b + 2, 5000);
        put32(ch, b + 6, rx || 145500000);
        put32(ch, b + 10, rx || 145500000);
        ch[b + 98] = 1;
        ch[idOff(i)] = 0;
        ch[usedOff(i)] = 1;
    }

    remove(i) {
        const ch = this.ch, b = chOff(i);
        ch[usedOff(i)] = 0;
        ch.fill(0, b, b + CH_SIZE);
        ch.fill(0, dvOff(i), dvOff(i) + CH_DV_SIZE);
        ch[idOff(i)] = 0;
        if (this.sl && (this.sl[BANKS_FLAGS] & 1)) {
            setSkip(this.sl, i, false);
            for (let k = 0; k < BANK_MAX; k++) setBank(this.sl, k, i, false);
        }
    }

    /* Copy channel src over dst (prefix, digital record, identity,
     * skip and banks). */
    copy(src, dst) {
        this.restore(dst, this.snapshot(src));
    }

    swap(a, b) {
        if (a === b) return;
        const tmp = this.snapshot(a);
        this.copy(b, a);
        this.restore(b, tmp);
        this.followVfos(new Map([[a, b], [b, a]]));
    }

    /* First free slot from i on, going by step (1 or -1); src counts
     * as free. -1 when there is none. */
    freeFrom(i, step, src) {
        for (; i >= 0 && i < CH_MAX; i += step)
            if (i === src || !this.used(i)) return i;
        return -1;
    }

    /* Where the channels from slot i go to free it: the slot that
     * takes the last one shifted (i when it is free already), -1 when
     * all are taken. Up first, for a new channel. */
    roomAt(i) {
        const up = this.freeFrom(i, 1);
        return up >= 0 ? up : this.freeFrom(i, -1);
    }

    /* Put channel src in slot dst. Channels in the way shift by one
     * towards src, up to the first free slot: none is lost and their
     * order stays. Identity, Skip and banks go with each channel. */
    move(src, dst) {
        if (src === dst || !this.used(src)) return;
        const s = this.snapshot(src);
        const end = this.freeFrom(dst, dst < src ? 1 : -1, src);
        this.remove(src);
        const map = this.shift(dst, end);
        this.restore(dst, s);
        map.set(src, dst);
        this.followVfos(map);
    }

    /* Free slot dst for a new channel; false when all are taken. */
    makeRoom(dst) {
        const end = this.roomAt(dst);
        if (end < 0) return false;
        this.followVfos(this.shift(dst, end));
        return true;
    }

    /* Shift channels dst..end by one, onto the free slot end. */
    shift(dst, end) {
        const map = new Map();
        const step = end < dst ? -1 : 1;
        for (let k = end; k !== dst; k -= step) {
            this.copy(k - step, k);
            map.set(k - step, k);
        }
        if (end !== dst) this.remove(dst);
        return map;
    }

    /* The channels the two VFOs were left on, after a move (old slot ->
     * new slot). Each VFO has its own bank: with one, the radio saves a
     * rank in it, left alone. */
    followVfos(map) {
        const img = this.img;
        const at = img[UI_BANK_ON] ? [] : [UI_INDEX];
        const o = SETTINGS_TAIL - SETTINGS_PREFIX;
        if (img.length >= o + DW_MEM_INDEX + 2 &&
            (img[o + DW_MEM] & 0xFE) === 0x80)
            at.push(o + DW_MEM_INDEX);
        for (const k of at) {
            const to = map.get(u16(img, k));
            if (to !== undefined) put16(img, k, to);
        }
    }

    snapshot(i) {
        const ch = this.ch;
        const s = {
            prefix: ch.slice(chOff(i), chOff(i) + CH_SIZE),
            dv: ch.slice(dvOff(i), dvOff(i) + CH_DV_SIZE),
            used: ch[usedOff(i)],
            id: ch[idOff(i)],
            skip: this.skip(i) === "S",
            banks: [],
        };
        if (this.sl && (this.sl[BANKS_FLAGS] & 1))
            for (let k = 0; k < BANK_MAX; k++) {
                const [o, b] = bankBits(k, i);
                s.banks.push(bitOf(this.sl, o, b));
            }
        return s;
    }

    restore(i, s) {
        const ch = this.ch;
        ch.set(s.prefix, chOff(i));
        ch.set(s.dv, dvOff(i));
        ch[usedOff(i)] = s.used;
        ch[idOff(i)] = s.id;
        if (this.sl && (this.sl[BANKS_FLAGS] & 1)) {
            setSkip(this.sl, i, s.skip);
            for (let k = 0; k < BANK_MAX; k++)
                setBank(this.sl, k, i, !!s.banks[k]);
        }
    }

    setName(i, name) {
        name = radioText(name);
        const b = chOff(i);
        if (cstr(this.ch, b + 16, 32).slice(0, 16) === name.slice(0, 16))
            return;
        putCstr(this.ch, b + 16, 32, name.slice(0, 16));
    }

    setFreqs(i, rx, tx) {
        const b = chOff(i);
        put32(this.ch, b + 6, rx);
        put32(this.ch, b + 10, tx);
    }

    setMode(i, mode) {
        const ch = this.ch, b = chOff(i);
        if (ch[b] === OPEN_MODES[mode]) return;
        const fromM17 = ch[b] === OPEN_MODES.M17;
        ch[b] = OPEN_MODES[mode];
        chanDstFollow(ch, i);
        // The byte shared by tones and the CAN: no stale tone or CAN
        if (mode === "M17") {
            const can = ch[b + 89] & 0x0F;
            ch.fill(0, b + TONE_CTCSS, b + TONE_FLAGS + 1);
            this.setCan(i, can);
        } else if (mode !== "FM" || fromM17) {
            ch.fill(0, b + TONE_CTCSS, b + TONE_FLAGS + 1);
        }
        // P25 keeps its NAC where NXDN keeps its source ID: a channel
        // that becomes P25 starts on the default (0: any NAC, sends
        // $293), not on a stale NXDN ID
        if (mode === "P25") put16(ch, dvOff(i) + 2, 0);
    }

    setBandwidth(i, bw) {
        const b = chOff(i);
        if (![BW_NARROW, BW_WIDE, BW_625].includes(bw))
            throw new Error("largeur de bande inconnue : " + bw);
        this.ch[b + 1] = (this.ch[b + 1] & ~0x03) | bw;
    }

    setPower(i, mw) { put32(this.ch, chOff(i) + 2, mw); }

    /* CTCSS by its index in TONES, -1 for no tone at all */
    setTone(i, which, idx) {
        toneSet(this.ch, chOff(i), which === "tx",
                idx < 0 ? null : {hz: TONES[idx]});
    }

    /* DCS as "023N" or "023I" (inverted), "" for no tone at all */
    setDcs(i, which, text) {
        const code = text.slice(0, 3);
        if (text && (!DCS_CODES.includes(code) ||
                     !["N", "I"].includes(text.slice(3))))
            throw new Error("code DCS inconnu : " + text);
        toneSet(this.ch, chOff(i), which === "tx",
                text ? {code: code, inv: text[3] === "I"} : null);
    }

    setCan(i, can) {
        can &= 0x0F;
        this.ch[chOff(i) + 89] = can | (can << 4);
    }

    setModule(i, letter) {
        const b = chOff(i);
        letter = (letter || "").toUpperCase();
        const m = (letter >= "A" && letter <= "Z")
            ? letter.charCodeAt(0) - 64 : 0;
        this.ch[b + 1] = (this.ch[b + 1] & 0x07) | (m << 3);
    }

    setIdentity(i, n) {
        this.ch[idOff(i)] = n;
        if (n) this.ensureIds();
    }

    skip(i) {
        if (!this.sl || !(this.sl[BANKS_FLAGS] & 1)) return "";
        return isSkip(this.sl, i) ? "S" : "";
    }

    setSkip(i, on) {
        if (!this.sl && !on) return;
        setSkip(this.ensureSl(), i, on);
    }

    bankLabels() {
        const out = [];
        if (!this.sl) return out;
        for (let k = 0; k < BANK_MAX; k++)
            if (this.sl[bankOff(k) + BANK_LABEL] === 1)
                out.push(cstr(this.sl, bankOff(k), BANK_LABEL));
        return out;
    }

    banks(i) {
        if (!this.sl || !(this.sl[BANKS_FLAGS] & 1)) return "";
        const out = [];
        for (let k = 0; k < BANK_MAX; k++)
            if (bankHas(this.sl, k, i))
                out.push(cstr(this.sl, bankOff(k), BANK_LABEL));
        return out.join(";");
    }

    setBanks(i, text) {
        const labels = String(text).split(";").map((s) => s.trim())
            .filter((s) => s);
        if (!this.sl && !labels.length) return;
        const sl = this.ensureSl();
        for (let k = 0; k < BANK_MAX; k++) setBank(sl, k, i, false);
        for (const l of labels) setBank(sl, this.bankSlot(l), i, true);
    }

    /* Follow a bank (its slot), -1 for a plain channel. The channel
     * takes the frequency of its first site, as the radio does; false
     * when the bank has no channel of its mode. */
    setRoam(i, slot) {
        if (slot >= 0) {
            const b = chOff(i);
            let site = -1;
            for (let k = 0; k < CH_MAX && site < 0; k++)
                if (k !== i && this.used(k) && this.sl &&
                    bankHas(this.sl, slot, k) &&
                    this.ch[chOff(k)] === this.ch[b] &&
                    roamGet(this.ch, k) < 0) site = k;
            if (site < 0) return false;
            const s = chOff(site);
            this.ch.copyWithin(b + 6, s + 6, s + 14);
        }
        roamSet(this.ch, i, slot);
        return true;
    }

    /* Label of the bank channel i follows, "" for a plain channel. */
    roamLabel(i) {
        const slot = this.used(i) ? roamGet(this.ch, i) : -1;
        if (slot < 0 || !this.sl || this.sl[bankOff(slot) + BANK_LABEL] !== 1)
            return "";
        return cstr(this.sl, bankOff(slot), BANK_LABEL);
    }

    /* [{slot, label}] of the banks in use. */
    bankList() {
        const out = [];
        for (let k = 0; this.sl && k < BANK_MAX; k++)
            if (this.sl[bankOff(k) + BANK_LABEL] === 1)
                out.push({slot: k, label: cstr(this.sl, bankOff(k),
                                               BANK_LABEL)});
        return out;
    }

    bankSlot(label) {
        const sl = this.ensureSl();
        label = radioText(label).slice(0, BANK_LABEL);
        for (let k = 0; k < BANK_MAX; k++) {
            const o = bankOff(k);
            if (sl[o + BANK_LABEL] === 1 && cstr(sl, o, BANK_LABEL) === label)
                return k;
        }
        for (let k = 0; k < BANK_MAX; k++) {
            const o = bankOff(k);
            if (sl[o + BANK_LABEL] !== 1) {
                clearBank(sl, k);
                putCstr(sl, o, BANK_LABEL, label);
                sl[o + BANK_LABEL] = 1;
                return k;
            }
        }
        throw new Error(BANK_MAX + " banques au plus : " + label);
    }

    // -- CSV (same columns as scripts/c62_chirp.py)

    csvRow(i) {
        const c = this.channel(i);
        if (!c) return null;
        let duplex = "", offset = 0;
        if (c.rx && c.tx && c.tx !== c.rx) {
            duplex = c.tx > c.rx ? "+" : "-";
            offset = Math.abs(c.tx - c.rx) / 1e6;
        }
        const fm = c.mode === "FM", b = chOff(i);
        const tones = toneColumns(fm ? toneGet(this.ch, b, true) : null,
                                  fm ? toneGet(this.ch, b, false) : null);
        const chirp = c.mode === "FM" ? (c.bw === BW_WIDE ? "FM" : "NFM")
            : CHIRP_MODE[c.mode];
        return {
            Location: i + 1,
            Name: c.name,
            Frequency: (c.rx / 1e6).toFixed(6),
            Duplex: duplex,
            Offset: offset.toFixed(6),
            ...tones,
            Mode: chirp,
            Power: (c.power / 1000).toFixed(3),
            OpenMode: c.mode,
            Can: c.mode === "M17" ? c.can : "",
            Module: c.mode === "M17" ? c.module : "",
            Identity: c.identity,
            Skip: c.skip,
            Banks: c.banks,
            // CHIRP has no mode for 6.25 kHz: NFM, and the width here
            Bandwidth: c.mode === "FM" && c.bw === BW_625 ? "6.25" : "",
            Roaming: this.roamLabel(i),
            Gssi: c.gssi || "",
        };
    }

    exportCsv() {
        const lines = ["# Callsign," + cstr(this.img, CALLSIGN, 10)];
        if (this.ids) {
            for (let k = 0; k < ID_MAX; k++) {
                const o = k * ID_REC;
                if (this.ids[o + 26] !== 1) continue;
                lines.push("# Identity " + (k + 1) + "," +
                           csvCell(cstr(this.ids, o, 12).trim()) + "," +
                           csvCell(cstr(this.ids, o + 12, 10).trim()));
            }
        }
        lines.push(CSV_COLUMNS.join(","));
        for (let i = 0; i < CH_MAX; i++) {
            const r = this.csvRow(i);
            if (r) lines.push(CSV_COLUMNS.map((k) => csvCell(r[k])).join(","));
        }
        return lines.join("\n") + "\n";
    }

    /* The channels of a CHIRP CSV replace all channels; identities and
     * banks follow the columns there are (as c62_chirp.py import
     * --from the loaded codeplug). Returns the number of channels. */
    importCsv(text) {
        const img = this.img;
        const rows = [];
        const lines = [];
        for (const line of text.split(/\r?\n/)) {
            if (line.startsWith("# Callsign,")) {
                putCstr(img, CALLSIGN, 10,
                        line.split(",").slice(1).join(",").trim());
                continue;
            }
            if (line.startsWith("#") || !line.trim()) continue;
            lines.push(line);
        }
        const table = parseCsv(lines.join("\n"));
        if (!table.length) throw new Error("CSV vide");
        const head = table[0].map((h) => h.trim());
        for (const r of table.slice(1)) {
            const o = {};
            head.forEach((h, k) => { o[h] = r[k] === undefined ? "" : r[k]; });
            if (String(o.Location || "").trim()) rows.push(o);
        }
        const hasSkip = head.includes("Skip");
        const hasBanks = head.includes("Banks");
        this.ch.fill(0);
        const seen = new Set();
        const chanIds = new Array(CH_MAX).fill(0);
        for (const row of rows) {
            const i = applyRow(this.ch, row);
            seen.add(i);
            const idt = String(row.Identity || "").trim();
            const n = idt ? Number(idt) : 0;
            if (!Number.isInteger(n) || n < 0 || n > ID_MAX)
                throw new Error("identité 0-8 : " + idt);
            chanIds[i] = n;
            if (this.sl || hasSkip || hasBanks) {
                const sl = this.ensureSl();
                if (hasSkip)
                    setSkip(sl, i,
                            String(row.Skip || "").trim().toUpperCase() === "S");
                if (hasBanks) this.setBanks(i, row.Banks || "");
            }
            const roam = String(row.Roaming || "").trim();
            if (roam && ROAM_CHAN_MODES.includes(this.ch[chOff(i)]))
                roamSet(this.ch, i, this.bankSlot(roam));
        }
        for (let i = 0; i < CH_MAX; i++) this.ch[idOff(i)] = chanIds[i];
        if (chanIds.some((x) => x)) this.ensureIds();
        if (this.sl) {
            for (let i = 0; i < CH_MAX; i++) {
                if (seen.has(i)) continue;
                setSkip(this.sl, i, false);
                for (let k = 0; k < BANK_MAX; k++)
                    setBank(this.sl, k, i, false);
            }
        }
        return rows.length;
    }
}

function bitOf(area, off, ch) {
    return (area[off + (ch >> 3)] & (1 << (ch & 7))) !== 0;
}

function setBit(area, off, ch, on) {
    if (on) area[off + (ch >> 3)] |= 1 << (ch & 7);
    else area[off + (ch >> 3)] &= ~(1 << (ch & 7)) & 0xFF;
}

function toneIndex(hz) {
    if (!(hz > 0)) return 0;
    let best = 0;
    for (let k = 1; k < TONES.length; k++)
        if (Math.abs(TONES[k] - hz) < Math.abs(TONES[best] - hz)) best = k;
    return best;
}

/* Tone of one side of an FM channel: null, {hz} or {code, inv}, as
 * core/fm_tone.c reads it. */
function toneGet(buf, b, tx) {
    const side = tx ? 1 : 0, ctcss = buf[b + TONE_CTCSS + side];
    if (ctcss & 1)
        return (ctcss >> 1) < TONES.length ? {hz: TONES[ctcss >> 1]} : null;
    const flags = buf[b + TONE_FLAGS], dcs = buf[b + TONE_DCS + side];
    if ((flags & DCS_MARK_MASK) !== DCS_MARK || !(flags & (1 << side)) ||
        (dcs & 0x7F) >= DCS_CODES.length)
        return null;
    return {code: DCS_CODES[dcs & 0x7F], inv: (dcs & 0x80) !== 0};
}

/* One side, as fm_tone_set(); the other side is not changed. */
function toneSet(buf, b, tx, tone) {
    const side = tx ? 1 : 0, o = b + TONE_CTCSS + side;
    if (tone && tone.hz) buf[o] = (toneIndex(tone.hz) << 1) | 1;
    else buf[o] &= 0xFE;
    const dcs = tone && tone.code;
    if ((buf[b + TONE_FLAGS] & DCS_MARK_MASK) !== DCS_MARK) {
        if (!dcs) return;
        buf[b + TONE_DCS] = 0;
        buf[b + TONE_DCS + 1] = 0;
        buf[b + TONE_FLAGS] = DCS_MARK;
    }
    if (!dcs) {
        buf[b + TONE_FLAGS] &= ~(1 << side) & 0xFF;
        return;
    }
    buf[b + TONE_DCS + side] = DCS_CODES.indexOf(tone.code) |
        (tone.inv ? 0x80 : 0);
    buf[b + TONE_FLAGS] |= 1 << side;
}

/* c62_chirp.tone_columns */
function toneColumns(tx, rx) {
    const kind = (t) => !t ? "" : t.hz ? "Tone" : "DTCS";
    const hz = (t) => t && t.hz ? String(Number(t.hz.toFixed(1))) : "";
    const code = (t) => t && t.code ? t.code : "";
    const pol = (t) => t && t.inv ? "R" : "N";
    const k = kind(tx) + "->" + kind(rx);
    let tone = {"->": "", "Tone->Tone": "TSQL", "Tone->": "Tone",
                "->Tone": "RX"}[k];
    if (k === "DTCS->DTCS" && tx.code === rx.code) tone = "DTCS";
    if (tone === undefined) tone = "Cross";
    return {
        Tone: tone,
        rToneFreq: hz(tx), cToneFreq: hz(rx),
        DtcsCode: code(tx),
        DtcsPolarity: k.includes("DTCS") ? pol(tx) + pol(rx) : "",
        RxDtcsCode: code(rx),
        CrossMode: tone === "Cross" ? k : "",
    };
}

/* c62_chirp.row_tones: [TX, RX] */
function rowTones(row) {
    const text = (k) => String(row[k] || "").trim();
    const mode = text("Tone");
    let kinds = {Tone: ["Tone", ""], TSQL: ["Tone", "Tone"],
                 RX: ["", "Tone"], DTCS: ["DTCS", "DTCS"]}[mode] || ["", ""];
    if (mode === "Cross") {
        kinds = text("CrossMode").split("->");
        if (kinds.length !== 2 ||
            kinds.some((k) => !["", "Tone", "DTCS"].includes(k)))
            throw new Error("CrossMode inconnu : " + text("CrossMode"));
    }
    const pol = (text("DtcsPolarity").toUpperCase() + "NN").slice(0, 2);
    const one = (kind, hzKey, code, p) => {
        if (kind === "Tone") {
            const hz = parseFloat(text(hzKey) || "0");
            return hz > 0 ? {hz: TONES[toneIndex(hz)]} : null;
        }
        if (kind !== "DTCS") return null;
        code = code.padStart(3, "0");
        if (!DCS_CODES.includes(code))
            throw new Error("code DCS inconnu : " + code);
        return {code: code, inv: p === "R" || p === "I"};
    };
    // CHIRP's DTCS has one code for both sides
    const rxCode = mode === "DTCS" ? text("DtcsCode")
        : text("RxDtcsCode") || text("DtcsCode");
    return [one(kinds[0], "rToneFreq", text("DtcsCode"), pol[0]),
            one(kinds[1], "cToneFreq", rxCode, pol[1])];
}

function mhz(text) {
    text = String(text || "").trim();
    if (!text) return 0;
    return Math.round(parseFloat(text) * 1e6);
}

/* c62_chirp.apply_row: returns the channel index. */
function applyRow(img, row) {
    const loc = parseInt(row.Location || "0", 10);
    if (!(loc >= 1 && loc <= CH_MAX))
        throw new Error("emplacement hors de 1.." + CH_MAX + " : " +
                        row.Location);
    const i = loc - 1, b = chOff(i);
    img.fill(0, b, b + CH_SIZE);
    img.fill(0, dvOff(i), dvOff(i) + CH_DV_SIZE);
    let om = String(row.OpenMode || "").trim().toUpperCase();
    const cm = String(row.Mode || "FM").trim().toUpperCase();
    if (om === "TETRA") om = "T";
    if ((om === "" || om === "FM") && cm === "AM") om = "AM";
    if (om === "" && FROM_CHIRP[cm]) om = FROM_CHIRP[cm];
    const mode = OPEN_MODES[om] || OPEN_MODES.FM;
    let bw = cm === "NFM" ? BW_NARROW : BW_WIDE;
    // Only with NFM: a row whose mode was changed to FM is wide again
    if (mode === OPEN_MODES.FM && bw === BW_NARROW &&
        String(row.Bandwidth || "").trim().replace(",", ".")
            .startsWith("6.25"))
        bw = BW_625;
    const letter = String(row.Module || "").trim().toUpperCase().slice(0, 1);
    const mod = (letter >= "A" && letter <= "Z")
        ? letter.charCodeAt(0) - 64 : 0;
    const rx = mhz(row.Frequency), off = mhz(row.Offset);
    const dup = String(row.Duplex || "").trim();
    let tx = rx;
    if (dup === "+") tx = rx + off;
    else if (dup === "-") tx = rx > off ? rx - off : rx;
    let p = parseFloat(String(row.Power || "1").replace(/[Ww]+$/, ""));
    if (isNaN(p)) p = 1;
    img[b] = mode;
    img[b + 1] = (bw & 3) | ((mod & 0x1F) << 3);
    put32(img, b + 2, Math.max(0, Math.round(p * 1000)));
    put32(img, b + 6, rx);
    put32(img, b + 10, tx);
    putCstr(img, b + 16, 32, radioText(row.Name || "").slice(0, 16));
    if (mode === OPEN_MODES.FM) {
        const [txTone, rxTone] = rowTones(row);
        // Off: the CTCSS of the row is kept for when it is turned on
        const kept = (k) => toneIndex(parseFloat(row[k] || "0")) << 1;
        img[b + TONE_CTCSS] = kept("cToneFreq");
        img[b + TONE_CTCSS + 1] = kept("rToneFreq");
        toneSet(img, b, true, txTone);
        toneSet(img, b, false, rxTone);
    } else if (mode === OPEN_MODES.M17) {
        let can = parseInt(row.Can || "0", 10);
        if (isNaN(can)) can = 0;
        can &= 0x0F;
        img[b + 89] = can | (can << 4);
    }
    img[b + 98] = 1;
    const gssi = Number(row.Gssi || 0);
    if (mode === OPEN_MODES.T && gssi) gssiSet(img, i, gssi);
    img[usedOff(i)] = 1;
    return i;
}

function csvCell(v) {
    const s = v === undefined || v === null ? "" : String(v);
    return /[",\n]/.test(s) ? '"' + s.replace(/"/g, '""') + '"' : s;
}

function parseCsv(text) {
    const rows = [];
    let row = [], cell = "", q = false;
    for (let k = 0; k < text.length; k++) {
        const c = text[k];
        if (q) {
            if (c === '"') {
                if (text[k + 1] === '"') { cell += '"'; k++; }
                else q = false;
            } else cell += c;
        } else if (c === '"') q = true;
        else if (c === ",") { row.push(cell); cell = ""; }
        else if (c === "\n" || c === "\r") {
            if (c === "\r" && text[k + 1] === "\n") k++;
            row.push(cell); rows.push(row); row = []; cell = "";
        } else cell += c;
    }
    if (cell !== "" || row.length) { row.push(cell); rows.push(row); }
    return rows;
}

// ------------------------------------------------------------ OCPL

const SYNC0 = 0xAA, SYNC1 = 0x55;
const OCPL_VERSION = 3;

function frame(cmd, payload) {
    payload = payload || new Uint8Array(0);
    const out = new Uint8Array(7 + payload.length);
    out[0] = SYNC0; out[1] = SYNC1;
    out[2] = cmd; out[3] = payload.length & 0xFF;
    out[4] = (payload.length >> 8) & 0xFF;
    out.set(payload, 5);
    const c = crcCcitt(out, 2, 5 + payload.length);
    out[5 + payload.length] = c & 0xFF;
    out[6 + payload.length] = c >> 8;
    return out;
}

class LinkError extends Error {}

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const ch = (s) => s.charCodeAt(0);

/*
 * OCPL over a transport { write(Uint8Array) -> Promise, onData(cb) }:
 * the radio's PC link (scripts/c62_codeplug.py).
 */
class Ocpl {
    constructor(io, baud) {
        this.io = io;
        this.baud = baud || 115200;
        this.buf = new Uint8Array(0);
        this.wake = null;
        this.version = 0;
        this.span = CODEPLUG_SPAN;
        this.maxRead = 1024;
        this.maxWrite = 4096;
        this.retries = 3;
        io.onData((d) => {
            this.buf = concat(this.buf, d);
            if (this.wake) { const w = this.wake; this.wake = null; w(); }
        });
    }

    flush() { this.buf = new Uint8Array(0); }

    async send(cmd, payload) { await this.io.write(frame(cmd, payload)); }

    take() {
        for (;;) {
            const b = this.buf;
            let i = -1;
            for (let k = 0; k + 1 < b.length; k++)
                if (b[k] === SYNC0 && b[k + 1] === SYNC1) { i = k; break; }
            if (i < 0) {
                if (b.length > 1) this.buf = b.slice(b.length - 1);
                return null;
            }
            if (i) { this.buf = b.slice(i); continue; }
            if (b.length < 5) return null;
            const plen = b[3] | (b[4] << 8);
            if (plen > 4 + 4096 + 16) { this.buf = b.slice(1); continue; }
            const need = 7 + plen;
            if (b.length < need) return null;
            const got = b[5 + plen] | (b[6 + plen] << 8);
            if (crcCcitt(b, 2, 5 + plen) !== got) {
                this.badFrames = (this.badFrames || 0) + 1;
                this.buf = b.slice(1);
                continue;
            }
            const f = {cmd: b[2], pay: b.slice(5, 5 + plen)};
            this.buf = b.slice(need);
            return f;
        }
    }

    async waitFor(expect, timeoutMs, match) {
        const deadline = Date.now() + timeoutMs;
        for (;;) {
            const f = this.take();
            if (f) {
                if (f.cmd === ch("e"))
                    throw new LinkError("erreur radio " +
                                        (f.pay.length ? f.pay[0] : 0));
                if (f.cmd === expect && (!match || match(f.pay))) return f.pay;
                continue;
            }
            const left = deadline - Date.now();
            if (left <= 0) return null;
            await new Promise((res) => {
                this.wake = res;
                setTimeout(res, left);
            });
            this.wake = null;
        }
    }

    async ask(cmd, payload, expect, timeoutMs, what, match) {
        let last = null;
        for (let t = 0; t < this.retries; t++) {
            await this.send(cmd, payload);
            let pay;
            try {
                pay = await this.waitFor(expect, timeoutMs, match);
            } catch (e) {
                if (!(e instanceof LinkError)) throw e;
                last = e;
                this.flush();
                continue;
            }
            if (pay) return pay;
            this.flush();
        }
        throw new LinkError(what + " : pas de réponse après " + this.retries +
                            " essais" + (last ? " (" + last.message + ")" : ""));
    }

    /* Wake the PC link (0x55 burst), then H until the radio answers. */
    async open(opts) {
        opts = opts || {};
        this.flush();
        const n = Math.floor(this.baud * 0.2 / 10);
        await this.io.write(new Uint8Array(n).fill(0x55));
        await sleep(50);
        this.flush();
        const deadline = Date.now() + (opts.helloMs || 3000);
        for (;;) {
            await this.send(ch("H"));
            let pay = null;
            try { pay = await this.waitFor(ch("h"), 100); }
            catch (e) { if (!(e instanceof LinkError)) throw e; }
            if (pay) return this.hello(pay);
            if (Date.now() >= deadline)
                throw new LinkError("Le poste ne répond pas : est-il allumé, " +
                                    "câble branché ? (ou Menu > Apps > " +
                                    "PC link)");
        }
    }

    hello(pay) {
        if (pay.length < 7) throw new LinkError("hello trop court");
        const ver = pay[0], size = u32(pay, 1), page = u16(pay, 5);
        let span = CODEPLUG_SPAN;
        if (pay.length >= 9) span = u16(pay, 7) || CODEPLUG_SPAN;
        if (ver < 1 || ver > OCPL_VERSION)
            throw new LinkError("version OCPL " + ver + " non gérée");
        if (size !== PART_SIZE)
            throw new LinkError("taille de partition inattendue 0x" +
                                size.toString(16));
        this.version = ver;
        this.span = span;
        this.maxRead = ver >= 2 ? 1024 : 512;
        if (pay.length >= 11) this.maxRead = u16(pay, 9) || 1024;
        if (this.shrunk) this.maxRead = Math.min(this.maxRead, this.shrunk);
        this.maxWrite = ver >= 2 ? 4096 : 256;
        // Firmware with loadable apps: where the slots are
        this.apps = null;
        if (pay.length >= 21 && u32(pay, 15))
            this.apps = {base: u32(pay, 11), size: u32(pay, 15),
                         slotSize: pay[19] * 4096, abi: pay[20]};
        // 512-channel firmware: where the channel area is
        this.chanArea = null;
        if (pay.length >= 29) {
            const off = u32(pay, 21), n = u32(pay, 25);
            if (n && off + n <= PART_SIZE)
                this.chanArea = {off: off, size: n};
        }
        return {version: ver, size: size, page: page, span: span,
                apps: this.apps, chanArea: this.chanArea};
    }

    /* Offset and length inside the storage partition or the app slots. */
    checkArea(offset, length) {
        const a = this.apps;
        if (a && offset >= a.base) {
            if (length < 0 || offset + length > a.base + a.size)
                throw new RangeError("plage hors de la zone des apps");
        } else if (offset < 0 || length < 0 || offset + length > PART_SIZE) {
            throw new RangeError("plage hors de la partition");
        }
    }

    async readRange(offset, length, progress) {
        this.checkArea(offset, length);
        const out = new Uint8Array(length);
        let done = 0, fails = 0;
        while (done < length) {
            const n = Math.min(this.maxRead, length - done);
            const off = offset + done;
            const p = new Uint8Array(6);
            put32(p, 0, off); put16(p, 4, n);
            const tmo = 500 + (n + 16) * 10000 / this.baud * 2;
            await this.send(ch("R"), p);
            let pay = null;
            try {
                pay = await this.waitFor(ch("r"), tmo, (q) =>
                    q.length >= 4 + n && u32(q, 0) === off);
            } catch (e) {
                if (!(e instanceof LinkError)) throw e;
                this.lastError = e.message;
            }
            if (!pay) {
                // Silence: again, with smaller replies (a long reply the
                // cable lost does not come back by itself)
                this.flush();
                this.misses = (this.misses || 0) + 1;
                if (this.maxRead > 256) {
                    this.maxRead >>= 1;
                    this.shrunk = this.maxRead;
                    continue;
                }
                if (++fails < this.retries) {
                    // The DSP writes a log line on the cable every
                    // 280 ms: a random wait keeps the tries off it.
                    await sleep(Math.random() * 140);
                    continue;
                }
                throw new LinkError("lecture à 0x" + off.toString(16) +
                    " : pas de réponse, même par blocs de " + this.maxRead +
                    " octets" + this.stats());
            }
            fails = 0;
            out.set(pay.subarray(4, 4 + n), done);
            done += n;
            if (progress) progress(done, length);
        }
        return out;
    }

    /* What went wrong on the line, for an error message. */
    stats() {
        const t = [];
        if (this.badFrames) t.push(this.badFrames + " trame(s) reçue(s) " +
                                   "corrompue(s)");
        if (this.misses) t.push(this.misses + " réponse(s) manquée(s)");
        if (this.lastError) t.push("dernière erreur : " + this.lastError);
        return t.length ? " (" + t.join(", ") + ")" : "";
    }

    async writeRange(offset, data, progress) {
        const length = data.length;
        this.checkArea(offset, length);
        let done = 0;
        while (done < length) {
            const n = Math.min(this.maxWrite, length - done);
            const off = offset + done;
            const p = new Uint8Array(4 + n);
            put32(p, 0, off);
            p.set(data.subarray(done, done + n), 4);
            const tmo = 2000 + (n + 16) * 10000 / this.baud * 2;
            await this.ask(ch("W"), p, ch("w"), tmo,
                           "écriture à 0x" + off.toString(16),
                           (q) => q.length >= 6 && u32(q, 0) === off &&
                           u16(q, 4) === n);
            done += n;
            if (progress) progress(done, length);
        }
    }

    /* Ends the link; the radio reboots on the new codeplug. */
    async commit() {
        await this.send(ch("C"));
        try { await this.waitFor(ch("c"), 1000); } catch (e) { /* reboot */ }
    }

    /* Ends the link; the radio goes back to its screen. */
    async quit() {
        await this.send(ch("Q"));
        try { await this.waitFor(ch("q"), 500); } catch (e) { /* gone */ }
    }
}

// ------------------------------------------------------------ apps
// Loadable apps (openrtx/include/apps/openrtx_app.h): .capp images in
// 8 slots of 32 KiB, reached over OCPL from link.apps.base.

const APP_MAGIC = 0x50504143;       // "CAPP"
const APP_ABI = 1;
const APP_HDR = 84;
const APP_RAM_BASE = 0x303A0000;
const APP_RAM_SIZE = 0x20000;
const APP_SLOT_SIZE = 0x8000;
const APP_SLOTS = 8;
const APP_FLAGS = [[1, "RX"], [2, "TX"], [4, "câble"]];

/*
 * The header of an app image, checked; bad lists what is wrong (empty
 * for a good image). With full, the CRC is checked too.
 */
function appInfo(img, full) {
    const bad = [];
    if (img.length < APP_HDR || u32(img, 0) !== APP_MAGIC)
        return null;
    const info = {
        abi: u16(img, 4), size: u32(img, 8), crc: u32(img, 12),
        load: u32(img, 16), bssStart: u32(img, 20), bssEnd: u32(img, 24),
        flags: u32(img, 28), minor: u16(img, 32), ops: u32(img, 36),
        name: cstr(img, 40, 16), version: cstr(img, 56, 12), bad,
    };
    info.ram = info.bssEnd - info.load;
    if (info.abi !== APP_ABI) bad.push("ABI " + info.abi + " (attendu " +
                                       APP_ABI + ")");
    if (info.size < APP_HDR || info.size > APP_SLOT_SIZE)
        bad.push("taille " + info.size + " hors d'une case de 32 Kio");
    if (info.load !== APP_RAM_BASE || info.bssStart < info.load + info.size ||
            info.bssEnd < info.bssStart ||
            info.bssEnd > APP_RAM_BASE + APP_RAM_SIZE)
        bad.push("plan mémoire incorrect");
    if (info.ops <= APP_RAM_BASE || info.ops >= APP_RAM_BASE + info.size)
        bad.push("table des fonctions hors de l'image");
    if (full) {
        if (img.length < info.size) {
            bad.push("image tronquée");
        } else if (appCrc(img.subarray(0, info.size)) !== info.crc) {
            bad.push("CRC faux");
        }
    }
    return info;
}

function appCrc(img) {
    const b = new Uint8Array(img);
    b[12] = b[13] = b[14] = b[15] = 0;
    return crc32(b);
}

function appFlags(flags) {
    return APP_FLAGS.filter(([bit]) => flags & bit).map(([, t]) => t)
        .join(", ") || "—";
}

/* The apps installed: one entry a slot, null when empty or damaged. */
async function readApps(link, progress) {
    if (!link.apps) throw new LinkError("ce firmware n'a pas d'apps " +
                                        "installables");
    const a = link.apps, out = [];
    const n = Math.min(APP_SLOTS, Math.floor(a.size / a.slotSize));
    for (let s = 0; s < n; s++) {
        const off = a.base + s * a.slotSize;
        const head = await link.readRange(off, APP_HDR);
        let info = appInfo(head, false);
        if (info && !info.bad.length) {
            const img = await link.readRange(off, info.size);
            info = appInfo(img, true);
        }
        out.push(info);
        if (progress) progress(s + 1, n);
    }
    return out;
}

/* Install an image in a slot; the radio lists it at once. */
async function writeApp(link, slot, img, progress) {
    const info = appInfo(img, true);
    if (!info) throw new LinkError("ce fichier n'est pas une app OpenRTX");
    if (info.bad.length) throw new LinkError(info.bad.join(", "));
    const a = link.apps;
    if (!a) throw new LinkError("ce firmware n'a pas d'apps installables");
    if (slot < 0 || slot >= Math.floor(a.size / a.slotSize))
        throw new RangeError("case " + slot);
    const off = a.base + slot * a.slotSize;
    await link.writeRange(off, img.subarray(0, info.size), progress);
    const back = await link.readRange(off, info.size);
    if (appCrc(back) !== info.crc)
        throw new LinkError("relecture : l'app écrite ne correspond pas");
}

/* Free a slot: its first page erased, the radio no longer lists it. */
async function eraseApp(link, slot) {
    const a = link.apps;
    if (!a) throw new LinkError("ce firmware n'a pas d'apps installables");
    await link.writeRange(a.base + slot * a.slotSize,
                          new Uint8Array(4096).fill(0xFF));
}

// ------------------------------------------------------------ contacts DB
// scripts/c62_contacts.py: journal at partition+0x10000 (two 8 KiB
// banks), image ("OCDB") at partition+0x14000.

const DB_JOURNAL_OFF = 0x10000;
const DB_JOURNAL_SIZE = 0x4000;
const DB_BANK_SIZE = 0x2000;
const DB_IMAGE_OFF = 0x14000;
const DB_IMAGE_MAX = CH_AREA_OFF - DB_IMAGE_OFF;   // the channels after
const DB_HDR = 32;
const DB_REC = 42;
const DB_MODES = ["DMR", "NXDN", "DPMR", "YSF", "DSTAR", "M17", "TETRA"];
const DB_MODE_ALIASES = {"D-STAR": "DSTAR", "C4FM": "YSF"};
const DB_COLUMNS = ["No.", "Radio ID", "Callsign", "Name", "City", "State",
                    "Country", "Remarks", "Call Type", "Call Alert", "Mode"];
const REC_GROUP = 1, REC_ALERT = 2;

let CRC32_TABLE = null;
function crc32(data, start, end) {
    if (!CRC32_TABLE) {
        CRC32_TABLE = new Uint32Array(256);
        for (let n = 0; n < 256; n++) {
            let c = n;
            for (let k = 0; k < 8; k++)
                c = (c & 1) ? (0xEDB88320 ^ (c >>> 1)) : (c >>> 1);
            CRC32_TABLE[n] = c >>> 0;
        }
    }
    let crc = 0xFFFFFFFF;
    for (let i = start || 0; i < (end === undefined ? data.length : end); i++)
        crc = CRC32_TABLE[(crc ^ data[i]) & 0xFF] ^ (crc >>> 8);
    return (crc ^ 0xFFFFFFFF) >>> 0;
}

/* c62_contacts.ascii_text: accents folded, printable ASCII, trimmed. */
function asciiText(text, size, upper) {
    let t = String(text || "").normalize("NFKD");
    t = [...t].filter((c) => c >= " " && c <= "~").join("").trim();
    if (upper) t = t.toUpperCase();
    return t.slice(0, size);
}

function contactKey(c) {
    return c.id ? c.mode + ":" + c.id : c.mode + ":0:" + c.call;
}

function cmpBytes(a, b) {
    for (let i = 0; i < Math.min(a.length, b.length); i++)
        if (a[i] !== b[i]) return a[i] - b[i];
    return a.length - b.length;
}

function callBytes(call) {
    const b = new Uint8Array(8);
    for (let i = 0; i < call.length && i < 8; i++) b[i] = call.charCodeAt(i);
    return b;
}

function packContact(c, out, o) {
    put32(out, o, c.id >>> 0);
    out[o + 4] = c.mode;
    out[o + 5] = c.flags;
    putCstr(out, o + 6, 8, asciiText(c.call, 8, true));
    putCstr(out, o + 14, 16, asciiText(c.name, 16));
    putCstr(out, o + 30, 12, asciiText(c.city, 12));
}

function unpackContact(b, o) {
    return {id: u32(b, o), mode: b[o + 4], flags: b[o + 5],
            call: cstr(b, o + 6, 8), name: cstr(b, o + 14, 16),
            city: cstr(b, o + 30, 12)};
}

/* The contacts database: a list of contacts, built into the image the
 * firmware reads (build_image). */
class ContactsDb {
    constructor(list) { this.list = list || []; this.edits = 0; }

    /* Last one wins on the same key, as read_csv does. */
    normalized() {
        const m = new Map();
        for (const c of this.list) {
            const n = {id: Math.max(0, Math.floor(Number(c.id) || 0)),
                       mode: c.mode | 0, flags: c.flags & 0xFF,
                       call: asciiText(c.call, 8, true),
                       name: asciiText(c.name, 16),
                       city: asciiText(c.city, 12)};
            if (!n.id && !n.call) continue;
            m.set(contactKey(n), n);
        }
        return [...m.values()];
    }

    build(index) {
        if (index === undefined) index = true;
        const recs = this.normalized();
        const cb = new Map(recs.map((c) => [c, callBytes(c.call)]));
        recs.sort((a, b) => (a.mode - b.mode) || (a.id - b.id) ||
                  cmpBytes(cb.get(a), cb.get(b)));
        const n = recs.length;
        if (index && n > 0xFFFF) throw new Error("65535 contacts au plus");
        const size = DB_HDR + n * DB_REC + (index ? 2 * n : 0);
        const img = new Uint8Array(size);
        recs.forEach((c, i) => packContact(c, img, DB_HDR + i * DB_REC));
        let idxOff = 0;
        if (index) {
            idxOff = DB_HDR + n * DB_REC;
            const order = [...Array(n).keys()].sort((x, y) =>
                cmpBytes(cb.get(recs[x]), cb.get(recs[y])) ||
                (recs[x].mode - recs[y].mode) || (recs[x].id - recs[y].id));
            order.forEach((r, k) => put16(img, idxOff + 2 * k, r));
        }
        img.set([0x4F, 0x43, 0x44, 0x42], 0);    // "OCDB"
        put16(img, 4, 1);
        put16(img, 6, DB_REC);
        put32(img, 8, n);
        put32(img, 12, DB_HDR);
        put32(img, 16, idxOff);
        put16(img, 20, index ? 1 : 0);
        put16(img, 22, 0);
        put32(img, 24, crc32(img, DB_HDR));
        put32(img, 28, 0);
        return img;
    }

    /* Bytes to write at partition+0x10000: erased journal, image. */
    area() {
        const img = this.build();
        if (img.length > DB_IMAGE_MAX)
            throw new Error(this.list.length + " contacts : il faut " +
                            img.length + " octets, le poste en a " +
                            DB_IMAGE_MAX);
        const out = new Uint8Array(DB_JOURNAL_SIZE + img.length).fill(0xFF);
        out.set(img, DB_JOURNAL_SIZE);
        return out;
    }

    /* Replace the contacts of a partition. The channel area after them
     * stays. */
    putInto(part) {
        const area = this.area();
        part.fill(0xFF, DB_JOURNAL_OFF, CH_AREA_OFF);
        part.set(area, DB_JOURNAL_OFF);
    }

    static capacity() { return Math.floor((DB_IMAGE_MAX - DB_HDR) /
                                          (DB_REC + 2)); }

    /* Image length from its header, 0 when there is no image. */
    static imageLength(hdr) {
        if (!eqBytes(hdr, 0, [0x4F, 0x43, 0x44, 0x42])) return 0;
        const n = u32(hdr, 8), recOff = u32(hdr, 12), idx = u32(hdr, 16);
        return (u16(hdr, 20) & 1) ? idx + 2 * n : recOff + n * DB_REC;
    }

    /* From the journal and the image (parse_image, parse_journal,
     * apply_journal). */
    static parse(journal, img) {
        if (!img || !eqBytes(img, 0, [0x4F, 0x43, 0x44, 0x42]))
            return new ContactsDb([]);
        if (u16(img, 4) !== 1 || u16(img, 6) !== DB_REC)
            throw new Error("base de contacts de version non gérée");
        const end = ContactsDb.imageLength(img);
        if (end > img.length) throw new Error("base de contacts tronquée");
        if (crc32(img, DB_HDR, end) !== u32(img, 24))
            throw new Error("base de contacts : CRC faux");
        const n = u32(img, 8), recOff = u32(img, 12);
        const table = new Map();
        for (let i = 0; i < n; i++) {
            const c = unpackContact(img, recOff + i * DB_REC);
            table.set(contactKey(c), c);
        }
        let edits = 0;
        if (journal) {
            let best = null;
            for (let b = 0; b < DB_JOURNAL_SIZE / DB_BANK_SIZE; b++) {
                const o = b * DB_BANK_SIZE;
                if (!eqBytes(journal, o, [0x4F, 0x43, 0x4A, 0x31])) continue;
                const gen = u32(journal, o + 4);
                if (!best || gen > best.gen) best = {gen: gen, o: o};
            }
            if (best) {
                for (let off = 16; off + 48 <= DB_BANK_SIZE; off += 48) {
                    const e = best.o + off;
                    if (journal[e] !== 0xC5) break;
                    const op = journal[e + 1];
                    const sum = new Uint8Array(1 + DB_REC);
                    sum[0] = op;
                    sum.set(journal.subarray(e + 4, e + 4 + DB_REC), 1);
                    if (u16(journal, e + 2) !== crcCcitt(sum)) continue;
                    const c = unpackContact(journal, e + 4);
                    if (op === 1) { table.set(contactKey(c), c); edits++; }
                    else if (op === 2) { table.delete(contactKey(c)); edits++; }
                }
            }
        }
        const db = new ContactsDb([...table.values()]);
        db.edits = edits;
        return db;
    }

    static fromPartition(part) {
        const img = part.subarray(DB_IMAGE_OFF);
        if (!ContactsDb.imageLength(img)) return null;
        return ContactsDb.parse(
            part.subarray(DB_JOURNAL_OFF, DB_JOURNAL_OFF + DB_JOURNAL_SIZE),
            img);
    }

    /* AnyTone "Digital Contact List" CSV, with the optional Mode
     * column (read_csv). Returns {db, warnings}. */
    static fromCsv(text) {
        text = text.replace(/^﻿/, "");
        const rows = parseCsv(text);
        if (!rows.length) throw new Error("CSV vide");
        const head = rows[0].map((x) => x.trim());
        for (const need of ["Radio ID", "Callsign"])
            if (!head.includes(need))
                throw new Error("colonne « " + need + " » absente");
        const col = (r, k) => {
            const i = head.indexOf(k);
            return i < 0 || r[i] === undefined ? "" : r[i].trim();
        };
        const list = [], warnings = [];
        rows.slice(1).forEach((r, k) => {
            if (r.length === 1 && !r[0].trim()) return;
            const line = k + 2;
            let mode = col(r, "Mode").toUpperCase();
            mode = DB_MODE_ALIASES[mode] || mode;
            const m = mode ? DB_MODES.indexOf(mode) : 0;
            if (m < 0) { warnings.push("ligne " + line + " : mode " + mode); return; }
            const rid = col(r, "Radio ID") ? Number(col(r, "Radio ID")) : 0;
            if (!Number.isInteger(rid) || rid < 0 || rid > 0xFFFFFFFF) {
                warnings.push("ligne " + line + " : ID invalide");
                return;
            }
            const call = asciiText(col(r, "Callsign"), 8, true);
            if (!rid && !call) {
                warnings.push("ligne " + line + " : ni ID ni indicatif");
                return;
            }
            let flags = 0;
            if (col(r, "Call Type").toLowerCase().startsWith("group"))
                flags |= REC_GROUP;
            const al = col(r, "Call Alert").toLowerCase();
            if (al && al !== "none") flags |= REC_ALERT;
            list.push({id: rid, mode: m, flags: flags, call: call,
                       name: asciiText(col(r, "Name"), 16),
                       city: asciiText(col(r, "City") || col(r, "State") ||
                                       col(r, "Country"), 12)});
        });
        const db = new ContactsDb(list);
        db.list = db.normalized();
        return {db: db, warnings: warnings};
    }

    toCsv() {
        const cb = (c) => callBytes(c.call);
        const recs = this.normalized().sort((a, b) => (a.mode - b.mode) ||
            (a.id - b.id) || cmpBytes(cb(a), cb(b)));
        const lines = [DB_COLUMNS.join(",")];
        recs.forEach((c, i) => lines.push([
            i + 1, c.id || "", c.call, c.name, c.city, "", "", "",
            c.flags & REC_GROUP ? "Group Call" : "Private Call",
            c.flags & REC_ALERT ? "Ring" : "None",
            DB_MODES[c.mode] || String(c.mode)].map(csvCell).join(",")));
        return lines.join("\r\n") + "\r\n";
    }
}

const api = {
    MAGIC, PART_OFF, PART_SIZE, CH_COUNT, CH_MAX, CH_SIZE, CHANNELS, CH_USED,
    CH_DV, CH_DV_SIZE, CH_AREA_OFF, CH_AREA_SIZE, SL_AREA, chOff, dvOff,
    idOff, readChanArea, bankHas, isSkip, DB_IMAGE_MAX, ID_OFF, SL_OFF,
    SLOTS_OFF, ID_TABLE, ID_MAX, BANK_MAX,
    TETRA_LIST_MAX, CODEPLUG_SPAN, VERSION_SIZES, TONES, DCS_CODES, TIMERS, MODE_LIST,
    MODE_LABEL, OPEN_MODES, CSV_COLUMNS, TABLES,
    crcCcitt, frame, Field, radioFields, keyFields, digitalFields,
    channelFields, KEY_ACTIONS, KEY_DIGITS, OWN_KEYS,
    dmrFlagsGet, dmrFlagsSet, gssiGet, gssiSet, roamGet, bankOff,
    ROAM_CHAN_MODES, tetraListGet, tetraListSet, partitionBytes,
    parseSlot, bestImage, Codeplug, Ocpl, LinkError, parseCsv, u16, u32,
    put16, put32, ContactsDb, crc32, DB_MODES, DB_JOURNAL_OFF,
    DB_JOURNAL_SIZE, DB_IMAGE_OFF, DB_HDR, NAC_DEFAULT,
    APP_MAGIC, APP_ABI, APP_HDR, APP_SLOT_SIZE, APP_SLOTS, appInfo, appCrc,
    appFlags, readApps, writeApp, eraseApp,
};
if (typeof module !== "undefined" && module.exports) module.exports = api;
else root.C62 = api;
})(typeof window !== "undefined" ? window : this);
