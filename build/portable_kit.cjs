// The file size is only a routing hint. Both compilers verify the SHA-256 of
// both originals against the selected kit before opening the APK.
const fs = require("node:fs");
const path = require("node:path");
const {jp} = require("../game/regions.json");

module.exports = function portableKit(site, apk) {
  if (fs.statSync(apk).size !== jp.apkSize) return "windows";
  if (!fs.existsSync(path.join(site, "windows-jp", "game-plan.json"))) {
    throw Error("This builder does not include the Japanese desktop kit (windows-jp).");
  }
  return "windows-jp";
};
