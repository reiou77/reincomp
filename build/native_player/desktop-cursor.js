// Decode only in the browser. The game receives a bounded RGBA square and
// click point, independent of the original image format and local path.
(() => {
  const form = document.querySelector('form[action="/controller"]');
  if (!form?.elements.pointer) return;
  const field = form.elements.pointer;
  const saved = field.value;
  const get = name => form.querySelector("#pointer-" + name);
  const mode = get("mode"), size = get("size"), file = get("file"), target = get("target");
  const message = get("message"), preview = get("test").querySelector("canvas");
  const side = 96, clamp = n => Math.max(0, Math.min(side - 1, n));
  const canvas = () => {
    const c = document.createElement("canvas");
    c.width = c.height = side;
    return c;
  };
  // CUR uses the ICO directory with a hotspot in place of planes/bit depth.
  // Let WebView2 decode a single icon, so the selected hotspot always matches.
  function cursorIcon(data) {
    const count = data.getUint16(4, true);
    if (data.getUint32(0, true) !== 0x20000 || !count || count > 256) throw Error();
    let best;
    for (let i = 0; i < count; ++i) {
      const p = 6 + i * 16, w = data.getUint8(p) || 256, h = data.getUint8(p+1) || 256;
      const x = data.getUint16(p+4, true), y = data.getUint16(p+6, true);
      const length = data.getUint32(p+8, true), start = data.getUint32(p+12, true);
      if (x >= w || y >= h || start < 6 + 16*count || !length || start + length > data.byteLength) continue;
      if (!best || w*h > best.w*best.h) best = {p, w, h, x, y, length, start};
    }
    if (!best) throw Error();
    const {p, w, h, x, y, length, start} = best;
    const header = new DataView(new ArrayBuffer(22));
    header.setUint16(2, 1, true);
    header.setUint16(4, 1, true);
    header.setUint32(6, data.getUint32(p, true), true);
    header.setUint32(14, length, true);
    header.setUint32(18, 22, true);
    const blob = new Blob([header, data.buffer.slice(start, start + length)], {type:"image/x-icon"});
    return {blob, w, h, x, y};
  }
  async function decode(f) {
    if (f.size > 4 * 1024 * 1024 || f.size < 24) throw Error();
    const data = new DataView(await f.arrayBuffer());
    let source;
    if (data.getUint32(0) === 0x89504e47 && data.getUint32(4) === 0x0d0a1a0a) {
      const w = data.getUint32(16), h = data.getUint32(20);
      if (data.getUint32(12) !== 0x49484452 || !w || !h || w > 2048 || h > 2048) throw Error();
      source = {blob:new Blob([data], {type:"image/png"}), w, h, x:0, y:0};
    } else if (file.accept.includes(".cur")) source = cursorIcon(data);
    else throw Error();
    // Decode the bytes directly. The in-game WebView2 cannot load blob URLs
    // through the same image path as the standalone browser.
    const img = await createImageBitmap(source.blob);
    try {
      if (img.width !== source.w || img.height !== source.h) throw Error();
      const image = canvas(), ctx = image.getContext("2d");
      const scale = side / Math.max(source.w, source.h);
      ctx.imageSmoothingQuality = "high";
      ctx.drawImage(img, 0, 0, source.w*scale, source.h*scale);
      if (!ctx.getImageData(0, 0, side, side).data.some((v, i) => i%4 === 3 && v)) throw Error();
      return {image, x:Math.floor(source.x*scale), y:Math.floor(source.y*scale)};
    } finally { img.close(); }
  }
  let custom;
  if (saved.startsWith("custom,")) {
    const [, pixels, x, y, hex] = saved.split(",");
    const image = canvas(), rgba = new Uint8ClampedArray(side*side*4);
    for (let i=0; i<rgba.length; i++) rgba[i] = parseInt(hex.slice(i*2, i*2+2), 16);
    image.getContext("2d").putImageData(new ImageData(rgba, side, side), 0, 0);
    custom = {image, x:+x, y:+y, hex};
    mode.value = "custom";
    size.value = pixels;
  }
  let generation = 0;
  const formats = file.accept.includes(".cur") ? "PNG or Windows CUR" : "PNG";
  function render(error = "") {
    const enabled = mode.value === "custom", n = +size.value;
    get("editor").hidden = !enabled;
    file.required = enabled && !custom;
    if (!enabled) { field.value = "system"; return; }
    target.parentNode.hidden = !custom;
    size.disabled = !custom;
    form.querySelector('output[for="pointer-size"]').textContent = n + " px";
    message.toggleAttribute("data-error", !!error);
    get("pick-label").textContent = custom ? "Replace image" : "Choose image";
    const stored = custom && saved.endsWith("," + custom.hex);
    message.textContent = error || (stored ? "Using your saved cursor image." :
      formats + " · up to 4 MB. A copy is saved with your controls.");
    if (!custom) { field.value = "system"; return; }
    const {image, x, y} = custom;
    if (!custom.hex) {
      const data = image.getContext("2d").getImageData(0, 0, side, side).data;
      custom.hex = Array.from(data, v => v.toString(16).padStart(2, "0")).join("");
    }
    field.value = ["custom", n, x, y, custom.hex].join(",");
    const px = Math.floor(x*n/side), py = Math.floor(y*n/side);
    get("coords").textContent = "X " + px + "   Y " + py;
    const ctx = target.getContext("2d");
    ctx.clearRect(0, 0, 192, 192);
    ctx.drawImage(image, 0, 0, 192, 192);
    ctx.beginPath();
    ctx.moveTo(2*x + 1, 0); ctx.lineTo(2*x + 1, 192);
    ctx.moveTo(0, 2*y + 1); ctx.lineTo(192, 2*y + 1);
    ctx.lineWidth = 3; ctx.strokeStyle = "#fff"; ctx.stroke();
    ctx.lineWidth = 1; ctx.strokeStyle = "#913714"; ctx.stroke();
    preview.width = preview.height = n;
    preview.getContext("2d").drawImage(image, 0, 0, n, n);
    get("test").style.cursor = "url(" + preview.toDataURL() + ") " + px + " " + py + ", auto";
  }
  file.addEventListener("change", async () => {
    const f = file.files[0];
    if (!f) return;
    const serial = ++generation;
    file.setCustomValidity("Wait for the image preview.");
    try {
      const choice = await decode(f);
      if (serial !== generation) return;
      custom = choice;
      render();
    } catch {
      if (serial !== generation) return;
      file.value = "";
      render("Could not read this image. Choose a visible " + formats + " file up to 4 MB and 2048 × 2048 px.");
    } finally {
      if (serial === generation) file.setCustomValidity("");
    }
  });
  target.addEventListener("click", e => {
    const rect = target.getBoundingClientRect();
    custom.x = clamp(Math.floor((e.clientX - rect.left)*side/rect.width));
    custom.y = clamp(Math.floor((e.clientY - rect.top)*side/rect.height));
    render();
  });
  target.addEventListener("keydown", e => {
    const step = {ArrowLeft:[-1,0], ArrowRight:[1,0], ArrowUp:[0,-1], ArrowDown:[0,1]}[e.key];
    if (!step) return;
    e.preventDefault();
    custom.x = clamp(custom.x + step[0]);
    custom.y = clamp(custom.y + step[1]);
    render();
  });
  function switchMode() {
    generation++;
    file.setCustomValidity("");
    file.value = "";
    render();
  }
  get("reset").addEventListener("click", () => {
    mode.value = "system";
    size.value = 32;
    custom = undefined;
    switchMode();
    mode.focus();
  });
  mode.addEventListener("change", switchMode);
  size.addEventListener("input", () => render());
  render();
})();
