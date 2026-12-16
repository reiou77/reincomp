// Keep the manifest as the document. Only editor selection and history live
// elsewhere. A saved book can be opened directly by the editor or the game.
const $ = id => document.getElementById(id)
const clamp = (x, lo, hi) => Math.min(hi, Math.max(lo, x))
const choose = (ok, message) => { if (!ok) throw new Error(message) }
const validId = value => typeof value === "string" && /^[a-z][a-z0-9_-]{0,47}$/.test(value)
const flatFile = name => /^[a-zA-Z0-9_-][a-zA-Z0-9_.-]{0,119}$/.test(name)
  && !/^(con|prn|aux|nul|com[0-9]|lpt[0-9])$/i.test(name.split(".")[0])
const isArt = name => /\.(png|jpe?g)$/i.test(name)
const isMusic = name => /\.(mp3|wav|ogg)$/i.test(name)
const number = (v, lo, hi) => Number.isInteger(v) && v >= lo && v <= hi
const sentence = text => typeof text === "string" && text.length <= 2048 && !text.includes("\0")
const label = text => sentence(text) && text.trim().length && text.length <= 100
const clone = value => structuredClone(value)
const assets = new Map()
let book, mainKey, level, walk, route, selected = 0, knot = 0, tab = "art", view = 640, pending = ""
let past = [], future = [], lastSave = ""
const current = () => walk.stops[selected]
const pageFor = stop => book.scenes[stop.scene]
const keysOf = item => Object.keys(item.choices || {})
const mode = item => ["Finish", "Walk", "Choice"][keysOf(item).length]
const range = () => [route.path[0][0], route.path.at(-1)[0]]
const pan = centre => view = clamp(centre, 640, walk.width - 640)
function ground(x) {
  const path = route.path
  const right = path.findIndex(p => p[0] >= x)
  if (right === -1) return path.at(-1)[1]
  if (!right) return path[0][1]
  const [a,b] = path[right-1], [c,d] = path[right]
  return b + (d-b)*(x-a)/(c-a)
}
const pinY = stop => stop.cue.y ?? clamp(ground(stop.x)-walk.height-62,85,615)
function defaults(doc) {
  const first = doc.menu[0].scene, stage = doc.scenes[first], w = stage.walk
  w.height ??= 156
  w.frames ??= 1
  const r = w.picturebook
  r.speed ??= 280
  r.stride ??= 128
  r.sequence ??= true
  for (const stop of w.stops) {
    stop.cue ??= {}
    stop.cue.radius ??= 100
    stop.cue.zoom ??= 110
    stop.cue.trigger ??= "tap"
  }
  return doc
}
function use(doc) {
  book = doc
  mainKey = doc.menu[0].scene
  level = doc.scenes[mainKey]
  walk = level.walk
  route = walk.picturebook
  selected = clamp(selected, 0, walk.stops.length-1)
  knot = clamp(knot, 0, route.path.length-1)
  pending = ""
  pan(view)
}
function newId(prefix) {
  for (let i=1;;i++) if (!Object.hasOwn(book.scenes, prefix+i)) return prefix+i
}
function checkDocument(doc) {
  const supported = "This editor handles one walk with separate stops, each returning, ending or offering two endings. Use mod.json for more complex stories."
  const fields = (obj, names) => choose(obj && typeof obj === "object" && !Array.isArray(obj)
    && Object.keys(obj).every(key => names.split(" ").includes(key)), supported)
  fields(doc,"api id name version author description options scenes menu")
  choose(doc.api === 1 && validId(doc.id),"Give your mod a short ID starting with a lowercase letter. Use lowercase letters, numbers, hyphens and underscores.")
  choose(doc.scenes?.[doc.menu?.[0]?.scene]?.walk?.deck && doc.scenes[doc.menu[0].scene].walk.actor, "Choose the map and character images in Art.")
  choose(label(doc.name) && label(doc.author) && label(doc.version),"Fill in the title, author and version in Book.")
  choose(sentence(doc.description ?? "") && Array.isArray(doc.menu) && doc.menu.length === 1, supported)
  const menu = doc.menu[0]
  fields(menu, "title description direct slot scene")
  choose(label(menu.title) && validId(menu.scene) && sentence(menu.description ?? "")
    && menu.slot==="subquests" && menu.direct===true,supported)
  const scene = doc.scenes[menu.scene]
  fields(scene,"text walk image music")
  const w = scene.walk
  fields(w,"actor deck near frames width height spawn stops picturebook guide")
  const p = w.picturebook
  fields(p,"path marker frame speed sequence stride")
  choose(sentence(scene.text) && number(w.width,1280,16384) && number(w.height,24,480) && number(w.frames,1,64), "Check the map width, character size and frame count in Art.")
  choose(Array.isArray(p.path) && number(p.path.length,2,256) && number(p.speed,40,800)
    && number(p.stride,8,640) && typeof p.sequence === "boolean", "Check the walking speed, stride and path.")
  let x = 39
  for (const pair of p.path) {
    choose(Array.isArray(pair) && pair.length===2 && number(pair[0],x+1,w.width-40) && number(pair[1],0,720),
      "Place the path inside the painting, from left to right.")
    x=pair[0]
  }
  const lo = p.path[0][0], hi = p.path.at(-1)[0]
  choose(number(w.spawn,lo,hi), "Move the starting point onto the path.")
  if (doc.options || w.guide) {
    choose(validId(w.guide) && Object.keys(doc.options ?? {}).length === 1, supported)
    const opt = doc.options[w.guide]
    fields(opt,"label type default help")
    choose(opt.type === "toggle" && label(opt.label) && typeof opt.default === "boolean" && sentence(opt.help ?? ""),supported)
  }
  choose(Array.isArray(w.stops) && number(w.stops.length,1,64), "Add a stop before exporting.")
  const positions = new Set(), seen = new Set([menu.scene])
  function read(key) {
    choose(validId(key) && !seen.has(key) && Object.hasOwn(doc.scenes,key),supported)
    seen.add(key)
    const page = doc.scenes[key]
    fields(page,"text music choices")
    choose(sentence(page.text), "Keep each scene under 2,049 characters.")
    if (page.choices) choose(typeof page.choices === "object" && !Array.isArray(page.choices),supported)
    return page
  }
  for (const stop of w.stops) {
    fields(stop,"x label scene cue")
    choose(label(stop.label), "Name every stop before exporting.")
    choose(number(stop.x,lo,hi) && !positions.has(stop.x), "Put every stop at a different position on the path.")
    positions.add(stop.x)
    const c = stop.cue
    fields(c,"trigger radius zoom y")
    choose(["tap","enter"].includes(c.trigger) && number(c.radius,16,320) && number(c.zoom,100,150)
      && (c.y == null || number(c.y,0,720)), "Check each stop's height, radius and zoom.")
    const page=read(stop.scene), links=keysOf(page)
    choose(links.length<=2 && (links.length!==1 || links[0]===menu.scene),supported)
    for (const key of links) {
      choose(label(page.choices[key]), "Fill in both choice labels before exporting.")
      if (links.length === 2) choose(!keysOf(read(key)).length,supported)
    }
  }
  choose(seen.size===Object.keys(doc.scenes).length,supported)
  const names = new Set()
  function media(name,kind) {
    if (!name) return
    choose(typeof name==="string" && flatFile(name) && kind(name), "Choose PNG or JPEG artwork and WAV, MP3 or OGG audio.")
    names.add(name)
  }
  for (const name of [w.deck,w.actor,scene.image,w.near,p.marker,p.frame]) media(name,isArt)
  for (const entry of Object.values(doc.scenes)) media(entry.music,isMusic)
  return names
}

async function loadAsset(name, bytes) {
  choose(bytes?.length && bytes.length<=64*1024*1024, "Missing or oversized file " + name)
  const art = isArt(name)
  const type = ({png:"image/png",jpg:"image/jpeg",jpeg:"image/jpeg",wav:"audio/wav",ogg:"audio/ogg",mp3:"audio/mpeg"})[name.split(".").pop().toLowerCase()]
  const url = URL.createObjectURL(new Blob([bytes], {type}))
  if (!art) return {url, bytes}
  const image = new Image()
  image.src = url
  try {
    await image.decode()
    choose(image.naturalWidth * image.naturalHeight <= 16777216, "Choose an image under 16 megapixels.")
    return {url, bytes, image}
  } catch (e) {
    URL.revokeObjectURL(url)
    throw new Error("Could not load " + name + ". Use a PNG or JPEG up to 16 megapixels.")
  }
}
function newBook() {
  const walk = {
    width:2560, height:156, frames:1, spawn:240, guide:"hint",
    picturebook:{path:[[80,550],[2480,550]]},
    stops:[{label:"Stop 1", x:840, scene:"stop-1"}]
  }
  // An empty, unsaved document. Only the author's files can supply the art.
  const doc = defaults({
    api:1, id:"my-story", name:"My story", version:"1.0", author:"",
    menu:[{title:"My story",slot:"subquests",direct:true,scene:"start"}],
    options:{hint:{type:"toggle",label:"Show the opening hint",default:true}},
    scenes:{start:{text:"",walk},"stop-1":{text:""}}
  })
  replaceBook(doc, new Map(), "art")
}
async function loadBook(blob) {
  const files = await archive.extract(blob)
  const source = JSON.parse(archive.decode(files.get("mod.json")))
  choose(source?.menu?.length===1 && source.scenes?.[source.menu[0].scene]?.walk?.picturebook?.path,
    "Open a ZIP containing a walkable picturebook.")
  const doc = defaults(source)
  const loaded = new Map()
  try {
    for (const name of checkDocument(doc)) loaded.set(name, await loadAsset(name,files.get(name)))
  } catch (error) {
    for (const a of loaded.values()) URL.revokeObjectURL(a.url)
    throw error
  }
  replaceBook(doc, loaded, "stops")
}
function replaceBook(doc, loaded, panel) {
  clearTimeout(timer)
  $("notice").hidden=true
  $("inspector").parentNode.scrollTop=0
  for (const a of assets.values()) URL.revokeObjectURL(a.url)
  assets.clear()
  for (const [k,v] of loaded) assets.set(k,v)
  selected=knot=0
  view=640
  tab=panel
  use(doc)
  past=[]; future=[]
  lastSave=JSON.stringify(doc)
  update()
}
function packageBook() {
  const names = checkDocument(book)
  const data = new Map([["mod.json", archive.encode(JSON.stringify(book,null,2)+"\n")]])
  for (const name of names) data.set(name, assets.get(name).bytes)
  return archive.build(data)
}
