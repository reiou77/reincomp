const picture = $("picture"), overview = $("overview")
const ctx = picture.getContext("2d"), mini = overview.getContext("2d")
let drag, scrubbing=false, sim=null, tick=0, lastTime=0, keyDir=0
const art = name => assets.get(name)?.image
const first = () => sim.read.findIndex(v => !v)
const available = i => !sim || (!sim.read[i] && (!route.sequence || i===first()))
const stopX = stop => stop.x-view+640

function disk(g,x,y,r,hot,text="") {
  g.fillStyle=hot ? "#b33f24" : "#1e302f"
  g.strokeStyle="#fff4dc"
  g.lineWidth=r/7
  g.beginPath()
  g.arc(x,y,r,0,2*Math.PI)
  g.fill()
  g.stroke()
  if (text!=="") {
    g.fillStyle="#fff6df"
    g.font="bold "+Math.round(r*1.13)+"px Segoe UI, sans-serif"
    g.textAlign="center"
    g.textBaseline="middle"
    g.fillText(text,x,y-1)
  }
}
function showPath(g,x,y,edit) {
  g.beginPath()
  for (const [px,py] of route.path) g.lineTo(x(px),y(py))
  g.lineJoin="round"
  g.strokeStyle="#111e20c9"
  g.lineWidth=edit?9:4
  g.stroke()
  g.strokeStyle="#ffe7b5"
  g.lineWidth=edit?4:2
  g.stroke()
}
function mapView() {
  // Match the strip's actual aspect ratio so handles stay round on phones.
  const w=overview.clientWidth*2, h=overview.clientHeight*2
  if (!w || !h) return
  if (overview.width!==w || overview.height!==h) {
    overview.width=w
    overview.height=h
  }
  const x=at=>at*w/walk.width, y=py=>py*h/720
  mini.fillStyle="#8f8873"
  mini.fillRect(0,0,w,h)
  if (art(level.image)) mini.drawImage(art(level.image),0,0,w,h)
  if (art(walk.deck)) mini.drawImage(art(walk.deck),0,0,w,h)
  if (art(walk.near)) mini.drawImage(art(walk.near),0,0,w,h)
  const left=x(view-640), right=x(view+640)
  mini.fillStyle="#111d20ac"
  mini.fillRect(0,0,left,h)
  mini.fillRect(right,0,w-right,h)
  showPath(mini,x,y,false)
  mini.strokeStyle="#fff2d4"
  mini.lineWidth=3
  mini.strokeRect(left+1.5,1.5,right-left-3,h-3)
  walk.stops.forEach((s,i) => {
    if (sim && sim.read[i]) return
    const hot=sim ? first()===i : tab==="stops" && selected===i
    disk(mini,x(s.x),h*.5,hot?25:20,hot,i+1)
  })
  disk(mini,x(sim?.at ?? walk.spawn),y(ground(sim?.at ?? walk.spawn)),6,true)
}
new ResizeObserver(()=>{if (book) draw()}).observe(overview)
function draw() {
  if (!book) return
  const offset=walk.width/2-view
  ctx.save()
  ctx.fillStyle="#1a2325"
  ctx.fillRect(0,0,1280,720)
  $("starter").hidden=!!walk.deck
  if (!walk.deck) {
    ctx.restore()
    mini.clearRect(0,0,overview.width,overview.height)
    return
  }
  const zoom=sim?.zoom || 1
  ctx.translate(640,360)
  ctx.scale(zoom,zoom)
  ctx.translate(-640,-360)
  if (art(level.image)) ctx.drawImage(art(level.image),-80+offset*144/walk.width,0,1440,720)
  ctx.drawImage(art(walk.deck),640-view,0,walk.width,720)
  const at=sim?.at ?? walk.spawn, foot=ground(at), face=sim?.face ?? 1
  const actor=art(walk.actor), fw=actor ? actor.width/walk.frames : 0
  const pose=sim?.walking && walk.frames>1 ? 1+Math.floor(sim.travel*(walk.frames-1)/route.stride)%(walk.frames-1) : 0
  const width=actor ? walk.height*fw/actor.height : walk.height*.45
  ctx.save()
  ctx.translate(640+at-view,foot)
  ctx.scale(face,1)
  ctx.fillStyle="#1a1c1daa"
  ctx.fillRect(-walk.height*.215,-1.5,walk.height*.43,3)
  if (actor) ctx.drawImage(actor,fw*pose,0,fw,actor.height,-width/2,-walk.height,width,walk.height)
  else {
    ctx.fillStyle="#18202066"
    ctx.strokeStyle="#fff3d6"
    ctx.setLineDash([8,6])
    ctx.lineWidth=2
    ctx.fillRect(-width/2,-walk.height,width,walk.height)
    ctx.strokeRect(-width/2,-walk.height,width,walk.height)
  }
  ctx.restore()
  if (art(walk.near)) ctx.drawImage(art(walk.near),640+offset*1.1-walk.width/2,0,walk.width,720)
  ctx.restore()
  if (art(route.frame)) ctx.drawImage(art(route.frame),0,0,1280,720)
  if (sim?.page || sim?.finished) {
    ctx.fillStyle="#0c111399"
    ctx.fillRect(0,0,1280,720)
    ctx.fillStyle="#fffaef"
    ctx.font=(picture.clientWidth<450 ? 42 : 34)+"px Georgia,serif"
    ctx.textAlign="left"
    ctx.textBaseline="top"
    const lines=sim.finished ? ["End of story"] : sim.lines.slice(0,sim.line+1)
    lines.forEach((s,i)=>ctx.fillText(s,80,120+i*48,1110))
  } else if (sim || tab==="stops") {
    walk.stops.forEach((s,i) => {
      if (!available(i)) return
      const x=640+(s.x-view)*zoom, y=360+(pinY(s)-360)*zoom
      if (sim && art(route.marker)) ctx.drawImage(art(route.marker),x-36,y-36,72,72)
      else {
        if (!sim && i===selected) {
          ctx.save()
          ctx.setLineDash([7,7])
          ctx.lineWidth=3
          ctx.strokeStyle="#ffebbe"
          ctx.beginPath()
          ctx.moveTo(x,y+26)
          ctx.lineTo(x,ground(s.x))
          ctx.stroke()
          ctx.restore()
          disk(ctx,x,ground(s.x),8,true)
        }
        disk(ctx,x,y,sim || i===selected ? 31 : 25,sim || i===selected,sim ? (s.cue.trigger==="tap"?"?":"!") : i+1)
      }
    })
  } else if (tab==="path") {
    showPath(ctx,x=>x-view+640,y=>y,true)
    route.path.forEach(([x,y],i)=>disk(ctx,x-view+640,y,i===knot?21:15,i===knot))
    const sx=walk.spawn-view+640
    ctx.fillStyle="#fff6df"
    ctx.font="bold 20px Segoe UI, sans-serif"
    ctx.textAlign="center"
    ctx.fillText("START",sx,ground(walk.spawn)+41)
  }
  mapView()
}
function here(e) {
  const rect=picture.getBoundingClientRect()
  return [Math.round(1280*(e.clientX-rect.left)/rect.width+view-640),
          Math.round(720*(e.clientY-rect.top)/rect.height)]
}
function nearest(points,x,y,threshold=40) {
  let which=-1, distance=threshold
  points.forEach(([px,py],i)=>{
    const d=Math.hypot(px-x,py-y)
    if (d<distance) { distance=d; which=i }
  })
  return which
}
function scrub(e) {
  if (sim) return
  const rect=overview.getBoundingClientRect()
  const x=(e.clientX-rect.left)/rect.width*walk.width
  pan(x)
  if (tab==="stops") {
    const i=walk.stops.findIndex(s=>Math.abs(s.x-x)*rect.width/walk.width<15)
    if (i>=0 && i!==selected) {selected=i; inspect()}
  }
  draw()
}
overview.onpointerdown=e=>{
  if (sim || !walk?.deck || loading) return
  overview.setPointerCapture(e.pointerId)
  scrubbing=true
  scrub(e)
}
overview.onpointermove=e=>{if (scrubbing) scrub(e)}
overview.onlostpointercapture=()=>scrubbing=false
picture.onwheel=e=>{
  if (sim || e.ctrlKey || !book) return
  e.preventDefault()
  pan(view+(Math.abs(e.deltaX)>Math.abs(e.deltaY) ? e.deltaX : e.deltaY)*1.6)
  draw()
}
picture.onpointerdown=e=>{
  if (!book || drag || loading || !e.isPrimary || e.button!==0) return
  const [x,y]=here(e)
  if (sim?.finished) {endPreview();return}
  if (sim?.page) {advance();return}
  drag={start:e.clientX, left:view, before:snapshot(), move:"pan"}
  picture.setPointerCapture(e.pointerId)
  if (sim) {
    drag.move="walk"
    sim.dir=0
    sim.goal=clamp(x,...range())
    sim.aim=nearest(walk.stops.map((s,i)=>available(i)?[s.x,pinY(s)]:[Infinity,Infinity]),x,y,65)
    if (sim.aim>=0) sim.goal=walk.stops[sim.aim].x
  } else if (pending==="spawn") {
    walk.spawn=clamp(x,...range())
    pending=""
    drag.move="spawn"
  } else if (tab==="path") {
    const near=nearest(route.path,x,y)
    if (near>=0) {knot=near;drag.move="knot"}
    else if (pending==="point" || Math.abs(ground(x)-y)<60) {
      if (route.path.length>=256) return warn("A path supports up to 256 points.")
      const px=clamp(x,40,walk.width-40)
      if (route.path.some(a=>a[0]===px)) return warn("A point already has that X position.")
      route.path.push([px,clamp(y,0,720)])
      route.path.sort((a,b)=>a[0]-b[0])
      knot=route.path.findIndex(a=>a[0]===px)
      drag.move="knot"
    }
    pending=""
  } else if (tab==="stops") {
    const near=nearest(walk.stops.map(s=>[s.x,pinY(s)]),x,y,53)
    if (pending==="stop") {
      if (walk.stops.length>=64) return warn("A walk supports up to 64 stops.")
      const id=newId("stop-"), px=clamp(x,...range())
      if (walk.stops.some(s=>s.x===px)) return warn("Choose a different X position.")
      // Extend a linear book in reading order. Keep authored branches intact.
      const index=walk.stops.findIndex(s=>(route.sequence && mode(pageFor(s))!=="Walk") || s.x>px)
      const last=walk.stops.at(-1)
      const extend=route.sequence && index===walk.stops.length-1 &&
        px>last.x && mode(pageFor(last))==="Finish"
      selected=index===-1 || extend ? walk.stops.length : index
      book.scenes[id]={text:""}
      if (extend) after(pageFor(last),"Walk")
      else after(book.scenes[id],"Walk")
      walk.stops.splice(selected,0,{x:px,label:"New stop",scene:id,
        cue:{y:clamp(y,0,720),radius:100,trigger:"tap",zoom:110}})
      drag.move="pin"
    } else if (near>=0) {
      selected=near
      drag.move="pin"
    }
    pending=""
  }
  if (!sim && drag.move!=="pan") {inspect();draw()}
}
picture.onpointermove=e=>{
  if (!book) return
  const [x,y]=here(e)
  if (!sim) $("coords").textContent="X "+clamp(x,0,walk.width)+"    Y "+clamp(y,0,720)
  if (!drag || !picture.hasPointerCapture(e.pointerId)) return
  const dx=(e.clientX-drag.start)*1280/picture.clientWidth
  if (sim) {
    if (Math.abs(dx)>18 && !sim.page) {
      sim.dir=clamp(dx/100,-1,1)
      sim.aim=sim.goal=-1
    }
    return
  }
  if (drag.move==="pan") pan(drag.left-dx)
  if (drag.move==="pin") moveStop(x,y)
  if (drag.move==="knot") movePoint(x,y)
  if (drag.move==="spawn") walk.spawn=clamp(x,...range())
  if (drag.move!=="pan") syncPosition()
  draw()
}
picture.onlostpointercapture=()=>{
  if (!drag) return
  if (sim) sim.dir=0
  else if (drag.move!=="pan") {remember(drag.before);update()}
  drag=null
}
picture.onpointerleave=()=>{if (!sim) $("coords").textContent=walk.width+" × 720"}

// The preview checks placement and branching. The actual game draws and
// advances the final lettering with its own story controller.
function startPreview() {
  try { checkDocument({...book,author:book.author || "Preview"}) } catch (e) {warn(e.message);return}
  sim={at:walk.spawn,face:1,travel:0,read:walk.stops.map(()=>false),dir:0,goal:-1,aim:-1,
    zoom:1,focus:0,prev:view,finished:false}
  pending=""
  keyDir=0
  pan(walk.spawn)
  update()
  lastTime=performance.now()
  tick=requestAnimationFrame(frame)
}
function endPreview() {
  if (!sim) return
  cancelAnimationFrame(tick)
  pan(sim.prev)
  sim=null
  keyDir=0
  $("answers").hidden=true
  update()
}
function dialogFor(key) {
  const page=book.scenes[key]
  sim.page=page
  sim.dir=keyDir=0
  sim.walking=false
  sim.goal=sim.aim=-1
  sim.pages=[]
  let group=[]
  for (let line of page.text.split("\n")) {
    if (!line && group.length) {sim.pages.push(group);group=[]}
    while (line.length) {
      const chunk=line.match(/^.{1,52}(?=\s|$)/u)?.[0] || Array.from(line).slice(0,52).join("")
      group.push(chunk)
      line=line.slice(chunk.length).trimStart()
      if (group.length===5) {sim.pages.push(group);group=[]}
    }
  }
  if (group.length) sim.pages.push(group)
  sim.lines=sim.pages.shift() || []
  sim.line=0
  if (!sim.lines.length) advance()
  statusText()
}
function advance() {
  if (!sim.page || !$("answers").hidden) return
  if (++sim.line<sim.lines.length) return
  if (sim.pages.length) {sim.lines=sim.pages.shift();sim.line=0;return}
  const links=keysOf(sim.page)
  if (links.length===2) {
    const box=$("answers")
    box.replaceChildren()
    box.hidden=false
    for (const key of links) {
      const button=document.createElement("button")
      button.textContent=sim.page.choices[key]
      button.onclick=()=>{box.hidden=true;dialogFor(key)}
      box.append(button)
    }
    box.firstChild.focus({preventScroll:true})
    $("status").textContent="Choose an ending."
  } else {
    sim.page=null
    sim.finished=!links.length
    statusText()
  }
}
function frame(now) {
  if (!sim) return
  const dt=clamp((now-lastTime)/1000,0,.06)
  lastTime=now
  if (!sim.page && !sim.finished) {
    const direction=keyDir || sim.dir
    if (direction) sim.aim=sim.goal=-1
    const step=dt*route.speed, before=sim.at
    sim.at+=direction ? direction*step : sim.goal>=0 ? clamp(sim.goal-sim.at,-step,step) : 0
    const i=first()
    if (route.sequence && i>=0) {
      const s=walk.stops[i], side=(i?walk.stops[i-1].x:walk.spawn)<=s.x?1:-1
      const limit=s.x+side*s.cue.radius*.65
      if ((sim.at-limit)*side>0 && (sim.at-before)*side>0)
        sim.at=side>0 ? Math.max(before,limit) : Math.min(before,limit)
    }
    sim.at=clamp(sim.at,...range())
    sim.walking=Math.abs(sim.at-before)>.01
    if (sim.walking) {
      sim.face=sim.at>before ? 1 : -1
      sim.travel+=Math.hypot(sim.at-before,ground(sim.at)-ground(before))
    }
    const idx=walk.stops.findIndex((s,n)=>available(n) && Math.abs(sim.at-s.x)<=s.cue.radius
      && (s.cue.trigger==="enter" || sim.aim===n || sim.inspect))
    sim.inspect=false
    if (idx>=0) {
      sim.focus=idx
      sim.read[idx]=true
      dialogFor(walk.stops[idx].scene)
    }
  }
  const focused=sim.page || sim.finished, item=walk.stops[sim.focus]
  const centre=sim.at+(focused ? (item.x-sim.at)*.35 : 0)
  sim.zoom+=((focused?item.cue.zoom/100:1)-sim.zoom)*(1-Math.exp(-3.4*dt))
  pan(view+(centre-view)*(1-Math.exp(-6*dt)))
  draw()
  tick=requestAnimationFrame(frame)
}
window.addEventListener("blur",()=>{keyDir=0;if(sim)sim.dir=0})
document.addEventListener("keyup", e=>{
  if (["ArrowRight","d","ArrowLeft","a"].includes(e.key)) keyDir=0
})
document.addEventListener("keydown", e=>{
  if (e.target.matches("input,textarea,select") || $("confirm").open || !book) return
  const key=e.key
  const dir=["ArrowRight","d"].includes(key) ? 1 : ["ArrowLeft","a"].includes(key) ? -1 : 0
  if (!sim) {
    if (key==="Escape") {pending="";statusText();return}
    if (dir && !e.altKey) {e.preventDefault();pan(view+dir*90);draw()}
    if ((e.ctrlKey || e.metaKey) && key.toLowerCase()==="z") {
      e.preventDefault()
      historyStep(e.shiftKey)
    }
    return
  }
  if (key==="Escape") {endPreview();return}
  if (!$("answers").hidden || (e.target.matches("button") && key==="Enter" && e.target!==$("preview"))) return
  if (dir && !sim.page) {e.preventDefault();keyDir=dir}
  if (["Enter"," ","e"].includes(key)) {
    e.preventDefault()
    if (e.repeat) return
    if (sim.finished) endPreview()
    else if (sim.page) advance()
    else sim.inspect=true
  }
})
