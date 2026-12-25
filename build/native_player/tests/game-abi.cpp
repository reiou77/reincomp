// Decodes RGH1 and RGH2 game packages and checks both frame layouts, without
// Unity, the interpreter or any game file. The header layout is the one written
// by build/native_player/external_mods/game.py.
#include "../../../host/fields/game_vm.h"
#include <cassert>
#include <cstddef>
#include <cstring>
#include <iostream>
using namespace reincomp::game;
namespace {
using Bytes=reincomp::field::Bytes;
Bytes png(uint32_t width,uint32_t height,size_t size=64) {
    Bytes out(size);
    std::memcpy(out.data(),"\211PNG\r\n\032\n\0\0\0\rIHDR",16);
    for(int i=0;i<4;i++){out[16+i]=uint8_t(width>>(24-8*i));out[20+i]=uint8_t(height>>(24-8*i));}
    return out;
}
Bytes package(const char *tag,const std::vector<Bytes> &images={},bool listed=true) {
    Bytes out;
    auto put=[&](const void *p,size_t n){auto c=static_cast<const unsigned char *>(p);out.insert(out.end(),c,c+n);};
    auto word=[&](uint32_t v){put(&v,4);};
    char actor[64]{};std::strcpy(actor,"hero");
    put(tag,4);put(actor,64);word(0);word(0);
    if(listed) {
        word(uint32_t(images.size()));
        for(auto &image:images){word(uint32_t(image.size()));put(image.data(),image.size());}
    }
    static constexpr unsigned char module[]={0,97,115,109,1,0,0,0};
    put(module,sizeof module);
    return out;
}
std::string refusal(const Bytes &bytes) {
    try {Package::decode(bytes);} catch(const std::exception &e) {return e.what();}
    return {};
}
}
int main() {
    // RGH1 has no image list: its module follows the costumes directly.
    auto old=Package::decode(package("RGH1",{},false));
    assert(old.abi==v1::version && old.images.empty() && old.wasm.size()==8);
    assert(!refusal(package("RGH1",{png(1,1)})).empty());
    auto none=Package::decode(package("RGH2"));
    assert(none.abi==v2::version && none.images.empty() && none.wasm.size()==8);
    std::vector<Bytes> many(maxImages,png(256,256));
    auto full=Package::decode(package("RGH2",many));
    assert(full.images.size()==maxImages && full.images[0]==many[0]);
    // A tag this player does not know is refused with the version message,
    // which is what a player built before RGH2 says about an RGH2 package.
    assert(refusal(package("RGH4"))=="Unsupported game hook version");
    auto pad=Package::decode(package("RGH3",{png(1,1)}));
    assert(pad.abi==v3::version && pad.images.size()==1 && pad.wasm.size()==8);
    assert(refusal(package("RGH2",{png(1,1,32)}))!="");
    Bytes notPng=png(1,1);notPng[1]='J';
    assert(refusal(package("RGH2",{notPng}))=="Invalid game overlay image");
    assert(refusal(package("RGH2",{png(maxImageSide+1,1)}))=="Invalid game overlay image");
    assert(refusal(package("RGH2",{png(0,1)}))=="Invalid game overlay image");
    assert(refusal(package("RGH2",{png(1,1,maxImageBytes+1)}))!="");
    assert(refusal(package("RGH2",std::vector<Bytes>(maxImages+1,png(1,1))))!="");
    assert(refusal(package("RGH2",std::vector<Bytes>(5,png(1,1,maxImageBytes))))=="Invalid game overlay image");
    assert(refusal(package("RGH2",std::vector<Bytes>(5,png(512,512))))=="Invalid game overlay image");
    // The largest legal package must fit the player's read limit
    // (game_runtime.h: 512 KiB module, images, the clip bundle, then 32 KiB
    // for the header). 64 clips, each with a pack flag in the RGHB section.
    size_t header=4+64+8+64*128+8*(4+8*132)+4+maxImages*4+4+64+4;
    assert(header<=32768);

    // An RGH1 frame becomes the current one with no speed, images or swap, and
    // the game's HUD left alone.
    // An RGH1 guest is given the Input fields before swap and nothing after.
    static_assert(offsetof(Input,swap)==v1::inputSize && v2::inputSize==v1::inputSize+8);
    v1::Output before;
    before.drive=Drive::Move;before.x=1;before.level=2;before.animation=0;before.count=1;
    before.widgets[0].button=LB;before.widgets[0].color=0x11223344;
    std::strcpy(before.widgets[0].label,"Hold LB");
    auto after=upgrade(before);
    assert(after.abi==version && after.drive==Drive::Move && after.x==1 && after.level==2 && after.count==1);
    assert(after.speed==0 && after.swap==0 && after.widgets[0].image==0 && after.widgets[0].button==LB);
    for(auto &h:after.hud)assert(h.placement==Placement::Stock && !h.x && !h.y);
    assert(after.widgets[0].color==0x11223344 && !std::strcmp(after.widgets[0].label,"Hold LB"));
    validate(after,old);
    before.abi=v2::version;
    bool refused=false;
    try {validate(upgrade(before),old);} catch(const std::exception &) {refused=true;}
    assert(refused);

    // Only an RGH3 pack may put a trigger or stick click on a widget.
    Output touch;
    touch.count=1;touch.widgets[0].button=RT;
    validate(touch,pad);
    refused=false;
    try {validate(touch,none);} catch(const std::exception &) {refused=true;}
    assert(refused);

    // Sticks: at rest inside the dead zone, 0 to 1 past it, never longer than 1.
    float x=9,y=9;
    stick(.1f,-.1f,.24f,x,y);assert(!x && !y);
    stick(0,1,.24f,x,y);assert(!x && std::abs(y-1)<1e-5f);
    stick(-1,1,.24f,x,y);assert(std::abs(std::hypot(x,y)-1)<1e-5f && x<0 && y>0);
    stick(.62f,0,.24f,x,y);assert(std::abs(x-.5f)<1e-5f && !y);
    stick(NAN,1,.24f,x,y);assert(!x && !y);
    std::cout<<"game package and frame layouts passed\n";
}
