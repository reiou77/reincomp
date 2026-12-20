// Uses the production interpreter and game-v1 adapter with a synthetic field.
// Compile sdk/field/game_example.cpp to WebAssembly, pass the packaged bin.
#include "../../../host/fields/game_runtime.h"
#include <cassert>
#include <iostream>
using namespace reincomp::game;
namespace {
struct Node {uintptr_t reserved[2]{},native=1;bool visible=true;};
struct Name {uintptr_t padding[2]{};int length;char16_t data[64];};
struct Array {uintptr_t reserved[3]{},count=1;P value;};
Node shell,body,coat,clip,actor,model,donor,oldMesh,newMesh,bone,bundle,request,dash;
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
int bundleLoads=0,assetLoads=0,unloads=0;
bool refuse=false;
std::vector<uint8_t> managedBytes;
V vectorValue{};
P invoke(P method,P self,P *args,P *) {
    std::string m=static_cast<const char *>(method);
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
    if(m=="get_MoveLevel" || m=="get_MoveLevelCapacity")return &maxLevel;
    if(m=="FindObjectsOfTypeAll"){++scans;return &clips;}
    if(m=="get_font")return &shell;
    if(m=="set_text"){assert(*static_cast<const char*>(args[0]));++labels;}
    if(m=="Move") {
        auto &d=*static_cast<V*>(args[0]);
        assert(self==&actor && d.z==1 && !d.x && !d.y && *static_cast<int*>(args[1])==2);
        ++moves;
    }
    if(m=="Stop")++stops;
    if(m=="ReplaceAnimation"){assert(args[1]==&clip || args[1]==&dash);++replaced;}
    if(m=="ResetAnimation")++restored;
    return nullptr;
}
// The pack's clip bundle arrives as a managed byte array copied from the package.
P opened(P data) {
    assert(data==managedBytes.data() && !std::memcmp(managedBytes.data()+32,"UnityFS\0",8));
    ++bundleLoads;bundle.native=!refuse;
    return refuse?nullptr:&bundle;
}
P engine(const char *raw) {
    std::string n=raw;
#define FN(key,fn) if(n=="UnityEngine." key)return reinterpret_cast<P>(+fn)
    FN("Component::get_gameObject",[](P p)->P{return p;});
    FN("GameObject::get_activeInHierarchy",[](P)->uint8_t{return 1;});
    FN("GameObject::GetComponent",[](P p,P)->P{return p==&model?nullptr:p;});
    FN("GameObject::get_transform",[](P p)->P{return p;});
    FN("GameObject::Find",[](P)->P{return &shell;});
    FN("GameObject::Internal_CreateGameObject",[](P,P){++roots;});
    FN("GameObject::Internal_AddComponentWithType",[](P p,P)->P{return p;});
    FN("GameObject::SetActive",[](P,uint8_t){});
    FN("GameObject::set_layer",[](P,int){});
    FN("Transform::SetParent",[](P,P,uint8_t){});
    FN("Transform::get_childCount",[](P p)->int{return p==&model?2:0;});
    FN("Transform::GetChild",[](P,int i)->P{return i?&coat:&body;});
    FN("Renderer::get_enabled",[](P p)->uint8_t{return static_cast<Node*>(p)->visible;});
    FN("Renderer::set_enabled",[](P p,uint8_t on){static_cast<Node*>(p)->visible=on;});
    FN("SkinnedMeshRenderer::get_bones",[](P p)->P{return incompatible && p==&donor?&wrong:&rig;});
    FN("Object::GetName",[](P p)->P{return p==&newMesh?&alternateMesh:p==&clip?&waveName:p==&body?&bodyName:&coatName;});
    FN("Object::Destroy",[](P,float){--roots;});
    FN("Canvas::set_scaleFactor",[](P,float v){assert(v>0);});
    FN("Canvas::set_sortingOrder",[](P,int){});
    FN("Canvas::set_renderMode",[](P,int){});
    FN("RectTransform::set_sizeDelta_Injected",[](P,reincomp::field::V2*){});
    FN("RectTransform::set_anchoredPosition_Injected",[](P,reincomp::field::V2*){});
#ifdef REINCOMP_HANDHELD_SCENE
    FN("AssetBundle::LoadFromMemoryAsync_Internal",[](P data,uint32_t crc)->P{assert(!crc);return opened(data)?&request:nullptr;});
    FN("AssetBundleCreateRequest::get_assetBundle",[](P r)->P{assert(r==&request);return &bundle;});
#else
    FN("AssetBundle::LoadFromMemory_Internal",[](P data,uint32_t crc)->P{assert(!crc);return opened(data);});
#endif
    FN("AssetBundle::LoadAsset_Internal",[](P b,P name,P)->P{
        assert(b==&bundle && bundle.native);++assetLoads;
        if(std::string(static_cast<const char *>(name))!="dash")return nullptr;
        dash.native=1;return &dash;});
    FN("AssetBundle::Unload",[](P b,uint8_t all){assert(b==&bundle && all);++unloads;bundle.native=dash.native=0;});
#undef FN
    return nullptr;
}
P api(const char *name) {
    std::string n=name;
#define FN(key,fn) if(n=="il2cpp_" #key)return reinterpret_cast<P>(+fn)
    FN(domain_get,[]()->P{return &shell;});
    FN(domain_get_assemblies,[](P,size_t *n)->P*{*n=1;static P a=&shell;return &a;});
    FN(assembly_get_image,[](P p)->P{return p;});
    FN(class_from_name,[](P,const char*,const char*)->P{return &shell;});
    FN(class_get_method_from_name,[](P,const char *s,int)->P{return const_cast<char*>(s);});
    FN(object_new,[](P)->P{return &shell;});
    FN(object_unbox,[](P o)->P{return o;});
    FN(type_get_object,[](P p)->P{return p;});
    FN(class_get_type,[](P p)->P{return p;});
    FN(string_new,[](const char *s)->P{return const_cast<char*>(s);});
    FN(runtime_invoke,invoke);
    FN(gchandle_new,[](P,int)->uint32_t{return ++handles;});
    FN(gchandle_free,[](uint32_t){--handles;});
    FN(array_new,[](P,size_t n)->P{managedBytes.assign(32+n,0);return managedBytes.data();});
#undef FN
    return reinterpret_cast<P>(+[](){assert(false);});
}
}
int main(int argc,char **argv) {
    assert(argc==2 || argc==3);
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
    // The fixture's second clip is in the pack's own bundle. Hold the bundle
    // back until the pack clip checks at the end.
    assert(r.pack.clips.size()==2 && !r.pack.clips[0].pack && r.pack.clips[1].pack);
    auto clipBundle=std::move(r.pack.clipBundle);
    r.pack.clipBundle.clear();
    assert(clipBundle.size()==18 && !std::memcmp(clipBundle.data(),"UnityFS\0test clips",18));
    r.controls={1280,720,0,.016f,0,0,false};
    auto tick=[&](uint32_t keys){r.controls.held=keys;r.frame(bridge,false);assert(!r.failed);};
    tick(0);
    assert(labels==4 && r.actor.controller==&actor);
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
    // A clip from the pack's bundle plays through the same call. The bundle
    // loads with the scene, once, and stays loaded across detaches.
    clips.value=&clip;
    r.pack.clipBundle=clipBundle;
    std::swap(r.pack.clips[0],r.pack.clips[1]);
    previous=scans;
    int played=replaced;
    tick(0);assert(bundleLoads==1 && !assetLoads);
    tick(LB|Y);assert(replaced==played+1 && assetLoads==1 && r.actor.animation==1 && scans==previous);
    tick(B);tick(LB|Y);assert(replaced==played+2 && assetLoads==1);
    tick(B);r.frame(bridge,true);assert(handles==2 && bundleLoads==1);
    // A map load can unload the clip or the whole bundle. Either is loaded
    // again from the package bytes.
    dash.native=0;
    tick(LB|Y);assert(replaced==played+3 && assetLoads==2 && bundleLoads==1);
    tick(B);bundle.native=dash.native=0;
    scene++;tick(0);assert(bundleLoads==2);
    tick(LB|Y);assert(replaced==played+4 && assetLoads==3);
    // A name missing from the bundle is looked up once and reported.
    tick(B);r.pack.clips[0].name="absent";r.actor.own.clips.clear();
    tick(LB|Y);tick(B);tick(LB|Y);
    assert(replaced==played+4 && assetLoads==4 && (r.actor.unavailable&Animation));
    r.pack.clips[0].name="dash";r.actor.own.clips.clear();
    // A bundle Unity refuses is not tried again until the package changes.
    tick(B);bundle.native=0;refuse=true;
    int attempts=bundleLoads;
    tick(LB|Y);tick(B);tick(LB|Y);
    assert(bundleLoads==attempts+1 && r.actor.own.broken && (r.actor.unavailable&Animation));
    refuse=false;r.actor.own.broken=false;
    tick(B);tick(LB|Y);assert(replaced==played+5 && bundleLoads==attempts+2);
    // Replacing or removing the package unloads the bundle and its clips.
    auto file=std::filesystem::path(argv[1])/"game-v1.bin";
    std::filesystem::last_write_time(file,std::filesystem::last_write_time(file)+std::chrono::seconds(2));
    r.retry=0;
    assert(r.refresh(argv[1],bridge));
    assert(unloads==1 && !handles && !r.actor.own.bundle && r.pack.clipBundle==clipBundle);
    if(argc==3) {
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
    std::cout<<"game-v1 integration passed\n";
}
