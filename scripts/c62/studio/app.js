/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/* C62 Studio page: Web Serial, the tabs and the editors. */
(function () {
"use strict";

const C = window.C62;
const $ = (id) => document.getElementById(id);

let cp = null;              // the Codeplug being edited
let lastRead = null;        // partition bytes as read from the radio
let db = null;              // ContactsDb, when read or imported
let dbDirty = false;
let dbPage = 0;
let dirty = false;
let tab = "channels";
let selected = -1;
let showEmpty = false;
let port = null;
const logLines = [];

// ------------------------------------------------------------ helpers

function h(tag, attrs, ...kids) {
    const e = document.createElement(tag);
    for (const k in attrs || {}) {
        const v = attrs[k];
        if (v === undefined || v === null || v === false) continue;
        if (k.startsWith("on")) e.addEventListener(k.slice(2), v);
        else if (k === "class") e.className = v;
        else if (k === "value") e.value = v;
        else if (k === "checked") e.checked = !!v;
        else e.setAttribute(k, v === true ? "" : v);
    }
    for (const kid of kids.flat()) {
        if (kid === null || kid === undefined || kid === false) continue;
        e.append(kid instanceof Node ? kid : document.createTextNode(kid));
    }
    return e;
}

function log(msg) {
    const t = new Date().toLocaleTimeString();
    logLines.push(t + "  " + msg);
    if (logLines.length > 200) logLines.shift();
    const el = $("log");
    if (el) { el.textContent = logLines.join("\n"); el.scrollTop = 1e9; }
}

function status(text, cur, max) {
    $("st-text").innerHTML = "";
    $("st-text").append(text);
    if ((dirty && cp) || dbDirty)
        $("st-text").append(" ", h("span", {class: "dirty"}, "● modifié"));
    const p = $("st-prog");
    if (cur === undefined) { p.hidden = true; return; }
    p.hidden = false; p.max = max; p.value = cur;
}

function idle() {
    const parts = [];
    if (cp) {
        parts.push("Codeplug v" + cp.version() + " · " + cp.count() + "/" +
                   C.CH_MAX + " canaux");
    }
    if (db) parts.push(db.list.length.toLocaleString("fr") + " contacts");
    status(parts.length ? parts.join(" · ") : "Aucun codeplug");
}

function touch() { dirty = true; idle(); }

function download(name, data, type) {
    const blob = new Blob([data], {type: type || "application/octet-stream"});
    const a = h("a", {href: URL.createObjectURL(blob), download: name});
    document.body.append(a);
    a.click();
    setTimeout(() => { URL.revokeObjectURL(a.href); a.remove(); }, 1000);
}

function stamp() {
    const d = new Date(), p = (n) => String(n).padStart(2, "0");
    return d.getFullYear() + p(d.getMonth() + 1) + p(d.getDate()) + "-" +
        p(d.getHours()) + p(d.getMinutes());
}

/* A dialog with buttons: [{key, label, primary}]; resolves to the key
 * pressed, null when closed. */
function choose(title, body, buttons) {
    return new Promise((res) => {
        const d = $("dlg");
        $("dlg-title").textContent = title;
        $("dlg-body").innerHTML = "";
        $("dlg-body").append(body);
        const menu = $("dlg-menu");
        menu.innerHTML = "";
        for (const b of buttons)
            menu.append(h("button", {class: b.primary ? "primary" : "",
                onclick: () => { d.close(); res(b.key); }}, b.label));
        d.oncancel = () => res(null);
        d.showModal();
    });
}

async function ask(title, body, yes) {
    return await choose(title, body, [{key: false, label: "Annuler"},
        {key: true, label: yes || "Continuer", primary: true}]) === true;
}

async function tell(title, body) {
    await choose(title, body, [{key: true, label: "OK", primary: true}]);
}

function mhzText(hz) { return (hz / 1e6).toFixed(5).replace(/0+$/, "")
    .replace(/\.$/, ".0"); }
function parseMhz(t) {
    t = String(t).trim().replace(",", ".");
    if (!/^\d+(\.\d*)?$/.test(t)) return NaN;
    return Math.round(parseFloat(t) * 1e6);
}

// ------------------------------------------------------------ serial

/* A Web Serial port as the transport Ocpl wants. */
async function openLink() {
    if (!("serial" in navigator))
        throw new Error("Ce navigateur n'a pas Web Serial : utilisez " +
                        "Chrome, Edge ou Opera sur ordinateur.");
    if (!port) {
        const known = await navigator.serial.getPorts();
        port = known.length === 1 ? known[0]
            : await navigator.serial.requestPort();
    }
    await port.open({baudRate: 115200, bufferSize: 16384});
    // DTR/RTS at rest: cskburn uses them to reset the radio
    try {
        await port.setSignals({dataTerminalReady: false,
                               requestToSend: false});
    } catch (e) { /* some adapters refuse */ }
    let onData = () => {};
    const reader = port.readable.getReader();
    const writer = port.writable.getWriter();
    let closed = false;
    const pump = (async () => {
        try {
            for (;;) {
                const {value, done} = await reader.read();
                if (done) break;
                if (value && value.length) onData(value);
            }
        } catch (e) {
            if (!closed) log("lecture série : " + e.message);
        }
    })();
    const io = {
        onData(cb) { onData = cb; },
        write: (d) => writer.write(d),
        async close() {
            closed = true;
            try { await reader.cancel(); } catch (e) { /* closed */ }
            await pump;
            reader.releaseLock();
            writer.releaseLock();
            try { await port.close(); } catch (e) { /* gone */ }
        },
    };
    return io;
}

async function withLink(what, fn) {
    let io = null;
    setBusy(true);
    try {
        io = await openLink();
        const link = new C.Ocpl(io);
        status("Réveil du poste…", 0, 1);
        const hi = await link.open();
        log("OCPL v" + hi.version + ", zone de " + (hi.span >> 10) +
            " Kio, page " + hi.page);
        return await fn(link, hi);
    } catch (e) {
        if (e.name === "NotFoundError") { log("aucun port choisi"); return; }
        log(what + " : " + e.message);
        await tell(what + " impossible", h("p", {}, e.message));
    } finally {
        if (io) await io.close();
        setBusy(false);
        idle();
    }
}

function setBusy(on) {
    on = on || !!fw.io || !!fw.running;    // the flasher holds the port
    $("b-read").disabled = on;
    $("b-open").disabled = on;
    $("b-new").disabled = on;
    $("b-write").disabled = on || (!cp && !db);
    $("b-save").disabled = on || !cp;
    $("b-csv-out").disabled = on || !cp;
    $("b-csv-in").disabled = on || !cp;
}

async function readRadio() {
    const what = await choose("Lire le poste", h("div", {},
        h("p", {}, "Que lire ?"),
        h("p", {class: "hint"}, "Configuration : canaux, réglages, " +
          "identités, banques, plages (64 Kio, puis 160 Kio pour les 512 " +
          "canaux, environ 30 s). " +
          "Contacts : la base complète (jusqu'à 400 Kio, environ une " +
          "minute)."),
        (cp && dirty) || dbDirty ? h("p", {class: "warnbox"},
            "Les modifications non écrites de ce que vous relisez seront " +
            "perdues.") : null),
        [{key: null, label: "Annuler"},
         {key: "db", label: "Contacts"},
         {key: "cfg", label: "Configuration"},
         {key: "both", label: "Les deux", primary: true}]);
    if (!what) return;
    await withLink("Lecture", async (link, hi) => {
        // Everything is read before anything is shown: the link stays busy
        let data = null, got = null;
        const t0 = Date.now();
        if (what !== "db") {
            const ca = hi.chanArea;
            const total = hi.span + (ca ? ca.size : 0);
            const prog = (base) => (cur) =>
                status("Lecture de la configuration…", base + cur, total);
            data = new Uint8Array(C.PART_SIZE).fill(0xFF);
            data.set(await readSafe(link, 0, hi.span, prog(0)));
            // 512-channel firmware: the channels are in their own area
            if (ca)
                data.set(await readSafe(link, ca.off, ca.size,
                                        prog(hi.span)), ca.off);
            else
                log("firmware sans zone de canaux : 64 canaux au plus");
            log("configuration : " + total + " octets lus en " +
                ((Date.now() - t0) / 1000).toFixed(1) + " s");
        }
        if (what !== "cfg") got = await readContacts(link);
        if (link.misses || link.badFrames)
            log("ligne série" + link.stats() + " ; lecture finie par blocs " +
                "de " + link.maxRead + " octets");
        if (data) {
            load(data, "lu dans le poste");
            lastRead = data.slice();
        }
        if (got) {
            db = got;
            dbDirty = false;
            dbPage = 0;
            log("base de contacts : " + db.list.length + " contacts" +
                (db.edits ? ", dont " + db.edits + " modifications faites " +
                 "sur le poste" : ""));
            if (what === "db") tab = "contactsdb";
        }
        await link.quit();
        setBusy(false);
        render();
    });
}

/* readRange, and once more on a new link when the radio went quiet (it
 * leaves the PC link after 10 s without a frame, or may have missed the
 * wake): the error says what was tried. */
async function readSafe(link, off, len, progress) {
    try {
        return await link.readRange(off, len, progress);
    } catch (e) {
        if (!(e instanceof C.LinkError)) throw e;
        log(e.message + " ; nouveau réveil du PC link");
        try {
            await link.open();
        } catch (e2) {
            throw new C.LinkError(e.message + ". Le poste ne répond plus " +
                "au réveil : a-t-il quitté l'écran PC link ou redémarré ?");
        }
        try {
            return await link.readRange(off, len, progress);
        } catch (e3) {
            throw new C.LinkError(e3.message + " (aussi après un nouveau " +
                "réveil du PC link ; le poste répond au réveil mais pas à " +
                "la lecture à 0x" + off.toString(16) + ")");
        }
    }
}

/* The contacts area: journal and image header first, then the image. */
async function readContacts(link) {
    const first = C.DB_JOURNAL_SIZE + C.DB_HDR;
    const head = await readSafe(link, C.DB_JOURNAL_OFF, first,
        (cur, tot) => status("Lecture des contacts…", cur, tot));
    const journal = head.subarray(0, C.DB_JOURNAL_SIZE);
    const hdr = head.subarray(C.DB_JOURNAL_SIZE);
    const len = C.ContactsDb.imageLength(hdr);
    if (!len) { log("pas de base de contacts dans le poste"); return new C.ContactsDb([]); }
    if (len > C.DB_IMAGE_MAX)
        throw new Error("en-tête de base de contacts incohérent");
    const img = new Uint8Array(len);
    img.set(hdr);
    if (len > C.DB_HDR) {
        const rest = await readSafe(link, C.DB_IMAGE_OFF + C.DB_HDR,
            len - C.DB_HDR, (cur, tot) =>
                status("Lecture des contacts…", first + cur, first + tot));
        img.set(rest, C.DB_HDR);
    }
    return C.ContactsDb.parse(journal, img);
}

async function writeRadio() {
    if (!cp && !db) return;
    const cfgBox = h("input", {type: "checkbox", checked: !!cp &&
                               (dirty || !dbDirty), disabled: !cp});
    const dbBox = h("input", {type: "checkbox", checked: !!db && dbDirty,
                              disabled: !db});
    const body = h("div", {},
        h("p", {}, "Écrire dans le poste par le PC link. Le poste " +
          "redémarre à la fin."),
        h("p", {}, h("label", {}, cfgBox, " Configuration (canaux, " +
          "réglages, identités, banques, plages)", dirty ? " · modifiée" : "")),
        h("p", {}, h("label", {}, dbBox, " Base de contacts", db
          ? " (" + db.list.length + ")" + (dbDirty ? " · modifiée" : "")
          : " (non lue)")),
        h("p", {class: "hint"}, "Seule la partition de stockage est " +
          "écrite. Le firmware n'est pas touché."),
        db ? h("p", {class: "hint"}, "La base de contacts remplace celle " +
          "du poste, y compris les modifications faites sur le poste " +
          "depuis la lecture.") : null,
        cp && !lastRead ? h("p", {class: "warnbox"}, "La configuration ne " +
          "vient pas d'une lecture du poste dans cette page : enregistrez " +
          "d'abord une sauvegarde si vous ne l'avez pas.") : null);
    if (!await ask("Écrire dans le poste ?", body, "Écrire")) return;
    const doCfg = cfgBox.checked && cp, doDb = dbBox.checked && db;
    if (!doCfg && !doDb) return;
    let part = null, area = null;
    try {
        if (doCfg) part = cp.seal();
        if (doDb) area = db.area();
    } catch (e) {
        await tell("Écriture impossible", h("p", {}, e.message));
        return;
    }
    await withLink("Écriture", async (link, hi) => {
        if (area) {
            await link.writeRange(C.DB_JOURNAL_OFF, area,
                (cur, tot) => status("Écriture des contacts…", cur, tot));
            log("contacts : " + db.list.length + " écrits (" +
                (area.length >> 10) + " Kio)");
        }
        if (part) {
            const ca = hi.chanArea;
            const total = hi.span + (ca ? ca.size : 0);
            const prog = (base) => (cur) =>
                status("Écriture de la configuration…", base + cur, total);
            if (!ca && cp.count() > cp.legacyCount()) {
                await tell("Firmware trop ancien", h("p", {},
                    "Ce firmware n'a que 64 canaux : les canaux après le " +
                    "64e ne seront pas écrits. Mettez à jour le firmware."));
            }
            await link.writeRange(0, part.subarray(0, hi.span), prog(0));
            if (ca)
                await link.writeRange(ca.off,
                    part.subarray(ca.off, ca.off + ca.size), prog(hi.span));
            log("configuration : " + total + " octets écrits");
        }
        status("Validation, le poste redémarre…");
        await link.commit();
        if (part) { cp.adopt(part); lastRead = part.slice(); dirty = false; }
        if (area) dbDirty = false;
        log("le poste redémarre");
        render();
    });
}

// ------------------------------------------------------------ files

function load(part, from) {
    try {
        cp = new C.Codeplug(part);
    } catch (e) {
        tell("Codeplug illisible", h("p", {}, e.message + ". Le poste " +
             "a-t-il démarré au moins une fois avec OpenRTX ?"));
        return;
    }
    dirty = false;
    selected = -1;
    log("codeplug v" + cp.version() + " " + from + ", " + cp.count() +
        " canaux" +
        (cp.ids ? ", identités" : "") + (cp.sl ? ", plages et banques" : ""));
    setBusy(false);
    render();
}

async function openFile(file) {
    const data = new Uint8Array(await file.arrayBuffer());
    let part;
    try { part = C.partitionBytes(data); } catch (e) {
        await tell("Fichier refusé", h("p", {}, e.message));
        return;
    }
    lastRead = null;
    try {
        const found = C.ContactsDb.fromPartition(part);
        if (found) {
            db = found;
            dbDirty = false;
            dbPage = 0;
            log("base de contacts du fichier : " + db.list.length);
        }
    } catch (e) { log("contacts du fichier ignorés : " + e.message); }
    load(part, "ouvert depuis " + file.name);
}

function saveBin() {
    if (!cp) return;
    let part;
    try {
        part = cp.seal();
        if (db) db.putInto(part);
        const n = new C.Codeplug(part).count();
        if (n !== cp.count())
            throw new Error("le fichier n'aurait que " + n + " canaux sur " +
                            cp.count());
    } catch (e) {
        tell("Enregistrement impossible", h("p", {}, e.message));
        return;
    }
    download("c62_stockage_" + stamp() + ".bin", part);
    log("enregistré : partition de " + (part.length >> 10) + " Kio, " +
        cp.count() + " canaux" +
        (db ? " avec " + db.list.length + " contacts" : " sans la base de " +
         "contacts (non lue)") + ", à écrire en 0x2B0000 seulement");
}

async function importCsv(file) {
    const text = await file.text();
    if (!await ask("Importer " + file.name + " ?", h("p", {},
        "Les canaux du fichier remplacent tous les canaux. Réglages, " +
        "contacts et identités restent."), "Importer")) return;
    if (/Radio ID/.test(text.slice(0, 400))) {
        await tell("Mauvais fichier", h("p", {}, "C'est une liste de " +
            "contacts : importez-la dans l'onglet Base de contacts."));
        return;
    }
    try {
        const n = cp.importCsv(text);
        log("importé " + n + " canaux depuis " + file.name);
        touch();
        render();
    } catch (e) {
        await tell("Import refusé", h("p", {}, e.message));
    }
}

// ------------------------------------------------------------ tabs

const TABS = [
    ["channels", "Canaux"],
    ["settings", "Réglages"],
    ["dmr_contacts", "Contacts DMR"],
    ["dmr_lists", "Listes RX DMR"],
    ["contactsdb", "Base de contacts"],
    ["tetra", "TETRA"],
    ["identities", "Identités"],
    ["banks", "Banques"],
    ["ranges", "Plages de scan"],
    ["flash", "Firmware"],
    ["apps", "Apps"],
];

function renderTabs() {
    const nav = $("tabs");
    nav.innerHTML = "";
    for (const [k, label] of TABS)
        nav.append(h("button", {class: k === tab ? "on" : "",
                                onclick: () => { tab = k; render(); }},
                     label));
}

function render() {
    renderTabs();
    idle();
    const m = $("main");
    m.innerHTML = "";
    if (tab === "flash") { m.append(flashPage()); }
    else if (tab === "apps") { m.append(appsPage()); }
    else if (tab === "contactsdb") { m.append(contactsDbPage()); }
    else if (!cp) { m.append(welcome()); }
    else if (tab === "channels") { m.append(channelsPage()); }
    else if (tab === "settings") { m.append(settingsPage()); }
    else if (tab === "tetra") {
        m.append(tablePage("tetra_groups"), tablePage("tetra_lists"));
    } else m.append(tablePage(tab));
    m.append(h("div", {class: "card"}, h("h2", {}, "Journal"),
               h("div", {id: "log"}, logLines.join("\n"))));
}

function welcome() {
    const serial = "serial" in navigator;
    return h("div", {class: "card empty-state"},
        h("h2", {}, "Éditeur de codeplug du Retevis C62 sous OpenRTX"),
        h("p", {}, "Poste allumé, câble de programmation branché, puis ",
          h("b", {}, "Lire le poste"), ". Le PC link s'ouvre tout seul."),
        h("p", {}, "Ou ouvrez une image : lecture du PC link, partition " +
          "de stockage, ou sauvegarde complète de 4 Mo."),
        serial ? null : h("p", {class: "warnbox"}, "Ce navigateur n'a pas " +
          "Web Serial : l'accès au poste demande Chrome, Edge ou Opera sur " +
          "ordinateur. Les fichiers s'ouvrent quand même."),
        h("p", {class: "hint"}, "Rien ne quitte votre ordinateur : la page " +
          "tourne entièrement dans le navigateur."));
}

// ------------------------------------------------------------ channels

/* The kind of tone, then its value, for one side of an FM channel */
function toneSelect(c, which) {
    const i = c.index;
    const ctcss = which === "tx" ? c.txTone : c.rxTone;
    const dcs = which === "tx" ? c.txDcs : c.rxDcs;
    const changed = () => { touch(); refreshRow(i); };
    const kind = h("select", {title: which.toUpperCase() + " : type",
        onchange: (e) => {
            const v = e.target.value;
            if (v === "CTCSS") cp.setTone(i, which, C.TONES.indexOf(88.5));
            else cp.setDcs(i, which, v && (dcs.slice(0, 3) || "023") + v);
            changed();
        }},
        [["", "—"], ["CTCSS", "CTCSS"], ["N", "DCS N"], ["I", "DCS I"]].map(
            ([v, t]) => h("option", {value: v}, t)));
    kind.value = ctcss >= 0 ? "CTCSS" : dcs.slice(3);
    if (!kind.value) return kind;
    const value = h("select", {title: which.toUpperCase() + " : valeur",
        onchange: (e) => {
            if (ctcss >= 0) cp.setTone(i, which, Number(e.target.value));
            else cp.setDcs(i, which, e.target.value + dcs.slice(3));
            changed();
        }},
        ctcss >= 0
            ? C.TONES.map((t, k) => h("option", {value: k}, t.toFixed(1)))
            : C.DCS_CODES.map((t) => h("option", {value: t}, t)));
    value.value = ctcss >= 0 ? String(ctcss) : dcs.slice(0, 3);
    return [kind, value];
}

function modeSelect(value, onchange) {
    const s = h("select", {onchange: (e) => onchange(e.target.value)},
                C.MODE_LIST.map((m) => h("option", {value: m},
                                         C.MODE_LABEL[m])));
    s.value = value;
    return s;
}

/* The Duplex choice of a channel, where its frequencies alone do not
 * tell it: "TX" picked before a TX frequency is typed, or for a narrow
 * split. slot -> {cp, rx, tx, dup}, void once the frequencies differ. */
const dupPicked = new Map();

function pickDup(i, rx, tx, dup) {
    cp.setFreqs(i, rx, tx);
    dupPicked.set(i, {cp, rx, tx, dup});
}

/* How to show the TX frequency: "" (simplex), "+", "-" or "split". */
function dupOf(i, c) {
    const p = dupPicked.get(i);
    if (p && p.cp === cp && p.rx === c.rx && p.tx === c.tx) return p.dup;
    if (c.tx === c.rx) return "";
    // A wide split reads better as the TX frequency
    if (Math.abs(c.tx - c.rx) > 20e6) return "split";
    return c.tx > c.rx ? "+" : "-";
}

function channelRow(i) {
    const c = cp.channel(i);
    const sel = i === selected;
    const tr = h("tr", {class: (sel ? "sel " : "") + (c ? "" : "unused"),
                        "data-i": i});
    tr.addEventListener("click", (e) => {
        if (selected === i) return;
        const old = document.querySelector("tr.sel");
        if (old) old.classList.remove("sel");
        tr.classList.add("sel");
        selected = i;
        renderDetail();
    });
    if (!c) {
        tr.append(h("td", {class: "num"}, i + 1),
                  h("td", {colspan: 12}, h("button", {class: "small",
                      onclick: (e) => { e.stopPropagation(); newChannel(i); }},
                      "+ créer")));
        return tr;
    }
    const upd = (fn) => (e) => {
        try {
            fn(e);
            e.target.classList.remove("bad");
            touch();
            refreshRow(i);
            if (selected === i) renderDetail();
        } catch (err) {
            e.target.classList.add("bad");
            log("canal " + (i + 1) + " : " + err.message);
        }
    };
    const dup = dupOf(i, c), off = Math.abs(c.tx - c.rx);
    const offText = dup === "split" ? mhzText(c.tx)
        : dup ? mhzText(off) : "";
    const dupBox = h("select", {disabled: c.roam >= 0, onchange: (e) => {
        const d = e.target.value;
        upd(() => {
            let tx = c.rx;
            if (d === "+") tx = c.rx + (off || 600000);
            else if (d === "-")
                tx = c.rx - (off && off < c.rx ? off : 600000);
            else if (d === "split") tx = c.tx;
            pickDup(i, c.rx, tx, d);
        })(e);
        if (d !== "split") return;
        // The TX frequency is what comes next
        const f = document.querySelector('tr[data-i="' + i + '"] .w-tx');
        if (f) { f.focus(); f.select(); }
    }}, h("option", {value: ""}, "simplex"), h("option", {value: "+"}, "+"),
        h("option", {value: "-"}, "−"), h("option", {value: "split"}, "TX"));
    dupBox.value = dup;
    const fm = c.mode === "FM";
    tr.append(
        h("td", {class: "num"}, dragHandle(tr, i),
          h("input", {class: "w-num", value: i + 1, inputmode: "numeric",
                      title: "Numéro du canal : tapez-en un autre pour " +
                          "le déplacer",
                      onfocus: (e) => e.target.select(),
                      onchange: (e) => {
                          const t = e.target.value;
                          e.target.value = i + 1;
                          renumber(i, t);
                      }})),
        h("td", {}, h("input", {class: "w-name", value: c.name,
                                maxlength: 16,
                                onchange: upd((e) =>
                                    cp.setName(i, e.target.value))})),
        h("td", {}, h("input", {class: "w-freq", value: mhzText(c.rx),
            // The bank it follows gives its frequencies
            disabled: c.roam >= 0,
            onchange: upd((e) => {
                const rx = parseMhz(e.target.value);
                if (!(rx > 0)) throw new Error("fréquence invalide");
                if (dup === "split") pickDup(i, rx, c.tx, dup);
                else cp.setFreqs(i, rx, rx + c.tx - c.rx);
            })})),
        h("td", {}, dupBox),
        h("td", {}, dup ? h("input", {class: "w-freq w-tx", value: offText,
            disabled: c.roam >= 0,
            title: dup === "split" ? "Fréquence d'émission (MHz)"
                : "Décalage (MHz)",
            onchange: upd((e) => {
                const v = parseMhz(e.target.value);
                if (dup === "split") {
                    if (!(v > 0)) throw new Error("fréquence TX invalide");
                    pickDup(i, c.rx, v, dup);
                    return;
                }
                if (!(v >= 0)) throw new Error("valeur invalide");
                cp.setFreqs(i, c.rx,
                            Math.max(0, dup === "+" ? c.rx + v : c.rx - v));
            })}) : ""),
        h("td", {}, modeSelect(c.mode, (v) => {
            cp.setMode(i, v); touch(); refreshRow(i); renderDetail();
        })),
        h("td", {}, fm ? (() => {
            const s = h("select", {onchange: upd((e) =>
                cp.setBandwidth(i, Number(e.target.value)))},
                h("option", {value: "1"}, "25 kHz"),
                h("option", {value: "0"}, "12,5 kHz"),
                h("option", {value: "2"}, "6,25 kHz"));
            s.value = String(c.bw);
            return s;
        })() : ""),
        h("td", {}, h("input", {class: "w-sm", type: "number", min: 0,
                                max: 5, step: 0.5, value: c.power / 1000,
            onchange: upd((e) => {
                const w = parseFloat(e.target.value);
                if (!(w >= 0 && w <= 5)) throw new Error("puissance 0-5 W");
                cp.setPower(i, Math.round(w * 1000));
            })}), " W"),
        h("td", {}, fm ? toneSelect(c, "rx") : ""),
        h("td", {}, fm ? toneSelect(c, "tx") : ""),
        h("td", {}, (() => {
            const s = h("select", {onchange: upd((e) =>
                cp.setIdentity(i, Number(e.target.value)))},
                h("option", {value: 0}, "défaut"),
                [...Array(C.ID_MAX).keys()].map((k) =>
                    h("option", {value: k + 1}, identityName(k))));
            s.value = c.identity;
            return s;
        })()),
        h("td", {}, h("input", {type: "checkbox", checked: c.skip === "S",
                                title: "Exclu du scan mémoire et du spectre",
                                onchange: upd((e) =>
                                    cp.setSkip(i, e.target.checked))})),
        h("td", {}, bankPicker(i, c)),
    );
    return tr;
}

function identityName(k) {
    if (!cp.ids) return String(k + 1);
    const o = k * 48;
    if (cp.ids[o + 26] !== 1) return (k + 1) + " (vide)";
    let t = "";
    for (let j = 0; j < 12 && cp.ids[o + j]; j++)
        t += String.fromCharCode(cp.ids[o + j]);
    return (k + 1) + " " + t.trim();
}

function refreshRow(i) {
    if (i < 0) return;
    const old = document.querySelector('tr[data-i="' + i + '"]');
    if (!old) return;
    const focused = document.activeElement;
    const tdIndex = focused && old.contains(focused)
        ? [...old.children].indexOf(focused.closest("td")) : -1;
    const row = channelRow(i);
    old.replaceWith(row);
    if (tdIndex >= 0) {
        const f = row.children[tdIndex] &&
            row.children[tdIndex].querySelector("input,select");
        if (f) f.focus();
    }
}

function newChannel(i) {
    let rx = 145500000;
    for (let k = i - 1; k >= 0; k--) {
        const c = cp.channel(k);
        if (c) { rx = c.rx; break; }
    }
    cp.create(i, rx);
    selected = i;
    touch();
    showChannels();
}

/* Draw the channels again without losing the place: the selected row
 * stays in sight. from: the slot it was in, to keep it at the same
 * height on the screen while the others move around it. */
function showChannels(from) {
    const top = (w, i) => {
        const r = w && w.querySelector('tr[data-i="' + i + '"]');
        return r ? r.getBoundingClientRect().top -
            w.getBoundingClientRect().top : null;
    };
    const old = document.querySelector(".tablewrap");
    const y = window.scrollY;
    const sy = old ? old.scrollTop : 0, sx = old ? old.scrollLeft : 0;
    let was = from === undefined ? null : top(old, from);
    if (was !== null && (was < 0 || was > old.clientHeight)) was = null;
    render();
    renderDetail();
    const w = document.querySelector(".tablewrap");
    if (!w) return;
    w.scrollTop = sy;
    w.scrollLeft = sx;
    let now = top(w, selected);
    if (now !== null) {
        if (was !== null) w.scrollTop += now - was;
        now = top(w, selected);
        const head = w.querySelector("thead").offsetHeight;
        const row = w.querySelector("tr.sel").offsetHeight;
        if (now < head) w.scrollTop -= head - now;
        else if (now + row > w.clientHeight)
            w.scrollTop += now + row - w.clientHeight;
    }
    window.scrollTo(window.scrollX, y);
}

// -- channel numbers

/* A typed channel number as a slot, -1 when there is no such number. */
function parseSlot(text) {
    const n = /^\s*\d+\s*$/.test(text) ? Number(text) : 0;
    return n >= 1 && n <= C.CH_MAX ? n - 1 : -1;
}

function channelTitle(i) {
    const c = cp.channel(i);
    return (i + 1) + " (" + (c.name || mhzText(c.rx) + " MHz") + ")";
}

/* What shifting channels dst..end does, "" when dst is free. */
function shiftText(dst, end) {
    if (dst === end) return "";
    const by = end > dst ? "+1" : "−1";
    const last = end > dst ? end - 1 : end + 1;
    if (last === dst) return "le canal " + (dst + 1) + " passe au n° " +
        (end + 1);
    return "les canaux " + (Math.min(dst, last) + 1) + " à " +
        (Math.max(dst, last) + 1) + " changent de numéro (" + by + ")";
}

function moveChannel(src, dst, from) {
    cp.move(src, dst);
    selected = dst;
    touch();
    showChannels(from);
}

/* The number of channel i typed over: a taken number asks first. */
async function renumber(i, text) {
    const j = parseSlot(text);
    if (j === i) return;
    if (j < 0) {
        await tell("Numéro invalide", h("p", {}, "Entrez un numéro de 1 à " +
                                        C.CH_MAX + "."));
        return;
    }
    if (cp.used(j)) {
        const end = cp.freeFrom(j, j < i ? 1 : -1, i);
        const how = await choose("Le numéro " + (j + 1) + " est pris",
            h("div", {},
              h("p", {}, "Canal " + channelTitle(j) + "."),
              h("p", {}, h("b", {}, "Insérer"), " : " + shiftText(j, end) +
                "."),
              h("p", {}, h("b", {}, "Échanger"), " : les canaux " + (i + 1) +
                " et " + (j + 1) + " échangent leurs numéros.")),
            [{key: null, label: "Annuler"}, {key: "swap", label: "Échanger"},
             {key: "insert", label: "Insérer", primary: true}]);
        if (!how) return;
        if (how === "swap") {
            cp.swap(i, j);
            selected = j;
            touch();
            showChannels(i);
            return;
        }
    }
    moveChannel(i, j, i);
}

/* A new channel at a chosen number. */
async function addChannelAt() {
    const free = freeSlot(selected >= 0 ? selected + 1 : 0);
    if (free < 0) { noRoom(); return; }
    const note = h("p", {class: "hint"});
    const num = h("input", {class: "w-num", id: "new-num", value: free + 1,
                            inputmode: "numeric"});
    const check = () => {
        const j = parseSlot(num.value);
        num.classList.toggle("bad", j < 0);
        note.textContent = j < 0 ? "Un numéro de 1 à " + C.CH_MAX + "."
            : !cp.used(j) ? "Emplacement libre."
            : "Pris par le canal " + channelTitle(j) + ". Insérer : " +
              shiftText(j, cp.roomAt(j)) + ".";
    };
    num.addEventListener("input", check);
    num.addEventListener("keydown", (e) => {
        if (e.key !== "Enter") return;
        e.preventDefault();
        $("dlg-menu").querySelector("button.primary").click();
    });
    check();
    const done = ask("Nouveau canal", h("div", {},
        h("label", {}, "Numéro : ", num), note), "Créer");
    num.focus();
    num.select();
    if (!await done) return;
    const j = parseSlot(num.value);
    if (j < 0) return;
    cp.makeRoom(j);
    newChannel(j);
}

// -- drag and drop

let drag = null;            // {src, dst, end}: the drop as it would be

function dragHandle(tr, i) {
    return h("span", {class: "grip", draggable: "true",
        title: "Glisser pour déplacer le canal",
        ondragstart: (e) => {
            drag = {src: i, dst: -1};
            e.dataTransfer.effectAllowed = "move";
            e.dataTransfer.setData("text/plain", String(i + 1));
            e.dataTransfer.setDragImage(tr, 10, 10);
            tr.classList.add("dragged");
        },
        ondragend: () => {
            tr.classList.remove("dragged");
            clearDrop();
            drag = null;
        }}, "⠿");
}

function clearDrop() {
    for (const r of document.querySelectorAll(".drop-before, .drop-after"))
        r.classList.remove("drop-before", "drop-after");
    const tip = $("drop-tip");
    if (tip) tip.remove();
    if (drag) drag.dst = -1;
}

/* The slot for a drop on the upper or lower half of row r: the free
 * slot on that side when there is one, so that nothing else moves,
 * else between the two channels. */
function dropSlot(src, r, after) {
    if (r === src) return src;
    if (!cp.used(r)) return r;
    const side = after ? r + 1 : r - 1;
    if (side === src) return src;
    if (side >= 0 && side < C.CH_MAX && !cp.used(side)) return side;
    const gap = after ? r + 1 : r;
    return src < gap ? gap - 1 : gap;
}

function dragOver(e) {
    if (!drag) return;
    // Near the top or the bottom the list scrolls (this event repeats
    // while the mouse stays there)
    const w = e.currentTarget, view = w.getBoundingClientRect();
    if (e.clientY < view.top + 45) w.scrollTop -= 25;
    else if (e.clientY > view.bottom - 45) w.scrollTop += 25;
    const tr = e.target.closest && e.target.closest("tr[data-i]");
    if (!tr) { clearDrop(); return; }
    e.preventDefault();
    e.dataTransfer.dropEffect = "move";
    const r = Number(tr.dataset.i), box = tr.getBoundingClientRect();
    const after = e.clientY > box.top + box.height / 2;
    clearDrop();
    const dst = dropSlot(drag.src, r, after);
    if (dst === drag.src) return;
    drag.dst = dst;
    tr.classList.add(after ? "drop-after" : "drop-before");
    const shifts = shiftText(dst, cp.freeFrom(dst, dst < drag.src ? 1 : -1,
                                              drag.src));
    document.body.append(h("div", {id: "drop-tip",
        style: "left:" + (e.clientX + 16) + "px;top:" + (e.clientY + 14) +
            "px"}, "→ n° " + (dst + 1) + (shifts ? " · " + shifts : "")));
}

function dropRow(e) {
    if (!drag) return;
    e.preventDefault();
    const {src, dst} = drag;
    clearDrop();
    drag = null;
    if (dst >= 0) moveChannel(src, dst);
}

function channelsPage() {
    const wrap = h("div", {});
    const tools = h("div", {class: "grp", style: "margin-bottom:10px"},
        h("label", {}, h("input", {type: "checkbox", checked: showEmpty,
            onchange: (e) => { showEmpty = e.target.checked;
                               showChannels(selected); }}),
          " Afficher les emplacements vides"),
        h("div", {class: "sep"}),
        h("button", {onclick: () => moveSel(-1)}, "↑ Monter"),
        h("button", {onclick: () => moveSel(1)}, "↓ Descendre"),
        h("button", {onclick: dupSel}, "Dupliquer"),
        h("button", {class: "danger", onclick: delSel}, "Supprimer"),
        h("button", {onclick: addChannel}, "+ Nouveau canal"),
        h("button", {onclick: addChannelAt,
                     title: "Créer un canal au numéro de votre choix"},
          "+ Nouveau au n°…"));
    const table = h("table", {},
        h("thead", {}, h("tr", {}, ["#", "Nom", "RX (MHz)", "Duplex",
            "Décalage / TX", "Mode", "Largeur", "Puissance", "Tone RX",
            "Tone TX", "Identité", "Skip", "Banques"].map((t) =>
                h("th", {}, t)))));
    const body = h("tbody", {});
    for (let i = 0; i < C.CH_MAX; i++)
        if (showEmpty || cp.used(i) || i === selected)
            body.append(channelRow(i));
    table.append(body);
    wrap.append(h("div", {class: "card"}, tools,
                  h("div", {class: "tablewrap", ondragover: dragOver,
                            ondrop: dropRow}, table)),
                h("div", {id: "detail"}));
    setTimeout(renderDetail, 0);
    return wrap;
}

function moveSel(d) {
    if (selected < 0) return;
    const j = selected + d;
    if (j < 0 || j >= C.CH_MAX) return;
    const from = selected;
    cp.swap(from, j);
    selected = j;
    touch();
    showChannels(from);
}

function noRoom() {
    tell("Plus de place", h("p", {}, "Les " + C.CH_MAX +
                            " canaux sont pris."));
}

function freeSlot(from) {
    for (let k = from; k < C.CH_MAX; k++) if (!cp.used(k)) return k;
    for (let k = 0; k < from; k++) if (!cp.used(k)) return k;
    return -1;
}

function dupSel() {
    if (selected < 0 || !cp.used(selected)) return;
    const k = freeSlot(selected + 1);
    if (k < 0) { noRoom(); return; }
    cp.copy(selected, k);
    selected = k;
    touch();
    showChannels();
}

function addChannel() {
    const k = freeSlot(selected >= 0 ? selected + 1 : 0);
    if (k < 0) { noRoom(); return; }
    newChannel(k);
}

async function delSel() {
    if (selected < 0 || !cp.used(selected)) return;
    const c = cp.channel(selected);
    if (!await ask("Supprimer le canal " + (selected + 1) + " ?",
                   h("p", {}, c.name || mhzText(c.rx) + " MHz"), "Supprimer"))
        return;
    cp.remove(selected);
    touch();
    showChannels(selected);
}

/* The digital fields of the selected channel, for its mode. */
// ------------------------------------------------------------ name lists

/* Records of a table that are in use: [{n (1-based), label}]. */
function tableNames(key) {
    const t = C.TABLES.find((x) => x.key === key);
    const buf = cp && cp.area(t.area);
    const out = [];
    if (!buf || !t.cols(0).every((f) => f.fits(buf))) return out;
    for (let r = 0; r < t.count; r++) {
        const f = {};
        for (const c of t.cols(r)) f[c.key] = c.get(buf);
        if (key === "dmr_contacts") {
            if (!f.id) continue;
            out.push({n: r + 1, id: f.id, label: (f.name || "sans nom") +
                      " · " + (f.priv ? "privé " : "TG ") + f.id});
        } else if (key === "tetra_groups") {
            if (!f.gssi) continue;
            out.push({n: r + 1, id: f.gssi, label: (f.name || "sans nom") +
                      " · " + f.gssi});
        } else {
            if (!f.name) continue;
            out.push({n: r + 1, label: f.name});
        }
    }
    return out;
}

/* A button opening a list of checkboxes. items [{value, label}],
 * chosen: Set of values; onchange(Set). newItem(label) when given lets
 * a new entry be typed (for banks). */
function multiSelect(source, chosen, onchange, opts) {
    opts = opts || {};
    const fresh = () => typeof source === "function" ? source() : source;
    let items = fresh();
    const btn = h("button", {class: "ms", type: "button"});
    const show = () => {
        const labels = items.filter((it) => chosen.has(it.value))
            .map((it) => it.short || it.label);
        btn.textContent = labels.length ? labels.join(", ")
            : (opts.empty || "aucune");
        btn.title = btn.textContent;
    };
    show();
    btn.addEventListener("click", (e) => {
        e.stopPropagation();
        closePopups();
        items = fresh();
        const pop = h("div", {class: "popup"});
        pop.addEventListener("click", (ev) => ev.stopPropagation());
        const list = h("div", {class: "popup-list"});
        const draw = () => {
            list.innerHTML = "";
            if (!items.length)
                list.append(h("div", {class: "hint"}, opts.none || "Rien à choisir."));
            for (const it of items)
                list.append(h("label", {}, h("input", {type: "checkbox",
                    checked: chosen.has(it.value), onchange: (ev) => {
                        if (ev.target.checked) chosen.add(it.value);
                        else chosen.delete(it.value);
                        try { onchange(chosen); } catch (err) {
                            log(err.message);
                        }
                        show();
                    }}), " ", it.label));
        };
        draw();
        pop.append(list);
        if (opts.newItem) {
            const inp = h("input", {placeholder: "nouvelle banque",
                                    maxlength: 10});
            const add = () => {
                const v = inp.value.trim();
                if (!v) return;
                try {
                    const it = opts.newItem(v);
                    if (!items.some((x) => x.value === it.value)) items.push(it);
                    chosen.add(it.value);
                    onchange(chosen);
                } catch (err) { log(err.message); }
                inp.value = "";
                draw();
                show();
            };
            inp.addEventListener("keydown", (ev) => {
                if (ev.key === "Enter") add();
            });
            pop.append(h("div", {class: "popup-new"}, inp,
                         h("button", {class: "small", onclick: add}, "+")));
        }
        const r = btn.getBoundingClientRect();
        pop.style.left = Math.min(r.left + window.scrollX,
                                  window.innerWidth - 260) + "px";
        pop.style.top = (r.bottom + window.scrollY + 2) + "px";
        document.body.append(pop);
    });
    return btn;
}

function closePopups() {
    for (const p of document.querySelectorAll(".popup")) p.remove();
}
document.addEventListener("click", closePopups);

function bankPicker(i, c) {
    const chosen = new Set(c.banks ? c.banks.split(";") : []);
    return multiSelect(() => cp.bankLabels().map((l) =>
        ({value: l, label: l})), chosen, (set) => {
        cp.setBanks(i, [...set].join(";"));
        touch();
    }, {empty: "—", none: "Aucune banque : créez-en une ci-dessous.",
        newItem: (label) => {
            cp.bankSlot(label);
            return {value: label.slice(0, 10), label: label.slice(0, 10)};
        }});
}

/* The digital fields of the selected channel, for its mode. */
function renderDetail() {
    const box = $("detail");
    if (!box) return;
    box.innerHTML = "";
    if (selected < 0 || !cp.used(selected)) return;
    const i = selected, c = cp.channel(i);
    const form = h("div", {class: "form"});
    const row = (label, input) => form.append(h("label", {}, label), input);
    if (C.ROAM_CHAN_MODES.includes(C.OPEN_MODES[c.mode])) {
        const banks = cp.bankList();
        const s = h("select", {title: "Le canal suit les canaux de cette " +
                "banque et garde son nom, son filtre et sa puissance",
            onchange: (e) => {
                const slot = Number(e.target.value);
                if (!cp.setRoam(i, slot)) {
                    log("canal " + (i + 1) + " : aucun canal " +
                        C.MODE_LABEL[c.mode] + " dans cette banque");
                    e.target.value = c.roam;
                    return;
                }
                touch();
                refreshRow(i);
                renderDetail();
            }}, h("option", {value: -1}, "Non"),
            banks.map((b) => h("option", {value: b.slot}, b.label)));
        if (c.roam >= 0 && !banks.some((b) => b.slot === c.roam))
            s.append(h("option", {value: c.roam}, "(banque supprimée)"));
        s.value = c.roam;
        row("Roaming sur la banque", s);
    }
    if (c.mode === "M17") {
        row("CAN", numInput(c.can, 0, 15, (v) => cp.setCan(i, v)));
        const s = h("select", {onchange: (e) => {
            cp.setModule(i, e.target.value); touch(); }},
            h("option", {value: ""}, "tous"),
            [..."ABCDEFGHIJKLMNOPQRSTUVWXYZ"].map((l) =>
                h("option", {value: l}, l)));
        s.value = c.module;
        row("Module (réflecteur)", s);
    }
    if (c.mode === "DMR" && cp.hasDv()) {
        const f = C.dmrFlagsGet(cp.ch, i);
        const set = (cc, ts, priv) => {
            C.dmrFlagsSet(cp.ch, i, cc, ts, priv); touch(); renderDetail();
        };
        row("Code couleur", numInput(f.cc, 0, 15,
                                     (v) => set(v, f.ts, f.priv)));
        row("Timeslot", selectOf(["1", "2"], f.ts - 1,
                                 (k) => set(f.cc, k + 1, f.priv)));
        row("Appel", selectOf(["Groupe", "Privé"], f.priv ? 1 : 0,
                              (k) => set(f.cc, f.ts, k === 1)));
    }
    for (const [f, modes] of C.channelFields(i)) {
        if (!modes.includes(c.mode) || !f.fits(cp.ch)) continue;
        if (f.key === "dmr_tg") row(f.label, tgPicker(f));
        else if (f.key === "dmr_list")
            row(f.label, namedSelect(f, tableNames("dmr_lists"), "Aucune"));
        else row(f.label, fieldInput(f, cp.ch));
    }
    if (c.mode === "T") {
        const lists = tableNames("tetra_lists");
        const s = h("select", {onchange: (e) => {
            C.tetraListSet(cp.ch, i, Number(e.target.value)); touch(); }},
            h("option", {value: 0}, "Tout écouter"),
            [...Array(C.TETRA_LIST_MAX).keys()].map((k) => {
                const it = lists.find((x) => x.n === k + 1);
                return h("option", {value: k + 1}, (k + 1) + " · " +
                         (it ? it.label : "(vide)"));
            }));
        s.value = C.tetraListGet(cp.ch, i);
        row("Liste de groupes", s);
        row("Un seul GSSI (0 = la liste)",
            numInput(c.gssi, 0, 16777215, (v) => C.gssiSet(cp.ch, i, v)));
    }
    if (!form.children.length)
        form.append(h("span", {class: "hint"},
                      "Pas de réglage numérique pour ce mode."));
    box.append(h("div", {class: "card"},
        h("h2", {}, "Canal " + (i + 1) + " · " + (c.name || "sans nom") +
          " ", h("span", {class: "pill"}, C.MODE_LABEL[c.mode])), form,
        h("p", {class: "hint"}, "Seuls les champs du mode " +
          C.MODE_LABEL[c.mode] + " sont montrés ; ceux des autres modes " +
          "gardent leur valeur.")));
}

/* DMR TG: one of the 32 codeplug contacts, or any ID. */
function tgPicker(f) {
    const contacts = tableNames("dmr_contacts");
    const cur = f.get(cp.ch);
    const num = h("input", {type: "number", min: 0, max: f.hi, value: cur,
                            class: "w-md"});
    const sel = h("select", {},
        h("option", {value: "other"}, "Autre ID"),
        contacts.map((c) => h("option", {value: c.id}, c.label)));
    sel.value = contacts.some((c) => c.id === cur) ? cur : "other";
    const put = (v) => {
        try { if (f.set(cp.ch, v)) touch(); num.classList.remove("bad"); }
        catch (e) { num.classList.add("bad"); log(e.message); }
    };
    sel.addEventListener("change", () => {
        if (sel.value === "other") { num.focus(); return; }
        num.value = sel.value;
        put(Number(sel.value));
    });
    num.addEventListener("change", () => {
        const v = Number(num.value);
        sel.value = contacts.some((c) => c.id === v) ? v : "other";
        put(v);
    });
    return h("span", {}, sel, " ", num);
}

/* A list field (0 = none, k = record k) shown with the record names. */
function namedSelect(f, names, none) {
    const s = h("select", {onchange: (e) => {
        if (f.set(cp.ch, Number(e.target.value))) touch(); }},
        f.options.map((o, k) => {
            if (k === 0) return h("option", {value: 0}, none);
            const it = names.find((x) => x.n === k);
            return h("option", {value: k}, k + " · " +
                     (it ? it.label : "(vide)"));
        }));
    s.value = f.get(cp.ch);
    return s;
}

function numInput(value, lo, hi, set) {
    return h("input", {type: "number", min: lo, max: hi, value: value,
        onchange: (e) => {
            const v = Number(e.target.value);
            if (!Number.isInteger(v) || v < lo || v > hi) {
                e.target.classList.add("bad");
                return;
            }
            e.target.classList.remove("bad");
            set(v);
            touch();
        }});
}

function selectOf(options, value, set) {
    const s = h("select", {onchange: (e) => set(Number(e.target.value))},
                options.map((o, k) => h("option", {value: k}, o)));
    s.value = value;
    return s;
}

/* An input for a Field of buf; after a change, after(f) if given. */
function fieldInput(f, buf, after) {
    const commit = (e, v) => {
        try {
            if (f.set(buf, v)) { touch(); if (after) after(f); }
            e.target.classList.remove("bad");
            e.target.title = "";
        } catch (err) {
            e.target.classList.add("bad");
            e.target.title = err.message;
            log(err.message);
        }
    };
    const v = f.get(buf);
    if (f.kind === "bool")
        return h("input", {type: "checkbox", checked: v,
                           onchange: (e) => commit(e, e.target.checked)});
    if (f.kind === "list") {
        const s = h("select", {onchange: (e) =>
            commit(e, Number(e.target.value))},
            f.options.map((o, k) => h("option", {value: k}, o)));
        s.value = v;
        return s;
    }
    if (f.kind === "int")
        return h("input", {type: "number", min: f.lo, max: f.hi, value: v,
                           class: f.hi > 99999 ? "w-md" : "w-sm",
                           onchange: (e) => commit(e, e.target.value)});
    if (f.kind === "hex" && f.zero !== undefined) {
        // The default in a list, any hexadecimal value typed
        if (!$("dl-zero-" + f.key))
            document.body.append(h("datalist", {id: "dl-zero-" + f.key},
                h("option", {value: f.zero}), h("option", {value: "293"}),
                h("option", {value: "F7E"})));
        return h("input", {value: v, list: "dl-zero-" + f.key, class: "w-lg",
                           title: "Hexadécimal, ou « " + f.zero + " »",
                           onfocus: (e) => { if (e.target.value === f.zero)
                               e.target.select(); },
                           onchange: (e) => commit(e, e.target.value)});
    }
    return h("input", {value: v, maxlength: f.kind === "str" ? f.size : null,
                       class: f.size > 20 ? "w-lg" : "w-md",
                       onchange: (e) => commit(e, e.target.value)});
}

// ------------------------------------------------------------ settings

function settingsPage() {
    const out = h("div", {class: "cols"});
    const ids = cp.identitiesValid();
    const keys = "Ce que fait un appui long sur une touche, sur l'écran " +
        "principal. Le 5 ouvre toujours le spectre.";
    const own = "L'indicatif et le DMR ID sont ceux des identités " +
        "(onglet Identités).";
    for (const [title, fields, hint] of [
        ["Poste", C.radioFields(), ids ? own : null],
        ["Raccourcis clavier", C.keyFields(), keys],
        ["Numérique", C.digitalFields(), ids ? own : null]]) {
        const form = h("div", {class: "form"});
        for (const f of fields) {
            if (!f.fits(cp.img) || (ids && C.OWN_KEYS.includes(f.key)))
                continue;
            form.append(h("label", {}, f.label), fieldInput(f, cp.img));
        }
        if (!form.children.length) continue;
        out.append(h("div", {class: "card"}, h("h2", {}, title), form,
                     hint ? h("p", {class: "hint"}, hint) : null));
    }
    if (!C.radioFields().every((f) => f.fits(cp.img)))
        out.append(h("div", {class: "card hint"}, "Codeplug v" +
            cp.version() + " : certains réglages n'existent qu'à partir " +
            "de la v8. Le firmware récent convertit le codeplug au " +
            "démarrage ; relisez le poste ensuite."));
    return out;
}

// ------------------------------------------------------------ tables

function tablePage(key) {
    const t = C.TABLES.find((x) => x.key === key);
    const buf = cp.area(t.area);
    const card = h("div", {class: "card"}, h("h2", {}, t.title));
    if (!buf || !t.cols(0).every((f) => f.fits(buf))) {
        card.append(h("p", {class: "hint"}, t.area === "img"
            ? "Ce codeplug (v" + cp.version() + ") n'a pas encore cette " +
              "zone. Le firmware récent l'ajoute au démarrage ; relisez " +
              "le poste ensuite."
            : "Le poste n'a pas encore cette zone : elle est créée par le " +
              "firmware récent la première fois que vous l'utilisez dans " +
              "les menus du poste. Relisez ensuite."));
        return card;
    }
    const after = t.area === "sl" && key === "banks"
        ? () => cp.ensureSl()
        : key === "identities" ? () => cp.ownFollowIdentity() : null;
    if (t.extra) {
        const form = h("div", {class: "form", style: "margin-bottom:10px"});
        for (const f of t.extra())
            form.append(h("label", {}, f.label), fieldInput(f, buf, after));
        card.append(form);
    }
    // Masks pick records of another table, by name
    const maskOf = {dmr_lists: "dmr_contacts", tetra_lists: "tetra_groups"};
    const head = t.cols(0).map((f) => h("th", {}, f.label.replace(
        / \([0-9;]+\)$/, "")));
    const body = h("tbody", {});
    for (let r = 0; r < t.count; r++)
        body.append(h("tr", {}, h("td", {class: "num"}, r + 1),
                      t.cols(r).map((f) => h("td", {},
                          f.kind === "mask" && maskOf[key]
                              ? maskPicker(f, buf, maskOf[key])
                              : fieldInput(f, buf, after)))));
    card.append(h("div", {class: "tablewrap"},
                  h("table", {}, h("thead", {}, h("tr", {}, h("th", {}, "#"),
                                                  head)), body)));
    const hints = {
        dmr_contacts: "32 contacts du codeplug : ce sont les TG et appels " +
            "privés que les canaux et le quick menu proposent. La base " +
            "complète est dans l'onglet Base de contacts.",
        dmr_lists: "Cochez les contacts de chaque liste.",
        tetra_lists: "Cochez les groupes de chaque liste.",
        identities: "Une identité regroupe indicatif et ID de chaque mode ; " +
            "chaque canal choisit la sienne (colonne Identité). Un champ " +
            "vide (ou 0) est pris dans l'identité par défaut.",
        ranges: "Fréquences en Hz, par exemple 144000000.",
    };
    if (hints[key]) card.append(h("p", {class: "hint"}, hints[key]));
    return card;
}

function maskPicker(f, buf, of) {
    const names = tableNames(of);
    const chosen = new Set(String(f.get(buf)).split(";").filter((x) => x)
                               .map(Number));
    const items = [];
    for (let n = 1; n <= f.width; n++) {
        const it = names.find((x) => x.n === n);
        if (it || chosen.has(n))
            items.push({value: n, label: n + " · " +
                        (it ? it.label : "(vide)"),
                        short: it ? it.label.split(" · ")[0] : String(n)});
    }
    return multiSelect(items, chosen, (set) => {
        if (f.set(buf, [...set].sort((a, b) => a - b).join(";"))) touch();
    }, {empty: "aucun", none: "Remplissez d'abord la table des " +
        (of === "dmr_contacts" ? "contacts DMR." : "groupes TETRA.")});
}

// ------------------------------------------------------------ later

// ------------------------------------------------------------ contacts DB

const DB_PAGE = 100;
let dbFilter = "";
let dbMode = -1;

function contactsDbPage() {
    const card = h("div", {class: "card"}, h("h2", {}, "Base de contacts"));
    if (!db) {
        card.append(h("p", {}, "La base complète (jusqu'à " +
            C.ContactsDb.capacity().toLocaleString("fr") + " contacts, " +
            "tous modes) n'est pas chargée."),
            h("p", {}, h("button", {class: "primary", onclick: readRadio},
                         "Lire le poste…"), " ",
              h("button", {onclick: () => $("f-dbcsv").click()},
                "Importer un CSV…"), " ",
              h("button", {onclick: () => { db = new C.ContactsDb([]);
                                            dbDirty = true; render(); }},
                "Base vide")),
            h("p", {class: "hint"}, "CSV au format « Digital Contact List » " +
              "d'AnyTone (Radio ID, Callsign, Name, City, Call Type, " +
              "Call Alert), avec une colonne Mode facultative (DMR, NXDN, " +
              "DPMR, YSF, DSTAR, M17, TETRA). Exemple : l'export de " +
              "radioid.net."));
        return card;
    }
    const q = dbFilter.toLowerCase();
    const rows = db.list.filter((c) => (dbMode < 0 || c.mode === dbMode) &&
        (!q || String(c.id).includes(q) || c.call.toLowerCase().includes(q) ||
         c.name.toLowerCase().includes(q) || c.city.toLowerCase().includes(q)));
    const pages = Math.max(1, Math.ceil(rows.length / DB_PAGE));
    dbPage = Math.min(dbPage, pages - 1);
    const search = h("input", {placeholder: "Rechercher ID, indicatif, nom, " +
                               "ville", value: dbFilter, class: "w-lg",
                               style: "border-color:var(--line)"});
    search.addEventListener("input", () => {
        dbFilter = search.value; dbPage = 0;
        const pos = search.selectionStart;
        render();
        const s = document.querySelector("#dbsearch");
        if (s) { s.focus(); s.setSelectionRange(pos, pos); }
    });
    search.id = "dbsearch";
    const modeSel = h("select", {style: "border-color:var(--line)",
        onchange: (e) => { dbMode = Number(e.target.value); dbPage = 0;
                           render(); }},
        h("option", {value: -1}, "Tous les modes"),
        C.DB_MODES.map((m, k) => h("option", {value: k}, dbModeLabel(k))));
    modeSel.value = dbMode;
    const full = db.list.length > C.ContactsDb.capacity();
    card.append(h("div", {class: "grp", style: "margin-bottom:10px;" +
                          "flex-wrap:wrap"},
        search, modeSel,
        h("button", {onclick: addContact}, "+ Ajouter"),
        h("button", {onclick: () => $("f-dbcsv").click()}, "Importer CSV…"),
        h("button", {onclick: () => download("c62_contacts_" + stamp() +
                                             ".csv", db.toCsv(), "text/csv")},
          "Exporter CSV"),
        h("span", {class: full ? "dirty" : "hint"},
          db.list.length.toLocaleString("fr") + " / " +
          C.ContactsDb.capacity().toLocaleString("fr") + " contacts" +
          (dbDirty ? " · modifiée" : ""))));
    const body = h("tbody", {});
    for (const c of rows.slice(dbPage * DB_PAGE, (dbPage + 1) * DB_PAGE))
        body.append(contactRow(c));
    card.append(h("div", {class: "tablewrap"}, h("table", {},
        h("thead", {}, h("tr", {}, ["Mode", "ID", "Indicatif", "Nom",
            "Ville", "Groupe", "Alerte", ""].map((t) => h("th", {}, t)))),
        body)));
    card.append(h("div", {class: "grp", style: "margin-top:8px"},
        h("button", {disabled: dbPage === 0, onclick: () => {
            dbPage--; render(); }}, "‹"),
        h("span", {class: "hint"}, "page " + (dbPage + 1) + " / " + pages +
          " · " + rows.length.toLocaleString("fr") + " résultats"),
        h("button", {disabled: dbPage >= pages - 1, onclick: () => {
            dbPage++; render(); }}, "›")));
    return card;
}

function dbModeLabel(k) {
    const m = C.DB_MODES[k];
    return m === "YSF" ? "C4FM" : m === "DSTAR" ? "D-STAR" :
        m === "DPMR" ? "dPMR" : m;
}

function contactRow(c) {
    const ch = () => { dbDirty = true; idle(); };
    const mode = h("select", {onchange: (e) => {
        c.mode = Number(e.target.value); ch(); }},
        C.DB_MODES.map((m, k) => h("option", {value: k}, dbModeLabel(k))));
    mode.value = c.mode;
    const txt = (key, size, cls) => h("input", {value: c[key], maxlength: size,
        class: cls, onchange: (e) => {
            c[key] = key === "call" ? e.target.value.toUpperCase()
                : e.target.value;
            e.target.value = c[key];
            ch();
        }});
    const flag = (bit) => h("input", {type: "checkbox",
        checked: (c.flags & bit) !== 0, onchange: (e) => {
            c.flags = e.target.checked ? (c.flags | bit) : (c.flags & ~bit);
            ch();
        }});
    return h("tr", {},
        h("td", {}, mode),
        h("td", {}, h("input", {type: "number", min: 0, value: c.id || "",
            class: "w-md", onchange: (e) => {
                const v = Number(e.target.value || 0);
                if (!Number.isInteger(v) || v < 0 || v > 0xFFFFFFFF) {
                    e.target.classList.add("bad"); return;
                }
                e.target.classList.remove("bad");
                c.id = v; ch();
            }})),
        h("td", {}, txt("call", 8, "w-md")),
        h("td", {}, txt("name", 16, "w-name")),
        h("td", {}, txt("city", 12, "w-md")),
        h("td", {}, flag(1)),
        h("td", {}, flag(2)),
        h("td", {}, h("button", {class: "small danger", title: "Supprimer",
            onclick: () => {
                db.list.splice(db.list.indexOf(c), 1);
                dbDirty = true;
                render();
            }}, "✕")));
}

function addContact() {
    db.list.unshift({id: 0, mode: dbMode < 0 ? 0 : dbMode, flags: 0,
                     call: "", name: "", city: ""});
    dbFilter = ""; dbPage = 0;
    dbDirty = true;
    render();
    const first = document.querySelector("#main tbody input[type=number]");
    if (first) first.focus();
}

async function importContactsCsv(file) {
    let r;
    try { r = C.ContactsDb.fromCsv(await file.text()); }
    catch (e) { await tell("Import refusé", h("p", {}, e.message)); return; }
    if (db && db.list.length && !await ask("Importer " + file.name + " ?",
        h("p", {}, r.db.list.length + " contacts remplacent les " +
          db.list.length + " de la base."), "Remplacer")) return;
    db = r.db;
    dbDirty = true;
    dbPage = 0;
    log("importé " + db.list.length + " contacts de " + file.name +
        (r.warnings.length ? " (" + r.warnings.length + " lignes " +
         "ignorées : " + r.warnings.slice(0, 5).join(" ; ") + ")" : ""));
    if (db.list.length > C.ContactsDb.capacity())
        log("attention : plus que la capacité du poste (" +
            C.ContactsDb.capacity() + ")");
    tab = "contactsdb";
    setBusy(false);
    render();
}

// ------------------------------------------------------------ later

// ------------------------------------------------------------ firmware

/* Flashing over the cskburn protocol, radio in burn mode. One link stays
 * open from "Connecter" to the end; the PC link buttons wait meanwhile. */
const fw = {
    files: {},          // zephyr / dsp: {name, data, sha, bad}
    sums: null,         // SHA256SUMS: name -> hash
    io: null, csk: null, info: null,
    backup: false,      // a full backup was read and verified here
    haveBackup: false,  // the user says they have one
    running: "",        // what is running, "" when idle
    cancel: false,
    done: false,
};
const FW_NAMES = {zephyr: "zephyr.bin", dsp: "dsp_firmware.bin"};
const FW_ADDR = {zephyr: 0x0, dsp: 0x100000};

async function sha256(data) {
    if (!(window.crypto && crypto.subtle)) return null;
    const d = await crypto.subtle.digest("SHA-256", data);
    return [...new Uint8Array(d)].map((x) =>
        x.toString(16).padStart(2, "0")).join("");
}

const hex32 = (n) => "0x" + n.toString(16).toUpperCase().padStart(6, "0");
const kib = (n) => (n / 1024).toLocaleString("fr", {maximumFractionDigits: 1}) +
    " Kio";

async function fwPick(list) {
    for (const f of list) {
        const data = new Uint8Array(await f.arrayBuffer());
        if (/sha256sums/i.test(f.name) || /\.sha256$/i.test(f.name)) {
            fw.sums = {};
            for (const line of new TextDecoder().decode(data).split(/\r?\n/)) {
                const m = /^([0-9a-f]{64})\s+\*?(.+)$/i.exec(line.trim());
                if (m) fw.sums[m[2].split("/").pop()] = m[1].toLowerCase();
            }
            log(f.name + " : " + Object.keys(fw.sums).length + " empreintes");
            continue;
        }
        // By name first, then by content
        let kind = Object.keys(FW_NAMES).find((k) => FW_NAMES[k] === f.name);
        if (!kind)
            kind = ["zephyr", "dsp"].find((k) =>
                window.CSK.checkImage(k, data).length === 0);
        if (!kind) {
            await tell("Fichier ignoré", h("p", {}, f.name + " n'est ni " +
                "zephyr.bin ni dsp_firmware.bin."));
            continue;
        }
        fw.files[kind] = {name: f.name, data, sha: await sha256(data),
                          bad: window.CSK.checkImage(kind, data)};
        log(f.name + " : " + data.length + " octets");
    }
    fw.done = false;
    render();
}

/* Problems with the chosen files, empty when they can be written. */
function fwProblems() {
    const out = [];
    const kinds = Object.keys(fw.files);
    if (!kinds.length) out.push("aucun fichier choisi");
    for (const k of kinds) {
        const f = fw.files[k];
        for (const b of f.bad) out.push(f.name + " : " + b);
        if (fw.sums) {
            const want = fw.sums[FW_NAMES[k]] || fw.sums[f.name];
            if (!want) out.push(f.name + " absent de SHA256SUMS");
            else if (f.sha && want !== f.sha)
                out.push(f.name + " ne correspond pas à SHA256SUMS");
        }
    }
    return out;
}

function fwStep(n, title, ...kids) {
    return h("div", {class: "card fw-step"},
        h("h2", {}, n + ". " + title), ...kids);
}

function flashPage() {
    const K = window.CSK;
    const busy = !!fw.running;
    const connected = !!fw.csk;
    const problems = fwProblems();
    const out = h("div", {});

    if (!K || !window.CSK_BURNER) {
        out.append(h("div", {class: "card"}, h("p", {},
            "csk.js ou burner.js manquant : la page est incomplète.")));
        return out;
    }

    // 1. Files
    const pick = h("input", {type: "file", multiple: true, hidden: true,
        accept: ".bin,.txt,SHA256SUMS",
        onchange: (e) => { fwPick([...e.target.files]); e.target.value = ""; }});
    const rows = Object.keys(FW_NAMES).map((k) => {
        const f = fw.files[k];
        let check = "";
        if (f && fw.sums) {
            const want = fw.sums[FW_NAMES[k]] || fw.sums[f.name];
            check = !want ? "absent de SHA256SUMS"
                : want === f.sha ? "✓ SHA256SUMS" : "✗ SHA256SUMS";
        }
        return h("tr", {},
            h("td", {}, h("code", {}, hex32(FW_ADDR[k]))),
            h("td", {}, FW_NAMES[k]),
            h("td", {}, f ? f.name : "—"),
            h("td", {}, f ? kib(f.data.length) : ""),
            h("td", {class: "mono"}, f && f.sha ? f.sha.slice(0, 16) + "…" : ""),
            h("td", {class: f && f.bad.length ? "bad" : ""},
              f ? (f.bad.length ? f.bad.join(", ") : "✓ " + (check || "en-tête"))
                : ""),
            h("td", {}, f && !busy ? h("button", {onclick: () => {
                delete fw.files[k]; render(); }}, "Retirer") : ""));
    });
    out.append(fwStep(1, "Fichiers du firmware",
        h("p", {}, "Choisissez zephyr.bin et dsp_firmware.bin (l'un, l'autre " +
          "ou les deux), et SHA256SUMS s'il accompagne la livraison : les " +
          "empreintes sont alors vérifiées."),
        pick,
        h("button", {disabled: busy, onclick: () => pick.click()},
          "Choisir les fichiers…"),
        h("table", {class: "grid fw-files"},
          h("tr", {}, ["Adresse", "Rôle", "Fichier", "Taille", "SHA-256",
                       "Contrôle", ""].map((t) => h("th", {}, t))), rows),
        fw.sums ? h("p", {class: "hint"}, "SHA256SUMS chargé (" +
            Object.keys(fw.sums).length + " empreintes).") : null));

    // 2. Burn mode and link
    out.append(fwStep(2, "Mode burn et connexion",
        h("ol", {},
          h("li", {}, "Poste éteint, câble de programmation branché."),
          h("li", {}, "Maintenir la touche latérale basse et allumer le poste ; " +
            "relâcher. L'écran reste noir : c'est normal."),
          h("li", {}, "Cliquer sur Connecter, puis choisir le port du câble. " +
            "La page attend le poste jusqu'à une minute.")),
        connected
          ? h("p", {}, "Connecté : flash " + (fw.info.size >> 20) + " Mo (id " +
              hex32(fw.info.id) + "), puce " + fw.info.chip + ".")
          : null,
        h("div", {class: "row"},
          connected ? h("button", {disabled: busy, onclick: fwDisconnect},
                        "Déconnecter")
                    : h("button", {class: "primary", disabled: busy,
                                   onclick: fwConnect}, "Connecter"),
          busy && fw.running !== "Écriture" ? h("button", {onclick: () => {
                fw.cancel = true; }},
                   "Annuler") : null)));

    // 3. Backup
    out.append(fwStep(3, "Sauvegarde complète (4 Mo)",
        h("p", {}, "Avant toute écriture, lisez toute la flash du poste : " +
          "firmware, DSP, codeplug, calibrations, contacts. Comptez environ " +
          "13 minutes. Le fichier est vérifié par MD5 contre le poste puis " +
          "téléchargé ; gardez-le."),
        h("div", {class: "row"},
          h("button", {class: fw.backup ? "" : "primary",
                       disabled: busy || !connected, onclick: fwBackup},
            fw.backup ? "Refaire la sauvegarde" : "Sauvegarder les 4 Mo"),
          fw.backup ? h("span", {class: "ok"}, "✓ sauvegarde vérifiée et " +
                        "téléchargée") : null),
        h("label", {},
          h("input", {type: "checkbox", checked: fw.haveBackup,
                      disabled: busy || fw.backup,
                      onchange: (e) => { fw.haveBackup = e.target.checked;
                                         render(); }}),
          " J'ai déjà une sauvegarde complète de 4 Mo de ce poste")));

    // 4. Write
    const ready = connected && !busy && !problems.length &&
        (fw.backup || fw.haveBackup);
    out.append(fwStep(4, "Écriture",
        h("p", {}, "Seules les adresses 0x000000 (zephyr.bin) et 0x100000 " +
          "(dsp_firmware.bin) sont écrites. Rien n'est jamais écrit à partir " +
          "de 0x2B0000 : codeplug, contacts et réglages du poste restent " +
          "intacts. Chaque image est relue par MD5 après écriture."),
        problems.length && Object.keys(fw.files).length
          ? h("ul", {class: "bad"}, problems.map((p) => h("li", {}, p)))
          : null,
        !(fw.backup || fw.haveBackup)
          ? h("p", {class: "hint"}, "Faites d'abord la sauvegarde (étape 3).")
          : null,
        h("button", {class: "primary danger", disabled: !ready,
                     onclick: fwWrite}, "Flasher le poste…"),
        fw.done ? h("p", {class: "ok"}, "✓ Firmware écrit et vérifié. " +
          "Éteignez le poste puis rallumez-le normalement.") : null));

    out.append(h("details", {class: "card"},
        h("summary", {}, "Équivalent en ligne de commande (cskburn)"),
        h("pre", {}, "cskburn -s /dev/ttyUSB0 -C 6 -b 115200 -v " +
          "--read 0x0:0x400000:backup.bin\n\ncskburn -s /dev/ttyUSB0 -C 6 " +
          "-b 115200 -v --verify-all \\\n    0x100000 dsp_firmware.bin \\\n" +
          "    0x000000 zephyr.bin")));
    return out;
}

/* Runs a step with the link open; errors end in a dialog. */
async function fwRun(what, fn) {
    fw.running = what;
    fw.cancel = false;
    setBusy(true);
    render();
    try {
        await fn();
    } catch (e) {
        if (e.name === "NotFoundError") log("aucun port choisi");
        else {
            log(what + " : " + e.message);
            await tell(what + " : échec", h("p", {}, e.message));
        }
    } finally {
        fw.running = "";
        setBusy(false);
        idle();
        render();
    }
}

function fwConnect() {
    return fwRun("Connexion", async () => {
        fw.io = await openLink();
        try {
            const csk = new window.CSK.Csk(fw.io);
            const burner = Uint8Array.from(atob(window.CSK_BURNER),
                                           (c) => c.charCodeAt(0));
            status("En attente du poste en mode burn…", 0, 1);
            await csk.connect(burner, {
                waitMs: 60000,
                cancelled: () => fw.cancel,
                status: (t) => status(t, 0, 1),
                progress: (i, n) => status("Chargement du chargeur…", i, n),
            });
            const info = await csk.flashInfo();
            info.chip = await csk.chipId();
            if (info.size < window.CSK.FLASH_SIZE)
                throw new Error("flash de " + (info.size >> 10) + " Kio : " +
                                "ce n'est pas un C62");
            fw.csk = csk;
            fw.info = info;
            fw.backup = false;
            fw.done = false;
            log("mode burn : flash " + hex32(info.id) + ", " +
                (info.size >> 20) + " Mo, puce " + info.chip);
        } catch (e) {
            await fwClose();
            throw e;
        }
    });
}

async function fwClose() {
    const io = fw.io;
    fw.io = null;
    fw.csk = null;
    fw.info = null;
    if (io) await io.close();
}

function fwDisconnect() {
    return fwRun("Déconnexion", fwClose);
}

function fwBackup() {
    return fwRun("Sauvegarde", async () => {
        const K = window.CSK;
        const size = fw.info.size;
        const t0 = Date.now();
        const data = await fw.csk.read(0, size, (cur, max) => {
            const s = (Date.now() - t0) / 1000;
            const left = cur ? Math.round(s * (max - cur) / cur / 60) : "?";
            status("Sauvegarde : " + (cur >> 10) + " / " + (max >> 10) +
                   " Kio, encore ~" + left + " min", cur, max);
        }, () => fw.cancel);
        status("Vérification MD5…", 0, 1);
        const want = K.md5(data);
        const got = await fw.csk.md5(0, size);
        if (want !== got)
            throw new Error("la sauvegarde ne correspond pas au poste (MD5 " +
                            want + " lu, " + got + " sur le poste). " +
                            "Recommencez.");
        download("c62_sauvegarde_" + stamp() + "_" + fw.info.chip + ".bin",
                 data);
        fw.backup = true;
        log("sauvegarde de 4 Mo vérifiée, MD5 " + got);
    });
}

async function fwWrite() {
    const K = window.CSK;
    const order = ["dsp", "zephyr"].filter((k) => fw.files[k]);
    const go = await ask("Flasher le poste", h("div", {},
        h("p", {}, "Le poste en mode burn va recevoir :"),
        h("table", {class: "grid"},
          h("tr", {}, ["Adresse", "Fichier", "Taille", "SHA-256"]
            .map((t) => h("th", {}, t))),
          order.map((k) => h("tr", {},
            h("td", {}, h("code", {}, hex32(FW_ADDR[k]))),
            h("td", {}, fw.files[k].name),
            h("td", {}, fw.files[k].data.length + " octets"),
            h("td", {class: "mono"}, fw.files[k].sha || "—")))),
        h("p", {}, "Rien n'est écrit à partir de 0x2B0000. Ne débranchez pas " +
          "le câble et n'éteignez pas le poste pendant l'écriture."),
        h("p", {}, fw.backup ? "Sauvegarde : faite et vérifiée à l'instant."
          : "Sauvegarde : vous indiquez en avoir déjà une.")),
        "Flasher");
    if (!go) return;
    await fwRun("Écriture", async () => {
        for (const k of order) {
            const f = fw.files[k];
            K.checkWrite(FW_ADDR[k], f.data.length);
            log("écriture de " + f.name + " en " + hex32(FW_ADDR[k]));
            const got = await fw.csk.write(FW_ADDR[k], f.data, (cur, max) =>
                status("Écriture de " + f.name + " : " + (cur >> 10) + " / " +
                       (max >> 10) + " Kio", cur, max));
            log(f.name + " vérifié, MD5 " + got);
        }
        fw.done = true;
        await fwClose();
        await tell("Firmware écrit", h("p", {}, "Écriture vérifiée. " +
            "Éteignez le poste puis rallumez-le normalement (sans la touche " +
            "latérale)."));
    });
}

/* Loadable apps (Sonde M20, KISS TNC, POCSAG...): .capp files built in
 * apps/ and installed in the radio's 8 slots over the PC link. */
const apps = {
    slots: null,        // from the radio: info or null, one a slot
    files: [],          // chosen .capp files: {name, data, info, slot}
};

async function appsPick(list) {
    for (const f of list) {
        const data = new Uint8Array(await f.arrayBuffer());
        const info = C.appInfo(data, true);
        if (!info) {
            await tell("Fichier ignoré", h("p", {}, f.name + " n'est pas " +
                "une app OpenRTX (.capp)."));
            continue;
        }
        apps.files = apps.files.filter((x) => x.info.name !== info.name);
        apps.files.push({name: f.name, data, info, slot: -1});
        log(f.name + " : " + info.name + " " + info.version + ", " +
            info.size + " octets");
    }
    appsPlace();
    render();
}

/* A slot for each file: the one holding the same app, else a free one. */
function appsPlace() {
    const used = new Set();
    const slots = apps.slots || [];
    for (const f of apps.files) {
        let s = slots.findIndex((x, i) => x && !used.has(i) &&
                                x.name === f.info.name);
        if (s < 0)
            s = [...Array(C.APP_SLOTS).keys()].findIndex((i) =>
                !used.has(i) && (apps.slots ? !slots[i] || slots[i].bad.length
                                            : true));
        f.slot = s;
        if (s >= 0) used.add(s);
    }
}

async function appsRead() {
    await withLink("Lecture des apps", async (link) => {
        apps.slots = await C.readApps(link, (cur, tot) =>
            status("Lecture des apps…", cur, tot));
        log("apps : " + apps.slots.filter((x) => x && !x.bad.length).length +
            " installée(s) sur " + apps.slots.length + " cases");
        await link.quit();
        appsPlace();
        render();
    });
}

async function appsInstall() {
    const todo = apps.files.filter((f) => f.slot >= 0);
    if (!todo.length) return;
    await withLink("Installation", async (link) => {
        for (const f of todo) {
            await C.writeApp(link, f.slot, f.data, (cur, tot) =>
                status("Installation de " + f.info.name + "…", cur, tot));
            log(f.info.name + " " + f.info.version + " installée en case " +
                (f.slot + 1));
        }
        apps.slots = await C.readApps(link);
        apps.files = [];
        await link.quit();
        render();
    });
}

async function appsErase(slot) {
    const a = apps.slots[slot];
    if (!await ask("Supprimer une app", h("p", {}, "Retirer " +
        (a ? a.name : "l'app") + " de la case " + (slot + 1) + " du poste ? " +
        "Le fichier .capp permet de la réinstaller."), "Supprimer")) return;
    await withLink("Suppression", async (link) => {
        await C.eraseApp(link, slot);
        log("case " + (slot + 1) + " libérée");
        apps.slots = await C.readApps(link);
        await link.quit();
        appsPlace();
        render();
    });
}

function appsPage() {
    const out = h("div", {});
    const busy = !!fw.io || !!fw.running;
    const pick = h("input", {type: "file", multiple: true, hidden: true,
        accept: ".capp",
        onchange: (e) => { appsPick([...e.target.files]); e.target.value = ""; }});

    let table;
    if (!apps.slots) {
        table = h("p", {class: "hint"}, "Pas encore lu : poste allumé, câble " +
                  "branché, puis Lire les apps.");
    } else {
        table = h("table", {class: "grid"},
            h("tr", {}, ["Case", "App", "Version", "Taille", "RAM", "Utilise",
                         "État", ""].map((t) => h("th", {}, t))),
            apps.slots.map((a, i) => h("tr", {},
                h("td", {}, String(i + 1)),
                h("td", {}, a ? a.name : "—"),
                h("td", {}, a ? a.version : ""),
                h("td", {}, a ? kib(a.size) : ""),
                h("td", {}, a ? kib(a.ram) : ""),
                h("td", {}, a ? C.appFlags(a.flags) : ""),
                h("td", {class: a && a.bad.length ? "bad" : ""},
                  !a ? "libre" : a.bad.length ? a.bad.join(", ") : "✓"),
                h("td", {}, a && !busy ? h("button", {onclick: () =>
                    appsErase(i)}, "Supprimer") : ""))));
    }
    out.append(h("div", {class: "card"}, h("h2", {}, "Apps du poste"),
        h("p", {}, "Menu > Apps du poste liste les apps installées (" +
          C.APP_SLOTS + " au plus, 32 Kio chacune), puis PC link. Chaque " +
          "app se met à jour seule, sans toucher au firmware ni au " +
          "codeplug, et apparaît dans le menu dès l'installation."),
        h("div", {class: "row"},
          h("button", {class: "primary", disabled: busy, onclick: appsRead},
            "Lire les apps")),
        table));

    const rows = apps.files.map((f) => {
        const sel = h("select", {onchange: (e) => {
                f.slot = Number(e.target.value); render(); }},
            h("option", {value: -1}, "—"),
            [...Array(C.APP_SLOTS).keys()].map((i) => {
                const a = apps.slots && apps.slots[i];
                return h("option", {value: i}, "case " + (i + 1) +
                    (a ? " (remplace " + a.name + ")" : apps.slots
                         ? " (libre)" : ""));
            }));
        sel.value = f.slot;
        return h("tr", {},
            h("td", {}, f.name),
            h("td", {}, f.info.name + " " + f.info.version),
            h("td", {}, kib(f.info.size)),
            h("td", {}, C.appFlags(f.info.flags)),
            h("td", {class: f.info.bad.length ? "bad" : ""},
              f.info.bad.length ? f.info.bad.join(", ") : "✓"),
            h("td", {}, sel),
            h("td", {}, h("button", {onclick: () => {
                apps.files = apps.files.filter((x) => x !== f); render(); }},
                "Retirer")));
    });
    const slotsTaken = apps.files.map((f) => f.slot).filter((s) => s >= 0);
    const clash = new Set(slotsTaken).size !== slotsTaken.length;
    const bad = apps.files.some((f) => f.info.bad.length);
    out.append(h("div", {class: "card"}, h("h2", {}, "Installer des apps"),
        h("p", {}, "Choisissez des fichiers .capp (dossier apps/build après " +
          "scripts/c62/build_apps.sh). Une app déjà présente est remplacée " +
          "dans sa case ; quittez l'app sur le poste avant de l'installer."),
        pick,
        h("button", {disabled: busy, onclick: () => pick.click()},
          "Choisir des .capp…"),
        rows.length ? h("table", {class: "grid"},
            h("tr", {}, ["Fichier", "App", "Taille", "Utilise", "Contrôle",
                         "Case", ""].map((t) => h("th", {}, t))), rows) : null,
        clash ? h("p", {class: "bad"}, "Deux apps dans la même case.") : null,
        rows.length && !apps.slots ? h("p", {class: "hint"}, "Lisez d'abord " +
          "les apps du poste pour voir les cases libres.") : null,
        h("div", {class: "row"},
          h("button", {class: "primary",
                       disabled: busy || !rows.length || clash || bad ||
                                 !slotsTaken.length,
                       onclick: appsInstall}, "Installer dans le poste"))));
    return out;
}

// ------------------------------------------------------------ wiring

$("b-read").onclick = readRadio;
$("b-write").onclick = writeRadio;
$("b-open").onclick = async () => {
    if (cp && dirty && !await ask("Ouvrir un fichier",
        h("p", {}, "Les modifications non enregistrées seront perdues."),
        "Ouvrir")) return;
    $("f-bin").click();
};
$("f-bin").onchange = (e) => {
    if (e.target.files[0]) openFile(e.target.files[0]);
    e.target.value = "";
};
$("b-save").onclick = saveBin;
$("b-csv-out").onclick = () => {
    if (cp) download("c62_canaux_" + stamp() + ".csv", cp.exportCsv(),
                     "text/csv");
};
$("b-csv-in").onclick = () => $("f-csv").click();
$("f-csv").onchange = (e) => {
    if (e.target.files[0]) importCsv(e.target.files[0]);
    e.target.value = "";
};
$("f-dbcsv").onchange = (e) => {
    if (e.target.files[0]) importContactsCsv(e.target.files[0]);
    e.target.value = "";
};
$("b-new").onclick = async () => {
    if (cp && dirty && !await ask("Nouveau codeplug",
        h("p", {}, "Les modifications non enregistrées seront perdues."),
        "Continuer")) return;
    cp = C.Codeplug.blank();
    lastRead = null;
    selected = -1;
    dirty = true;
    log("codeplug vierge (v4 : le firmware le convertit au démarrage)");
    setBusy(false);
    render();
};
window.addEventListener("beforeunload", (e) => {
    if (dirty || dbDirty) { e.preventDefault(); e.returnValue = ""; }
});
if ("serial" in navigator)
    navigator.serial.addEventListener("disconnect", (e) => {
        if (e.target === port) { port = null; log("câble débranché"); }
    });

// Drop a .bin or .csv on the page
document.addEventListener("dragover", (e) => e.preventDefault());
document.addEventListener("drop", (e) => {
    e.preventDefault();
    const f = e.dataTransfer.files[0];
    if (!f) return;
    if (/\.csv$/i.test(f.name)) {
        f.slice(0, 400).text().then((head) => {
            if (/Radio ID/.test(head)) importContactsCsv(f);
            else if (cp) importCsv(f);
        });
    } else openFile(f);
});

setBusy(false);
render();
})();
