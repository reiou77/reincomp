// Native controller navigation of the game's own UI: a focus that the D-pad moves between the controls
// actually on screen, and A presses through the control's own handler (DarkButton.OnTap / OnLongTap,
// a Unity Selectable's OnPointerClick, a gesture detector's OnPointerDown/Up, the title's OnTapTitle).
// No touch is made. See docs/gamepad-movement.md.
// The input side (desktop-input.h) calls DesktopPadFocus once a frame on menu screens and shows its
// ring on the place this returns. Set REINCOMP_PAD_FOCUS_TRACE to log to pad-focus.log beside the player.
namespace desktop_focus {
using namespace desktop_skip;
using desktop_move::Handle;

// Tap: DarkButton. Click: Unity Selectable. Slide: Unity Slider. Gesture: a small EventSystemGestureDetector
// (the field's Yes/No answers and other tap areas). Screen: a tap-anywhere screen (the title), which A
// presses even when nothing has focus. Backdrop: a full-screen tap layer frontmost at the centre while no
// control is on screen ("Mama's News", story messages); A taps it, the D-pad does not stop on it.
enum Kind { Tap, Click, Slide, Gesture, Screen, Backdrop };
struct Item { P object; Kind kind; float x, y; };  // x, y: Unity pixels from the bottom left
static std::vector<Item> items;
static Handle focus;
static float focusAt[2];
static ULONGLONG scanAt, holdSince;
static bool holding, longTapped;
static int retryDirection;
static ULONGLONG retryAt;

#ifndef PAD_FOCUS_LOG
#define PAD_FOCUS_LOG "pad-focus.log"
#endif
static FILE *trace(){
    static FILE *file=std::getenv("REINCOMP_PAD_FOCUS_TRACE")?std::fopen(PAD_FOCUS_LOG,"w"):nullptr;
    return file;
}
static std::string nameOf(P object){
    std::string out;
    P text=get(object,"get_name");
    if(!text)return out;
    const int length=*reinterpret_cast<int32_t *>(static_cast<char *>(text)+0x10);
    auto chars=reinterpret_cast<const uint16_t *>(static_cast<char *>(text)+0x14);
    for(int i=0;i<length && i<48;++i)out+=char(chars[i]<0x80?chars[i]:'?');
    return out;
}
static P all(const char *ns,const char *name){
    static auto find=reinterpret_cast<P(*)(P)>(registry.at("UnityEngine.Object::FindObjectsOfType"));
    P cls=type(ns,name);
    return cls?find(il2cpp_type_get_object(il2cpp_class_get_type(cls))):nullptr;
}
static int length(P array){return array?int(invoke("il2cpp_array_length",array)):0;}
static P at(P array,int i){
    P item=nullptr;
    std::memcpy(&item,static_cast<const char *>(array)+il2cpp_array_object_header_size()+size_t(i)*sizeof(P),sizeof item);
    return item;
}
static bool flag(P object,const char *getter){
    bool on=false;
    return value(get(object,getter),on) && on;
}
static void screenSize(int &w,int &h){
    static P screen=type("UnityEngine","Screen");
    P box=nullptr;
    w=h=0;
    if(call(screen,nullptr,"get_width",{},&box))value(box,w);
    if(call(screen,nullptr,"get_height",{},&box))value(box,h);
}
static void dumpItems();
static P componentOf(P gameObject,P typeObject);
static P frontAt(float x,float y);
// The field's own drag area: the full-screen gesture catcher the walk reads, named "detector".
static bool fieldDragArea(P detector){return nameOf(detector)=="detector";}
// The field's prompt (the mark over a door or a person) while it is hidden: it keeps taking raycasts
// under a question, faded out by its own AccessIconAction (_isVisible false). Gathered once a scan.
static std::vector<P> hiddenPrompts;
static void findHiddenPrompts(){
    hiddenPrompts.clear();
    P actions=all("Dark.View.HeadUpDisplay","AccessIconAction");
    for(int i=0,n=length(actions);i<n;++i){
        P action=at(actions,i);
        auto field=il2cpp_class_get_field_from_name(classOf(action),"_isVisible");
        uint8_t visible=1;
        if(field)invoke("il2cpp_field_get_value",action,field,&visible);
        if(!visible)hiddenPrompts.push_back(get(action,"get_transform"));
    }
}
// A faded-out icon: the graphic a raycast met is a picture (an Image with a sprite) whose colour has been
// faded to nothing, as HUD buttons are when the HUD hides. Invisible tap areas have no sprite.
static bool fadedIcon(P hit,P control){
    static P imageType=[]{P c=type("UnityEngine.UI","Image");return c?il2cpp_type_get_object(il2cpp_class_get_type(c)):nullptr;}();
    P image=componentOf(hit,imageType);
    float colour[4]{};
    if(!image || !value(get(image,"get_color"),colour) || colour[3]>=.05f || !get(image,"get_sprite"))return false;
    if(auto f=trace()){
        static std::string said;
        const std::string name=nameOf(control)+" ";
        if(said.find(name)==std::string::npos){said+=name;std::fprintf(f,"  %s left out: faded icon %s\n",nameOf(control).c_str(),nameOf(hit).c_str());std::fflush(f);}
    }
    return true;
}
static bool hiddenPrompt(P control){
    if(hiddenPrompts.empty())return false;
    P transform=get(control,"get_transform");
    for(P prompt:hiddenPrompts){
        bool inside=false;
        if(prompt && value(get(transform,"IsChildOf",{prompt}),inside) && inside)return true;
    }
    return false;
}
// Every control a finger could press now: live, on screen and frontmost where it stands.
static void scan(){
    items.clear();
    HitTest test;
    int w=0,h=0;
    screenSize(w,h);
    if(!w || !h || !test.init())return;
    findHiddenPrompts();
    auto add=[&](P object,Kind kind){
        float position[2];
        if(!test.hits(object,position,w,h) || hiddenPrompt(object) || fadedIcon(test.lastHit,object))return;
        for(auto &item:items)
            if(std::fabs(item.x-position[0])<4 && std::fabs(item.y-position[1])<4)return;  // one control, two parts
        items.push_back({object,kind,position[0],position[1]});
    };
    P buttons=all("Dark.View.UserInterface.Parts","DarkButton");
    for(int i=0,n=length(buttons);i<n;++i){
        P button=at(buttons,i);
        if(flag(button,"get_IsActive"))add(button,Tap);
    }
    // Gesture detectors: only ones the size of a control. The field's drag area and other catchers that
    // cover much of the screen are not things to point at.
    P detectors=all("Adam.Framework.FrontEnd.UserInterface","EventSystemGestureDetector");
    for(int i=0,n=length(detectors);i<n;++i){
        P detector=at(detectors,i);
        float rect[4];
        P transform=get(detector,"get_transform");
        P scale=transform?get(transform,"get_lossyScale"):nullptr;
        float s[3]={1,1,1};
        if(!value(get(transform,"get_rect"),rect))continue;
        if(scale)value(scale,s);
        // Rough size in screen pixels: the canvas scale is in lossyScale for overlay canvases.
        const float area=std::fabs(rect[2]*s[0]*rect[3]*s[1]);
        if(area>.45f*w*h || area<1){
            if(auto f=trace())if(flag(detector,"get_isActiveAndEnabled") && area>=1){
                static std::string skipped;
                const std::string name=nameOf(detector);
                if(skipped.find(name)==std::string::npos){skipped+=name+" ";std::fprintf(f,"detector %s left out: %.0f%% of the screen\n",name.c_str(),100*area/(w*h));std::fflush(f);}
            }
            continue;
        }
        add(detector,Gesture);
    }
    P titles=all("Dark.View.Title","TitleScreen");
    for(int i=0,n=length(titles);i<n;++i){
        P title=at(titles,i);
        if(!flag(title,"get_isActiveAndEnabled"))continue;
        float position[2]={w*.5f,h*.15f};  // where "Tap to start" stands
        items.push_back({title,Screen,position[0],position[1]});
    }
    static P sliderClass=type("UnityEngine.UI","Slider");
    P selectables=all("UnityEngine.UI","Selectable");
    for(int i=0,n=length(selectables);i<n;++i){
        P control=at(selectables,i);
        if(!flag(control,"IsInteractable"))continue;
        add(control,sliderClass && il2cpp_class_is_subclass_of(classOf(control),sliderClass,false)?Slide:Click);
    }
    // No control on screen: a full-screen tap layer frontmost at the centre takes A, as a tap anywhere
    // would. Not the field's own drag area, which a tap would only turn into a step.
    bool controls=false;
    for(auto &item:items)controls|=item.kind!=Screen;
    if(!controls && w>0){
        static P detectorType=[]{P c=type("Adam.Framework.FrontEnd.UserInterface","EventSystemGestureDetector");
                                 return c?il2cpp_type_get_object(il2cpp_class_get_type(c)):nullptr;}();
        P hit=frontAt(w*.5f,h*.5f);
        P detector=hit && detectorType?componentOf(hit,detectorType):nullptr;
        if(detector && flag(detector,"get_isActiveAndEnabled") && !fieldDragArea(detector))
            items.push_back({detector,Backdrop,w*.5f,h*.5f});
    }
    dumpItems();
}
// With the trace on: the controls found, whenever the set changes; and gesture detectors left out.
static void dumpItems(){
    auto f=trace();
    if(!f)return;
    static std::string last;
    std::string now;
    char line[128];
    for(auto &item:items){
        std::snprintf(line,sizeof line," %s/%d@%.0f,%.0f",nameOf(item.object).c_str(),int(item.kind),item.x,item.y);
        now+=line;
    }
    if(now==last)return;
    last=now;
    std::fprintf(f,"controls:%s\n",now.c_str());
    std::fflush(f);
}
static int indexOf(P object){
    for(size_t i=0;i<items.size();++i)if(items[i].object==object)return int(i);
    return -1;
}
// 1 up, 2 down, 3 left, 4 right: the nearest control that way, favouring ones in line.
static int nearest(float x,float y,int direction){
    int best=-1;
    float bestScore=1e30f;
    for(size_t i=0;i<items.size();++i){
        const float dx=items[i].x-x,dy=items[i].y-y;
        const float along=direction==1?dy:direction==2?-dy:direction==3?-dx:dx;
        const float across=std::fabs(direction<=2?dx:dy);
        if(along<8 || items[i].kind==Backdrop)continue;
        // Nearest by distance, with the sideways part counted double. Controls within 45 degrees of the
        // direction come first: otherwise a header button a little to the left but far above wins "left"
        // over the next control on the same row. Outside that cone only when there is none in it (the
        // battle menu's Quit, below and between its two upper buttons).
        const float score=along*along+4*across*across+(across>along?1e12f:0.f);
        if(score<bestScore){bestScore=score;best=int(i);}
    }
    return best;
}
static void setFocus(const Item &item){
    focus.set(item.object,true);
    focusAt[0]=item.x;focusAt[1]=item.y;
    if(auto f=trace()){std::fprintf(f,"focus %s at %.0f,%.0f (%zu controls)\n",nameOf(item.object).c_str(),item.x,item.y,items.size());std::fflush(f);}
}
#if defined(__ANDROID__) && defined(REINCOMP_PAD_PROBE)
#include <sys/system_properties.h>
// Test builds: debug.reincomp.pid sets the pointer id a Gesture press uses.
static bool probePointerId(int &id){
    char text[PROP_VALUE_MAX]{};
    return __system_property_get("debug.reincomp.pid",text)>0 && std::sscanf(text,"%d",&id)==1;
}
#else
static bool probePointerId(int &){return false;}
#endif
// The pointer id a press uses. The Windows player's gestures take the mouse's -1 (a new PointerEventData's);
// the phones' (and the Linux player's, which reports touch support) answer only touch ids: there A did
// nothing on Missions' Close, its tabs or Receive until the press used finger 0 (BlueStacks, 2026-12-19).
static bool pressPointerId(int &id){
    if(probePointerId(id))return true;
#ifdef _WIN32
    return false;
#else
    id=0;
    return true;
#endif
}
static bool press(const Item &item,const char *how){
    P object=item.object;
    float pos[2]={item.x,item.y};
    bool ok=false;
    if(item.kind==Tap){
        ok=call(classOf(object),object,how,{pos});
    }else if(item.kind==Screen){
        ok=!std::strcmp(how,"OnTap") && call(classOf(object),object,"OnTapTitle",{});
    }else if(item.kind==Gesture || item.kind==Backdrop){
        HitTest test;
        const char *event=!std::strcmp(how,"down")?"OnPointerDown":!std::strcmp(how,"OnTap")?"OnPointerUp":nullptr;
        if(event && test.init()){
            call(classOf(test.pointer),test.pointer,"set_position",{pos});
            if(int id=0; pressPointerId(id))call(classOf(test.pointer),test.pointer,"set_pointerId",{&id});
            ok=call(classOf(object),object,event,{test.pointer});
        }
    }else if(!std::strcmp(how,"OnTap")){
        HitTest test;
        if(test.init()){
            int left=0;
            call(classOf(test.pointer),test.pointer,"set_position",{pos});
            call(classOf(test.pointer),test.pointer,"set_button",{&left});
            if(int id=0; pressPointerId(id))call(classOf(test.pointer),test.pointer,"set_pointerId",{&id});
            ok=call(classOf(object),object,"OnPointerClick",{test.pointer});
        }
    }
    if(auto f=trace()){std::fprintf(f,"%s %s -> %d\n",how,nameOf(object).c_str(),int(ok));std::fflush(f);}
    return ok;
}
static void slide(P slider,int step){
    float v=0,lo=0,hi=1;
    value(get(slider,"get_value"),v);value(get(slider,"get_minValue"),lo);value(get(slider,"get_maxValue"),hi);
    // Whole steps where the range is a small count (the game's 0-10 volumes are float sliders shown
    // as whole numbers); twentieths of a fraction range.
    const float range=hi-lo;
    const float delta=flag(slider,"get_wholeNumbers") || (range>=2 && range<=40)?1.f:range/20.f;
    float next=std::clamp(v+step*delta,lo,hi);
    call(classOf(slider),slider,"set_value",{&next});
}
// A game object's first component of a type. GameObject.GetComponent(Type) shares its name and argument
// count with GetComponent(String), which a lookup by name and count can pick instead: use GetComponents.
static P componentOf(P gameObject,P typeObject){
    P found=gameObject && typeObject?get(gameObject,"GetComponents",{typeObject}):nullptr;
    return length(found)?at(found,0):nullptr;
}
// The scroll view a control sits in (Unity's ScrollRect or the game's DarkScrollRect), or null.
static P scrollerOf(P control){
    static P types[2]={};
    static bool ready=false;
    if(!ready){
        P a=type("UnityEngine.UI","ScrollRect"),b=type("Dark.View.UserInterface.ScrollView","DarkScrollRect");
        types[0]=a?il2cpp_type_get_object(il2cpp_class_get_type(a)):nullptr;
        types[1]=b?il2cpp_type_get_object(il2cpp_class_get_type(b)):nullptr;
        ready=true;
    }
    // Walk up by hand: GetComponentInParent did not find the game's DarkScrollRect.
    P node=control?get(control,"get_transform"):nullptr;
    for(int depth=0;node && depth<12;++depth,node=get(node,"get_parent")){
        P object=get(node,"get_gameObject");
        for(P t:types){
            P scroller=t && object?componentOf(object,t):nullptr;
            if(scroller && flag(scroller,"get_isActiveAndEnabled"))return scroller;
        }
    }
    return nullptr;
}
// Scroll a scroll view by about four fifths of its view, natively (normalizedPosition: 0 left/bottom,
// 1 right/top). False when it is already at that end or cannot scroll that way.
static bool scrollBy(P scroller,int direction){
    float pos[2]{};
    if(!value(get(scroller,"get_normalizedPosition"),pos))return false;
    const int axis=direction<=2?1:0;
    float step=.25f;
    P content=get(scroller,"get_content");
    P view=get(scroller,"get_viewport");
    if(!view)view=get(scroller,"get_transform");
    float c[4]{},v[4]{};
    if(content && view && value(get(content,"get_rect"),c) && value(get(view,"get_rect"),v)){
        const float extra=c[2+axis]-v[2+axis];
        if(extra<=1)return false;
        step=std::min(1.f,.8f*v[2+axis]/extra);
    }
    float sign=axis?(direction==2?-1.f:1.f):(direction==4?1.f:-1.f);
    // The game's DarkScrollRect counts down from the top: 0 is the top of the list.
    static P dark=type("Dark.View.UserInterface.ScrollView","DarkScrollRect");
    if(axis && classOf(scroller)==dark)sign=-sign;
    if(auto f=trace()){std::fprintf(f,"  list at %.3f,%.3f step %.2f sign %.0f\n",pos[0],pos[1],step,sign);std::fflush(f);}
    float next[2]={pos[0],pos[1]};
    next[axis]=std::clamp(pos[axis]+sign*step,0.f,1.f);
    if(std::fabs(next[axis]-pos[axis])<1e-3f)return false;
    call(classOf(scroller),scroller,"set_normalizedPosition",{next});
    if(auto f=trace()){std::fprintf(f,"scroll %s %d: %.2f -> %.2f\n",il2cpp_class_get_name(classOf(scroller)),direction,pos[axis],next[axis]);std::fflush(f);}
    return true;
}
// The frontmost UI object at a point (Unity pixels from the bottom left), or null.
static P frontAt(float x,float y){
    HitTest test;
    if(!test.init())return nullptr;
    float pos[2]={x,y};
    int count=0,index=0;
    P hit=nullptr;
    if(!call(classOf(test.pointer),test.pointer,"set_position",{pos}) ||
       !call(classOf(test.system),test.system,"RaycastAll",{test.pointer,test.results}) ||
       !value(get(test.results,"get_Count"),count) || !count || !value(get(test.results,"get_Item",{&index}),hit))return nullptr;
    return hit;
}
// On the field the D-pad walks; it moves the focus only while something lies over the field: the Mom
// menu, a question, a dialog (anything frontmost at the centre of the screen other than the field's own
// drag area), or while nothing walks (the title, a loading scene).
static bool fieldPaused(){
    // Asked every frame on the field: look again at most every 100 ms (each look makes a pointer event).
    static ULONGLONG lookAt=0;
    static bool cached=false;
    const auto tick=GetTickCount64();
    if(tick<lookAt)return cached;
    lookAt=tick+100;
    P controller=desktop_move::current();
    bool paused=!controller || flag(controller,"IsPause");
    std::string front;
    if(!paused){
        // Free when the field's own drag area (a gesture catcher covering most of the screen) is frontmost
        // at most of five points; a menu or a question covers it.
        int w=0,h=0;
        screenSize(w,h);
        static P detectorType=[]{P c=type("Adam.Framework.FrontEnd.UserInterface","EventSystemGestureDetector");
                                 return c?il2cpp_type_get_object(il2cpp_class_get_type(c)):nullptr;}();
        static constexpr float points[5][2]={{.5f,.5f},{.3f,.3f},{.7f,.3f},{.3f,.7f},{.7f,.7f}};
        int free=0;
        for(auto &point:points){
            P hit=w?frontAt(w*point[0],h*point[1]):nullptr;
            P detector=hit && detectorType?componentOf(hit,detectorType):nullptr;
            float rect[4]{};
            bool big=false;
            if(detector && value(get(get(detector,"get_transform"),"get_rect"),rect)){
                float scale[3]={1,1,1};
                value(get(get(detector,"get_transform"),"get_lossyScale"),scale);
                big=std::fabs(rect[2]*scale[0]*rect[3]*scale[1])>.5f*w*h;
            }
            // The walk takes touches that no UI catches. Another full-screen catcher (a tap-to-continue
            // layer such as "Mama's News") covers the field.
            big=big && fieldDragArea(detector);
            free+=big || !hit;
            front+=(front.empty()?"":",")+(hit?nameOf(hit):std::string("-"))+(big?"*":"");
        }
        paused=free<3;
        // A question on the field ("Enter story?", "Begin battle?") covers only a strip at the bottom.
        P choices=paused?nullptr:all("Dark.Variable.HeadUpDisplay.Choices","VariableChoicesParameter");
        // Asked only while it stands waiting for an answer (VariableChoicesState: StateType Idle, 3), as
        // Bunker's confirm checks: the object stays live after it is answered.
        static P stateType=[]{P c=type("Dark.Variable.HeadUpDisplay.Choices","VariableChoicesState");
                              return c?il2cpp_type_get_object(il2cpp_class_get_type(c)):nullptr;}();
        for(int i=0,n=length(choices);i<n && !paused;++i){
            P choice=at(choices,i);
            if(!flag(choice,"get_isActiveAndEnabled"))continue;
            P state=componentOf(get(choice,"get_gameObject"),stateType),data=nullptr;
            auto dataField=state?il2cpp_class_get_field_from_name(classOf(state),"_data"):nullptr;
            if(dataField)invoke("il2cpp_field_get_value",state,dataField,&data);
            auto kindField=data?il2cpp_class_get_field_from_name(classOf(data),"StateType"):nullptr;
            int kind=-1;
            if(kindField)invoke("il2cpp_field_get_value",data,kindField,&kind);
            if(kind==3){paused=true;front+=" +question";}
        }
    }
    static std::string last="?";
    const std::string now=std::to_string(int(controller!=nullptr))+std::to_string(int(paused))+front;
    if(now!=last)if(auto f=trace()){std::fprintf(f,"field controller=%d overlay=%d front=%s\n",int(controller!=nullptr),int(paused),front.c_str());std::fflush(f);}
    last=now;
    cached=paused;
    return paused;
}
}  // namespace desktop_focus

// Once a frame on menu screens. direction: 0 none, else 1 up, 2 down, 3 left, 4 right (one per press or
// repeat). confirm: A is held. from: where to start when nothing has focus yet (the ring, shares of the
// screen from the bottom left). out: the focused control (shares from the bottom left).
// Returns 1 while a control has focus, plus 2 when this call used A (the input side then makes no tap).
// A battle takes the D-pad itself; it goes to the focus only while a menu or a dialog has stopped the
// battle (Time.timeScale at 0: the battle menu, the quit question).
static bool battlePaused(){
    using namespace desktop_focus;
    static ULONGLONG lookAt=0;
    static bool cached=false;
    const auto tick=GetTickCount64();
    if(tick<lookAt)return cached;
    lookAt=tick+100;
    // Dialogs (the battle menu, its settings, the quit question) are listed by the dialog managers.
    const int open=desktop_skip::openDialogs();
    static P time=type("UnityEngine","Time");
    P box=nullptr;
    float scale=1;
    if(time && call(time,nullptr,"get_timeScale",{},&box))value(box,scale);
    const bool paused=open>0 || scale<.01f;
    if(paused!=cached)if(auto f=trace()){std::fprintf(f,"battle paused=%d (dialogs %d, timeScale %.2f)\n",int(paused),open,scale);std::fflush(f);}
    cached=paused;
    return paused;
}
// confirm: 1 A held, 2 B pressed this frame. Returns 1 while a control has focus, 2 when A was used,
// 4 when B was used (the page's back arrow).
// field: 1 the field screen, where focus waits for fieldPaused(); 2 a battle, where it waits for
// battlePaused().
PAD_EXPORT int DesktopPadFocus(int direction,int confirm,int field,const float *from,float *out){
    using namespace desktop_focus;
    const bool back=(confirm&2)!=0;  // B, on the frame it went down
    confirm&=1;
    if(field && !(field==2?battlePaused():fieldPaused())){focus.set(nullptr,true);holding=false;retryDirection=0;return 0;}
    const auto now=GetTickCount64();
    int w=0,h=0;
    screenSize(w,h);
    if(!w || !h)return 0;
    if(direction || confirm || now>=scanAt || (retryDirection && now>=retryAt)){
        scan();
        scanAt=now+250;
    }
    // B on a page: its header's back arrow, where a finger would go back. Some pages (the Menu screen)
    // ignore the Android back key that Bunker sends. Dialogs cover the arrow and keep Bunker's back.
    if(back)for(auto &item:items)
        if(item.kind!=Slide && nameOf(item.object)=="back_button"){
            press(item,"OnTap");
            focus.set(nullptr,true);holding=false;retryDirection=0;
            return 4;
        }
    P focused=focus.target();
    int index=focused?indexOf(focused):-1;
    if(index<0 && focused){focus.set(nullptr,true);holding=false;}
    if(index>=0){focusAt[0]=items[size_t(index)].x;focusAt[1]=items[size_t(index)].y;}
    // A move with no control beyond: scroll what is under the focus that way, then look again.
    bool retried=false;
    if(!direction && retryDirection && now>=retryAt){direction=retryDirection;retryDirection=0;retried=true;}
    int used=0;
    if(direction && !holding){
        if(index>=0 && items[size_t(index)].kind==Slide && direction>=3){
            slide(items[size_t(index)].object,direction==3?-1:1);
        }else{
            const float x=index>=0?focusAt[0]:from[0]*w,y=index>=0?focusAt[1]:from[1]*h;
            int next=index<0?-1:nearest(x,y,direction);
            if(index<0){  // the first press picks the control nearest the ring
                float best=1e30f;
                for(size_t i=0;i<items.size();++i){
                    const float d=std::hypot(items[i].x-x,items[i].y-y);
                    if(d<best){best=d;next=int(i);}
                }
            }
            // Inside a list, the next control outside it waits until the list has scrolled to its end.
            P list=index>=0 && next>=0?scrollerOf(items[size_t(index)].object):nullptr;
            if(list && scrollerOf(items[size_t(next)].object)!=list){
                if(retried)next=-2;  // looked again after a scroll: stay in the list
                else if(scrollBy(list,direction)){retryDirection=direction;retryAt=now+180;next=-2;}
            }
            if(next>=0){setFocus(items[size_t(next)]);index=next;}
            else if(next==-2){}
            else if(index>=0 && !retryDirection){
                // Nothing further that way: scroll the focused control's own list, natively, and look again.
                P scroller=scrollerOf(items[size_t(index)].object);
                const bool moved=scroller && scrollBy(scroller,direction);
                if(moved){retryDirection=direction;retryAt=now+180;}
                if(auto f=trace()){std::fprintf(f,"edge %d: %s\n",direction,moved?"scrolled":scroller?"list at its end":"no list");std::fflush(f);}
            }
        }
    }
    // A with nothing focused presses a tap-anywhere screen when there is one.
    int target=index;
    if(target<0)for(size_t i=0;i<items.size();++i)if(items[i].kind==Screen || items[i].kind==Backdrop){target=int(i);break;}
    if(target>=0){
        const Item item=items[size_t(target)];
        if(confirm && !holding){
            holding=true;longTapped=false;holdSince=now;used=2;
            if(item.kind==Gesture || item.kind==Backdrop)press(item,"down");
        }
        else if(confirm && holding){
            used=2;
            if(!longTapped && item.kind==Tap && now-holdSince>=500){press(item,"OnLongTap");longTapped=true;}
        }else if(!confirm && holding){
            holding=false;used=2;
            if(longTapped)press(item,"OnEndLongTap");
            else if(item.kind!=Slide)press(item,"OnTap");
            scanAt=0;
        }
    }else if(holding && !confirm)holding=false;
    if(index<0)return used?2:0;
    out[0]=focusAt[0]/w;out[1]=focusAt[1]/h;
    return 1|used;
}
