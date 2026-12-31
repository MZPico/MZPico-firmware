// The page's SHA-256 against node's, over the lengths where padding turns
const fs = require("fs"), crypto = require("crypto");
const src = fs.readFileSync(process.argv[2], "utf8");
const a = src.indexOf("function sha256"), b = src.indexOf("// ---- the card ----");
const sha256 = new Function(src.slice(a, b) + ";return sha256;")();
let bad = 0, n = 0;
for (const len of [0, 1, 3, 55, 56, 57, 63, 64, 65, 119, 120, 1000, 70000]) {
  const m = crypto.randomBytes(len);
  n++;
  if (crypto.createHash("sha256").update(m).digest("hex") !== Buffer.from(sha256(new Uint8Array(m))).toString("hex")) { bad++; console.log("FAIL: length " + len); }
}
console.log("web_page sha256: " + n + " checks, " + bad + " failures");
process.exit(bad ? 1 : 0);
