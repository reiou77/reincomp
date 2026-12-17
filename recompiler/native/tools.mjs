// The browser builder's compiler tools outside the browser. NativeTools runs
// the native programs build_tools.py makes; WasmTools runs the kit's own
// WebAssembly tools in Node, as the reference the native ones are checked
// against and as a linker where no native one is built. Both take the
// browser toolchain's arguments: inputs named /src/NAME, outputs /out/NAME.
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import {spawn} from "node:child_process";
import {pathToFileURL} from "node:url";
import {orderSpringSlots} from "../web/player-methods.mjs";

// The Global Unity vector trace has the same lifter-dependent scratch slot
// ordering as spring. Change references in this trace only, before COFF.
export const unityVectorTrace = 0x707f44cc;
export function orderUnitySlots(ir) {
  const trace = new RegExp("^(define [^\\n]+@sub_" + unityVectorTrace.toString(16) +
    "\\([^\\n]+\\{)([\\s\\S]*?)(?=\\n\\})", "m");
  return ir.replace(trace, (_, header, body) => header + orderSpringSlots(body));
}

const exe = process.platform === "win32" ? ".exe" : "";

// A file input given by its path rather than its bytes: the game image and
// the link's inputs are read where they are, never copied per run.
export class DiskFile {
  constructor(file) {
    this.path = path.resolve(file);
    this.size = fs.statSync(this.path).size;
  }
}

async function bytesOf(data) {
  if (data instanceof DiskFile) return fs.promises.readFile(data.path);
  if (data instanceof Uint8Array) return data;
  return new Uint8Array(await data.arrayBuffer());
}

function mapped(args, src, out) {
  return args.map(arg => arg === "/src" ? src : arg.startsWith("/src/") ? path.join(src, arg.slice(5)) :
    arg.startsWith("/out/") ? path.join(out, arg.slice(5)) : arg);
}

function execute(program, args, cwd) {
  return new Promise((resolve, reject) => {
    const child = spawn(program, args, {cwd, stdio:["ignore", "pipe", "pipe"], windowsHide:true});
    let log = "";
    const record = chunk => { log = (log + chunk).slice(-12000); };
    child.stdout.on("data", record);
    child.stderr.on("data", record);
    child.once("error", reject);
    child.once("close", (code, signal) => code === 0 ? resolve(log) :
      reject(new Error(path.basename(program) + " failed (" + (signal || "exit " + code) + ")\n" + log)));
  });
}

// GNU ld's @file: libiberty's buildargv splits at white space and keeps
// single-quoted text as it is, backslashes included (Windows paths). A single
// quote ends the quoting, is escaped outside it, and quoting resumes.
export function responseFile(args) {
  return args.map(arg => "'" + String(arg).replaceAll("'", "'\\''") + "'").join("\n") + "\n";
}

export class NativeTools {
  constructor(dir, scratch = os.tmpdir()) {
    this.dir = path.resolve(dir);
    this.scratch = path.resolve(scratch);
    for (const name of ["lift", "poll", "coff"])
      if (!fs.existsSync(this.program(name))) throw new Error("Missing native tool " + this.program(name));
    this.hasLinker = fs.existsSync(this.program("ld"));
  }

  program(name) { return path.join(this.dir, name + exe); }

  // The browser's WindowsToolchain.run: a fresh /src and /out per call.
  async run(name, args, files, outputs) {
    const work = await fs.promises.mkdtemp(path.join(this.scratch, name + "-"));
    try {
      const src = path.join(work, "src"), out = path.join(work, "out");
      await fs.promises.mkdir(src);
      await fs.promises.mkdir(out);
      for (const [file, data] of Object.entries(files)) {
        if (data instanceof DiskFile) await fs.promises.copyFile(data.path, path.join(src, file));
        else await fs.promises.writeFile(path.join(src, file), await bytesOf(data));
      }
      await execute(this.program(name), mapped(args, src, out), work);
      const result = {};
      for (const file of outputs) result[file] = new Blob([await fs.promises.readFile(path.join(out, file))]);
      return result;
    } finally {
      await fs.promises.rm(work, {recursive:true, force:true});
    }
  }

  // One shard, as WindowsToolchain.shard, reading the image, the semantics
  // and the trace boundaries in place. Returns the object file's path.
  async shard({image, address, entries, heads, semanticsDir, pollFlags, optimization = "-O1", work, orderSlots = false}) {
    const lifted = path.join(work, "lifted.bc"), instrumented = path.join(work, "instrumented.ll");
    const object = path.join(work, "shard.o"), targets = path.join(work, "targets.txt");
    await execute(this.program("lift"), ["--arch", "aarch64", "--os", "linux", "--semantics_dir", semanticsDir,
      "--bytes_file", image, "--address", String(address), "--entry_addresses_file", entries,
      "--trace_heads_file", heads, "--guest_call_transfer=true", "--bc_out", lifted], work);
    await execute(this.program("poll"), [...pollFlags, lifted, instrumented], work);
    if (orderSlots) {
      const ir = await fs.promises.readFile(instrumented, "utf8");
      await fs.promises.writeFile(instrumented, orderUnitySlots(ir));
    }
    const compile = level => execute(this.program("coff"), [level, instrumented, object, targets], work);
    try {
      await compile(optimization);
    } catch (error) {
      if (optimization !== "-O1") throw error;
      await compile("-O2");
    }
    await fs.promises.rm(lifted, {force:true});
    await fs.promises.rm(instrumented, {force:true});
    return {object, targets: await fs.promises.readFile(targets, "utf8")};
  }

  async link(files, args, output) {
    const out = path.dirname(output);
    const resolved = args.map(arg => {
      if (!arg.startsWith("/src/")) return arg;
      const file = files[arg.slice(5)];
      if (!(file instanceof DiskFile)) throw new Error("Link input not on disk: " + arg);
      return file.path;
    });
    // Thousands of objects pass Windows' 32,767-character command line. ld
    // reads the same arguments from a response file (libiberty's expandargv).
    const list = path.resolve(out, path.basename(output) + ".rsp");
    await fs.promises.writeFile(list, responseFile(["-o", path.basename(output), ...resolved]));
    try {
      await execute(this.program("ld"), ["@" + list], out);
    } finally {
      await fs.promises.rm(list, {force:true});
    }
    return output;
  }
}

// --- The kit's WebAssembly tools in Node -----------------------------------

// Emscripten's WORKERFS reads a mounted file through FileReaderSync, which
// Node lacks. Inputs are mounted as these readers instead of Blobs.
class SyncPart {
  constructor(read, start, end) { this.read = read; this.start = start; this.size = Math.max(0, end - start); }
  slice(start = 0, end = this.size) {
    start = Math.min(start, this.size); end = Math.min(end, this.size);
    return new SyncPart(this.read, this.start + start, this.start + Math.max(start, end));
  }
  bytes() { return this.read(this.start, this.size); }
}

function syncFile(data, opened) {
  if (data instanceof DiskFile) {
    const fd = fs.openSync(data.path, "r");
    opened.push(fd);
    return new SyncPart((start, size) => {
      const buffer = new Uint8Array(size);
      for (let done = 0; done < size;) {
        const n = fs.readSync(fd, buffer, done, size - done, start + done);
        if (!n) throw new Error("Truncated " + data.path);
        done += n;
      }
      return buffer;
    }, 0, data.size);
  }
  return new SyncPart((start, size) => data.subarray(start, start + size), 0, data.length);
}

function installWorkerGlobals(kit) {
  globalThis.self ??= {location:{href: pathToFileURL(kit + path.sep).href}};
  globalThis.FileReaderSync ??= class { readAsArrayBuffer(part) { const b = part.bytes(); return b.buffer.slice(b.byteOffset, b.byteOffset + b.byteLength); } };
}

export class WasmTools {
  constructor(kit) {
    this.kit = path.resolve(kit);
    this.tools = new Map();
    installWorkerGlobals(this.kit);
  }

  load(name, wasm = name) {
    if (!this.tools.has(name)) this.tools.set(name, (async () => {
      const module = await import(pathToFileURL(path.join(this.kit, name + ".mjs")).href);
      const binary = await WebAssembly.compile(await fs.promises.readFile(path.join(this.kit, wasm + ".wasm")));
      return {factory: module.default, binary};
    })());
    return this.tools.get(name);
  }

  async instance(name, wasm, record, options = {}) {
    const {factory, binary} = await this.load(name, wasm);
    return factory({noInitialRun:true, print:record, printErr:record, ...options,
      instantiateWasm(imports, ready) {
        const instance = new WebAssembly.Instance(binary, imports);
        ready(instance, binary);
        return instance.exports;
      }});
  }

  // toolchain.mjs's run, file for file.
  async run(name, args, files, outputs) {
    let log = "";
    const record = line => { log = (log + line + "\n").slice(-12000); };
    const app = await this.instance(name, name, record, {noExitRuntime:true});
    const opened = [];
    try {
      app.FS.mkdir("/src");
      app.FS.mkdir("/out");
      const blobs = [];
      for (const [file, data] of Object.entries(files)) blobs.push({name:file, data:syncFile(data instanceof DiskFile ? data : await bytesOf(data), opened)});
      app.FS.mount(app.WORKERFS, {blobs}, "/src");
      const status = app.callMain(args);
      if (status !== 0) throw new Error("exit " + status);
      return Object.fromEntries(outputs.map(file => [file, new Blob([app.FS.readFile("/out/" + file)])]));
    } catch (error) {
      throw new Error(name + " failed (" + error.message + ")\n" + log, {cause:error});
    } finally {
      for (const fd of opened) fs.closeSync(fd);
    }
  }

  // toolchain.mjs's shard.
  async shard({image, address, entries, heads, semantics, pollFlags, optimization = "-O1", binaryHeads = false}) {
    const headFile = binaryHeads ? "heads.u32" : "heads";
    const lifted = await this.run("lift", [
      "--arch", "aarch64", "--os", "linux", "--semantics_dir", "/src",
      "--bytes_file", "/src/image", "--address", String(address), "--entry_addresses_file", "/src/entries",
      "--trace_heads_file", "/src/" + headFile, "--guest_call_transfer=true", "--bc_out", "/out/lifted.bc"
    ], {image, entries, [headFile]:heads, "aarch64.bc":semantics}, ["lifted.bc"]);
    const instrumented = await this.run("poll", [...pollFlags, "/src/lifted.bc", "/out/instrumented.ll"], lifted, ["instrumented.ll"]);
    const compile = level => this.run("coff", [level, "/src/instrumented.ll", "/out/shard.o", "/out/targets.txt"],
      instrumented, ["shard.o", "targets.txt"]);
    let result;
    try {
      result = await compile(optimization);
    } catch (error) {
      if (optimization !== "-O1") throw error;
      result = await compile("-O2");
    }
    return {object: result["shard.o"], targets: await result["targets.txt"].text()};
  }

  // gnu-link.mjs's linkPlayer, with the output written straight to a file.
  async link(files, args, output) {
    let diagnostics = "";
    const record = line => { diagnostics = (diagnostics + line + "\n").slice(-6000); };
    const app = await this.instance("binutils", "gnu-link", record);
    const opened = [];
    const fd = fs.openSync(output, "w+");
    try {
      const FS = app.FS;
      FS.mkdir("/src"); FS.mkdir("/out");
      const blobs = [];
      for (const [name, data] of Object.entries(files)) blobs.push({name, data:syncFile(data instanceof DiskFile ? data : await bytesOf(data), opened)});
      FS.mount(app.WORKERFS, {blobs}, "/src");
      const dest = "/out/GuestRuntime.dll", node = FS.create(dest);
      const stat = node.node_ops.getattr;
      node.node_ops = {...node.node_ops, getattr(n) { return {...stat(n), size:fs.fstatSync(fd).size}; },
        setattr(n, attr) { if (attr.size !== undefined) fs.ftruncateSync(fd, attr.size); if (attr.mode !== undefined) n.mode = attr.mode; }};
      node.stream_ops = {...node.stream_ops,
        read(s, b, o, n, p) { return fs.readSync(fd, b, o, n, p); },
        write(s, b, o, n, p) { return fs.writeSync(fd, b, o, n, p); },
        llseek(s, off, whence) { return off + (whence === 1 ? s.position : whence === 2 ? fs.fstatSync(fd).size : 0); }};
      const code = app.callMain(["-o", dest, ...args]);
      if (code !== 0 || fs.fstatSync(fd).size < 512) throw new Error("The Windows release linker failed (" + code + ").\n" + diagnostics);
      return output;
    } finally {
      fs.closeSync(fd);
      for (const f of opened) fs.closeSync(f);
    }
  }
}
