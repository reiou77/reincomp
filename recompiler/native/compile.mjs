// compiler.mjs's compileWindows with native tools and no browser. The kit's
// own modules do everything that is not a compiler run: reading the APK,
// patching the libraries, the trace closure's inputs, the player methods'
// IR edits, the liveness edge and the EXE's packaging. This file keeps the
// browser's order everywhere an order reaches the output: shard keys, link
// order, the link recipe and the package's members.
import crypto from "node:crypto";
import fs from "node:fs";
import {createRequire} from "node:module";
import path from "node:path";
import {Readable} from "node:stream";
import {pipeline} from "node:stream/promises";
import {fileURLToPath, pathToFileURL} from "node:url";
import {DiskFile, NativeTools, WasmTools, unityVectorTrace} from "./tools.mjs";
import {profiles, verifyDigests} from "../web/build-objects.mjs";
import {hasLivenessCall} from "../web/liveness-edge.mjs";

export const POLL_FLAGS = ["--speed", "--inline-poll=teb", "--direct-calls"];

// The kit's modules read their files with fetch(new URL(name, import.meta.url)).
// Node's fetch has no file: URLs; serve them from disk as the loopback server does.
export function installFileFetch() {
  if (globalThis.fetch.fileURLs) return;
  const network = globalThis.fetch;
  const local = async (input, init) => {
    const url = new URL(input instanceof Request ? input.url : String(input));
    if (url.protocol !== "file:") return network(input, init);
    const file = fileURLToPath(url);
    const stat = await fs.promises.stat(file).catch(error => { if (error.code === "ENOENT") return null; throw error; });
    return stat?.isFile() ? new Response(await fs.openAsBlob(file)) : new Response(null, {status:404});
  };
  local.fileURLs = true;
  globalThis.fetch = local;
}

export async function fileSHA256(file) {
  const hash = crypto.createHash("sha256");
  for await (const chunk of fs.createReadStream(file)) hash.update(chunk);
  return hash.digest("hex");
}

const sha256 = bytes => crypto.createHash("sha256").update(bytes).digest("hex");
const shardKey = (name, index) => name + "-" + String(index).padStart(5, "0");

// Committed shards: the object, then its trace index, whose presence marks
// the pair complete. A stopped build resumes from here, like the browser's
// IndexedDB cache. The folder may be shared by builds (--shards): it is named
// by what its objects are made from and with (generations below), and it may
// be on another volume than the build's scratch folder.
export class ShardCache {
  constructor(dir) {
    this.dir = dir;
    this.revisions = new Map();
    this.reused = 0;
    this.compiled = 0;
    fs.mkdirSync(dir, {recursive:true});
  }
  async get(key, count = false) {
    key += this.revisions.get(key) ?? "";
    try {
      const targets = await fs.promises.readFile(path.join(this.dir, key + ".targets"), "utf8");
      if (count) ++this.reused;
      return {object:path.join(this.dir, key + ".o"), targets};
    } catch (error) {
      if (error.code === "ENOENT") return undefined;
      throw error;
    }
  }
  async put(key, object, targets) {
    key += this.revisions.get(key) ?? "";
    ++this.compiled;
    try {
      await fs.promises.rename(object, path.join(this.dir, key + ".o"));
    } catch (error) {
      if (error.code !== "EXDEV") throw error;
      // The cache is on another volume: copy beside the final name, then rename there.
      const pending = path.join(this.dir, key + ".o.partial");
      await fs.promises.copyFile(object, pending);
      await fs.promises.rename(pending, path.join(this.dir, key + ".o"));
      await fs.promises.unlink(object);
    }
    const pending = path.join(this.dir, key + ".targets.partial");
    await fs.promises.writeFile(pending, targets);
    await fs.promises.rename(pending, path.join(this.dir, key + ".targets"));
    return {object:path.join(this.dir, key + ".o"), targets};
  }
}

// compile-library.mjs's compileLibrary: the same rounds, 128-entry shards,
// keys and checks, with each shard a native lift, poll and coff.
export async function compileLibrary({name, image, address, valid, heads, semanticsDir, tools, cache, workers, scratch,
    progress = () => {}}) {
  [scratch, image, semanticsDir] = [scratch, image, semanticsDir].map(p => path.resolve(p));
  const known = new Set(heads), defined = new Set(), objects = [];
  if (!known.size || !Number.isInteger(workers) || workers < 1) throw Error("Invalid library build plan");
  for (const head of known) if (!valid(head)) throw Error("Invalid " + name + " head " + head);
  const sorted = values => [...values].sort((a, b) => a - b);
  let pending = sorted(known), round = 0;
  while (pending.length) {
    const headsFile = path.join(scratch, name + "-round" + round + ".u32");
    const boundaries = Uint32Array.from(sorted(known));
    await fs.promises.writeFile(headsFile, new Uint8Array(boundaries.buffer));
    const count = Math.ceil(pending.length / 128), offset = objects.length, needed = new Set();
    let next = 0, completed = 0, failure;
    async function lane() {
      while (!failure && next < count) {
        const index = next++;
        const key = shardKey(name, index + offset);
        const entries = pending.slice(index * 128, index * 128 + 128);
        // Keep the original linker name and reuse every unaffected cache entry.
        const orderSlots = name === "unity" && entries.includes(unityVectorTrace);
        if (orderSlots) cache.revisions.set(key, ".slots1");
        let result = await cache.get(key, true);
        if (!result) {
          const work = await fs.promises.mkdtemp(path.join(scratch, key + "-"));
          try {
            const list = path.join(work, "entries");
            await fs.promises.writeFile(list, entries.map(n => "0x" + n.toString(16) + "\n").join(""));
            // As compile-library.mjs: three Global Unity groups compile at O2.
            const optimization = name === "unity" && round === 0 && [6, 301, 523].includes(index) ? "-O2" : "-O1";
            let shard;
            try {
              shard = await tools.shard({image, address, entries:list, heads:headsFile, semanticsDir,
                pollFlags:POLL_FLAGS, optimization, work, orderSlots});
            } catch (error) {
              throw new Error("Compiling " + key + ": " + error.message, {cause:error});
            }
            if (!(await fs.promises.stat(shard.object)).size) throw Error("Empty object " + key);
            result = await cache.put(key, shard.object, shard.targets);
          } finally {
            await fs.promises.rm(work, {recursive:true, force:true});
          }
        }
        const own = new Set();
        for (const line of result.targets.trim().split("\n")) {
          const m = /^(defined|extern) ([a-f0-9]+)$/.exec(line);
          if (!m) throw Error("Invalid trace index for " + key);
          const pc = parseInt(m[2], 16);
          if (m[1] === "defined") {
            if (defined.has(pc)) throw Error("Duplicate trace " + m[2] + " in " + key);
            own.add(pc); defined.add(pc);
          } else needed.add(pc);
        }
        if (entries.some(pc => !own.has(pc))) throw Error("Missing requested trace in " + key);
        objects[offset + index] = key;
        progress({name, round, index, completed:++completed, count, object:key, entries});
      }
    }
    await Promise.all(Array.from({length:Math.min(workers, count)}, () => lane().catch(e => { failure = e; throw e; })));
    pending = sorted([...needed].filter(pc => !known.has(pc) && !defined.has(pc) && valid(pc)));
    for (const pc of pending) known.add(pc);
    ++round;
  }
  return objects;
}

// master-worker.js: Bunker's master data patch in the kit's Pyodide, so the
// patched master is the browser's to the byte.
export async function patchMaster(kit, master, region="global") {
  const profile = profiles[region];
  const require = createRequire(import.meta.url);
  const {loadPyodide} = require(path.join(kit, "pyodide", "pyodide.js"));
  const py = await loadPyodide({indexURL:path.join(kit, "pyodide") + path.sep, stdout:() => {}, stderr:() => {}});
  await py.loadPackage(["pycryptodome", "msgpack", "lz4"], {messageCallback:() => {}});
  py.FS.writeFile("/patch_masterdata.py", await fs.promises.readFile(path.join(kit, "patch_masterdata.py"), "utf8"));
  py.FS.writeFile("/original.bin.e", await fs.promises.readFile(master));
  py.runPython('import runpy, sys\nsys.argv = ["/patch_masterdata.py", "--input", "/original.bin.e", "--output", "/patched.bin.e"]\nrunpy.run_path(sys.argv[0], run_name="__main__")');
  const bytes = py.FS.readFile("/patched.bin.e");
  if (sha256(bytes) !== profile.patchedMasterSHA256) {
    py.FS.writeFile("/master_digest.py", await fs.promises.readFile(path.join(kit, "master_digest.py"), "utf8"));
    const tables = py.runPython('sys.path.insert(0,"/")\nfrom master_digest import table_digest\ntable_digest(open("/patched.bin.e","rb").read())');
    if (tables !== profile.masterTablesSHA256) throw Error("The master data tables differ from the release (" + tables + ").");
  }
  return bytes;
}

export async function kitModules(kit) {
  installFileFetch();
  const url = name => pathToFileURL(path.join(kit, name)).href;
  return {
    ...await import(url("apk.mjs")), ...await import(url("translate.mjs")),
    ...await import(url("player-methods.mjs")), ...await import(url("liveness-edge.mjs")),
    packagePlayer:(await import(url("compiler.mjs"))).packagePlayer,
  };
}

export async function readNumbers(file) {
  return (await fs.promises.readFile(file, "utf8")).trim().split(/\s+/).map(Number);
}

async function kitFile(kit, name, expected) {
  const file = path.join(kit, name);
  if (await fileSHA256(file) !== expected) throw Error("Damaged browser kit file " + name);
  return new DiskFile(file);
}

// The cache generation: what the objects are made from and with. Besides the
// tools and the kit's inputs, the shard recipe: how this driver compiles a
// shard. Recipe 1 is named by the SHA-256 of compile.mjs and tools.mjs as they
// were when it was first used, so caches made then keep their key; change it
// for changes that affect all shards. A trace-specific change can use
// a revision suffix on just the affected cache entry.
const SHARD_RECIPE = ["465a23a02e53831a773529767a7c203215b7d87ac0688619e3237e534a746ac1",
  "a4fa15b36e11d42f7c662b313d5e14ca41f9d320d323d17ca69ee65468161c54"];
// The same files checked out with CRLF line endings, as a Windows checkout may
// have them: a cache made there under recipe 1 is taken over under its key.
const SHARD_RECIPE_CRLF = ["2adeb83a028f0da71d380da692746bedea3d128a61a9e94d1d82d98e25a5a18b",
  "1658d77fcc01fe6ef83aa87cab109489b648326d583ca99702fa36ede1286605"];

export async function generations(kit, plan, tools) {
  const key = async recipe => {
    const parts = [JSON.stringify(plan), await fileSHA256(path.join(kit, "aarch64.bc")), ...recipe];
    for (const name of ["lift", "poll", "coff"]) parts.push(await fileSHA256(tools.program(name)));
    for (const lib of plan.libraries) parts.push(await fileSHA256(path.join(kit, lib.heads)));
    return sha256(parts.join("\n"));
  };
  return {current:await key(SHARD_RECIPE), crlf:await key(SHARD_RECIPE_CRLF)};
}

export async function shardCache(root, kit, plan, tools, log = () => {}) {
  const {current, crlf} = await generations(kit, plan, tools);
  const dir = path.join(root, current), older = path.join(root, crlf);
  if (!fs.existsSync(dir) && fs.existsSync(older)) {
    await fs.promises.rename(older, dir);
    log("Reusing the shards compiled from a CRLF checkout");
  }
  return new ShardCache(dir);
}

// Recompiles a sample of finished shards with the kit's WebAssembly tools and
// compares them byte for byte: a cheap first check of a new native toolchain.
async function checkShards({sample, wasm, libraries, log}) {
  const chosen = [];
  for (const lib of libraries) for (const shard of lib.shards) chosen.push({lib, shard});
  const step = Math.max(1, Math.floor(chosen.length / sample));
  let differences = 0, checked = 0;
  for (let i = 0; i < chosen.length && checked < sample; i += step, ++checked) {
    const {lib, shard} = chosen[i];
    const reference = await wasm.shard({image:new DiskFile(lib.imageFile), address:lib.address,
      entries:new TextEncoder().encode(shard.entries.map(n => "0x" + n.toString(16) + "\n").join("")),
      heads:new DiskFile(shard.headsFile), semantics:new DiskFile(lib.semantics), pollFlags:POLL_FLAGS,
      optimization:shard.optimization, binaryHeads:true});
    const ours = await fs.promises.readFile(shard.object);
    const same = Buffer.from(await reference.object.arrayBuffer()).equals(ours) && reference.targets === shard.targets;
    if (!same) {
      ++differences;
      // Kept beside the native object for comparison.
      await fs.promises.writeFile(shard.object.replace(/\.o$/, ".browser.o"), Buffer.from(await reference.object.arrayBuffer()));
      await fs.promises.writeFile(shard.object.replace(/\.o$/, ".browser.targets"), reference.targets);
    }
    log((same ? "Same as the browser tools: " : "DIFFERS from the browser tools: ") + shard.key + (same ? "" : " (" + shard.object + ")"));
  }
  if (differences) throw Error(differences + " of " + checked + " checked shards differ from the browser tools");
}

export async function compileWindows({kit, apk, master, output, toolsDir, work, workers, linker = "native", check = 0,
    shards, log = console.log}) {
  kit = path.resolve(kit);
  const k = await kitModules(kit);
  const plan = JSON.parse(await fs.promises.readFile(path.join(kit, "game-plan.json"), "utf8"));
  const recipe = JSON.parse(await fs.promises.readFile(path.join(kit, "link", "runtime-link.json"), "utf8"));
  const kitFiles = JSON.parse(await fs.promises.readFile(path.join(kit, "kit.json"), "utf8")).files;
  log("Checking the APK and master data…");
  verifyDigests(await fileSHA256(apk), await fileSHA256(master), plan);
  if ((recipe.region ?? "global") !== (plan.region ?? "global"))
    throw Error("The linker and game plan target different game regions.");
  const scratch = path.join(work, "scratch");
  await fs.promises.rm(scratch, {recursive:true, force:true});
  await fs.promises.mkdir(scratch, {recursive:true});
  const tools = new NativeTools(toolsDir, scratch);
  if (linker === "native" && !tools.hasLinker) {
    log("No native ld in " + toolsDir + ": linking with the kit's ld in Node");
    linker = "wasm";
  }
  const wasm = check || linker === "wasm" ? new WasmTools(kit) : null;
  const apkBlob = await fs.openAsBlob(apk), masterBlob = await fs.openAsBlob(master);
  const read = await k.openApk(apkBlob);
  const metadata = await k.patchedMember(read, plan.metadata);
  await kitFile(kit, "aarch64.bc", kitFiles["aarch64.bc"]);
  const cache = await shardCache(shards ? path.resolve(shards) : path.join(work, "shards"), kit, plan, tools, log);
  log("Compiled shards are kept in " + cache.dir);
  const groups = [], checked = [];
  for (const lib of plan.libraries) {
    log("Compiling " + lib.name + " for Windows…");
    const {image, address, valid} = await k.prepareLibrary(await k.patchedMember(read, lib), lib.bias, plan.patches);
    const imageFile = path.join(scratch, lib.name + ".image");
    await pipeline(Readable.fromWeb(image.stream()), fs.createWriteStream(imageFile));
    const heads = await readNumbers((await kitFile(kit, lib.heads, kitFiles[lib.heads])).path);
    const shards = [];
    const objects = await compileLibrary({name:lib.name, image:imageFile, address, valid, heads, semanticsDir:kit,
      tools, cache, workers, scratch, progress:state => {
        if (state.completed === state.count || state.completed % 20 === 0) log(state.name + " · " + state.completed + " / " + state.count);
        if (check) shards.push({key:state.object, entries:state.entries,
          headsFile:path.join(scratch, lib.name + "-round" + state.round + ".u32"),
          optimization:lib.name === "unity" && state.round === 0 && [6, 301, 523].includes(state.index) ? "-O2" : "-O1"});
      }});
    groups.push({name:lib.name, objects});
    checked.push({imageFile, address, semantics:path.join(kit, "aarch64.bc"), shards});
  }
  log("Shards: " + cache.reused + " reused, " + cache.compiled + " compiled");
  if (check) {
    for (const lib of checked) for (const shard of lib.shards) Object.assign(shard, await cache.get(shard.key));
    log("Checking " + check + " shards against the browser tools…");
    await checkShards({sample:check, wasm, libraries:checked, log});
  }
  log("Applying Bunker’s master data patch…");
  const patchedMaster = new Blob([await patchMaster(kit, master, plan.region)]);
  const il2cpp = plan.libraries.find(l => l.name === "il2cpp");
  log("Compiling the Windows navigation, animation and garbage collection methods…");
  const methodInputs = async () => [await read(il2cpp.path), await k.patchedMember(read, il2cpp),
    await fs.openAsBlob((await kitFile(kit, il2cpp.heads, kitFiles[il2cpp.heads])).path),
    await readNumbers(path.join(kit, "spring_group.entries")), await fs.openAsBlob(path.join(kit, "aarch64.bc")), plan.region];
  const methods = await k.playerMethods(tools, ...await methodInputs());
  if (check) {
    const reference = await k.playerMethods(wasm, ...await methodInputs());
    for (const [name, blob] of Object.entries(methods)) {
      const same = Buffer.from(await blob.arrayBuffer()).equals(Buffer.from(await reference[name].arrayBuffer()));
      log((same ? "Same as the browser tools: " : "DIFFERS from the browser tools: ") + name);
      if (!same) throw Error(name + " differs from the browser tools");
    }
  }
  const files = {};
  for (const [name, blob] of Object.entries(methods)) {
    const file = path.join(scratch, name);
    await fs.promises.writeFile(file, Buffer.from(await blob.arrayBuffer()));
    files[name] = new DiskFile(file);
  }
  for (const [name, digest] of Object.entries(recipe.files)) files[name] = await kitFile(kit, "link/" + name, digest);
  const objects = [];
  for (const {objects:keys} of groups) for (const key of keys) {
    const entry = await cache.get(key);
    if (!entry) throw Error("Missing compiled object " + key);
    const name = key + ".o";
    if (hasLivenessCall(entry.targets, plan.region)) {
      const routed = path.join(scratch, name);
      await fs.promises.writeFile(routed, Buffer.from(await (await k.routeLiveness(await fs.openAsBlob(entry.object), plan.region)).arrayBuffer()));
      files[name] = new DiskFile(routed);
    } else files[name] = new DiskFile(entry.object);
    objects.push("/src/" + name);
  }
  log("Linking the Windows game runtime…");
  const args = recipe.arguments.flatMap(a => a === "@game" ? objects : [a]);
  const runtime = path.join(scratch, "link", "GuestRuntime.dll");
  await fs.promises.mkdir(path.dirname(runtime), {recursive:true});
  await (linker === "wasm" ? wasm : tools).link(files, args, runtime);
  if (check && linker !== "wasm") {
    log("Linking again with the browser linker to compare…");
    const reference = path.join(scratch, "link", "GuestRuntime.wasm.dll");
    await wasm.link(files, args, reference);
    const same = await fileSHA256(reference) === await fileSHA256(runtime);
    log(same ? "Same as the browser linker: GuestRuntime.dll" : "DIFFERS from the browser linker: GuestRuntime.dll");
    if (!same) throw Error("GuestRuntime.dll differs from the browser linker's");
  }
  const exe = await k.packagePlayer({apk:apkBlob, master:masterBlob, patchedMaster, metadata,
    runtime:await fs.openAsBlob(runtime), read, log});
  await pipeline(Readable.fromWeb(exe.stream()), fs.createWriteStream(output, {flags:"wx"}));
  await fs.promises.rm(scratch, {recursive:true, force:true});
  return fileSHA256(output);
}
