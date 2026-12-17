// Find where a shard that --check reported stops matching the browser tools.
// It replays the stopped build's library from its shard cache to find the
// shard's entries and trace boundaries, then lifts, instruments and compiles
// it with both toolchains, crossing each stage's input, and keeps every
// intermediate file in OUT.
//   node recompiler/native/diff-shard.mjs SITE APK BUILD_WORK TOOLS KEY OUT
// BUILD_WORK is the build's work\native folder (it holds shards\).
import fs from "node:fs";
import path from "node:path";
import {compileLibrary, kitModules, readNumbers, ShardCache, POLL_FLAGS} from "./compile.mjs";
import {DiskFile, NativeTools, WasmTools, orderUnitySlots, unityVectorTrace} from "./tools.mjs";

const [site, apk, buildWork, toolsDir, key, out] = process.argv.slice(2);
if (!out) throw Error("usage: diff-shard.mjs SITE APK BUILD_WORK TOOLS KEY OUT");
const kit = path.resolve(site, "windows");
const name = key.replace(/-\d+$/, "");
const k = await kitModules(kit);
const plan = JSON.parse(fs.readFileSync(path.join(kit, "game-plan.json"), "utf8"));
const lib = plan.libraries.find(l => l.name === name);
const shardsRoot = path.join(buildWork, "shards");
const generation = fs.readdirSync(shardsRoot).find(g =>
  ["", ".slots1"].some(suffix => fs.existsSync(path.join(shardsRoot, g, key + suffix + ".targets"))));
if (!generation) throw Error("No cached " + key + " under " + shardsRoot);
fs.mkdirSync(out, {recursive:true});
const scratch = path.resolve(out, "scratch");
fs.mkdirSync(scratch, {recursive:true});
const read = await k.openApk(await fs.openAsBlob(apk));
const {image, address, valid} = await k.prepareLibrary(await k.patchedMember(read, lib), lib.bias, plan.patches);
const imageFile = path.join(scratch, name + ".image");
fs.writeFileSync(imageFile, Buffer.from(await image.arrayBuffer()));
let found;
await compileLibrary({name, image:imageFile, address, valid, heads:await readNumbers(path.join(kit, lib.heads)),
  semanticsDir:kit, tools:{shard() { throw Error("A shard is missing from the cache; diff a finished build"); }},
  cache:new ShardCache(path.join(shardsRoot, generation)), workers:1, scratch,
  progress:state => { if (state.object === key) found = state; }});
if (!found) throw Error(key + " is not a shard of this build");
const optimization = name === "unity" && found.round === 0 && [6, 301, 523].includes(found.index) ? "-O2" : "-O1";
const headsFile = path.join(scratch, name + "-round" + found.round + ".u32");
fs.copyFileSync(headsFile, path.join(out, "heads.u32"));
const entries = found.entries.map(n => "0x" + n.toString(16) + "\n").join("");
fs.writeFileSync(path.join(out, "entries"), entries);
fs.writeFileSync(path.join(out, "shard.json"), JSON.stringify({key, round:found.round, index:found.index, address, optimization}, null, 1));
const native = new NativeTools(toolsDir, scratch), wasm = new WasmTools(kit);
const semantics = new DiskFile(path.join(kit, "aarch64.bc"));
const save = async (file, blob) => { const b = Buffer.from(await blob.arrayBuffer()); fs.writeFileSync(path.join(out, file), b); return b; };
const liftArgs = ["--arch", "aarch64", "--os", "linux", "--semantics_dir", "/src", "--bytes_file", "/src/image",
  "--address", String(address), "--entry_addresses_file", "/src/entries", "--trace_heads_file", "/src/heads.u32",
  "--guest_call_transfer=true", "--bc_out", "/out/lifted.bc"];
const liftFiles = {image:new DiskFile(imageFile), entries:new TextEncoder().encode(entries),
  "heads.u32":new DiskFile(headsFile), "aarch64.bc":semantics};
const report = [];
const same = (label, a, b) => { const s = Buffer.compare(a, b) === 0; report.push((s ? "same     " : "DIFFERENT") + "  " + label); return s; };
const result = {};
for (const [tag, tools] of [["native", native], ["browser", wasm]]) {
  const lifted = (await tools.run("lift", liftArgs, liftFiles, ["lifted.bc"]))["lifted.bc"];
  result[tag] = {lifted:await save(tag + ".lifted.bc", lifted)};
}
same("lift: lifted.bc", result.native.lifted, result.browser.lifted);
const poll = async (tools, bc) => (await tools.run("poll", [...POLL_FLAGS, "/src/lifted.bc", "/out/instrumented.ll"],
  {"lifted.bc":bc}, ["instrumented.ll"]))["instrumented.ll"];
const coff = async (tools, ll) => (await tools.run("coff", [optimization, "/src/instrumented.ll", "/out/shard.o", "/out/targets.txt"],
  {"instrumented.ll":ll}, ["shard.o", "targets.txt"]))["shard.o"];
const strip = b => Buffer.from(b.toString("utf8").replace(/^; ModuleID = .*\n/, ""));
for (const [tag, tools] of [["native", native], ["browser", wasm]])
  result[tag].ll = strip(await save(tag + ".instrumented.ll", await poll(tools, new Blob([result.browser.lifted]))));
same("poll on the browser's lifted.bc (ModuleID line aside)", result.native.ll, result.browser.ll);
for (const [tag, tools] of [["native", native], ["browser", wasm]])
  result[tag].o = await save(tag + ".shard.o", await coff(tools, new Blob([result.browser.ll])));
same("coff on the browser's instrumented.ll", result.native.o, result.browser.o);
const nativeIR = await poll(native, new Blob([result.native.lifted]));
const ordered = name === "unity" && found.entries.includes(unityVectorTrace)
  ? new Blob([orderUnitySlots(await nativeIR.text())]) : nativeIR;
const nativeChain = await save("native-chain.shard.o", await coff(native, ordered));
same("native lift+poll+coff against the browser's", nativeChain, result.browser.o);
fs.writeFileSync(path.join(out, "report.txt"), report.join("\n") + "\n");
console.log(report.join("\n"));
fs.rmSync(scratch, {recursive:true, force:true});
