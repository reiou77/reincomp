// Compiled against both host/ and the prepared mobile header set.
// test_workshop.py --fixture emits the real manager's RCS5 data.
#include "mod_story.h"
#include <cassert>
#include <iostream>
#include <set>
using namespace reincomp::stories;

static void advance(Exploration &level,Progress &p,int ticks) {
    for (int i=0;i<ticks;++i) {
        std::vector<int> actions;
        level.step(p,{},1.f/30,actions);
        assert(level.level->walkable(level.hero.at));
        assert(actions.empty());
    }
}

static void validate(const std::string &raw) {
    for (size_t length:{size_t(0),size_t(3),size_t(8),raw.size()/2,raw.size()-1}) {
        try {
            auto cut=raw.substr(0,length);
            (void)Reader{cut}.decode();
            assert(false);
        } catch (const std::runtime_error &) {}
    }
    for (auto code:std::vector<std::vector<int>>{{0},{5},{1,3},{0,1,0,2},{9,8,9},{22},{0,1000001}}) {
        std::string bytes;
        int count=int(code.size()),budget=128;
        bytes.append(reinterpret_cast<const char*>(&count),4);
        bytes.append(reinterpret_cast<const char*>(code.data()),code.size()*4);
        Reader reader{bytes};
        try {
            Formula formula;
            formula.read(reader,1,budget);
            assert(false);
        } catch (const std::runtime_error &) {}
    }
    auto books=Reader{raw}.decode();
    auto rows=books;
    assert(rows.filter(false) && rows.menu.size()==3 && rows.menu.front().label=="Card");
    rows.menu.push_back(rows.menu.front());
    assert(rows.menuSlot(2) && rows.menu.size()==2 && rows.menu[1].label=="Card");
    assert(!rows.menuSlot(2) && !rows.menuSlot(3));
    rows=books;
    assert(!rows.filter(true));
    rows=books;
    assert(rows.filter(true,9582) && rows.menu.size()==1 && rows.menu.front().label=="Level");
    for (auto name:{"a","save_1","a-012"}) assert(Reader::validId(name));
    for (auto name:{"","../demo","a.b","x/y","-npc"}) assert(!Reader::validId(name));
}

static void material(const std::string &raw) {
    auto campaign=Reader{raw}.decode().campaigns.front();
    LevelRenderer surface;
    Level field;
    field.player=0;
    int uploads=0;
    auto load=[&](auto &name,auto &image,size_t available) {
        assert(available==4*1024*1024 && name==std::string(64,'c')+".png");
        ++uploads;
        image.width=image.height=2;
        image.pixels={0xff0000ffu,0x00000000,0xff00ff00u,0xffff0000u};
    };
    surface.prepare(campaign,field,load);
    surface.prepare(campaign,field,load);
    assert(uploads==1);
    Lens lens;
    surface.lens=&lens;
    Walker actor;
    actor.stride=1;
    actor.travel=.5f;
    surface.instance(campaign,0,actor,0,1,0);
    assert(surface.geometry.size()==13);
    auto &tri=surface.geometry.back();
    assert(tri.image && tri.uv[1].x==1 && tri.uv[2].z==1);
    // At phase 0.5 the hand has rotated about a local pivot and moved
    // one unit along X in its parent's frame.
    assert(std::abs(tri.a.x)<.0001f && std::abs(tri.a.y-1)<.0001f);
    assert(std::abs(tri.b.x)<.0001f && std::abs(tri.b.y-2)<.0001f);
    assert(tri.image->sample({-.25f,1.75f})==0xffff0000u);
    assert(tri.image->sample({1.25f,-.75f})==0xff0000ffu);
    surface.width=surface.height=surface.shadowSize=4;
    surface.depth.assign(16,1000);
    surface.sun.assign(16,1000);
    surface.budget=1000;
    uint32_t pixels[16]={};
    tri.color=0xffffffff;
    surface.draw<false>(tri,{0,0,2},{4,0,2},{0,4,2},pixels);
    surface.draw<true>(tri,{0,0,2},{4,0,2},{0,4,2},nullptr);
    assert(pixels[0]==0xff0000ffu && pixels[8]==0xff00ff00u);
    assert(pixels[2]==0 && surface.depth[2]==1000 && surface.sun[2]==1000 && surface.sun[0]==2);
    surface.geometry.clear();
    actor.stride=0;
    surface.instance(campaign,0,actor,0,1,0);
    assert(std::abs(surface.geometry.back().a.y-2)<.0001f);
}

static void testRender(Exploration &level,Progress &p) {
    LevelRenderer renderer;
    for (int w:{320,640,960}) {
        int h=w*9/16;
        std::vector<uint32_t> pixels(size_t(w)*h+2,11);
        renderer.render(pixels.data()+1,w,h,level,p);
        assert(pixels.front()==11 && pixels.back()==11 && !renderer.clipped);
        assert(std::set<uint32_t>(pixels.begin()+1,pixels.end()-1).size()>100);
        for (size_t i=1;i+1<pixels.size();++i) assert(pixels[i]>>24==255);
    }
    Vertex v=level.lens.project({-2.5f,0,1.2f});
    auto p2=level.lens.floor(v.x,720-v.y);
    assert(std::abs(p2.x+2.5f)<.0005f && std::abs(p2.z-1.2f)<.0005f);
}

static void campaign(const Path &dir,const string &raw,bool replayed) {
    std::filesystem::create_directories(dir);
    assert(Progress::replace(dir/"external-current","17-202"));
    assert(Progress::replace(dir/"external-scenes.bin",raw));
    auto journal=dir/"external-17-202.events";
    Player ui;
    ui.touchRoot=ui.touchSave=dir;
    ui.entry.subquests=true;
    auto &w=ui.workshop;
    auto current=[&]() ->Progress& {return *w.get(ui.book,ui.scene);};
    auto index=[&](const string &s){return current().spec->scene(s);};
    assert(ui.openBook(9582));
    int start=ui.book.menu.front().target;
    ui.start(start);
    assert(ui.scene==index("map") && current().expand("{n}")=="0");
    testRender(w.level,current());

    Input selector{};
    selector.openEntry=true;
    auto &screen=current().spec->screen(start);
    assert(w.navigate(screen,current(),selector));
    assert(w.focus>=0 && screen.widgets[w.focus].bind==1);
    selector={}; selector.bindings=2;
    auto button=w.button(screen,current(),selector,0,0);
    assert(button>=0 && button==screen.widgets[w.focus].action);
    ui.change(current().apply(button));
    assert(ui.scene==index("panel") && !w.spatial(ui.book,ui.scene));
    ui.change(current().apply(w.button(current().spec->screen(ui.scene),current(),selector,0,0)));
    assert(ui.scene==start);
    advance(w.level,current(),4);
    assert(w.level.nearest==0);
    ui.change(current().apply(w.level.level->triggers[0].action));
    assert(ui.scene==index("panel"));
    auto event=current().signal(Signal::Choice,ui.scene,index("wait"));
    assert(event.battle>=0 && event.suspend && event.target==index("wait"));
    QuestReturn returning;
    returning.expect(current(),current().spec->actions.at(event.battle).battle);
    assert(returning.quest==928201 && returning.chapter==9582);
    ui.change(event);
    assert(!ui.opened);
    returning.left=true;
    // Only a matching result resumes the campaign. A defeat keeps the retry prompt.
    assert(!ui.openBook(9582,&returning));
    assert(Progress::replace(journal,"100 1 2\n101 2 2\n"));
    assert(!ui.openBook(9582,&returning));
    assert(Progress::replace(journal,"102 1 928201\n103 3 928201\n"));
    assert(ui.openBook(9582,&returning));
    assert(current().expand("{n}")=="0" && ui.scene==index("wait"));
    ui.follow(index("panel"));
    ui.follow(index("wait"));
    assert(!ui.opened);
    // Try Again can return several native results before the next story
    // frame. The first victory advances the scene, the second is a no-op.
    const string win="104 1 928201\n105 2 928201\n";
    const string replay=win+"106 1 928201\n107 2 928201\n";
    assert(Progress::replace(journal,replayed?replay:win));
    assert(ui.openBook(9582,&returning));
    assert(current().expand("{n}")=="1" && ui.scene==start);
    assert(current().cursor==(replayed?107:105));
    auto handoff=current();
    handoff.consume("108 1 928201\n");
    assert(!returning.matches(handoff,start)); // An unfinished replay still owns the screen.
    handoff.consume("109 2 928201\n");
    assert(returning.matches(handoff,start));
    handoff.consume("110 1 999\n111 2 999\n112 1 928201\n113 2 928201\n");
    assert(!returning.matches(handoff,start)); // Another quest broke the retry sequence.
    // Cross the blocker via the projected target, then persist both positions.
    auto destination=w.level.lens.project({3,0,0});
    w.level.goTo(destination.x,720-destination.y);
    advance(w.level,current(),120);
    auto saved=w.level.checkpoint();
    assert(std::abs(saved.at.x-3)<.05f);
    assert((saved.at-saved.actors.at("unit").at).length()<1.5f);
    auto file=current().file;
    ui.close();
    assert(!ui.openBook(9582,&returning));
    assert(ui.openBook(9582));
    ui.start(start);
    assert(ui.scene==start);
    assert((w.level.hero.at-saved.at).length()<.0001f);
    assert((w.level.units.back().at-saved.actors.at("unit").at).length()<.0001f);
    current().finish();
    assert(current().save());
    ui.close();
    assert(ui.openBook(9582) && w.get(ui.book,start)->complete);
    ui.start(start);
    assert(current().expand("{n}")=="0" && ui.scene==start && current().cursor==(replayed?107:105));
    ui.close();
    // Recover the most recent good backup and never write it into another save.
    assert(Progress::replace(file,"corrupt"));
    assert(ui.openBook(9582));
    auto *restored=w.get(ui.book,start);
    assert(restored->recovered && restored->complete);
    assert(Progress::replace(dir/"external-current","18-202"));
    assert(!restored->save());
    ui.close();
    assert(ui.openBook(9582) && !w.get(ui.book,start)->resume(start) && !w.get(ui.book,start)->complete);
    ui.close();
}

static void controls(const Path &dir,const string &raw,int slot) {
    std::filesystem::create_directories(dir);
    assert(Progress::replace(dir/"external-current","16-101"));
    assert(Progress::replace(dir/"external-scenes.bin",raw));
    Player ui;
    ui.touchRoot=ui.touchSave=dir;
    auto current=[&]() ->Progress& {return *ui.workshop.get(ui.book,ui.scene);};
    auto play=[&](bool touch){
        auto &p=current();
        auto &screen=p.spec->screen(ui.scene);
        Input keys{};
        keys.click=touch;
        keys.bindings=touch?0:2;
        auto &w=screen.widgets.at(0);
        auto id=Workshop::button(screen,p,keys,w.x+w.width*.5f,w.y+w.height*.5f);
        assert(id>=0);
        ui.change(p.apply(id));
    };
    assert(ui.openBook(0,nullptr,slot) && ui.direct);
    assert(current().expand("{n}")=="0");
    play(true);
    play(false);
    assert(current().expand("{n}")==string(slot==1?"2":"6"));
    ui.close();
    assert(ui.openBook(0,nullptr,slot) && ui.direct && ui.scene==current().spec->scene("start"));
    auto &p=current();
    assert(p.expand("{n}")==string(slot==1?"2":"6"));
    auto &s=p.spec->screen(ui.scene);
    assert(!ui.workshop.tick(s,p,.3f).fired);
    ui.change(ui.workshop.tick(s,p,.31f));
    assert(ui.scene==p.spec->scene("end"));
    play(false);
    assert(ui.scene==p.spec->scene("start") && p.expand("{n}")=="0");
    ui.close();
}

static void events(const Path &dir,const string &raw) {
    std::filesystem::create_directories(dir);
    assert(Progress::replace(dir/"external-current","19-172"));
    auto campaign=Reader{raw}.decode().campaigns.front();
    campaign.events.push_back({Signal::Victory,-1,-1,333,0});
    Progress p;
    p.open(campaign,dir);
    assert(!p.unsaved);
    p.root=campaign.base;
    p.arrive(p.root,-1);
    assert(p.signal(Signal::Choice,p.root,p.root+1).fired);
    p.consume("120 2 333\n121 2 333\n");
    assert(p.values.front()==3 && p.save());
    p.open(campaign,dir);
    p.consume("120 2 333\n121 2 333\n");
    assert(p.expand("Count {n} {unknown}")=="Count 3 {unknown}");
    assert(p.resume(campaign.base));
    // Every expression in mix reads the same pre-action snapshot.
    // Calls see the results of previous steps. A failed guard does nothing.
    assert(p.enabled(1) && p.apply(1).fired && !p.enabled(1));
    assert(!p.apply(1).fired);
    assert(p.expand("{a} {b} {c} {d} {e} {f} {g} {h}")=="3 1 10 0 1000000 -2 0 1");
    assert(p.save());
    p.open(campaign,dir);
    assert(p.expand("{a} {b} {c}")=="3 1 10");
    // Moving an existing save to a later installation keeps a native result
    // that the source player had not processed. Consume it exactly once.
    campaign.since=999;
    assert(Progress::replace(dir/"external-19-172.events","121 2 333\n122 2 333\n"));
    p.open(campaign,dir);
    assert(p.values.front()==4 && p.cursor==122);
    p.open(campaign,dir);
    assert(p.values.front()==4 && p.cursor==122);
    campaign.revision++;
    p.open(campaign,dir);
    assert(!p.resume(campaign.base) && p.values.front()==0);
    campaign.since=999;
    p.open(campaign,dir);
    p.consume("120 2 333\n121 2 333\n");
    assert(p.values.front()==0);
}

int main(int argc,char **argv) {
    assert(argc==3);
    Path dir=argv[2];
    auto raw=bytes(argv[1],16*1024*1024);
    assert(!raw.empty());
    validate(raw);
    material(raw);
    controls(dir/"first",raw,1);
    controls(dir/"second",raw,2);
    events(dir/"events",raw);
    campaign(dir/"once",raw,false);
    campaign(dir/"retry",raw,true);
    std::cout<<"Campaign, menus, choices, victory, navigation, actors, shadows and saves passed.\n";
    return 0;
}
