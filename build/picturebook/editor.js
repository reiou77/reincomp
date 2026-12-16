const inspector=$("inspector")
let timer=0, loading=true
function warn(text) {
  clearTimeout(timer)
  $("notice").textContent=text
  $("notice").hidden=false
  timer=setTimeout(()=>$("notice").hidden=true,4800)
}
function snapshot() { return {data:JSON.stringify(book),tab,selected,knot,view} }
function remember(before) {
  if (before.data===JSON.stringify(book)) return
  past.push(before)
  if (past.length>60) past.shift()
  future=[]
  header()
}
function edit(change) {
  const before=snapshot()
  change()
  remember(before)
  update()
}
function historyStep(forward) {
  const item=(forward?future:past).pop()
  if (!item) return
  ;(forward?past:future).push(snapshot())
  tab=item.tab
  selected=item.selected
  knot=item.knot
  view=item.view
  use(JSON.parse(item.data))
  update()
}
function moveStop(x,y) {
  const spot=current(), px=clamp(x,...range())
  if (!walk.stops.some(s=>s!==spot && s.x===px)) spot.x=px
  if (y!==undefined) spot.cue.y=clamp(y,0,720)
}
function pointLimits() {
  const inside=[walk.spawn,...walk.stops.map(s=>s.x)], path=route.path
  const left=knot ? path[knot-1][0]+1 : 40
  const right=knot===path.length-1 ? walk.width-40 : path[knot+1][0]-1
  return [knot===path.length-1 ? Math.max(...inside,left) : left,
          knot===0 ? Math.min(...inside,right) : right]
}
function movePoint(x,y) {
  route.path[knot]=[clamp(x,...pointLimits()),clamp(y,0,720)]
}
function syncPosition() {
  const stop=tab==="stops"
  const [x,y]=stop ? [current().x,pinY(current())] : route.path[knot]
  if ($("x")) $("x").value=x
  if ($("y")) $("y").value=Math.round(y)
  if ($("spawn")) $("spawn").value=walk.spawn
}
function statusText() {
  if (!book) return
  const messages={
    art:"Replace individual layers. Drag the artwork to pan.",
    book:"Drag the strip below the scene to pan.",
    stops:"Drag a marker to move it. Drag the background to pan.",
    path:"Drag a point, or tap the line to add one.",
    stop:"Tap the artwork to place a new stop.",
    point:"Tap the artwork to add a point.",
    spawn:"Tap the path to set the start."
  }
  $("status").textContent=sim ? (sim.finished ? "Tap to return to the editor." :
    sim.page ? "Tap the page to continue." : "Tap a mark or walk with A / D and press Enter.") : messages[pending || tab]
  if (!walk.deck) $("status").textContent="Choose your artwork or open a picturebook ZIP."
  else if (!walk.actor) $("status").textContent="Add a character under Art to preview the walk."
  $("coords").textContent=sim || !walk.deck ? "" : walk.width+" × 720"
}
function header() {
  const locked=loading || !!sim
  $("title").textContent=book ? book.name : ""
  for (const id of ["newBook","open","export"]) $(id).disabled=locked
  $("preview").disabled=loading || !walk?.deck || !walk?.actor
  $("export").disabled=locked || !walk?.deck || !walk?.actor
  $("startMap").disabled=locked
  $("undo").disabled=locked || !past.length
  $("redo").disabled=locked || !future.length
  $("preview").textContent=sim ? "■ Edit" : "▶ Preview"
  $("preview").setAttribute("aria-pressed",!!sim)
  for (const b of document.querySelectorAll("[data-tab]")) {
    b.setAttribute("aria-pressed",b.dataset.tab===tab && !sim)
    b.disabled=locked
  }
}
function update() {
  header()
  statusText()
  inspect()
  draw()
}
function node(tag,parent,text,cls) {
  const el=document.createElement(tag)
  if (text!=null) el.textContent=text
  if (cls) el.className=cls
  parent.append(el)
  return el
}
function row() {return node("div",inspector,null,"row")}
function bar() {return node("div",inspector,null,"bar bottom")}
function btn(parent,text,action,cls="outline",hint="") {
  const b=node("button",parent,text,cls)
  b.onclick=action
  if (hint) {b.title=hint;b.setAttribute("aria-label",hint)}
  return b
}
function field(parent,caption,obj,key,opt={}) {
  const wrap=node("label",parent,caption)
  const el=node(opt.lines ? "textarea" : "input",wrap)
  if (opt.lines) el.rows=opt.lines
  if (opt.id) el.id=opt.id
  if (opt.placeholder) el.placeholder=opt.placeholder
  if (opt.bounds) {
    el.type="number"
    ;[el.min,el.max]=opt.bounds
    el.step=1
  } else el.maxLength=opt.limit || (opt.lines?2048:100)
  el.value=obj[key] ?? opt.fallback ?? ""
  let before
  el.onfocus=()=>before=snapshot()
  el.onblur=()=>{before=null;header()}
  const apply=value=>{
    if (opt.write) opt.write(value)
    else obj[key]=value
    draw()
    header()
    if (before && before.data!==JSON.stringify(book)) {
      $("undo").disabled=false
      $("redo").disabled=true
    }
  }
  el.oninput=()=>{
    if (!before) before=snapshot()
    if (opt.bounds) {
      if (number(el.valueAsNumber,...opt.bounds)) apply(el.valueAsNumber)
    } else apply(el.value)
  }
  el.onchange=()=>{
    if (opt.bounds) {
      const value=el.value==="" ? obj[key] ?? opt.fallback : Math.round(el.valueAsNumber)
      apply(clamp(value,...opt.bounds))
      el.value=opt.read ? opt.read() : obj[key]
    }
    if (before) remember(before)
    before=null
  }
  return el
}
function select(parent,title,items,value,set) {
  const el=node("select",node("label",parent,title))
  for (const [key,caption] of Object.entries(items)) node("option",el,caption).value=key
  el.value=value
  el.onchange=()=>set(el.value)
  return el
}
function check(title,obj,key) {
  const wrap=node("label",inspector,null,"check")
  const el=node("input",wrap)
  el.type="checkbox"
  el.checked=obj[key]
  el.onchange=()=>edit(()=>obj[key]=el.checked)
  node("span",wrap,title)
}
function navigatorBar(title,index,count,go) {
  const line=node("div",inspector,null,"bar")
  node("span",line,title+" "+(index+1)+" / "+count,"kicker")
  const actions=node("div",line,null,"buttons")
  btn(actions,"←",()=>go(index-1),"","Previous "+title.toLowerCase()).disabled=index===0
  btn(actions,"→",()=>go(index+1),"","Next "+title.toLowerCase()).disabled=index===count-1
}
function bringIntoView() {
  if (picture.getBoundingClientRect().top<0) $("work").scrollIntoView({block:"start"})
}
function goStop(i) {
  bringIntoView()
  selected=i
  pending=""
  pan(current().x)
  update()
}
function togglePlacement(type) {
  pending=pending===type ? "" : type
  if (pending) bringIntoView()
  update()
}
function placement(parent,type,text) {
  btn(parent,pending===type ? "Cancel" : text,()=>togglePlacement(type),pending===type?"outline active":"outline")
}
function removeBranches(item) {
  for (const key of keysOf(item)) if (key!==mainKey) delete book.scenes[key]
  delete item.choices
}
function after(item,value) {
  removeBranches(item)
  if (value==="Walk") item.choices={[mainKey]:"Keep walking"}
  if (value==="Choice") {
    item.choices={}
    for (let i=0;i<2;i++) {
      const key=newId("ending-")
      item.choices[key]=i ? "Leave it" : "Take it"
      book.scenes[key]={text:""}
    }
  }
}
function stopPanel() {
  const stops=walk.stops
  const s=current(), item=pageFor(s), cue=s.cue
  navigatorBar("Stop",selected,stops.length,goStop)
  field(inspector,"Stop name",s,"label",{id:"caption"})
  const xy=row()
  field(xy,"Position X",s,"x",{bounds:range(),id:"x",write:x=>{
    moveStop(x)
    if (cue.y==null) $("y").value=Math.round(pinY(s))
    pan(s.x)
  }})
  field(xy,"Marker Y",cue,"y",{bounds:[0,720],id:"y",fallback:Math.round(pinY(s))})
  select(inspector,"Open when",{tap:"Player examines the marker",enter:"Player walks up"},cue.trigger,
    v=>edit(()=>cue.trigger=v))
  const detail=row()
  field(detail,"Reach (px)",cue,"radius",{bounds:[16,320]})
  field(detail,"Zoom (%)",cue,"zoom",{bounds:[100,150]})
  field(inspector,"Story text",item,"text",{lines:5,id:"story",placeholder:"Write the first line here…" })
  node("p",inspector,"One line per tap. Leave a blank line to turn the page.","small")
  const follow=select(inspector,"After reading",{Walk:"Keep walking",Finish:"End the story",Choice:"Offer two endings"},mode(item),
    async v=>{
      if (mode(item)==="Choice" && !await ask("Replace the endings?","Both endings at this stop will be removed. You can undo the change.","Replace")) {
        follow.value="Choice";return
      }
      edit(()=>after(item,v))
    })
  if (mode(item)==="Choice") {
    keysOf(item).forEach((key,i)=>{
      node("h3",inspector,"Ending "+(i+1))
      field(inspector,"Button label",item.choices,key)
      field(inspector,"Ending text",book.scenes[key],"text",{lines:4})
      assetRow("Ending music",book.scenes[key],"music",true)
    })
  }
  const controls=bar()
  placement(controls,"stop","+ Add stop")
  btn(controls,"Delete stop",()=>edit(()=>{
    removeBranches(item)
    delete book.scenes[s.scene]
    stops.splice(selected,1)
    selected=Math.min(selected,stops.length-1)
    pan(current().x)
  }),"danger").disabled=stops.length===1
  if (stops.length>1) {
    const order=bar()
    const reorder=i=>edit(()=>{
      stops.splice(i,0,stops.splice(selected,1)[0])
      selected=i
    })
    btn(order,"Move earlier",()=>reorder(selected-1),"smallBtn").disabled=selected===0
    btn(order,"Move later",()=>reorder(selected+1),"smallBtn").disabled=selected===stops.length-1
    check("Visit stops in order",route,"sequence")
    if (route.sequence && stops.some((s,i)=>i<stops.length-1 && mode(pageFor(s))!=="Walk"))
      node("p",inspector,"An ending comes before the last stop. Move it later to make every stop reachable.")
  }
}
function pathPanel() {
  const path=route.path
  navigatorBar("Point",knot,path.length,i=>{knot=i;pan(path[i][0]);bringIntoView();update()})
  const xy=row()
  field(xy,"Position X",path[knot],0,{bounds:pointLimits(),id:"x",write:x=>{
    path[knot][0]=x
    pan(x)
  }})
  field(xy,"Ground Y",path[knot],1,{bounds:[0,720],id:"y"})
  const tools=bar()
  placement(tools,"point","+ Add point")
  btn(tools,"Delete point",()=>edit(()=>{path.splice(knot,1);knot=Math.min(knot,path.length-1)}),"danger")
    .disabled=path.length<=2 || knot===0 || knot===path.length-1
  node("p",inspector,"The line follows the character’s feet. Its ends keep the start and all stops in reach.")
  btn(inspector,"Flatten at selected height",()=>edit(()=>{
    const y=path[knot][1]
    route.path=range().map(x=>[x,y])
    knot=Number(path[knot][0]>walk.width/2)
    pending=""
  }))
  node("hr",inspector)
  field(inspector,"Start X",walk,"spawn",{bounds:range(),id:"spawn",write:x=>{walk.spawn=x;pan(x)}})
  placement(inspector,"spawn","Place start on map")
  node("h3",inspector,"Movement")
  const speed=row()
  field(speed,"Speed (px/s)",route,"speed",{bounds:[40,800]})
  field(speed,"Stride (px)",route,"stride",{bounds:[8,640]})
}
function requestFile(accept,action) {
  const input=$("upload")
  input.value=""
  input.accept=accept
  input.onchange=async()=>{
    const file=input.files[0]
    if (!file || loading) return
    loading=true
    header()
    try {await action(file)}
    catch (e) {warn(e.message)}
    finally {loading=false;header()}
  }
  input.click()
}
function fitWidth(next) {
  const factor=next/walk.width
  const scale=x=>clamp(Math.round(x*factor),40,next-40)
  const path=route.path.map(([x,y])=>[scale(x),y])
  const stops=walk.stops.map(s=>scale(s.x))
  choose(path.every(([x],i)=>!i || path[i-1][0]<x) && new Set(stops).size===stops.length,
    "Two points overlap at this width. Move them farther apart before resizing.")
  walk.spawn=scale(walk.spawn)
  route.path=path
  walk.stops.forEach((s,i)=>s.x=stops[i])
  walk.width=next
  pan(view*factor)
}
async function replaceAsset(obj,key,file,music) {
  choose(file.size<=64*1024*1024 && (music ? isMusic : isArt)(file.name),
    music ? "Use WAV, MP3 or OGG audio under 64 MiB." : "Use a PNG or JPEG under 64 MiB.")
  const ext=file.name.split(".").pop().toLowerCase()
  let base=file.name.slice(0,-ext.length-1).replace(/[^a-zA-Z0-9_-]+/g,"-").slice(0,80) || key
  if (!flatFile(base+"."+ext)) base=key
  let name=base+"."+ext
  const used=new Set([...assets.keys()].map(s=>s.toLowerCase()))
  for (let n=2;used.has(name.toLowerCase());n++) name=base+"-"+n+"."+ext
  const asset=await loadAsset(name,new Uint8Array(await file.arrayBuffer()))
  try {
    const before=snapshot()
    if (key==="deck") fitWidth(clamp(Math.round(asset.image.width*720/asset.image.height),1280,16384))
    if (key==="actor") walk.frames=1
    assets.set(name,asset)
    obj[key]=name
    remember(before)
    update()
  } catch (e) {
    URL.revokeObjectURL(asset.url)
    throw e
  }
}
function assetRow(title,obj,key,music=false) {
  const holder=node("div",inspector,null,"file")
  const name=obj[key], asset=assets.get(name)
  if (asset?.image) {
    const pic=node("img",holder)
    pic.alt=""
    pic.src=asset.url
  }
  const text=node("div",holder)
  node("b",text,title)
  node("span",text,name || (["actor","deck"].includes(key) ? "Required" : "Optional"))
  btn(holder,asset?"Change":"Choose",()=>requestFile(music?".wav,.mp3,.ogg":".png,.jpg,.jpeg",
    file=>replaceAsset(obj,key,file,music)),"outline","Choose "+title.toLowerCase())
  if (asset && !["actor","deck"].includes(key)) {
    btn(holder,"×",()=>edit(()=>delete obj[key]),"smallBtn","Remove "+title.toLowerCase())
  }
}
function artPanel() {
  node("h2",inspector,"Artwork")
  node("p",inspector,"Use PNG or JPEG. The map sets the walking width and rescales the path.")
  assetRow("Map",walk,"deck")
  assetRow("Character",walk,"actor")
  const sizes=row()
  sizes.style.marginTop="14px"
  field(sizes,"Height (px)",walk,"height",{bounds:[24,480]})
  field(sizes,"Frames",walk,"frames",{bounds:[1,64]})
  node("p",inspector,"A single image works. For a sprite strip, put the idle pose first, then the walking poses.","small")
  assetRow("Distant view",level,"image")
  assetRow("Foreground",walk,"near")
  assetRow("Frame",route,"frame")
  assetRow("Marker",route,"marker")
  assetRow("Music",level,"music",true)
}
function bookPanel() {
  node("h2",inspector,"Story details")
  field(inspector,"Title",book,"name",{write:v=>{
    const auto=book.id===slug(book.name)
    book.name=book.menu[0].title=v
    if (auto) {book.id=slug(v);$("modId").value=book.id}
  }})
  field(inspector,"Mod ID",book,"id",{limit:48,id:"modId"})
  node("p",inspector,"Give each new story its own ID. Keep it when updating a published story.","small")
  field(inspector,"Author",book,"author",{placeholder:"Your name"})
  field(inspector,"Version",book,"version")
  field(inspector,"Description",book,"description",{lines:3,write:v=>book.description=book.menu[0].description=v})
  node("hr",inspector)
  field(inspector,"Opening hint",level,"text",{lines:2})
  if (walk.guide) check("Show by default",book.options[walk.guide],"default")
  node("p",inspector,"Export the ZIP, then import it in Bunker’s External Mods. Open the story in Quests → Subquests.")
}
function slug(text) {
  return text.toLowerCase().trim().replace(/[^a-z0-9]+/g,"-").replace(/^[^a-z]+/,"").replace(/-$/,"").slice(0,48) || "my-story"
}
function inspect() {
  inspector.replaceChildren()
  if (sim) {
    node("h2",inspector,book.name)
    node("p",inspector,"Check the walk and story flow here. The game supplies its own lettering, timing, markers and audio.")
    node("h3",inspector,"Route")
    walk.stops.forEach((s,i)=>node("p",inspector,(i+1)+"   "+s.label))
    return
  }
  ;({stops:stopPanel,path:pathPanel,art:artPanel,book:bookPanel})[tab]()
}
function ask(title,detail,action) {
  const dlg=$("confirm")
  $("question").textContent=title
  $("detail").textContent=detail
  $("proceed").textContent=action
  dlg.returnValue=""
  dlg.showModal()
  return new Promise(resolve=>dlg.onclose=()=>resolve(dlg.returnValue==="ok"))
}
async function discard() {
  return !book || JSON.stringify(book)===lastSave || await ask("Leave this book?","Unsaved edits will be lost. Export a ZIP first to keep them.","Leave")
}
for (const b of document.querySelectorAll("[data-tab]")) b.onclick=()=>{
  tab=b.dataset.tab
  pending=""
  $("inspector").parentNode.scrollTop=0
  if (tab==="path") {
    knot=route.path.reduce((best,p,i)=>Math.abs(p[0]-view)<Math.abs(route.path[best][0]-view)?i:best,0)
  } else if (tab==="stops" && Math.abs(current().x-view)>610) pan(current().x)
  update()
}
$("preview").onclick=()=>{if(sim)endPreview();else startPreview()}
$("undo").onclick=()=>historyStep(false)
$("redo").onclick=()=>historyStep(true)
$("newBook").onclick=async()=>{
  if (!await discard()) return
  newBook()
}
$("open").onclick=()=>requestFile(".zip",async file=>{if(await discard())await loadBook(file)})
$("export").onclick=async()=>{
  try {
    if (route.sequence && walk.stops.some((s,i)=>i<walk.stops.length-1 && mode(pageFor(s))!=="Walk")) {
      throw new Error("An early ending blocks the next stop. Set it to Keep walking or move it to the end.")
    }
    if (!walk.stops.some(s=>mode(pageFor(s))!=="Walk") &&
        !await ask("Leave the route open?","All stops return to walking. Players can use Exit at any time.","Export")) return
    const link=document.createElement("a")
    link.href=URL.createObjectURL(packageBook())
    link.download=book.id+".zip"
    link.click()
    setTimeout(()=>URL.revokeObjectURL(link.href),30000)
    lastSave=JSON.stringify(book)
    warn("Exported "+link.download+". You can reopen it here or import it in Bunker.")
  } catch(e) {warn(e.message)}
}
window.addEventListener("beforeunload",e=>{
  if (book && lastSave!==JSON.stringify(book)) {e.preventDefault();e.returnValue=""}
})
$("startMap").onclick=()=>requestFile(".png,.jpg,.jpeg",file=>replaceAsset(walk,"deck",file,false))
$("starter").ondragover=e=>{e.preventDefault();e.dataTransfer.dropEffect="copy"}
$("starter").ondrop=async e=>{
  e.preventDefault()
  const file=e.dataTransfer.files[0]
  if (!file || loading) return
  loading=true
  header()
  try {await replaceAsset(walk,"deck",file,false)}
  catch(e){warn(e.message)}
  finally {loading=false;header()}
}
loading=false
newBook()
