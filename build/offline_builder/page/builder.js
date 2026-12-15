// The offline builder's page. It runs the web builder's own workers
// (windows-worker.js, linux-worker.js) and hands the result to the builder
// program, which saves it.
const $ = id => document.getElementById(id);
const say = text => fetch("log", {method: "POST", body: text}).catch(() => {});
function log(text) {
  $("log").textContent += text + "\n";
  say(text);
}
const platform = () => document.querySelector("input[name=platform]:checked")?.value;
let info, building = false;
let inputs, revision = 0;
const checked = new WeakMap();

function identify(file, kind) {
  if (!file) return null;
  let checks = checked.get(file);
  if (!checks) checked.set(file, checks = {});
  return checks[kind] ??= inputs.identifyInput(file, kind);
}

async function selection(target, game, master) {
  if (!inputs) return { release: info };
  const [apk, data] = await Promise.all([identify(game, "apk"), identify(master, "master")]);
  const mismatch = inputs.pairError(apk, data);
  if (mismatch) throw Error(mismatch);
  const region = apk || data;
  if (!region) return {};
  const profile = inputs.desktopProfiles[region];
  const release = region === "jp" ? info.jp : info;
  if (target === "windows" ? !release.windowsRuntime : !release.linuxRelease?.asset) {
    throw Error("This builder does not include the " + profile.label + " " + target + " runtime.");
  }
  return { profile, release, region };
}

async function update() {
  const id = ++revision;
  for (const element of document.querySelectorAll("#game, #master, input[name=platform]")) {
    element.disabled = building || (element.name === "platform" && !info[element.value]);
  }
  $("build").disabled = true;
  if (building) return;
  const game = $("game").files[0], master = $("master").files[0];
  const status = $("file-status");
  if (inputs) {
    const profiles = inputs.desktopProfiles;
    $("expected").textContent = (info.windowsRuntime ? profiles.global.masterName + " or " : "") + profiles.jp.masterName;
    status.textContent = game || master ? "Checking the selected files…" : "";
  }
  try {
    const {profile} = await selection(platform(), game, master);
    if (id !== revision) return;
    if (profile) {
      $("expected").textContent = profile.masterName;
      status.textContent = profile.label + " " + (game && master ? "APK and master data verified." :
        game ? "APK verified. Choose " + profile.masterName + "." : "master data verified. Choose the matching APK.");
    }
    $("build").disabled = !platform() || !game || !master;
  } catch (error) {
    if (id === revision) status.textContent = error.message;
  }
}

async function build(target, game, master) {
  building = true;
  update();
  $("log").textContent = "";
  try {
    // CLI requests also pass through the same pairing checks before routing.
    const {region, release} = await selection(target, game, master);
    const jp = region === "jp";
    if (target === "windows" ? !release.windowsRuntime : !release.linuxRelease?.asset)
      throw Error("This builder does not include the matching " + target + " runtime.");
    const blob = await new Promise((resolve, reject) => {
      const worker = new Worker(target + "-worker.js", {type: "module"});
      const end = (act, value) => { worker.terminate(); act(value); };
      worker.onerror = event => end(reject, Error(event.message || "The build worker could not start."));
      worker.onmessage = ({data}) => {
        if (data.type === "log") log(data.value);
        if (data.type === "error") end(reject, Error(data.value));
        if (data.type === "done") end(resolve, data.value.blob);
      };
      worker.postMessage({platform: target, game, master, windowsRuntime: release.windowsRuntime, linuxRelease: release.linuxRelease});
    });
    log("Saving the build…");
    const saved = await fetch("result/" + target + (jp ? "-jp" : ""), {method: "POST", body: blob});
    if (!saved.ok) throw Error(await saved.text());
    const {path} = await saved.json();
    $("log").textContent += "Done. Saved as " + path + "\n" + (target === "linux"
      ? "Extract the tar on Linux and run ./Play.sh. The runtime is inside it, so the first start downloads nothing.\n"
      : "The build is two files, the EXE and the .pak beside it. Keep them together in a folder of their own and open the EXE.\n");
  } catch (error) {
    $("log").textContent += "Build failed: " + (error.message || error) + "\n";
    await fetch("failed", {method: "POST", body: "Build failed: " + (error.stack || error)}).catch(() => {});
  } finally {
    building = false;
    update();
  }
}

async function input(name) {
  const response = await fetch("input/" + name);
  if (!response.ok) throw Error("Unable to read the " + name);
  return response.blob();
}

try {
  info = await (await fetch("info")).json();
  if (info.jp) {
    inputs = await import("./desktop-inputs.js");
    $("regions").textContent = info.windowsRuntime ? "Global or Japanese" : "Japanese";
  }
  $("release").textContent = `reincomp ${info.version} on Bunker ${info.bunkerVersion}. Builds are saved in ${info.out}`;
  for (const radio of document.querySelectorAll("input[name=platform]")) {
    radio.disabled = !info[radio.value];
    radio.addEventListener("change", update);
  }
  const first = document.querySelector("input[name=platform]:not(:disabled)" +
    (navigator.platform.startsWith("Win") ? "" : "[value=linux]")) || document.querySelector("input[name=platform]:not(:disabled)");
  if (first) first.checked = true;
  $("game").addEventListener("change", update);
  $("master").addEventListener("change", update);
  $("build").addEventListener("click", () => build(platform(), $("game").files[0], $("master").files[0]));
  update();
  if (info.auto) await build(info.auto, await input("apk"), await input("master"));
} catch (error) {
  $("log").textContent = "The builder program is not answering. Start it again.\n" + error;
  fetch("failed", {method: "POST", body: String(error.stack || error)}).catch(() => {});
}
