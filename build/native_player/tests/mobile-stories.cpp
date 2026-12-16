// Shared input logic, independent of a phone or a running Unity player.
#include "../mobile-stories.h"
#include <cassert>
using namespace reincomp::stories;

static Input sampleTouch(Tap &tap,int id,int phase,float x,bool opened=true) {
    Input input{};
    input.height=720;
    tap.sample(input,id,phase,x,320,opened);
    return input;
}

int main() {
    Contact drag;
    drag.sample(1,7,0,false);
    assert(drag.press && !drag.release && !drag.cancel);
    drag.sample(1,7,1,false);
    assert(!drag.press && !drag.release && !drag.cancel);
    drag.sample(1,7,3,false);
    assert(drag.release && !drag.cancel);
    drag.sample(1,7,3,false);
    assert(!drag.release);
    for(int i=0;i<5;++i) {
        drag.sample(1,1,0,false);
        assert(drag.press);
        drag.sample(i==0?0:i==1?2:1,i==2?2:1,i==3?4:1,i==4);
        assert(drag.cancel && !drag.release && !drag.press);
        drag.sample(1,1,3,false);
        assert(!drag.release);
    }
    Tap tap;
    assert(sampleTouch(tap,1,0,300,false).click);
    auto release=sampleTouch(tap,1,3,302,false);
    assert(release.release && !release.click);
    assert(!sampleTouch(tap,2,0,300).click);
    assert(!sampleTouch(tap,2,2,300).click);
    assert(sampleTouch(tap,2,3,304).click);
    assert(!sampleTouch(tap,2,3,304).click);
    sampleTouch(tap,3,0,300);
    sampleTouch(tap,3,1,380);
    assert(!sampleTouch(tap,3,3,300).click);
    sampleTouch(tap,4,0,300);
    assert(!sampleTouch(tap,4,4,300).click);
    assert(!sampleTouch(tap,5,3,300).click);

    Player player;
    player.touchRoot="tools";
    player.book.menu.resize(11);
    assert(!player.pager(false,120,100));
    assert(player.pager(false,400,590) && player.cursor==5);
    assert(player.pager(false,400,590) && player.cursor==10);
    assert(player.pager(false,400,590) && player.cursor==0);
    assert(player.pager(false,120,590) && player.cursor==10);
    player.book.scenes.resize(1);
    player.enter(0);
    auto &choices=player.book.scenes[0].choices;
    choices.resize(4);
    assert(!player.pager(false,1060,390));
    choices.resize(5);
    assert(player.pager(false,1060,390) && player.cursor==4);
    assert(player.pager(false,820,390) && player.cursor==0);
    // A long picturebook choice list has a centred column. Its pager
    // must not intercept taps on the right side of the choice itself.
    player.world=0;
    auto &picture=player.book.scenes[0].walk.picture;
    picture.path={{60,515},{1180,515}};
    assert(!player.pager(false,820,390));
    assert(player.pager(false,769,611) && player.cursor==4);
    assert(player.pager(false,516,612) && player.cursor==0);
    picture.path.clear();
    player.world=-1;
    player.pages.push_back("more text");
    assert(!player.pager(false,1060,390));
    player.touchRoot.clear();
    player.enter(-1);
    assert(!player.pager(false,400,590));

    // Remote play and an empty local library require no engine bindings.
    MobileStories mobile;
    mobile.configure("tools");
    assert(mobile.local);
    mobile.frame(nullptr,nullptr,1000);
    mobile.configure(nullptr);
    mobile.frame(nullptr,nullptr,2000);
    assert(!mobile.local && !mobile.ready && !mobile.failed);
}
