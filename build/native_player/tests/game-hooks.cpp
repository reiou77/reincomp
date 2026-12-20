// Uses the production interpreter and game-v1 adapter with a synthetic field.
// Compile sdk/field/game_example.cpp to WebAssembly, pass the packaged bin.
#include "../../../host/fields/game_runtime.h"
#include <cassert>
#include <cstddef>
#include <iostream>
using namespace reincomp::game;
namespace {
// position and direction are an ActorController's, place and turn its
// transform's. active is GameObject.SetActive.
struct Node {uintptr_t reserved[2]{},native=1;bool visible=true,active=true;V position{},direction{},place{};reincomp::field::Q turn{};};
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
// Actor swap: the costume table, the actor factory, the party and Mama, the navigator.
struct Agent {uintptr_t reserved[2]{},native=1;V offset{};P target=nullptr;};
struct List {uintptr_t reserved[2]{};P items=nullptr;int size=0;};
struct Strategies {uintptr_t reserved[2]{};P list=nullptr;};
Node second,third,fourth,fifth,mama,collider;
Agent agent;
Array following{{},1,&agent};
List followList{{},&following,1};
Strategies mamaStrategies{{},&followList};
std::map<std::string,Node> classes;
std::map<P,P> classOf;
std::map<int,std::string> keys;
std::map<std::string,Node*> factory;
std::map<int,int> costumeActors{{5001,1001002},{5002,1001003},{5003,1004001},{5004,1006001},{7777,1999999},{6000,42}};
std::map<int,int> entities;
std::vector<std::string> requested;
P user=&actor;
int userOid=1,lastId=0,creates=0,replaces=0,throws=0,adds=0,ignored=0,navPlays=0,playedId=-1,agentId=11,fits=0;
int partySize=1,yesValue=1,noValue=0;
bool fitReady=false;
std::string lastLabel;
double clockNow=100;
Node *N(P p){return static_cast<Node*>(p);}
P invoke(P method,P self,P *args,P *ex) {
    std::string m=static_cast<const char *>(method);
    if(m=="get_Master" || m=="get_EntityMCostumeTable" || m=="get_Party" || m=="get_CurrentActorObjectId")return &shell;
    if(m=="TryFindByCostumeId") {
        int id=*static_cast<int*>(args[0]);
        if(!costumeActors.count(id))return &noValue;
        entities[id]=costumeActors[id];
        *static_cast<P*>(args[1])=&entities[id];
        return &yesValue;
    }
    if(m=="get_ActorId")return self;
    if(m=="get_Instance")return &shell;
    if(m=="GenerateKeyForEventObject") {
        int id=*static_cast<int*>(args[0]);
        keys[id]="event"+std::to_string(id);
        return keys[id].data();
    }
    if(m=="GetAssetName"){int id=*static_cast<int*>(args[0]);return id==1999999?nullptr:&shell;}
    if(m=="CreateAsset"){assert(!args[2] && !args[3]);++creates;requested.push_back(static_cast<char*>(args[0]));}
    if(m=="TryGetAsset") {
        auto it=factory.find(static_cast<char*>(args[0]));
        if(it==factory.end())return &noValue;
        *static_cast<P*>(args[1])=it->second;
        return &yesValue;
    }
    if(m=="CheckAnimatorController"){++fits;assert(args[2]==user);return fitReady?&yesValue:&noValue;}
    if(m==".ctor")lastId=*static_cast<int*>(args[0]);
    if(m=="ReplaceCurrentUserActor") {
        auto it=factory.find(keys[lastId]);
        assert(it!=factory.end());
        user=it->second;userOid=lastId;++replaces;
        // The game's first call can throw after it already made the actor current.
        if(throws){--throws;*ex=&shell;return nullptr;}
        return &yesValue;
    }
    if(m=="get_CurrentUserActor")return user;
    if(m=="GetValue")return &userOid;
    if(m=="AddActor")++adds;
    if(m=="get_ActorCount")return &partySize;
    if(m=="GetActorControllerWithIndex")return &mama;
    if(m=="get_NaviFollowingAgent")return &agent;
    if(m=="get_NaviActorController")return &mama;
    // SetTarget rebuilds the follow, offset included, as the game's does.
    if(m=="SetTarget"){assert(self==&agent);agent.target=args[0];agent.offset={};}
    if(m=="SetTargetOffset"){assert(self==&agent);agent.offset=*static_cast<V*>(args[0]);}
    if(m=="get_ActorMovementStrategy")return self==&mama?&mamaStrategies:nullptr;
    if(m=="Play"){assert(self==&mamaStrategies);++navPlays;playedId=*static_cast<int*>(args[0]);}
    if(m=="get_Collision")return &collider;
    if(m=="IgnoreCollision"){assert(args[0]==&collider && *static_cast<bool*>(args[1]));++ignored;}
    if(m=="set_Position"){N(self)->position=*static_cast<V*>(args[0]);}
    if(m=="ResetDirection"){N(self)->direction=*static_cast<V*>(args[0]);}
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
    if(m=="get_CurrentUserActorController")return user;
    if(m=="get_ModelRoot")return &model;
    if(m=="get_Position")return self==&actor?&vectorValue:&N(self)->position;
    if(m=="get_Direction")return self==&shell?&vectorValue:&N(self)->direction;
    if(m=="get_CurrentSceneId")return &scene;
    if(m=="get_Id")return self==&agent?static_cast<P>(&agentId):&actorId;
    if(m=="get_MoveLevel")return &moveLevel;
    if(m=="get_MoveLevelCapacity")return &maxLevel;
    if(m=="FindObjectsOfTypeAll"){++scans;return &clips;}
    if(m=="get_font")return &shell;
    if(m=="set_text"){assert(*static_cast<const char*>(args[0]));++labels;lastLabel=static_cast<const char*>(args[0]);}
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
    FN("GameObject::GetComponent",[](P p,P)->P{return p==&model?nullptr:p;});
    FN("GameObject::get_transform",[](P p)->P{return p;});
    FN("GameObject::Find",[](P)->P{return &shell;});
    FN("GameObject::Internal_CreateGameObject",[](P,P){++roots;});
    FN("GameObject::Internal_AddComponentWithType",[](P p,P)->P{return p;});
    FN("GameObject::SetActive",[](P p,uint8_t on){N(p)->active=on;});
    FN("Transform::get_position_Injected",[](P p,V *v){*v=N(p)->place;});
    FN("Transform::get_rotation_Injected",[](P p,reincomp::field::Q *q){*q=N(p)->turn;});
    FN("Transform::SetPositionAndRotation_Injected",[](P p,V *v,reincomp::field::Q *q){N(p)->place=*v;N(p)->turn=*q;});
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
    FN(class_from_name,[](P,const char*,const char *n)->P{return &classes[n];});
    FN(class_get_field_from_name,[](P,const char *s)->P{return const_cast<char*>(s);});
    FN(field_get_offset,[](P f)->size_t{
        std::string n=static_cast<char*>(f);
        if(n=="_targetOffset")return offsetof(Agent,offset);
        if(n=="_strategies")return offsetof(Strategies,list);
        if(n=="_items")return offsetof(List,items);
        if(n=="_size")return offsetof(List,size);
        assert(false);return 0;});
    FN(object_get_class,[](P o)->P{return classOf.count(o)?classOf[o]:&shell;});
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
    assert(argc>=2 && argc<=5);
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
    if(argc>=4) {
        // A pack built before "abi": 2 runs as before: RGH1 frame, no
        // speed and no images, on the same player.
        assert(r.refresh(argv[3],bridge) && r.pack.abi==v1::version && r.pack.images.empty());
        int set=speeds,drawn=textures,moved=moves;
        tick(0);assert(r.menu.count==4 && r.menu.pictures.empty());
        tick(LB|Up|X|Y|RB);assert(moves==moved+1 && !body.visible && coat.visible);
        tick(0);assert(speeds==set && textures==drawn);
        r.frame(bridge,true);assert(!handles && body.visible);
    }
    if(argc==5) {
        // Actor swap, through the game's own factory and ReplaceCurrentUserActor.
        r.clock=[]{return clockNow;};
        classOf[&agent]=&classes["MovementStrategyAttachingActorByAgent"];
        auto key=[](int object){return "event"+std::to_string(object);};
        factory[key(1)]=&actor;
        vectorValue={1,2,3};actor.direction={0,0,-1};actor.place={4,5,6};actor.turn={0,1,0,0};
        agent.offset={.3f,0,-.3f};
        second.position=third.position=fourth.position={9,9,9};
        auto made=[&](int actorId,Node &node){factory[key(ActorSwap::objectBase+actorId-ActorSwap::firstActor)]=&node;};
        auto at=[](const V &a,const V &b){return a.x==b.x && a.y==b.y && a.z==b.z;};
        auto hold=[&](uint32_t id){tick(id<<16);};
        auto shows=[&](const char *text){tick(0);return lastLabel==text;};
        assert(r.refresh(argv[4],bridge) && r.pack.abi==v2::version && r.pack.actor.empty());
        // The very first frame after entering the field can ask for a swap.
        hold(5001);
        assert(creates==1 && requested.back()==key(600001002) && r.swap.result==SwapState::Working);
        assert(lastLabel=="S0 0c");
        // One swap at a time: another pick while it works is refused, not queued.
        hold(5002);hold(5002);
        assert(creates==1 && r.swap.costume==5001 && lastLabel=="S1 5001c");
        // Nothing is taken while the game blocks play.
        made(1001002,second);throws=1;
        r.frame(bridge,true);
        assert(r.swap.phase==ActorSwap::Phase::Taking && !replaces && user==&actor);
        // The game's first ReplaceCurrentUserActor throws after making the
        // actor current. The pose is copied anyway, and the take is retried.
        tick(0);
        assert(replaces==1 && user==&second && r.swap.phase==ActorSwap::Phase::Taking);
        assert(at(second.position,{1,2,3}) && at(second.direction,{0,0,-1}) && at(second.place,{4,5,6}));
        tick(0);assert(replaces==1);
        clockNow+=.31;tick(0);
        assert(replaces==2 && r.swap.phase==ActorSwap::Phase::Fitting && adds==2);
        // Position and facing are those of the character swapped away from,
        // the old one is switched off, and Mama follows at her own offset.
        assert(at(second.position,{1,2,3}) && at(second.direction,{0,0,-1}) && at(second.place,{4,5,6}));
        assert(second.turn.y==1 && !actor.active && second.active);
        assert(agent.target==&second && at(agent.offset,{.3f,0,-.3f}) && navPlays==2 && playedId==agentId);
        assert(ignored>=4 && r.actor.controller==&second);
        assert(shows("S1 5001c"));
        fitReady=true;tick(0);
        assert(r.swap.result==SwapState::Done && fits>=2 && shows("S2 5001c"));
        // Unknown costumes, and actors the factory cannot name, are refused
        // without asking the factory.
        hold(9999);assert(shows("S3 9999c"));
        hold(7777);assert(shows("S3 7777c"));
        hold(6000);assert(shows("S3 6000c") && creates==1);
        // An ActorId the factory cannot name is refused the same way.
        auto actorPick=[&](int id){r.controls.x=r.controls.width/2.f+id;tick(0x8000);};
        actorPick(1999999);
        assert(r.swap.result==SwapState::Unknown && r.swap.costume==(swapActor|1999999u) && creates==1);
        // Back and forth: the second character is made once, and the first is
        // found again in the factory. Only the player stays switched on.
        hold(5002);assert(creates==2);
        made(1001003,third);tick(0);
        assert(user==&third && !second.active && third.active && !actor.active);
        tick(0);assert(r.swap.result==SwapState::Done);
        hold(5001);tick(0);tick(0);
        assert(creates==2 && user==&second && second.active && !third.active && !actor.active);
        assert(r.swap.result==SwapState::Done);
        // The costume on screen is not made again.
        int before=replaces;
        hold(5002);tick(0);hold(5002);tick(0);hold(0);hold(5002);
        assert(r.swap.result==SwapState::Done && user==&third);
        hold(0);hold(5002);assert(replaces==before+1 && r.swap.result==SwapState::Done);
        // Unloading mid-swap keeps the character on screen. An actor that
        // arrives after the program went away is switched off on arrival.
        hold(5003);assert(creates==3 && r.swap.busy());
        assert(r.refresh(argv[1],bridge));
        assert(r.swap.phase==ActorSwap::Phase::Settling && r.swap.result==SwapState::Failed);
        fourth.active=true;made(1004001,fourth);
        r.refresh(argv[1],bridge);
        assert(!fourth.active && user==&third && r.swap.phase==ActorSwap::Phase::Idle && !handles);
        // Unloading while a made actor waits to be taken switches it off too.
        assert(r.refresh(argv[4],bridge));
        tick(0);hold(5004);assert(creates==4);
        made(1006001,fifth);r.frame(bridge,true);
        assert(r.swap.phase==ActorSwap::Phase::Taking && fifth.active);
        assert(r.refresh(argv[1],bridge) && !fifth.active && user==&third && !r.swap.busy());
        // A scene change or the deadline ends a swap as Failed.
        assert(r.refresh(argv[4],bridge));
        tick(0);factory.erase(key(600006001));hold(5004);
        assert(r.swap.busy() && creates==4);
        scene++;tick(0);assert(shows("S4 5004c") && !r.swap.busy());
        hold(0);hold(5004);assert(r.swap.busy() && creates==5);
        clockNow+=ActorSwap::deadline+1;tick(0);
        assert(r.swap.result==SwapState::Failed && user==&third && shows("S4 5004c"));
        // The late actor is waited for no longer than the settling time.
        assert(r.swap.phase==ActorSwap::Phase::Settling);
        clockNow+=ActorSwap::settling+1;r.refresh(argv[4],bridge);
        assert(r.swap.phase==ActorSwap::Phase::Idle);
        // A new pick ends that wait. If the late actor arrives anyway, the
        // next take switches it off with every other actor the swap made.
        hold(0);hold(5004);assert(r.swap.busy() && creates==5);
        clockNow+=ActorSwap::deadline+1;tick(0);
        assert(r.swap.phase==ActorSwap::Phase::Settling);
        hold(5001);assert(r.swap.phase==ActorSwap::Phase::Taking);
        fifth.active=true;made(1006001,fifth);
        tick(0);assert(user==&second && second.active && !fifth.active && !third.active);
        tick(0);assert(r.swap.result==SwapState::Done);
        // Removed right after a take that threw but did make the new actor
        // the player: that one stays, as Done, and the old one is switched off.
        hold(0);hold(5002);throws=1;tick(0);
        assert(user==&third && r.swap.phase==ActorSwap::Phase::Taking && second.active);
        assert(r.refresh(argv[1],bridge) && r.swap.result==SwapState::Done && !r.swap.busy());
        assert(!second.active && third.active && user==&third && !handles);
        // A character the master data has as an actor but not as a costume
        // is asked for by ActorId, and found under the same object id.
        assert(r.refresh(argv[4],bridge));
        tick(0);actorPick(1013901);
        assert(creates==6 && requested.back()==key(600013901) && r.swap.busy());
        Node sixth;made(1013901,sixth);tick(0);tick(0);tick(0);
        assert(user==&sixth && !third.active && r.swap.result==SwapState::Done);
        assert(shows(("S2 "+std::to_string(swapActor|1013901u)+"c").c_str()));
        r.frame(bridge,true);assert(!handles);
    }
    std::cout<<"game-v1 integration passed\n";
}
