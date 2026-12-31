// The page's own script (web/index.html) run against a card on this host:
// a few lines of pretend DOM, node's fetch. Usage: node page.js <index.html> <port>
const fs = require("fs");
const html = fs.readFileSync(process.argv[2], "utf8"), base = "http://127.0.0.1:" + process.argv[3];
const script = html.slice(html.indexOf("<script>") + 8, html.lastIndexOf("</script>"));
const els = {};
function el(id) {
  const e = { id, hidden: false, value: "", className: "", style: {}, kids: [], _t: "",
    append(...k) { this.kids.push(...k); },
    get textContent() { return this._t + this.kids.map(k => k.textContent).join(" | "); },
    set textContent(v) { this._t = v; this.kids = []; } };
  return e;
}
// every id the markup has, with its `hidden`
for (const m of html.matchAll(/<(\w+)[^>]*\sid=(\w+)([^>]*)>/g)) { els[m[2]] = el(m[2]); els[m[2]].hidden = / hidden/.test(m[0]); }
const store = {};
const env = {
  document: { getElementById: id => { if (!els[id]) throw new Error("no element " + id); return els[id]; }, createElement: () => el("") },
  sessionStorage: { getItem: k => k in store ? store[k] : null, setItem: (k, v) => { store[k] = v; }, removeItem: k => { delete store[k]; } },
  crypto: require("crypto").webcrypto,
  fetch: (path, o) => fetch(base + path, o),
  TextEncoder, setTimeout, clearTimeout, console, AbortController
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
  els.l_new.onclick();
  check(shown() == "pair", "forgot the password: the pairing screen");
  els.p_back.onclick();
  check(shown() == "login", "and back");
  console.log("web_page: " + checks + " checks, " + fails + " failures");
  process.exit(fails ? 1 : 0);
})().catch(e => { console.log("FAIL: " + e.stack); process.exit(1); });
