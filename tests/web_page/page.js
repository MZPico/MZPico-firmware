// The page's own script (web/index.html) run against a card on this host:
// a few lines of pretend DOM, node's fetch. Usage: node page.js <index.html> <port>
const fs = require("fs");
const html = fs.readFileSync(process.argv[2], "utf8"), base = "http://127.0.0.1:" + process.argv[3];
const script = html.slice(html.indexOf("<script>") + 8, html.lastIndexOf("</script>"));
const els = {};
function el(id) {
  const e = { id, hidden: false, value: "", className: "", style: {}, kids: [], _t: "", dataset: {}, disabled: false,
    get children() { return this.kids; },
    append(...k) { this.kids.push(...k); },
    get textContent() { return this._t + this.kids.map(k => k.textContent).join(" | "); },
    set textContent(v) { this._t = v; this.kids = []; } };
  return e;
}
// every id the markup has, with its `hidden`
for (const m of html.matchAll(/<(\w+)[^>]*\sid=(\w+)([^>]*)>/g)) { els[m[2]] = el(m[2]); els[m[2]].hidden = / hidden/.test(m[0]); }
const store = {}, asked = [];
let sayYes = true;
const env = {
  document: { getElementById: id => { if (!els[id]) throw new Error("no element " + id); return els[id]; }, createElement: () => el("") },
  sessionStorage: { getItem: k => k in store ? store[k] : null, setItem: (k, v) => { store[k] = v; }, removeItem: k => { delete store[k]; } },
  crypto: require("crypto").webcrypto,
  fetch: (path, o) => fetch(base + path, o),
  TextEncoder, setTimeout, clearTimeout, console, AbortController,
  confirm: q => { asked.push(q); return sayYes; }
};
new Function(...Object.keys(env), script)(...Object.values(env));

let fails = 0, checks = 0;
function check(c, what) { checks++; if (!c) { fails++; console.log("FAIL: " + what); } }
const sleep = ms => new Promise(r => setTimeout(r, ms));
async function until(f, what) { for (let i = 0; i < 100; i++) { if (f()) return true; await sleep(50); } check(false, "waited in vain: " + what); return false; }
const submit = id => els[id].onsubmit({ preventDefault() {} });
const shown = () => ["login", "pair", "app"].filter(v => !els[v].hidden).join(",");

(async () => {
  // no password yet: the page asks for one, with the code
  await until(() => shown() == "pair", "the pairing screen");
  check(els.p_back.hidden && els.out.hidden, "nothing to go back to, nothing to log out of");
  check(els.p_how.textContent.includes("Receive") && els.p_h.textContent == "Set the password", "texts are in");
  els.p_c.value = "45"; els.p_1.value = els.p_2.value = "a good password"; await submit("pair");
  check(els.p_m.textContent.includes("four digits") && shown() == "pair", "a code of two digits");
  els.p_c.value = "4567"; els.p_1.value = "short"; els.p_2.value = "short"; await submit("pair");
  check(els.p_m.textContent.includes("8 characters"), "a short password");
  els.p_1.value = "a good password"; els.p_2.value = "another password"; await submit("pair");
  check(els.p_m.textContent.includes("differ"), "two different passwords");
  els.p_c.value = "0000"; els.p_2.value = "a good password"; await submit("pair");
  check(els.p_m.textContent.includes("Wrong code") && shown() == "pair", "a wrong code: the card's own words - " + els.p_m.textContent);
  els.p_c.value = "4567"; await submit("pair");
  await until(() => shown() == "app", "the status after pairing: " + els.p_m.textContent);
  check(!els.out.hidden && !els.h_send.hidden && els.p_1.value == "" && store.mzpico && store.mzpico.length == 32, "logged in, the password is out of the form");
  await until(() => els.s_cd.textContent.includes("v-test"), "the first status");
  check(els.ver.textContent == "v-test", "the version in the header");
  check(/Firmware \| v-test \| Board \| (Deluxe|Frugal) 2M \| Running for \| \d+ (s|min)/.test(els.s_cd.textContent), els.s_cd.textContent);
  check(els.s_cd.textContent.includes("Free memory | 120 KB") && els.s_cd.textContent.includes("1000 / 4096, 1001 / 4096"), els.s_cd.textContent);
  check(els.s_wf.textContent.includes("home ?net? \u0161???") && els.s_wf.textContent.includes("127.0.0.1") && els.s_wf.textContent.includes("mzpico.local") && els.s_wf.textContent.includes("fair (-61 dBm)"), els.s_wf.textContent);
  check(els.s_dr.textContent.includes("Floppy 1 | sd:/a.dsk") && els.s_dr.textContent.includes("Floppy 2 | (empty)") && els.s_dr.textContent.includes("Quick Disk | sd:/q.mzq"), els.s_dr.textContent);
  check(els.s_mz.textContent.includes("Now | "), els.s_mz.textContent);
  // log out, a wrong password, the wait, the right one
  await els.out.onclick();
  await until(() => shown() == "login", "the login screen after logging out");
  check(!store.mzpico && !els.p_back.hidden, "the token is gone");
  els.l_p.value = "not the password"; await submit("login");
  check(els.l_m.textContent == "Wrong password." && shown() == "login", els.l_m.textContent);
  els.l_p.value = "a good password"; await submit("login");
  check(els.l_m.textContent.includes("wait a few seconds"), "at once after a wrong one: " + els.l_m.textContent);
  await sleep(1100);
  await submit("login");
  await until(() => shown() == "app", "the status after logging in: " + els.l_m.textContent);
  check(els.l_p.value == "", "the password is out of the form");
  // ---- Setup: the card's rows, and what their buttons send ----
  // who the card says has Setup: the page asks for nothing, the card gives and takes with each change
  const setup = async () => (await (await fetch(base + "/api/v1/status", { headers: { "X-MZPico": "1", "X-MZPico-Token": store.mzpico } })).json()).setup;
  const rowsOf = () => els.su_rows.kids, btn = (row, text) => row.kids.find(k => k._t == text && k.onclick), pre = row => row.kids[0]._t;
  els.t_setup.onclick();
  await until(() => rowsOf().length == 5, "the Setup page's rows: " + els.su_note.textContent + " / " + els.su_msg.textContent);
  check(els.v_status.hidden && !els.v_setup.hidden && els.su_note.hidden, "the Setup tab");
  check(els.su_title.textContent == "A test page" && els.su_pages.kids.length == 3 && els.su_pages.kids[0]._t == "Card" && els.su_pages.kids[2].disabled, "title and page list: " + els.su_pages.textContent);
  check(await setup() == "none", "looking at Setup takes it from nobody");
  check(pre(rowsOf()[0]).endsWith("off") && btn(rowsOf()[0], "Change") && rowsOf()[0].textContent.includes("The sound chip - Applies after a restart"), "a switch row with its help: " + rowsOf()[0].textContent);
  check(els.su_save.hidden && els.su_drop.hidden, "nothing to save yet");
  btn(rowsOf()[0], "Change").onclick();
  await until(() => rowsOf().length == 5 && pre(rowsOf()[0]).endsWith(" on"), "the switch is on after Change");
  check(!els.su_save.hidden && !els.su_drop.hidden, "unsaved: Save and Discard are there");
  check(await setup() == "web", "the first change made Setup the browser's");
  // a typed value, then its Default
  const name = rowsOf()[1], input = name.kids.find(k => k.onkeydown);
  check(input.value == "x" && btn(name, "Default"), "a text row holds the value and can go back to its default");
  input.value = "pr\u016fvodce";
  btn(name, "Set").onclick();
  await until(() => els.su_msg.textContent.includes("ASCII"), "a letter the MZ-800 cannot show is not sent: " + els.su_msg.textContent);
  input.value = "a & b = 100%";
  btn(name, "Set").onclick();
  await until(() => rowsOf().length == 5 && pre(rowsOf()[1]) == "Name   a & b = 100%", "the typed value came back from the card: " + pre(rowsOf()[1]));
  // an action with a question; one the card refuses; one that takes several rounds
  btn(rowsOf()[2], "Do it").onclick();
  await until(() => els.su_msg.textContent == "No, not that", "the card's refusal is shown: " + els.su_msg.textContent);
  check(asked.length == 1 && asked[0] == "Really check? Y/N" && els.su_msg.className == "bad", "the row's question was asked first");
  btn(rowsOf()[3], "Do it").onclick();
  await until(() => els.su_msg.textContent == "It is done", "not finished: asked again with + until it is: " + els.su_msg.textContent);
  // Discard, Save
  await els.su_drop.onclick();
  await until(() => rowsOf().length == 5 && pre(rowsOf()[0]).endsWith("off") && pre(rowsOf()[1]) == "Name   x", "Discard put the rows back");
  check(els.su_save.hidden, "nothing unsaved after Discard");
  check(await setup() == "none", "and Setup is nobody's again");
  // an action the card refuses, alone: nothing unsaved comes of it, Setup is not kept
  btn(rowsOf()[2], "Do it").onclick();
  await until(() => els.su_msg.textContent == "No, not that", "refused again");
  check(await setup() == "none", "a refused change keeps Setup from nobody");
  // two rows clicked at once: both changes are there afterwards
  btn(rowsOf()[2], "Do it").onclick();
  btn(rowsOf()[0], "Change").onclick();
  await until(() => rowsOf().length == 5 && pre(rowsOf()[0]).endsWith(" on") && !els.su_save.hidden, "a change right behind a refused one is kept");
  check(await setup() == "web", "and Setup is the browser's while it is unsaved");
  await els.su_drop.onclick();
  await until(() => els.su_save.hidden, "discarded");
  btn(rowsOf()[0], "Change").onclick();
  await until(() => !els.su_save.hidden, "a change again");
  await els.su_save.onclick();
  await until(() => els.su_save.hidden && els.su_msg.textContent.startsWith("Saved"), "Save: " + els.su_msg.textContent);
  // the card drops the unsaved changes behind the page's back (ten minutes, a reset): Save says so, not "Saved"
  btn(rowsOf()[0], "Change").onclick();
  await until(() => !els.su_save.hidden, "a change");
  await fetch(base + "/api/v1/setup:close", { method: "POST", headers: { "X-MZPico": "1", "X-MZPico-Token": store.mzpico } });
  await els.su_save.onclick();
  await until(() => els.su_msg.textContent.includes("unsaved changes are gone") && els.su_save.hidden, "Save after the card dropped them: " + els.su_msg.textContent);
  check(await setup() == "none", "nothing was taken for it");
  // Save runs the card's check first: what it finds is asked about, and "all the same" saves
  const n2 = rowsOf()[1].kids.find(k => k.onkeydown);
  n2.value = "wrong";
  btn(rowsOf()[1], "Set").onclick();
  await until(() => rowsOf().length == 5 && pre(rowsOf()[1]) == "Name   wrong" && !els.su_save.hidden, "a value the check will not like");
  const before0 = asked.length;
  sayYes = false;
  await els.su_save.onclick();
  await until(() => asked.length == before0 + 1, "the check's question");
  check(!els.su_save.hidden && els.su_msg.textContent.includes("The name is wrong here") && await setup() == "web", "answered No: nothing is saved, the changes stay");
  sayYes = true;
  const before = asked.length;
  await els.su_save.onclick();
  await until(() => els.su_save.hidden, "saved all the same: " + els.su_msg.textContent);
  check(asked.length == before + 1 && asked[before].includes("The name is wrong here (+1)") && asked[before].includes("Save all the same?"), "the check's finding was the question: " + asked[before]);
  check(await setup() == "none", "saved: Setup is nobody's");
  // "All settings": its rows are sections, opened as "=<name>"
  els.su_pages.kids[1].onclick();
  await until(() => els.su_title.textContent == "Page ini", "the page ini");
  btn(rowsOf()[4], "Open").onclick();
  await until(() => els.su_title.textContent == "Page =sub", "a section of 'All settings' opens as its page: " + els.su_title.textContent);
  els.su_back.onclick();
  await until(() => els.su_title.textContent == "Page ini" && els.su_back.hidden, "and back");
  els.su_pages.kids[0].onclick();
  await until(() => els.su_title.textContent == "A test page", "the first page again");
  // a sub-page and back
  btn(rowsOf()[4], "Open").onclick();
  await until(() => !els.su_back.hidden, "a link row opens its page");
  els.su_back.onclick();
  await until(() => els.su_back.hidden && rowsOf().length == 5, "and Back returns");
  // back to the status: it polls again
  els.t_status.onclick();
  check(!els.v_status.hidden && els.v_setup.hidden, "the Status tab");
  await els.out.onclick();
  await until(() => shown() == "login", "logged out from Setup's side");
  els.l_new.onclick();
  check(shown() == "pair", "forgot the password: the pairing screen");
  els.p_back.onclick();
  check(shown() == "login", "and back");
  console.log("web_page: " + checks + " checks, " + fails + " failures");
  process.exit(fails ? 1 : 0);
})().catch(e => { console.log("FAIL: " + e.stack); process.exit(1); });
