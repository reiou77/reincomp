// Compile once against host/ and once against each prepared phone player.
#include "mod_tactics.h"
#include "real_time_controls.h"
#if __has_include("real_time_handheld.h")
#include "real_time_handheld.h"
#else
#include "../battle-mouse.h"
#endif
#include <cassert>
using namespace bunker::battle;

int main(int argc,char **argv) {
    assert(argc==2);
    std::filesystem::path dir(argv[1]);
    std::filesystem::create_directories(dir);
    auto file=dir/"external-tactics.conf";
    Tactics ai;
    std::ofstream(file)<<"RTA1 5\n"
        "2 2 1 0 50 1 90 92 63 0 0\n"
        "1 3 0 0 100 1 90 36 0 0 0\n"
        "0 0 0 0 100 2 0 13 0 3 1\n"
        "0 0 0 0 100 1 0 26 0 1 1\n"
        "2 1 0 0 100 1 -1 200 65 0 0\n";
    ai.load(dir);
    assert(ai.size==5);
    Roster r;
    r.members[r.count++]={1,1,1000,true,true};
    r.members[r.count++]={2,2,1000,true,true};
    r.members[r.count++]={3,3,1000,true,true};
    r.members[r.count++]={4,1,1000,false,true};
    r.members[r.count++]={5,2,1000,false,true};
    Battle b;
    auto hp=[](Id id){return id==5?22:95;};
    ai.advance(b,r,1,50,1,hp);
    assert(b.incoming==5 && b.strikeAt==113);
    assert(ai.target(b,r,4,false)==5);
    assert(ai.prefer(b,r,b.choose(r,0))==3);
    assert(ai.prefer(b,r,b.choose(r,maxActions))==0);
    Input keys;
    ai.suggest(b,r,keys);
    assert(keys.attack && !keys.dodge);
    b.input(keys);
    assert(ai.prefer(b,r,b.choose(r,0))==1);
    // A rejected dequeue never commits an attack.
    assert(ai.state(1)->count==0 && b.canAttack(*r.find(1)));
    ai.started(b,*r.find(1));
    assert(b.clock(1)->readyAt==76 && ai.state(1)->count==1);
    ai.advance(b,r,1,60,1,hp);
    keys={};
    ai.suggest(b,r,keys);
    assert(keys.dodge && !keys.attack);
    assert(b.input(keys));
    ai.advance(b,r,1,3,1,hp);
    assert(b.choose(r,0)==5);
    ai.started(b,*r.find(5));
    assert(b.clock(5)->readyAt==205);
    keys={};
    keys.cycle=true;
    ai.suggest(b,r,keys);
    assert(ai.target(b,r,4,false)==4);
    r.members[3].active=false;
    assert(ai.target(b,r,4,false)==5);
    ai.announce(b,*r.find(5));
    assert(b.strikeAt==b.tick+63);
    std::ofstream(file)<<"RTA1 1\n2 0 0 0 90 1 80 60 -1 0 0\n";
    ai.load(dir);
    assert(!ai.size);
    std::ofstream(file)<<"RTA1 65\n";
    ai.load(dir);
    assert(!ai.size);
    // Quest-specific AI applies only inside the matching native battle.
    auto profile=dir/"external-current",journal=dir/"external-10-25.events";
    std::ofstream(profile)<<"10-25";
    std::ofstream(journal)<<"101 1 333\n";
    std::ofstream(file)<<"RTA2 2\n"
        "333 2 1 0 0 100 1 7 44 24 0 0\n"
        "444 2 1 0 0 100 1 8 66 35 0 0\n";
    ai.load(dir);
    assert(ai.scoped && ai.size==1 && ai.rules[0].recovery==44);
    std::ofstream(journal,std::ios::app)<<"102 2 333\n";
    ai.load(dir);
    assert(!ai.scoped && ai.size==0);
    std::ofstream(journal,std::ios::app)<<"103 1 444\n";
    ai.load(dir);
    assert(ai.scoped && ai.size==1 && ai.rules[0].recovery==66);
    std::ofstream(profile)<<"11-25";
    ai.load(dir);
    assert(!ai.scoped && ai.size==0);
    std::ofstream(profile)<<"10-25";
    std::ofstream(file)<<"RTA2 3\n"
        "0 0 0 0 0 100 1 0 19 0 0 0\n"
        "444 2 1 0 0 100 1 8 66 35 0 0\n"
        "0 1 1 0 0 100 1 8 77 0 0 0\n";
    ai.load(dir);
    assert(ai.scoped && ai.size==1 && ai.rules[0].recovery==66);
    std::ofstream(journal,std::ios::app)<<"104 4 444\n";
    ai.load(dir);
    assert(!ai.scoped && ai.size==2 && ai.rules[0].recovery==19);
    // State belongs to an actor. A rejected attack or a different
    // party member cannot advance its pattern.
    std::ofstream(file)<<"RTA3 4\n"
        "0 2 1 0 0 100 1 8 66 35 0 0 60 0 1 100 5\n"
        "0 2 1 0 0 100 1 8 81 60 0 0 60 1 0 100 5\n"
        "0 2 1 0 0 59 1 8 40 42 0 0 1 -1 -1 0 5\n"
        "0 0 0 0 0 100 1 0 0 0 2 0 1 -1 -1 0 12\n";
    ai.load(dir);
    assert(ai.size==4 && ai.needsHP);
    Battle timed;
    int health=60;
    r.members[3].active=true;
    auto ratio=[&](Id){return health;};
    ai.advance(timed,r,1,40,1,ratio);
    auto &first=*r.find(4);
    assert(ai.match(timed,first).recovery==66 && ai.state(4)->stage==0);
    timed.incoming=first.id;
    keys={};
    timed.strikeAt=timed.tick+13;
    ai.suggest(timed,r,keys);
    assert(!keys.dodge && ai.state(4)->stage==0);
    timed.strikeAt=timed.tick+12;
    ai.suggest(timed,r,keys);
    assert(keys.dodge);
    ai.started(timed,first);
    assert(timed.clock(4)->readyAt==timed.tick+66);
    assert(ai.state(4)->stage==1 && ai.state(5)->stage==0);
    assert(ai.match(timed,first).recovery==81);
    ai.started(timed,first);
    assert(ai.state(4)->stage==0 && timed.clock(4)->readyAt==timed.tick+81);
    health=59;
    ai.advance(timed,r,1,10,1,ratio);
    assert(ai.match(timed,first).recovery==40);
    health=60;
    ai.advance(timed,r,1,50,1,ratio);
    assert(timed.tick==100 && ai.match(timed,first).recovery==0);
    for (auto suffix:{"1 0 256 0 5","30 -1 -1 0 5","1 0 -1 2 5","1 0 0 0 13","1 0 0 0"}) {
        std::ofstream(file)<<"RTA3 1\n0 2 0 0 3 25 1 0 0 0 0 0 "<<suffix<<"\n";
        ai.load(dir);
        assert(!ai.size);
    }
    auto bar=dir/"external-techniques.conf";
    std::ofstream(bar)<<"RTM1 2\n0 1 90 5475726e 2 0 4 15 0\n444 1 48 5061727279 2 0 1 20 0\n";
    ai.load(dir);
    Display d{};
    ai.techniques.populate(d,0);
    assert(ai.techniques.enabled && std::string(d.bar.slots[0].label)=="Turn");
    assert(d.bar.hit(640,628,1280,720)==QuickBar::key(0));
    assert(d.bar.hit(1280,1256,2560,1440)==QuickBar::key(0));
    assert(d.bar.hit(640,574,1280,720)==0 && d.bar.hit(552,628,1280,720)==0);
    d.wave=7;
    d.bar.slots[3].label[0]='Z';
    assert(d.bar.hit(728,607,1280,720)==QuickBar::key(3) && !d.bar.hit(640,628,1280,720));
    Controls controls;
    controls.frame(&d,&keys,100);
    assert(keys.cancel);
    controls.sample(111,true,0,false,0);
    controls.sample(117,true,QuickBar::key(3),false,0);
    controls.frame(&d,&keys,124);
    assert(keys.techniques==QuickBar::key(3));
    controls.sample(140,true,QuickBar::key(3),false,0);
    controls.frame(&d,&keys,152);
    assert(!keys.techniques);
    controls.sample(160,true,0,false,0);
    controls.sample(164,true,QuickBar::key(0),false,0);
    controls.sample(187,false,0,false,0);
    controls.frame(&d,&keys,191);
    assert(keys.cancel && !keys.techniques);
#if __has_include("real_time_handheld.h")
    TouchLayout layout;
    layout.fit(1280,720,true);
    Handheld pad;
    pad.keys.state=d;
    pad.contact(layout,10,{552,607},0);
    assert(pad.stickId==-1 && pad.keys.pending.techniques==QuickBar::key(0));
    pad.keys.pending={};
    pad.contact(layout,10,{728,607},1);
    assert(!pad.keys.pending.techniques);
    pad.contact(layout,8,{155,310},0);
    pad.contact(layout,11,{728,628},0);
    assert(pad.stickId==8 && pad.keys.pending.techniques==QuickBar::key(3));
#else
    bunker::desktop_touch::Contact contact;
    bunker::desktop_touch::BattleMouse mouse;
    contact.sample(1,true,true,false,false,{552,607},{552,607},.02f);
    assert(mouse.sample(true,contact,{},1280,720,false,false,&d.bar)==QuickBar::key(0));
    assert(!contact.visible && mouse.consumes(0));
    contact.sample(1,false,false,true,false,{552,607},{580,606},.02f);
    assert(!mouse.sample(true,contact,{},1280,720,false,false,&d.bar));
    assert(!contact.visible && mouse.consumes(0));

    // An A press on the controller ring is a single technique, never a tap
    // through the HUD. Do not claim drags that started elsewhere.
    bunker::desktop_touch::BattleRing ring;
    Controls gamepad;
    gamepad.state=d;
    auto point=[&](bool live,bool held,float x) {
        contact.sample(1,false,held,false,!live,{x,607},{x,607},.02f);
        ring.sample(&gamepad,live,contact,1280,720);
    };
    point(true,false,552);
    point(true,true,552);
    assert(!contact.visible && gamepad.pending.techniques==QuickBar::key(0));
    gamepad.pending={};
    point(true,true,728);
    assert(!contact.visible && !gamepad.pending.techniques);
    point(true,false,728);
    assert(!contact.visible);
    point(true,true,900);
    assert(contact.visible);
    point(true,true,728);
    assert(contact.visible && !gamepad.pending.techniques);
    point(true,false,728);
    assert(contact.visible);
    point(true,true,728);
    assert(!contact.visible && gamepad.pending.techniques==QuickBar::key(3));
    gamepad.pending={};
    point(false,false,728);
    assert(!contact.visible);
    point(true,true,728); // Held when focus returns. Require release.
    assert(!contact.visible && !gamepad.pending.techniques);
    point(true,false,728);
    gamepad.state.cleared=true;
    point(true,true,728);
    assert(contact.visible && !gamepad.pending.techniques);
    point(true,false,728);
    ring.sample(nullptr,false,contact,1280,720);
#endif
    d.cleared=true;
    ai.techniques.populate(d,9);
    assert(d.bar.slots[0].label[0]=='T' && d.bar.slots[0].remaining==90);
    d.cleared=false;
    std::ofstream(journal,std::ios::app)<<"105 1 444\n";
    ai.load(dir);
    ai.techniques.populate(d,20);
    assert(std::string(d.bar.slots[0].label)=="Parry");
    keys={}; keys.techniques=QuickBar::key(0);
    ai.techniques.apply(keys,21);
    assert(keys.dodge && !keys.attack);
    keys={}; keys.techniques=QuickBar::key(0);
    ai.techniques.apply(keys,22);
    assert(!keys.dodge && !keys.attack);
    keys={};
    ai.techniques.apply(keys,42);
    assert(keys.attack);
    ai.techniques.populate(d,42);
    assert(d.bar.slots[0].remaining==27);
    keys={}; keys.techniques=QuickBar::key(0);
    ai.techniques.apply(keys,69);
    assert(keys.dodge);
    keys={}; keys.cancel=true;
    ai.techniques.apply(keys,71);
    keys={};
    ai.techniques.apply(keys,95);
    assert(!keys.attack && ai.techniques.index<0);
    std::ofstream(bar)<<"RTM1 1\n0 1 10 7f 1 0 0\n";
    ai.load(dir);
    assert(!ai.techniques.enabled);
    std::filesystem::remove(bar);
    std::ofstream(profile)<<"../10-25";
    assert(reincomp::local::signedIn(dir).empty());
    ai.load({});
    assert(!ai.scoped && ai.size==0);
    std::filesystem::remove(journal);
    std::filesystem::remove(profile);
    std::filesystem::remove(file);
    return 0;
}
