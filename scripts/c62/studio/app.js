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
        const used = [...Array(C.CH_COUNT).keys()].filter((i) => cp.used(i));
        parts.push("Codeplug v" + cp.version() + " · " + used.length +
                   "/64 canaux");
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
          "identités, banques, plages (64 Kio, quelques secondes). " +
          "Contacts : la base complète (jusqu'à 560 Kio, environ une " +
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
        if (what !== "db") {
            const part = new Uint8Array(C.PART_SIZE).fill(0xFF);
            const data = await link.readRange(0, hi.span,
                (cur, tot) => status("Lecture de la configuration…", cur, tot));
            part.set(data);
            load(part, "lu dans le poste");
            lastRead = part.slice();
            log("configuration : " + data.length + " octets lus");
        }
        if (what !== "cfg") {
            db = await readContacts(link);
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

/* The contacts area: journal and image header first, then the image. */
async function readContacts(link) {
    const first = C.DB_JOURNAL_SIZE + C.DB_HDR;
    const head = await link.readRange(C.DB_JOURNAL_OFF, first,
        (cur, tot) => status("Lecture des contacts…", cur, tot));
    const journal = head.subarray(0, C.DB_JOURNAL_SIZE);
    const hdr = head.subarray(C.DB_JOURNAL_SIZE);
    const len = C.ContactsDb.imageLength(hdr);
    if (!len) { log("pas de base de contacts dans le poste"); return new C.ContactsDb([]); }
    if (len > C.PART_SIZE - C.DB_IMAGE_OFF)
        throw new Error("en-tête de base de contacts incohérent");
    const img = new Uint8Array(len);
    img.set(hdr);
    if (len > C.DB_HDR) {
        const rest = await link.readRange(C.DB_IMAGE_OFF + C.DB_HDR,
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
            await link.writeRange(0, part.subarray(0, hi.span),
                (cur, tot) => status("Écriture de la configuration…",
                                     cur, tot));
            log("configuration : " + hi.span + " octets écrits");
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
    log("codeplug v" + cp.version() + " " + from +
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
        if (db) {
            const area = db.area();
            part.fill(0xFF, C.DB_JOURNAL_OFF);
            part.set(area, C.DB_JOURNAL_OFF);
        }
    } catch (e) {
        tell("Enregistrement impossible", h("p", {}, e.message));
        return;
    }
    download("c62_stockage_" + stamp() + ".bin", part);
    log("enregistré : partition de " + (part.length >> 10) + " Kio" +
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

function toneSelect(value, onchange) {
    const s = h("select", {onchange: (e) => onchange(Number(e.target.value))},
                h("option", {value: -1}, "—"),
                C.TONES.map((t, k) => h("option", {value: k}, t.toFixed(1))));
    s.value = value;
    return s;
}

function modeSelect(value, onchange) {
    const s = h("select", {onchange: (e) => onchange(e.target.value)},
                C.MODE_LIST.map((m) => h("option", {value: m},
                                         C.MODE_LABEL[m])));
    s.value = value;
    return s;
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
    let dup = "", off = 0;
    if (c.tx !== c.rx) {
        dup = c.tx > c.rx ? "+" : "-";
        off = Math.abs(c.tx - c.rx);
        // A wide split reads better as the TX frequency
        if (off > 20e6) dup = "split";
    }
    const offText = dup === "split" ? mhzText(c.tx)
        : dup ? mhzText(off) : "";
    const dupBox = h("select", {onchange: upd((e) => {
        const d = e.target.value;
        let tx = c.rx;
        if (d === "+") tx = c.rx + (off || 600000);
        else if (d === "-") tx = Math.max(0, c.rx - (off || 600000));
        else if (d === "split") tx = c.tx;
        cp.setFreqs(i, c.rx, tx);
    })}, h("option", {value: ""}, "simplex"), h("option", {value: "+"}, "+"),
        h("option", {value: "-"}, "−"), h("option", {value: "split"}, "TX"));
    dupBox.value = dup;
    const fm = c.mode === "FM";
    tr.append(
        h("td", {class: "num"}, i + 1),
        h("td", {}, h("input", {class: "w-name", value: c.name,
                                maxlength: 16,
                                onchange: upd((e) =>
                                    cp.setName(i, e.target.value))})),
        h("td", {}, h("input", {class: "w-freq", value: mhzText(c.rx),
            onchange: upd((e) => {
                const rx = parseMhz(e.target.value);
                if (!(rx > 0)) throw new Error("fréquence invalide");
                cp.setFreqs(i, rx, dup === "split" ? c.tx : rx + c.tx - c.rx);
            })})),
        h("td", {}, dupBox),
        h("td", {}, dup ? h("input", {class: "w-freq", value: offText,
            onchange: upd((e) => {
                const v = parseMhz(e.target.value);
                if (!(v >= 0)) throw new Error("valeur invalide");
                const tx = dup === "split" ? v : dup === "+" ? c.rx + v
                    : c.rx - v;
                cp.setFreqs(i, c.rx, Math.max(0, tx));
            })}) : ""),
        h("td", {}, modeSelect(c.mode, (v) => {
            cp.setMode(i, v); touch(); refreshRow(i); renderDetail();
        })),
        h("td", {}, fm ? (() => {
            const s = h("select", {onchange: upd((e) =>
                cp.setNarrow(i, e.target.value === "n"))},
                h("option", {value: "w"}, "25 kHz"),
                h("option", {value: "n"}, "12,5 kHz"));
            s.value = c.narrow ? "n" : "w";
            return s;
        })() : ""),
        h("td", {}, h("input", {class: "w-sm", type: "number", min: 0,
                                max: 10, step: 0.5, value: c.power / 1000,
            onchange: upd((e) => {
                const w = parseFloat(e.target.value);
                if (!(w >= 0 && w <= 10)) throw new Error("puissance 0-10 W");
                cp.setPower(i, Math.round(w * 1000));
            })}), " W"),
        h("td", {}, fm ? toneSelect(c.txTone, (k) => {
            cp.setTone(i, "tx", k); touch(); refreshRow(i);
        }) : ""),
        h("td", {}, fm ? toneSelect(c.rxTone, (k) => {
            cp.setTone(i, "rx", k); touch(); refreshRow(i);
        }) : ""),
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
    render();
}

function channelsPage() {
    const wrap = h("div", {});
    const tools = h("div", {class: "grp", style: "margin-bottom:10px"},
        h("label", {}, h("input", {type: "checkbox", checked: showEmpty,
            onchange: (e) => { showEmpty = e.target.checked; render(); }}),
          " Afficher les emplacements vides"),
        h("div", {class: "sep"}),
        h("button", {onclick: () => moveSel(-1)}, "↑ Monter"),
        h("button", {onclick: () => moveSel(1)}, "↓ Descendre"),
        h("button", {onclick: dupSel}, "Dupliquer"),
        h("button", {class: "danger", onclick: delSel}, "Supprimer"),
        h("button", {onclick: addChannel}, "+ Nouveau canal"));
    const table = h("table", {},
        h("thead", {}, h("tr", {}, ["#", "Nom", "RX (MHz)", "Duplex",
            "Décalage / TX", "Mode", "Largeur", "Puissance", "CTCSS TX",
            "CTCSS RX", "Identité", "Skip", "Banques"].map((t) =>
                h("th", {}, t)))));
    const body = h("tbody", {});
    for (let i = 0; i < C.CH_COUNT; i++)
        if (showEmpty || cp.used(i) || i === selected)
            body.append(channelRow(i));
    table.append(body);
    wrap.append(h("div", {class: "card"}, tools,
                  h("div", {class: "tablewrap"}, table)),
                h("div", {id: "detail"}));
    setTimeout(renderDetail, 0);
    return wrap;
}

function moveSel(d) {
    if (selected < 0) return;
    const j = selected + d;
    if (j < 0 || j >= C.CH_COUNT) return;
    cp.swap(selected, j);
    selected = j;
    touch();
    render();
}

function freeSlot(from) {
    for (let k = from; k < C.CH_COUNT; k++) if (!cp.used(k)) return k;
    for (let k = 0; k < from; k++) if (!cp.used(k)) return k;
    return -1;
}

function dupSel() {
    if (selected < 0 || !cp.used(selected)) return;
    const k = freeSlot(selected + 1);
    if (k < 0) { tell("Plus de place", h("p", {}, "Les 64 canaux sont pris.")); return; }
    cp.copy(selected, k);
    selected = k;
    touch();
    render();
}

function addChannel() {
    const k = freeSlot(selected >= 0 ? selected + 1 : 0);
    if (k < 0) { tell("Plus de place", h("p", {}, "Les 64 canaux sont pris.")); return; }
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
    render();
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
        const f = C.dmrFlagsGet(cp.img, i);
        const set = (cc, ts, priv) => {
            C.dmrFlagsSet(cp.img, i, cc, ts, priv); touch(); renderDetail();
        };
        row("Code couleur", numInput(f.cc, 0, 15,
                                     (v) => set(v, f.ts, f.priv)));
        row("Timeslot", selectOf(["1", "2"], f.ts - 1,
                                 (k) => set(f.cc, k + 1, f.priv)));
        row("Appel", selectOf(["Groupe", "Privé"], f.priv ? 1 : 0,
                              (k) => set(f.cc, f.ts, k === 1)));
    }
    for (const [f, modes] of C.channelFields(i)) {
        if (!modes.includes(c.mode) || !f.fits(cp.img)) continue;
        if (f.key === "dmr_tg") row(f.label, tgPicker(f));
        else if (f.key === "dmr_list")
            row(f.label, namedSelect(f, tableNames("dmr_lists"), "Aucune"));
        else row(f.label, fieldInput(f, cp.img));
    }
    if (c.mode === "T") {
        const lists = tableNames("tetra_lists");
        const s = h("select", {onchange: (e) => {
            C.tetraListSet(cp.img, i, Number(e.target.value)); touch(); }},
            h("option", {value: 0}, "Tout écouter"),
            [...Array(C.TETRA_LIST_MAX).keys()].map((k) => {
                const it = lists.find((x) => x.n === k + 1);
                return h("option", {value: k + 1}, (k + 1) + " · " +
                         (it ? it.label : "(vide)"));
            }));
        s.value = C.tetraListGet(cp.img, i);
        row("Liste de groupes", s);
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
    const cur = f.get(cp.img);
    const num = h("input", {type: "number", min: 0, max: f.hi, value: cur,
                            class: "w-md"});
    const sel = h("select", {},
        h("option", {value: "other"}, "Autre ID"),
        contacts.map((c) => h("option", {value: c.id}, c.label)));
    sel.value = contacts.some((c) => c.id === cur) ? cur : "other";
    const put = (v) => {
        try { if (f.set(cp.img, v)) touch(); num.classList.remove("bad"); }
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
        if (f.set(cp.img, Number(e.target.value))) touch(); }},
        f.options.map((o, k) => {
            if (k === 0) return h("option", {value: 0}, none);
            const it = names.find((x) => x.n === k);
            return h("option", {value: k}, k + " · " +
                     (it ? it.label : "(vide)"));
        }));
    s.value = f.get(cp.img);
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
    return h("input", {value: v, maxlength: f.kind === "str" ? f.size : null,
                       class: f.size > 20 ? "w-lg" : "w-md",
                       onchange: (e) => commit(e, e.target.value)});
}

// ------------------------------------------------------------ settings

function settingsPage() {
    const out = h("div", {class: "cols"});
    for (const [title, fields] of [["Poste", C.radioFields()],
                                   ["Numérique", C.digitalFields()]]) {
        const form = h("div", {class: "form"});
        for (const f of fields) {
            if (!f.fits(cp.img)) continue;
            form.append(h("label", {}, f.label), fieldInput(f, cp.img));
        }
        out.append(h("div", {class: "card"}, h("h2", {}, title), form));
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
        ? () => cp.ensureSl() : null;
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
            "chaque canal choisit la sienne (colonne Identité).",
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

function flashPage() {
    return h("div", {class: "card"}, h("h2", {}, "Mise à jour du firmware"),
        h("p", {}, "Prochaine étape de C62 Studio : flasher par le câble " +
          "(port Web Serial de cskburn), avec une sauvegarde complète de " +
          "4 Mo proposée avant. Seules les adresses 0x0 (zephyr.bin) et " +
          "0x100000 (dsp_firmware.bin) seront écrites, jamais à partir de " +
          "0x2B0000 (codeplug et données du poste)."),
        h("p", {}, "En attendant, avec cskburn, poste en mode burn (éteint, " +
          "touche latérale basse maintenue, allumer, relâcher) :"),
        h("pre", {}, "cskburn -s /dev/ttyUSB0 -C 6 -b 115200 -v " +
          "--read 0x0:0x400000:backup.bin\n\ncskburn -s /dev/ttyUSB0 -C 6 " +
          "-b 115200 -v --verify-all \\\n    0x100000 dsp_firmware.bin \\\n" +
          "    0x000000 zephyr.bin"));
}

function appsPage() {
    return h("div", {class: "card"}, h("h2", {}, "Apps"),
        h("p", {}, "À venir : carte de suivi de sonde M20, terminal KISS " +
          "TNC."));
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
