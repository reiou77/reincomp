import {openApk,patchedMember} from "./apk.mjs";
import {openBuildCache,compileLibrary} from "./compile-library.mjs";

const base=new URL("./",import.meta.url);
async function resource(name){
  const response=await fetch(new URL(name,base));
  if(!response.ok)throw Error("Cannot load "+name+" (HTTP "+response.status+")");
  return response;
}
async function hash(blob){
  const digest=await crypto.subtle.digest("SHA-256",await blob.arrayBuffer());
  return Array.from(new Uint8Array(digest),b=>b.toString(16).padStart(2,"0")).join("");
}

// Pinned independently of file names and of the downloaded game plan. The
// native compiler uses the same checks. See game/regions.json.
export const profiles = {
  global: {
    label:"Global", masterName:"20240404193219.bin.e",
    apkSHA256:"9ded0797ee607b6892b531ba3a02f4c4510774f5fe098ccada78ccff881c9209",
    masterSHA256:"60555788242de9a0580b0d86f6d109d67bd9cabd16d7bcda9b9a99745f270778",
    patchedMasterSHA256:"4ae6359cefe76eeea0c9dd6e818adc86bbe609405febe5f7014ac9f3486894f8",
    masterTablesSHA256:"1b54f24904e84fe7c3b88795ede5fb788ef76ca773981f167ee2719b0da3744f"
  },
  jp: {
    label:"Japanese", masterName:"20240405123139.bin.e",
    apkSHA256:"25b6326c610290dd1f581fc3b41e60efb1126172aae45804d5345caa0b653609",
    masterSHA256:"13730fb40bafaeace7a4eedb3dc9029200bac3ccdc334035bb6d2aebc2209b69",
    patchedMasterSHA256:"62883c200747c81cda6e3536400a8523e172e512fda70bd4131b8a6bf2e4ffd2",
    masterTablesSHA256:"67084386e75b8a14ba1fb86c67ee137d1ed4c1b8f22cb71ce5baaecb7711fd82"
  }
};

export function verifyDigests(apk,master,plan) {
  const region=plan.region ?? "global", profile=profiles[region];
  if(!Object.hasOwn(profiles,region) || plan.apkSHA256!==profile.apkSHA256 ||
     (region==="jp" && plan.masterSHA256!==profile.masterSHA256))
    throw Error("The game plan is for an unsupported release.");
  if(apk!==profile.apkSHA256)throw Error("This runtime needs the original "+profile.label+" 3.7.1 ARM64 APK.");
  if(master!==profile.masterSHA256)throw Error(profile.label+" APK detected. Choose the original "+profile.masterName+".");
  return profile;
}

export async function verifyOriginalInputs(apk,master,plan){
  return verifyDigests(await hash(apk),await hash(master),plan);
}

export async function buildObjects({apk,master,log,progress,workers}){
  const plan=await (await resource("game-plan.json")).json();
  await verifyOriginalInputs(apk,master,plan);
  const read=await openApk(apk), metadata=await patchedMember(read,plan.metadata);
  const semantics=await (await resource("aarch64.bc")).blob();
  const versions=[await hash(semantics),await hash(new Blob([JSON.stringify(plan)]))];
  for(const name of ["lift.wasm","poll.wasm","coff.wasm","toolchain.mjs","translate.mjs","shard-worker.mjs","compile-library.mjs"]){
    versions.push(await hash(await (await resource(name)).blob()));
  }
  const heads=new Map();
  for(const lib of plan.libraries){
    const file=await (await resource(lib.heads)).blob();
    versions.push(await hash(file));
    heads.set(lib.name,(await file.text()).trim().split(/\s+/).map(Number));
  }
  const generation=await hash(new Blob(versions)), cache=await openBuildCache(generation);
  const groups=[];
  try{
    for(const lib of plan.libraries){
      if(log)log("Compiling "+lib.name+" for Windows…");
      const elf=await patchedMember(read,lib);
      const objects=await compileLibrary({name:lib.name,elf,bias:lib.bias,patches:plan.patches,
        heads:heads.get(lib.name),semantics,cache,workers,progress});
      groups.push({name:lib.name,objects});
    }
    return {generation,groups,metadata};
  }finally{cache.close()}
}
