// g++ -std=c++17 -O2 real-time-battle.cpp -o real-time-battle
#include "../../../host/real_time_controls.h"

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
    assert(b.clock(97)->readyAt==b.tick+140000/900);
    // A manual input does not wait for the AI's inter-start interval
    // once its preparation has completed.
    assert(b.choose(r,1)==17 && b.display(r,1,1).ready);
    b.advance(r,17,9);
    b.input({false,true});
    assert(b.choose(r,1)==17);
    b.release(18);
    b.started(r.members[1]);
    assert(b.clock(18)->readyAt==b.tick+126000/1300);
    b.started(r.members[2]);
    assert(b.clock(19)->readyAt==b.tick+126000/700);
    assert(b.display(r,1).partyMask==7);
    b.select(18);
    assert(b.clock(18)->readyAt==b.tick+46000/1300);
    b.select(19);
    assert(b.clock(19)->readyAt==b.tick+46000/700);

    b={};
    b.advance(r,17,35);
    assert(b.choose(r,1)==18 && !b.choose(r,2)); // reserve final slot for input
    b.input({true});
    assert(b.choose(r,2)==17);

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
    assert(b.incoming==97 && b.display(r,1).warning==windup);
    const Input roll{false,false,true};
    assert(b.input(roll) && b.evading(17) && !b.evading(18));
    assert(!b.canAttack(r.members[0]));
    b.advance(r,17,dashDuration);
    assert(b.canAttack(r.members[0]) && b.avoids(97,17));
    b.advance(r,17,invulnerable-dashDuration);
    assert(!b.avoids(97,17) && !b.input(roll));
    b.advance(r,17,dodgeRecovery-invulnerable);
    assert(b.input(roll) && b.display(r,1).guarded);
    const int when = b.strikeAt;
    b.announce(98);
    assert(b.strikeAt==when && b.guarded(98,17) && !b.guarded(97,17));
    b.reserve(98);
    b.started(*r.find(98));
    b.playing(98);
    b.advance(r,17,dodgeRecovery);
    b.announce(97);
    b.advance(r,17,windup-12);
    assert(b.input(roll));
    b.reserve(97);
    b.started(*r.find(97));
    b.playing(97);
    b.advance(r,18,100);
    // Delayed contacts can arrive in the opposite order, even after a swap.
    assert(b.avoids(97,17) && b.avoids(98,17) && !b.avoids(98,18));
    b.release(97);
    assert(!b.avoids(97,17) && b.avoids(98,17));
    b.release(98);
    assert(!b.avoids(98,17));
    b.announce(97);
    b.advance(r,18,windup-1);
    assert(b.input(roll) && b.guarded(97,18));
    r.members[3].active = false;
    b.advance(r,18,invulnerable);
    assert(!b.avoids(97,18) && b.incoming!=97);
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
    int overlaps = 0, starts = 0;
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
    std::printf("120000 battle ticks, %d actions, %d overlapping starts.\n",starts,overlaps);
}

int main() {
    selection();
    opponents();
    commands();
    dodges();
    devices();
    simulation();
    std::puts("Real-time battle checks passed.");
}
