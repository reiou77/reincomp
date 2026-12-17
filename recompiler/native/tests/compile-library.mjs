// The native compileLibrary must cut a library into the browser's shards:
// the same keys, entries, trace boundaries and optimization levels, round by
// round, so its objects link in the browser's order. Both run here against
// one fake compiler; no LLVM is needed.
//   node recompiler/native/tests/compile-library.mjs
import assert from "node:assert/strict";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import {compileLibrary as browserCompile} from "../../web/compile-library.mjs";
import {compileLibrary as nativeCompile, ShardCache} from "../compile.mjs";
import {orderUnitySlots} from "../tools.mjs";

// The two lifts of the Unity vector trace can use different alloca numbers.
// Keep other traces, declarations and non-slot values untouched.
const slots = (pc, first, second) => 'define ptr @sub_' + pc + '(ptr %state) {\n' +
  '  %1 = alloca [16 x i8], align 16\n  %2 = alloca [16 x i8], align 16\n' +
  '  store i32 7, ptr %' + first + '\n  %3 = load i32, ptr %' + first +
  '\n  store i32 %3, ptr %' + second + '\n  ret ptr %state\n}\n';
const other = slots("707f44c0", 2, 1);
assert.equal(orderUnitySlots(other + slots("707f44cc", 2, 1) + other),
  other + slots("707f44cc", 1, 2) + other);

// Traces call two further traces each, some outside the library: three rounds.
const lo = 0x70001000, hi = 0x70100000;
const valid = pc => Number.isSafeInteger(pc) && pc % 4 === 0 && pc >= lo && pc < hi;
const calls = pc => [pc + 0x1000, (pc * 7) % 0x90000 + 0x6ffc0000].map(n => n - n % 4);
function targets(entries) {
  return entries.map(pc => "defined " + pc.toString(16) + "\n" +
    calls(pc).map(n => "extern " + n.toString(16) + "\n").join("")).join("");
}
const heads = Array.from({length:1000}, (_, i) => lo + 0x200 * i + (i % 3) * 4);

async function browserShards(name) {
  const shards = [];
  globalThis.Worker = class {
    postMessage(data) {
      queueMicrotask(async () => {
        if (data.library) { this.heads = data.library.heads; this.onmessage({data:{ready:true}}); return; }
        const entries = (await data.entries.text()).trim().split("\n").map(Number);
        const boundaries = Array.from(new Uint32Array(await this.heads.arrayBuffer()));
        shards.push({entries, boundaries, optimization:data.optimization});
        this.onmessage({data:{object:new Blob(["object"]), targets:targets(entries)}});
      });
    }
    terminate() {}
  };
  const store = new Map();
  // prepareLibrary needs an ELF: a header and one executable segment.
  const elf = new Uint8Array(64 + 56);
  const view = new DataView(elf.buffer);
  view.setUint32(0, 0x7f454c46); elf[4] = 2; elf[5] = 1; view.setUint16(18, 183, true);
  view.setBigUint64(32, 64n, true); view.setUint16(54, 56, true); view.setUint16(56, 1, true);
  view.setUint32(64, 1, true); view.setUint32(68, 5, true);
  view.setBigUint64(64 + 16, BigInt(lo - 0x70000000), true);
  view.setBigUint64(64 + 32, BigInt(hi - lo), true);
  view.setBigUint64(64 + 8, 0n, true);
  const objects = await browserCompile({name, elf:new Blob([elf, new Uint8Array(hi - lo)]), bias:0x70000000, patches:[],
    heads, semantics:new Blob([]), cache:{get:async k => store.get(k), put:async (k, v) => store.set(k, v)}, workers:3});
  return {objects, shards};
}

async function nativeShards(name) {
  const scratch = fs.mkdtempSync(path.join(os.tmpdir(), "native-library-"));
  try {
    const shards = [];
    const tools = {async shard({entries, heads:file, optimization, work}) {
      const list = fs.readFileSync(entries, "utf8").trim().split("\n").map(Number);
      const bytes = fs.readFileSync(file);
      shards.push({entries:list, boundaries:Array.from(new Uint32Array(bytes.buffer, bytes.byteOffset, bytes.length / 4)), optimization});
      const object = path.join(work, "shard.o");
      fs.writeFileSync(object, "object");
      return {object, targets:targets(list)};
    }};
    const image = path.join(scratch, "image");
    fs.writeFileSync(image, "");
    const objects = await nativeCompile({name, image, address:lo, valid, heads, semanticsDir:scratch, tools,
      cache:new ShardCache(path.join(scratch, "cache")), workers:3, scratch});
    // A second run takes every shard from the cache and compiles nothing.
    const before = shards.length;
    const again = await nativeCompile({name, image, address:lo, valid, heads, semanticsDir:scratch, tools,
      cache:new ShardCache(path.join(scratch, "cache")), workers:2, scratch});
    assert.deepEqual(again, objects);
    assert.equal(shards.length, before, "cached shards were compiled again");
    return {objects, shards};
  } finally {
    fs.rmSync(scratch, {recursive:true, force:true});
  }
}

for (const name of ["unity", "il2cpp"]) {
  const browser = await browserShards(name), native = await nativeShards(name);
  assert.ok(browser.objects.length > 10, "the fake library should need several shards");
  assert.ok(new Set(browser.shards.map(s => s.boundaries.length)).size > 1, "the fake library should need several rounds");
  if (name === "unity") assert.equal(browser.shards.filter(s => s.optimization === "-O2").length, 1);
  assert.deepEqual(native.objects, browser.objects);
  const byFirst = list => [...list].sort((a, b) => a.entries[0] - b.entries[0]);
  assert.deepEqual(byFirst(native.shards), byFirst(browser.shards));
}
console.log("native compileLibrary: the browser's shards");

// A warm pre-fix cache must refresh only the affected group once.
{
  const scratch = fs.mkdtempSync(path.join(os.tmpdir(), "unity-slots-"));
  try {
    const heads = Array.from({length:129}, (_, i) => 0x707f44cc - 512 + 4 * i);
    const cacheDir = path.join(scratch, "cache");
    const old = new ShardCache(cacheDir);
    const putOld = async (key, entries) => {
      const file = path.join(scratch, "old.o");
      fs.writeFileSync(file, "old");
      await old.put(key, file, entries.map(n => "defined " + n.toString(16)).join("\n"));
    };
    await putOld("unity-00000", heads.slice(0, 128));
    await putOld("unity-00001", heads.slice(128));
    for (const expected of [1, 0]) {
      const cache = new ShardCache(cacheDir);
      const tools = {async shard({orderSlots, work}) {
        assert.equal(orderSlots, true);
        const object = path.join(work, "new.o");
        fs.writeFileSync(object, "new");
        return {object, targets:"defined 707f44cc"};
      }};
      const keys = await nativeCompile({name:"unity", image:scratch, address:0x70000000, valid:() => true,
        heads, semanticsDir:scratch, tools, cache, workers:2, scratch});
      assert.deepEqual(keys, ["unity-00000", "unity-00001"]);
      assert.equal(cache.compiled, expected);
      assert.equal(fs.readFileSync((await cache.get(keys[0])).object, "utf8"), "old");
      assert.equal(fs.readFileSync((await cache.get(keys[1])).object, "utf8"), "new");
    }
  } finally {
    fs.rmSync(scratch, {recursive:true, force:true});
  }
}
