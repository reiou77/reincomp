// Uses the production interpreter and game-v1 adapter with a synthetic field.
// Compile sdk/field/game_example.cpp to WebAssembly, pass the packaged bin.
#include "../../../host/fields/game_runtime.h"
#include <cassert>
#include <deque>
#include <iostream>
using namespace reincomp::game;
namespace {
struct Node {uintptr_t reserved[2]{},native=1;bool visible=true;};
struct Name {uintptr_t padding[2]{};int length;char16_t data[64];};
struct Array {uintptr_t reserved[3]{},count=1;P value;};
Node shell,body,coat,clip,actor,model,donor,oldMesh,newMesh,bone;
bool incompatible=false,slot=false;
int plays=0,ends=0,scans=0;
Array originals{{},1,&body}, alternatives{{},1,&coat}, rig{{},1,&bone}, wrong{{},1,&body};
Name alternateMesh{{},5,u"armor"};
P wornMesh=&oldMesh,wornMaterials=&originals;
Name actorId{{},4,u"hero"},bodyName{{},4,u"body"},coatName{{},4,u"coat"},waveName{{},4,u"wave"};
Array clips{{},1,&clip};
bool enabled=true,disabled=false,blocked=false;
int moves=0,stops=0,replaced=0,restored=0,labels=0,roots=0,handles=0;
int maxLevel=2,scene=12;
V vectorValue{};
// Speed and overlay images. order shows SetMoveSpeed follows Move in a frame.
int moveLevel=2,speeds=0,resets=0,order=0,movedAt=0,spedAt=0,textures=0,decoded=0;
float speed=0;
bool decodes=true;
// The game's HUD. The Mama button has no CanvasGroup, so it is its own part.
// The access button has the game's group, so its children are the parts,
// except a child that has a group of its own.
using reincomp::field::V2;
struct Owner {uintptr_t reserved[2]{},native=1;P go;};
Node mamaClass,accessClass,groupClass,canvasClass,canvas;
Node mamaButton,accessButton,accessIcon,accessFrame,accessGlow,gameGroup;
Owner mamaOwner{{},1,&mamaButton},accessOwner{{},1,&accessButton};
Array mamaOwners{{},1,&mamaOwner},accessOwners{{},1,&accessOwner},noHud{{},0,nullptr};
std::map<P,V2> positions;
std::map<P,P> ours;          // GameObject -> the host's CanvasGroup
std::deque<Node> groups;
std::map<P,float> alphas;std::map<P,bool> blocking;
int placed=0,searches=0,destroyed=0;
bool hudPresent=true;
struct Box{float x,y,width,height;} canvasRect{0,0,1600,720};
P invoke(P method,P self,P *args,P *) {
    std::string m=static_cast<const char *>(method);
    if(m=="get_anchoredPosition")return &positions[self];
    if(m=="set_anchoredPosition"){positions[self]=*static_cast<V2*>(args[0]);++placed;}
    if(m=="GetComponentInParent"){assert(args[0]==&canvasClass);return &canvas;}
    if(m=="get_rootCanvas" || m=="get_transform"){assert(self==&canvas);return &canvas;}
    if(m=="get_rect"){assert(self==&canvas);return &canvasRect;}
    if(m=="set_alpha")alphas[self]=*static_cast<float*>(args[0]);
    if(m=="set_blocksRaycasts")blocking[self]=*static_cast<bool*>(args[0]);
    if(m=="get_StateActor" || m=="get_Accessor" || m=="get_Input")return &shell;
    if(m=="get_IsValidCurrentUserActor"||m=="get_IsInitialized")return &enabled;
    if(m=="get_IsInPlayEvent"||m=="IsAutoPlaying")return &disabled;
    if(m=="get_IsInSlotting")return &slot;
    if(m=="PlayOneShotSlot"){assert(!slot && args[0]==&clip);slot=true;++plays;}
    if(m=="StopSlot"){assert(slot);slot=false;++ends;}
    if(m=="get_sharedMesh")return self==&donor?&newMesh:wornMesh;
    if(m=="get_sharedMaterials")return self==&donor?&alternatives:wornMaterials;
    if(m=="set_sharedMesh"){assert(self==&body);wornMesh=args[0];}
    if(m=="set_sharedMaterials"){assert(self==&body);wornMaterials=args[0];}
    if(m=="get_IsRejectingInputDirection")return &blocked;
    if(m=="get_CurrentUserActorController")return &actor;
    if(m=="get_ModelRoot")return &model;
    if(m=="get_Position" || m=="get_Direction")return &vectorValue;
    if(m=="get_CurrentSceneId")return &scene;
    if(m=="get_Id")return &actorId;
    if(m=="get_MoveLevel")return &moveLevel;
    if(m=="get_MoveLevelCapacity")return &maxLevel;
    if(m=="FindObjectsOfTypeAll"){++scans;return &clips;}
    if(m=="get_font")return &shell;
    if(m=="set_text"){assert(*static_cast<const char*>(args[0]));++labels;}
    if(m=="Move") {
        auto &d=*static_cast<V*>(args[0]);
        assert(self==&actor && d.z==1 && !d.x && !d.y && *static_cast<int*>(args[1])==2);
        ++moves;movedAt=++order;
    }
    if(m=="SetMoveSpeed"){assert(self==&actor);speed=*static_cast<float*>(args[0]);++speeds;spedAt=++order;}
    if(m=="ResetMoveSpeed"){assert(self==&actor);++resets;}
    if(m=="set_texture"){assert(args[0]);++textures;}
    if(m=="Stop")++stops;
    if(m=="ReplaceAnimation"){assert(args[1]==&clip);++replaced;}
    if(m=="ResetAnimation")++restored;
    return nullptr;
}
P engine(const char *raw) {
    std::string n=raw;
#define FN(key,fn) if(n=="UnityEngine." key)return reinterpret_cast<P>(+fn)
    FN("Component::get_gameObject",[](P p)->P{return p;});
    FN("GameObject::get_activeInHierarchy",[](P)->uint8_t{return 1;});
    FN("GameObject::GetComponent",[](P p,P k)->P{
        if(k!=&groupClass)return p==&model?nullptr:p;
        if(p==&accessButton || p==&accessGlow)return &gameGroup;
        return ours.count(p)?ours[p]:nullptr;});
    FN("GameObject::get_transform",[](P p)->P{return p;});
    FN("GameObject::Find",[](P)->P{return &shell;});
    FN("GameObject::Internal_CreateGameObject",[](P,P){++roots;});
    FN("GameObject::Internal_AddComponentWithType",[](P p,P k)->P{
        if(k!=&groupClass)return p;
        assert(!ours.count(p) && p!=&accessButton && p!=&accessGlow);
        return ours[p]=&groups.emplace_back();});
    FN("GameObject::SetActive",[](P,uint8_t){});
    FN("GameObject::set_layer",[](P,int){});
    FN("Transform::SetParent",[](P,P,uint8_t){});
    FN("Transform::get_childCount",[](P p)->int{return p==&model?2:p==&accessButton?3:0;});
    FN("Transform::GetChild",[](P p,int i)->P{
        if(p==&accessButton)return i==0?&accessIcon:i==1?&accessFrame:&accessGlow;
        return i?&coat:&body;});
    FN("Object::FindObjectsOfType",[](P k)->P{
        ++searches;
        return !hudPresent?&noHud:k==&mamaClass?&mamaOwners:k==&accessClass?&accessOwners:&noHud;});
    FN("Renderer::get_enabled",[](P p)->uint8_t{return static_cast<Node*>(p)->visible;});
    FN("Renderer::set_enabled",[](P p,uint8_t on){static_cast<Node*>(p)->visible=on;});
    FN("SkinnedMeshRenderer::get_bones",[](P p)->P{return incompatible && p==&donor?&wrong:&rig;});
    FN("Object::GetName",[](P p)->P{return p==&newMesh?&alternateMesh:p==&clip?&waveName:p==&body?&bodyName:&coatName;});
    FN("Object::Destroy",[](P p,float){
        for(auto it=ours.begin();it!=ours.end();++it)if(it->second==p){ours.erase(it);++destroyed;return;}
        --roots;});
    FN("Canvas::set_scaleFactor",[](P,float v){assert(v>0);});
    FN("Canvas::set_sortingOrder",[](P,int){});
    FN("Canvas::set_renderMode",[](P,int){});
    FN("RectTransform::set_sizeDelta_Injected",[](P,reincomp::field::V2*){});
    FN("RectTransform::set_anchoredPosition_Injected",[](P,reincomp::field::V2*){});
    FN("Texture2D::Internal_CreateImpl",[](P,int,int,int,int,int,P)->uint8_t{return 1;});
    FN("ImageConversion::LoadImage",[](P,P bytes,uint8_t)->uint8_t{
        assert(!std::memcmp(static_cast<char*>(bytes)+32,"\x89PNG",4));++decoded;return decodes;});
    FN("Texture::set_wrapMode",[](P,int){});
    FN("Texture::set_filterMode",[](P,int){});
    FN("Texture::set_anisoLevel",[](P,int){});
#undef FN
    return nullptr;
}
P api(const char *name) {
    std::string n=name;
#define FN(key,fn) if(n=="il2cpp_" #key)return reinterpret_cast<P>(+fn)
    FN(domain_get,[]()->P{return &shell;});
    FN(domain_get_assemblies,[](P,size_t *n)->P*{*n=1;static P a=&shell;return &a;});
    FN(assembly_get_image,[](P p)->P{return p;});
    FN(class_from_name,[](P,const char*,const char *name)->P{
        std::string n=name;
        return n=="MomMenuButtonAction"?&mamaClass:n=="AccessButtonPlayer"?&accessClass:
               n=="CanvasGroup"?&groupClass:n=="Canvas"?&canvasClass:&shell;});
    FN(class_get_field_from_name,[](P,const char *s)->P{return const_cast<char*>(s);});
    FN(field_get_offset,[](P f)->size_t{
        std::string n=static_cast<const char *>(f);
        assert(n=="_momMenuButtonRootObject" || n=="_accessButton");
        return offsetof(Owner,go);});
    FN(class_get_method_from_name,[](P,const char *s,int)->P{return const_cast<char*>(s);});
    FN(object_new,[](P)->P{return &shell;});
    FN(object_unbox,[](P o)->P{return o;});
    FN(type_get_object,[](P p)->P{return p;});
    FN(class_get_type,[](P p)->P{return p;});
    FN(string_new,[](const char *s)->P{return const_cast<char*>(s);});
    FN(runtime_invoke,invoke);
    FN(gchandle_new,[](P,int)->uint32_t{return ++handles;});
    FN(gchandle_free,[](uint32_t){--handles;});
    FN(array_new,[](P,size_t n)->P{static std::vector<std::vector<char>> keep;return keep.emplace_back(32+n).data();});
#undef FN
    return reinterpret_cast<P>(+[](){assert(false);});
}
}
int main(int argc,char **argv) {
    assert(argc>=2 && argc<=4);
#ifdef REINCOMP_HANDHELD_SCENE
    rein_game_buttons((1<<4)|(1<<11)|(1<<1)|(1<<2));
    assert(mobileHeld.load()==(LB|Up|X|Y));
    rein_game_buttons((1<<4)|(1<<16));
    assert(mobileHeld.load()==(LB|Up));
    rein_game_buttons(0);
    assert(!mobileHeld.load());
#endif
    const ReincompSceneHost bridge{api,engine,[](const char *s){std::cerr<<s<<'\n';}};
    Runtime r;
    coat.visible=false;
    assert(r.refresh(argv[1],bridge));
    r.controls={1280,720,0,.016f,0,0,false};
    auto tick=[&](uint32_t keys){r.controls.held=keys;r.frame(bridge,false);assert(!r.failed);};
    tick(0);
    assert(labels==4 && r.actor.controller==&actor);
    // The first button's image is decoded once and drawn under its label.
    assert(r.pack.abi==v2::version && r.pack.images.size()==1 && r.menu.pictures.size()==4);
    assert(decoded==1 && textures==1 && !r.menu.unavailable);
    tick(0);assert(decoded==1 && textures==1);
    tick(LB|Up|X|Y);
    assert(moves==1 && !body.visible && coat.visible && replaced==1);
    tick(LB|Up|X|Y);
    assert(moves==2 && !body.visible && coat.visible && replaced==1);
    tick(0);
    assert(stops==1);
    r.frame(bridge,true);
    assert(body.visible && !coat.visible && restored==1 && handles==0 && !r.program.vm);
    // Two fingers on a wider screen, in the same centered safe area.
    r.controls.width=1600;
    tick(0);
    r.controls.touch=true;r.controls.second=true;
    r.controls.x=410;r.controls.x2=930;r.controls.y=r.controls.y2=68;
    tick(0);
    assert(!body.visible && coat.visible);
    blocked=true;tick(0);
    assert(body.visible && !coat.visible && !handles);
    blocked=false;r.controls.touch=r.controls.second=false;
    tick(LB|X|Y);assert(!body.visible && replaced==2);
    scene++;tick(0);assert(body.visible && !coat.visible && restored==2);
    // A partially missing costume must never leave an actor half dressed.
    r.pack.costumes[0].push_back({"missing","other",0});
    tick(LB|X);assert(body.visible && !coat.visible && (r.actor.unavailable&Costume));
    r.controls.inactive=true;tick(0);assert(!handles);
    auto rejected=[&](Output out){try{validate(out,r.pack);return false;}catch(...){return true;}};
    const Output clean;Output bad;bad.costume=9;assert(rejected(bad));
    bad=clean;bad.x=NAN;assert(rejected(bad));
    bad=clean;bad.level=77;assert(rejected(bad));
    bad=clean;bad.count=9;assert(rejected(bad));
    bad=clean;bad.count=1;std::strcpy(bad.widgets[0].label,"<link>");assert(rejected(bad));
    // Replace the guest with a module that traps only on field(2) while
    // the previous commands are live. Cleanup must still run on that frame.
    r.controls.inactive=false;
    r.pack.costumes[0].pop_back();
    tick(LB|Up|X|Y);assert(!body.visible && coat.visible && r.actor.moving);
    static constexpr unsigned char trap[]={
        0,97,115,109,1,0,0,0,1,6,1,96,1,127,1,127,3,2,1,0,5,4,1,1,1,16,
        7,18,2,6,109,101,109,111,114,121,2,0,5,102,105,101,108,100,0,0,
        10,15,1,13,0,32,0,65,2,70,4,64,0,11,65,0,11};
    r.program.vm.reset(reincomp::field::rein_field_create(trap,sizeof trap,nullptr,0));
    assert(r.program.vm);
    r.frame(bridge,false);
    assert(r.failed && body.visible && !coat.visible && !handles && !r.actor.moving && !r.menu.count);
    assert(stops==2 && restored==3);
    // One-shot clips must leave other slots alone. Restoring the same
    // manifest selection reuses the scene lookup.
    r.failed=false;
    r.pack.clips[0].state.clear();
    tick(0);
    int previous=scans;
    tick(LB|Y);assert(slot && plays==1);
    tick(B);assert(!slot && ends==1);
    tick(LB|Y);assert(slot && plays==2 && scans==previous+1);
    slot=false;tick(0);
    slot=true;tick(B);assert(slot && ends==1);
    slot=false;
    // Material-only, matching bones and mismatching bones on the same rig.
    clips.value=&donor;
    r.pack.costumes[0]={{"body","armor",1}};
    tick(LB|X);assert(wornMaterials==&alternatives && wornMesh==&oldMesh);
    tick(B);assert(wornMaterials==&originals);
    r.pack.costumes[0][0].mode=2;
    tick(LB|X);assert(wornMaterials==&alternatives && wornMesh==&newMesh);
    tick(B);assert(wornMaterials==&originals && wornMesh==&oldMesh);
    incompatible=true;
    tick(LB|X);assert(wornMaterials==&originals && wornMesh==&oldMesh && (r.actor.unavailable&Costume));
    r.frame(bridge,true);
    assert(!handles);
    // Speed follows the actor's own movement. It is set after Move on every
    // frame that asks, also for the player's own stick (Drive::Stock with a
    // move level), and handed back with ResetMoveSpeed when the guest stops
    // asking, the actor stands still or the program is released.
    incompatible=false;clips.value=&clip;
    tick(LB|Up|RB);assert(speeds==1 && speed==7.5f && spedAt>movedAt && !resets);
    tick(LB|Up|RB);assert(speeds==2 && spedAt>movedAt);
    tick(LB|Up);assert(speeds==2 && resets==1);
    tick(RB);assert(speeds==3 && resets==1);
    moveLevel=0;tick(RB);assert(speeds==3 && resets==2);
    moveLevel=2;tick(RB);assert(speeds==4);
    r.frame(bridge,true);assert(resets==3 && !handles);
    tick(0);assert(resets==3);
    {
        Output bad;bad.speed=-1;assert(rejected(bad));
        bad.speed=NAN;assert(rejected(bad));
        bad.speed=maxSpeed+1;assert(rejected(bad));
        bad.speed=maxSpeed;assert(!rejected(bad));
        bad.count=1;bad.widgets[0].image=2;assert(rejected(bad));
        bad.widgets[0].image=1;assert(!rejected(bad));
    }
    // The game's HUD. The fixture's LB + Down hides the touch interact button
    // and raises the Mama button by a fifth of the screen: 144 of the root
    // canvas's 720 units.
    positions[&mamaButton]={-500,300};
    int found=searches;
    tick(0);assert(!placed && ours.empty() && searches==found);
    tick(LB|Down);
    assert(searches==found+2 && placed==1);
    assert(positions[&mamaButton].x==-500 && positions[&mamaButton].y==444);
    assert(ours.size()==2 && ours.count(&accessIcon) && ours.count(&accessFrame));
    for(auto &[go,g]:ours)assert(alphas[g]==0 && !blocking[g]);
    tick(0);tick(0);assert(placed==1 && searches==found+2 && ours.size()==2);
    // When the game places the button itself, that becomes the base.
    positions[&mamaButton]={-500,250};
    tick(0);assert(positions[&mamaButton].y==394 && placed==2);
    // Stock hands both back: the base is written back, the groups go.
    tick(LB|Down);
    assert(positions[&mamaButton].y==250 && ours.empty() && destroyed==2 && placed==3);
    tick(0);assert(placed==3 && searches==found+2);
    // Outside the field the program is blocked: both come back at once, and
    // nothing touches the HUD while it stays blocked.
    tick(LB|Down);assert(ours.size()==2 && positions[&mamaButton].y==394);
    int layoutWrites=placed;
    r.frame(bridge,true);
    assert(positions[&mamaButton].y==250 && ours.empty() && !handles && placed==layoutWrites+1);
    r.frame(bridge,true);r.frame(bridge,true);assert(placed==layoutWrites+1 && ours.empty());
    // Removing the pack restores them too.
    tick(LB|Down);assert(ours.size()==2 && positions[&mamaButton].y==394);
    assert(!r.refresh({},bridge));
    assert(positions[&mamaButton].y==250 && ours.empty() && !handles);
    assert(r.refresh(argv[1],bridge));
    // A field without the HUD yet: one search, then 30 frames before the next.
    hudPresent=false;
    tick(LB|Down);int searched=searches;
    for(int i=0;i<30;i++)tick(0);
    assert(searches==searched && ours.empty());
    hudPresent=true;tick(0);
    assert(searches==searched+2 && ours.size()==2);
    r.frame(bridge,true);assert(ours.empty() && !handles);
    // A player that cannot reach the HUD leaves it alone.
    r.layout.ready=false;
    tick(LB|Down);assert(ours.empty() && positions[&mamaButton].y==250);
    r.frame(bridge,true);r.layout.ready=true;
    {
        Output bad;bad.hud[MamaButton].placement=Placement(3);assert(rejected(bad));
        bad=Output{};bad.hud[AccessButton].placement=Placement::Offset;
        bad.hud[AccessButton].x=1.5f;assert(rejected(bad));
        bad.hud[AccessButton].x=NAN;assert(rejected(bad));
        bad.hud[AccessButton].x=-1;bad.hud[AccessButton].y=1;assert(!rejected(bad));
    }
    // An image the player cannot decode leaves the label and sets the bit.
    decodes=false;r.frame(bridge,true);
    int shown=labels,drawn=textures;
    tick(0);assert((r.menu.unavailable&Image) && labels>shown && textures==drawn);
    decodes=true;r.frame(bridge,true);
    tick(0);assert(!r.menu.unavailable && textures==drawn+1);
    r.frame(bridge,true);assert(!handles);
    if(argc>=3) {
        assert(r.refresh(argv[2],bridge));
        tick(0);
        assert(r.menu.count==2);
        r.controls.touch=r.controls.second=true;
        r.controls.x=410;r.controls.x2=670;
        tick(0);assert(r.actor.moving);
        r.controls.touch=r.controls.second=false;
        tick(0);assert(!r.actor.moving);
        tick(LB|X|Y);assert(!r.actor.animation && !r.actor.costume);
        r.frame(bridge,true);assert(!handles);
    }
    if(argc==4) {
        // A pack built before "abi": 2 runs as before: RGH1 frame, no
        // speed and no images, on the same player.
        assert(r.refresh(argv[3],bridge) && r.pack.abi==v1::version && r.pack.images.empty());
        int set=speeds,drawn=textures,moved=moves;
        tick(0);assert(r.menu.count==4 && r.menu.pictures.empty());
        tick(LB|Up|X|Y|RB);assert(moves==moved+1 && !body.visible && coat.visible);
        tick(0);assert(speeds==set && textures==drawn);
        int writes=placed;
        tick(LB|Down);tick(0);assert(ours.empty() && placed==writes);
        r.frame(bridge,true);assert(!handles && body.visible);
    }
    std::cout<<"game-v1 integration passed\n";
}
