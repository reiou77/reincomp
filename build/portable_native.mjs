// The portable EXE without a browser: portable_web.cjs's build with the
// native compiler tools recompiler/native/build_tools.py makes. The site is
// the same prepared folder; the result is checked against the expected SHA-256
// ("new" reports it instead) and kept beside the output only if it differs.
//
//   node build/portable_native.mjs SITE APK MASTER OUT TOOLS JOBS DIGEST [--work DIR] [--shards DIR] [--linker native|wasm] [--check N]
//
// --shards DIR keeps the compiled shards in DIR instead of the work folder, so
// builds can share them: a shard is reused only by a build with the same tools,
// kit plan, semantics and entry lists (compile.mjs's generations).
// --check N recompiles N shards spread over the game, the player methods and
// the link with the kit's own WebAssembly tools in Node and stops at the first
// byte that differs. --linker wasm links with the kit's GNU ld in Node.
import fs from "node:fs";
import path from "node:path";
import {compileWindows} from "../recompiler/native/compile.mjs";
import portableKit from "./portable_kit.cjs";

function options(argv) {
  const [site, apk, master, out, tools, count, digest, ...rest] = argv;
  const a = {site, apk, master, out, tools, jobs:Number(count), digest, linker:"native", check:0};
  for (let i = 0; i < rest.length; i += 2) {
    const [flag, value] = [rest[i], rest[i + 1]];
    if (flag === "--work") a.work = value;
    else if (flag === "--shards" && value) a.shards = value;
    else if (flag === "--linker" && ["native", "wasm"].includes(value)) a.linker = value;
    else if (flag === "--check" && /^\d+$/.test(value || "")) a.check = Number(value);
    else throw Error("Unknown option " + flag);
  }
  if (!site || !apk || !master || !out || !tools || !Number.isInteger(a.jobs) || a.jobs < 1 ||
      !(digest === "new" || /^[a-f0-9]{64}$/.test(digest || ""))) throw Error("Invalid build arguments");
  return a;
}

async function main() {
  const [major] = process.versions.node.split(".").map(Number);
  if (major < 20) throw Error("The native build needs Node.js 20 or newer");
  const a = options(process.argv.slice(2));
  const output = path.resolve(a.out);
  const work = path.resolve(a.work || path.join(path.dirname(output), "native-work"));
  await fs.promises.mkdir(work, {recursive:true});
  const partial = path.join(work, "player.partial");
  await fs.promises.rm(partial, {force:true});
  const result = await compileWindows({kit:path.join(a.site, portableKit(a.site, a.apk)), apk:a.apk, master:a.master, output:partial,
    toolsDir:a.tools, work, workers:a.jobs, linker:a.linker, check:a.check, shards:a.shards});
  if (a.digest !== "new" && result !== a.digest)
    throw Error("Source-built EXE differs from the release. SHA-256 " + result + ". Candidate retained at " + partial);
  try {
    await fs.promises.link(partial, output);
  } catch (error) {
    if (!["EPERM", "ENOTSUP", "EXDEV"].includes(error.code)) throw error;
    await fs.promises.copyFile(partial, output, fs.constants.COPYFILE_EXCL);
  }
  await fs.promises.unlink(partial);
  console.log(a.digest === "new" ? "Built EXE SHA-256" : "Verified EXE SHA-256", result);
}

main().catch(error => { console.error(error.stack || error.message); process.exitCode = 1; });
