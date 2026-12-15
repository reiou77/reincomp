// g++ -std=c++17 -O2 real-time-battle.cpp -o real-time-battle
#include "../../../host/real_time_controls.h"
#include "../../../host/real_time_camera.h"
#include "../../../host/real_time_arena.h"

#include <cassert>
#include <cstdio>
#include <random>

using namespace bunker::battle;

static Roster party() {
    Roster r;
    r.members[r.count++] = {17,1,1000,true,true};
    r.members[r.count++] = {18,2,1300,true,true};
    r.members[r.count++] = {19,3,700,true,true};
    r.members[r.count++] = {97,1,900,false,true};
    r.members[r.count++] = {98,2,1100,false,true};
    return r;
}

static void selection() {
    auto r = party();
    assert(r.presenter(17)==1 && r.presenter(19)==3 && !r.presenter(97));
    assert(r.neighbour(17,-1)==18 && r.neighbour(19,1)==18);
    assert(r.neighbour(17,1)==19 && r.neighbour(18,1)==17);
    Battle order;
    order.advance(r,17,1);
    assert(order.display(r,1).partySize==3 && Roster::column(order.display(r,1).slot)==1);
    r.members[1].active = false;
    assert(r.neighbour(17,1)==19 && r.neighbour(19,-1)==17);
    assert(order.display(r,1).partyMask==6);
    r.members[2].active = false;
    assert(!r.neighbour(17,1) && !r.neighbour(17,-1));
    assert(r.neighbour(19,1)==17);
    r.count = 2;
    assert(r.presenter(17)==3 && r.presenter(18)==1);
    r.count = 1;
    assert(r.presenter(17)==3 && !r.neighbour(17,1));

    r = party();
    Battle b;
    b.advance(r,17,1);
    b.input({true});
    assert(b.choose(r,0)==17);
    b.select(18);
    // The former player can immediately act as an ally.
    assert(!b.buffered() && b.choose(r,0)==17);
    b.input({true});
    r.members[1].active = false;
    b.advance(r,17,1);
    assert(!b.buffered() && b.choose(r,0)!=18);
    r.members[1].id = 20;
    b.advance(r,17,1);
    assert(!b.clock(18) && b.clock(20));
}

static void opponents() {
    assert(supported(Story::Main,1,true,false,false));
    assert(supported(Story::Sub,1,true,false,false));
    assert(!supported(Story::Main,1,true,true,false));
    assert(!supported(Story::Main,1,true,false,true));
    assert(!supported(Story::Main,1,false,false,false));
    assert(!supported(Story::Main,2,true,false,false));
    for (Story mode : {Story::Arena, Story::BigHunt, Story::CharacterViewer, Story::Content, Story::Portal})
        assert(!supported(mode,1,true,false,false));

    auto r = party();
    Battle b;
    b.advance(r,17,1);
    assert(!b.display(r,1,3).ready && !b.display(r,1,1,17).ready);
    assert(b.display(r,1).canSwitch);
    b.reserve(17);
    b.started(*r.find(17));
    b.playing(17);
    b.reserve(18);
    b.started(*r.find(18));
    b.playing(18);
    assert(!b.exchanging(17,18));
    b.reserve(97);
    assert(!b.exchanging(97,17));
    b.started(*r.find(97));
    assert(b.exchanging(17,97) && b.exchanging(97,18));
    b.release(97);
    assert(!b.exchanging(17,97));
    b.reserve(97);
    b.started(*r.find(97),false);
    assert(!b.exchanging(97,17));
    b.release(97);
    b.reserve(123);
    assert(b.preparing==123);
    b.release(123);
    assert(!b.preparing);
}

static void commands() {
    Roster r = party();
    Battle b;
    b.advance(r,17,1);
    assert(!b.choose(r,0) && b.display(r,1).ready);
    assert(!b.input({true}));
    assert(!b.choose(r,3) && b.choose(r,2)==17);
    // A pending cast by another actor stays in the queue. An actor
    // cannot request both its own normal and active skills at once.
    assert(b.choose(r,1,97)==17 && !b.choose(r,1,17));
    b.reserve(18);
    assert(!b.choose(r,1) && !b.display(r,1).ready);
    b.playing(18);
    assert(b.choose(r,1)==17);
    b.reserve(17);
    b.started(r.members[0]);
    assert(!b.buffered() && !b.canAttack(r.members[0]));
    b.advance(r,17,3);
    b.advance(r,17,51);
    assert(!b.choose(r,2));
    b.playing(17);
    b.input({false,true});
    assert(!b.canAttack(r.members[0]));
    b.release(17);
    assert(b.canAttack(r.members[0]));
    // A due enemy attack precedes a held attack and spends its own clock.
    assert(b.choose(r,1)==97);
    b.started(r.members[3]);
    assert(b.clock(97)->readyAt==b.tick+166000/900);
    // A manual input does not wait for the AI's inter-start interval
    // once its preparation has completed.
    assert(b.choose(r,1)==17 && b.display(r,1,1).ready);
    b.advance(r,17,9);
    b.input({false,true});
    assert(b.choose(r,1)==17);
    b.release(18);
    b.started(r.members[1]);
    assert(b.clock(18)->readyAt==b.tick+150000/1300);
    b.started(r.members[2]);
    assert(b.clock(19)->readyAt==b.tick+150000/700);
    assert(b.display(r,1).partyMask==7);
    b.select(18);
    assert(b.clock(18)->readyAt==b.tick+24000/1300);
    b.select(19);
    assert(b.clock(19)->readyAt==b.tick+24000/700);

    b={};
    b.advance(r,17,40);
    assert(b.choose(r,1)==18 && !b.choose(r,2)); // reserve final slot for input
    b.input({true});
    assert(b.choose(r,2)==17);

    b={};
    b.advance(r,17,4);
    b.advance(r,17,windup-5);
    assert(b.canAttack(r.members[1]) && !b.choose(r,0));
    b.input({true});
    assert(b.choose(r,0)==17); // even late in an enemy's windup
    b.advance(r,17,5);
    assert(b.choose(r,0)==97);
    b.started(r.members[3]);
    b.advance(r,17,startGap-1);
    b.input({false,false,false,true});
    assert(!b.choose(r,0));
    b.advance(r,17,1);
    assert(b.choose(r,0)==18);
    assert(!b.incoming);
    b.advance(r,17,warningGap-startGap);
    assert(b.incoming==98);

    b = {};
    r.count = 1;
    b.advance(r,17,1);
    r.members[0].busy = true;
    b.input({true});
    assert(!b.choose(r,0));
    b.advance(r,17,inputBuffer);
    r.members[0].busy = false;
    assert(b.choose(r,0)==17);
    b.advance(r,17,1);
    assert(!b.choose(r,0));
    b.input({true});
    b.input({true,true,true,true});
    assert(!b.buffered() && !b.evading(17));
}

static void dodges() {
    auto r = party();
    Battle b;
    b.advance(r,17,4);
    assert(b.incoming==97 && b.display(r,1).warning<0);
    const Input roll{false,false,true};
    assert(b.input(roll) && b.evading(17) && !b.evading(18));
    assert(!b.canAttack(r.members[0]));
    b.advance(r,17,invulnerable);
    assert(!b.evading(17) && !b.input(roll) && !b.display(r,1).dodgeCue);
    b.advance(r,17,windup);
    b.reserve(97);
    b.started(*r.find(97));
    assert(!b.defer(1,97,18,10) && !b.defer(1,17,17,10));
    assert(b.defer(1,97,17,10) && b.defer(2,97,17,15));
    b.playing(97);
    assert(!b.display(r,1).dodgeCue);
    b.advance(r,17,14);
    assert(b.display(r,1).dodgeCue && b.display(r,1).threat==97);
    assert(b.input(roll));
    b.advance(r,17,16);
    assert(b.evading(17) && b.take(1).damage==10 && !b.take(1).token);
    b.advance(r,18,8);
    assert(!b.evading(17) && !b.display(r,1).dodgeCue);
    assert(b.take(2).damage==15);
    b.release(97);
}

static void chains() {
    const auto r=party();
    Battle b;
    b.advance(r,17,1);
    b.input({true,false});
    assert(b.chain==0 && b.choose(r,0)==17);
    b.started(*r.find(17));
    b.advance(r,17,manualRecovery);
    assert(!b.buffered() && !b.chain);
    b.input({true,true});
    assert(!b.chain);
    b.reserve(17);
    b.started(*r.find(17));
    b.playing(17);
    b.advance(r,17,3);
    assert(b.display(r,1).extending && b.chain==1);
    b.release(17);
    b.advance(r,17,manualRecovery);
    b.input({false,true});
    assert(b.choose(r,0)==17);
    b.started(*r.find(17));
    assert(b.chain==2);
    b.input({});
    assert(!b.chain && !b.held);
    b.reserve(97);
    b.started(*r.find(97),false);
    b.playing(97);
    b.advance(r,17,manualRecovery);
    b.input({true,false});
    assert(!b.choose(r,1,0,97) && !b.display(r,1,1,0,97).ready);
    assert(b.choose(r,1,0,98)==17); // free to retarget during a special
    b.release(97);
    assert(b.choose(r,0,0,97)==17);
}

static void manualPlayback() {
    const auto r=party();
    Battle b;
    b.advance(r,17,1);
    b.reserve(17);
    b.started(*r.find(17));
    assert(!b.display(r,1).quickBasic);
    b.playing(17);
    assert(b.display(r,1).quickBasic);
    b.advance(r,17,24);
    assert(!b.canAttack(*r.find(17))); // the actual motion still owns its slot
    b.input({true});
    b.release(17);
    assert(!b.display(r,1).quickBasic && b.choose(r,0)==17);
    b.reserve(17);
    b.playing(17,SkillShot::First);
    assert(!b.display(r,1).quickBasic);
    b.release(17);
    b.reserve(17);
    b.started(*r.find(17));
    b.playing(17);
    b.select(18);
    assert(!b.display(r,1).quickBasic);
}

// Exercise the managed speed property's ownership, including interrupted
// casts and a scene teardown, without needing a Unity player.
static void timelineSpeed() {
    assert(Arena::basicSpeed(0)==1.f && Arena::basicSpeed(.72)==1.f);
    assert(Arena::basicSpeed(2.3)>2.7f && Arena::basicSpeed(2.3)<2.85f);
    assert(Arena::basicSpeed(4.067)==2.85f);
    struct Mock { Object header[3]; Object next; float speed; };
    static Mock clip{{nullptr,nullptr,reinterpret_cast<Object>(1)},nullptr,1.f};
    static double duration=2.3;
    auto &rate=clip.speed;
    static int refs=0,positionWrites=0;
    Arena a;
    a.wave=1;
    a.manager=(Object)1; a.lookup=(Object)2; a.skillTimeline=(Object)3;
    a.assetPlayer=(Object)4; a.setSpeed=(Object)5; a.setActorPos=(Object)6;
    a.director=(Object)7; a.component=(Object)8; a.clipLength=(Object)9;
    a.playerOffset=a.currentOffset=offsetof(Mock,next);
    a.speedOffset=offsetof(Mock,speed);
    a.u.gchandle_new=[](Object,int)->uint32_t { ++refs; return 1; };
    a.u.gchandle_free=[](uint32_t){ --refs; };
    a.u.gchandle_get_target=[](uint32_t)->Object { return &clip; };
    a.u.object_unbox=[](Object p){return p;};
    a.u.runtime_invoke=[](Object method,Object,Object *args,Object *)->Object {
        if (method==(Object)5) clip.speed=*static_cast<float *>(args[0]);
        if (method==(Object)6) ++positionWrites;
        if (method==(Object)9) return &duration;
        return &clip;
    };
    Display d{1,1}; d.player=17; d.quickBasic=true;
    a.basic(d); // director not bound yet
    assert(!refs && rate==1.f);
    clip.next=&clip;
    a.basic(d); a.basic(d);
    assert(rate==Arena::basicSpeed(duration) && refs==1);
    d.quickBasic=false; a.basic(d);
    assert(rate==1.f && refs==0);
    d.quickBasic=true; a.basic(d);
    rate=.5f; // another effect took over
    d.cleared=true; a.basic(d);
    assert(rate==.5f && refs==1);
    d.quickBasic=false; a.basic(d);
    d.quickBasic=true;
    d.cleared=false; a.basic(d);
    assert(rate==.5f && !refs);
    rate=1.f; duration=4.067; a.basic(d);
    assert(rate==2.85f && refs==1);
    a.cleared=true;
    a.restore();
    assert(!refs && !positionWrites && rate==1.f);
}

static void cinematics() {
    assert(skillShot(1,1)==SkillShot::First && skillShot(1,2)==SkillShot::Second);
    assert(skillShot(5,1)==SkillShot::Ultimate);
    assert(skillShot(1,3)==SkillShot::None && skillShot(2,1)==SkillShot::None && skillShot(3,1)==SkillShot::None);
    auto r=party();
    Battle b;
    b.advance(r,17,1);
    b.reserve(17);
    assert(b.display(r,1).shot==SkillShot::None);
    b.playing(17,SkillShot::Ultimate);
    b.advance(r,17,6);
    b.reserve(18);
    b.playing(18,SkillShot::Second);
    b.release(18);
    assert(b.display(r,1).shot==SkillShot::Ultimate && b.display(r,1).shotAge==6);
    b.release(17);
    assert(b.display(r,1).shot==SkillShot::None);
    b.reserve(17);
    b.playing(17,SkillShot::First);
    b.select(18);
    assert(b.display(r,1).shot==SkillShot::None);
    b.select(17);
    b.playing(17,SkillShot::Second);
    assert(b.input({false,false,true}));
    assert(b.display(r,1).shot==SkillShot::None);
    b.playing(17,SkillShot::Second);
    b.clock(17)->flows=0; // engine cancelled the flow
    b.advance(r,17,1);
    assert(b.display(r,1).shot==SkillShot::None);

    for (int fps : {30,60,120}) {
        CameraRig transition;
        const float dt=1.f/fps;
        float weight=transition.handoff(true,false,dt);
        assert(weight>0 && weight<.03f);
        for(int n=0;n<fps/2;++n) weight=transition.handoff(false,false,dt);
        assert(weight==1);
        for(int n=0;n<fps/2;++n) {
            const float next=transition.handoff(false,true,dt);
            assert(next<=weight && weight-next<.16f);
            weight=next;
        }
        assert(weight==0);
        for (auto shot : {SkillShot::First,SkillShot::Second,SkillShot::Ultimate}) {
            CameraRig rig;
            rig.heading={0,0,1};
            Display d;
            const auto frame=[&](bool start=false) {
                return rig.compose(d,{0,0,0},{0,0,4},44,16.f/9,1.f/fps,start);
            };
            const auto wide=frame(true);
            d.shot=shot;
            for (int i=0;i<=fps*4;++i) {
                d.shotAge=uint16_t(30*i/fps);
                auto f=frame();
                assert(std::abs(CameraRig::length(f.axis)-1)<.0001f && f.range>=4 && f.range<=14.8f);
                if (i==fps/2) {
                    assert((shot==SkillShot::Second ? -1 : 1)*f.axis.x>.16f);
                    assert(f.range<wide.range-1 && f.pitch<wide.pitch-.12f);
                    if (shot==SkillShot::Ultimate) assert(f.range<6 && f.pitch<.25f);
                }
            }
            assert(std::abs(rig.yaw)<.001f && std::abs(frame().range-wide.range)<.01f);
            d.shotAge=15;
            for (int i=0;i<fps/2;++i) frame();
            const float close=rig.focus;
            d.warning=2;
            for (int i=0;i<fps/3;++i) frame();
            assert(rig.focus<close*.4f);
            d.shot=SkillShot::None;
            for (int i=0;i<fps/2;++i) frame();
            assert(std::abs(rig.yaw)<.001f);
        }
    }
}

static void devices() {
    Controls d;
    Input i;
    Display hud{1,1};
    using K = Controls;
    unsigned ms = 100;
    auto frame = [&] { d.frame(&hud,&i,ms++); };
    auto poll = [&](unsigned k,unsigned p=0,bool pad=true,bool focus=true) {
        return d.sample(ms++,focus,k,pad,p);
    };
    assert(!poll(K::Attack));
    frame();
    assert(i.cancel);
    poll(K::Attack);
    frame();
    assert(!i.attack && !i.held);
    // Sample a whole tap between simulation steps.
    poll(0);
    poll(K::Attack,K::Dodge);
    poll(0);
    frame();
    assert(i.attack && !i.held && i.dodge);
    frame();
    assert(!i.attack && !i.held && !i.dodge);
    poll(K::Attack);
    frame();
    assert(i.attack && i.held);
    frame();
    assert(!i.attack && i.held);
    poll(0,K::Next);
    poll(0,K::Next);
    frame();
    assert(i.change==1);
    poll(0,K::Next);
    frame();
    assert(!i.change);
    poll(0,K::Attack);
    assert(!poll(0,0,false));
    frame();
    assert(i.cancel && !i.attack);
    poll(0,K::Attack);
    frame();
    assert(!i.held && !i.attack);
    poll(0);
    poll(0,K::Attack);
    frame();
    assert(i.held && i.attack);
    assert(!poll(0,0,true,false));
    poll(K::Attack);
    frame();
    assert(i.cancel && !i.attack);
    poll(K::Attack);
    frame();
    assert(!i.attack && !i.held);
    poll(0);
    poll(K::Attack);
    ++hud.wave;
    frame();
    assert(i.cancel && !i.held && !i.attack);
    poll(0);
    poll(K::Attack);
    ms += 250;
    frame();
    assert(i.cancel && !i.held && !i.attack);
    d.frame(nullptr,nullptr,ms);
    assert(!d.active(ms));
}

// Exercise both AI sides with variable preparation and playback times.
// No release is allowed to clear another actor's reservation.
static void simulation() {
    const auto r = party();
    Battle b;
    std::mt19937 rng(51484);
    struct Action { int play = 0, end = 0, starts = 0; };
    std::array<Action,maxActors> actions{};
    int overlaps = 0, starts = 0, full = 0;
    for (int t=1; t<=120000; ++t) {
        int running = 0;
        b.advance(r,17,1);
        for (int i=0; i<r.count; ++i) {
            const auto id = r.members[i].id;
            if (actions[i].play==t) b.playing(id);
            if (actions[i].end==t) b.release(id);
            const auto live = actions[i].end>t;
            assert(b.clock(id)->flows==int(live));
            running += live;
        }
        if (running==maxActions) ++full;
        const bool held = (t/600)%2;
        b.input({false,held});
        auto choice = b.choose(r,running);
        if (!choice) continue;
        auto a = r.find(choice);
        assert(a && b.canAttack(*a) && !b.preparing && running<3);
        assert(choice!=17 || held);
        auto &x = actions[a-r.members.data()];
        assert(x.end<=t);
        ++x.starts;
        x.play = t+1+int(rng()%30);
        x.end = x.play+25+int(rng()%130);
        b.reserve(choice);
        b.started(*a);
        assert(!b.choose(r,running+1));
        ++starts;
        overlaps += (running>0);
    }
    for (int i=0; i<r.count; ++i) assert(actions[i].starts>200);
    // The original schedule spent 62% of this scenario at capacity.
    // Preserve overlapping actions without crowding out manual attacks.
    assert(overlaps>0 && full<120000/2 && actions[0].starts>500);
    std::printf("120000 battle ticks, %d actions, %d overlapping starts, %.1f%% at capacity.\n",
                starts,overlaps,full/1200.f);
}

int main() {
    selection();
    opponents();
    commands();
    manualPlayback();
    timelineSpeed();
    dodges();
    chains();
    cinematics();
    devices();
    simulation();
    std::puts("Real-time battle checks passed.");
}
