#include "../scene-shadows.h"
#include "mock-lighting.h"
#include <array>

using namespace lighting_test;
using namespace scene_shadows;
using Vector=std::array<float,4>;

static void store(P out,int,P in) { std::memcpy(out,in,sizeof(Vector)); }
template<bool Global> Vector render(int id,Vector source) {
    Vector original=source, out{};
    shader.setVector<Global>(reinterpret_cast<P>(store),&out,id,source.data());
    assert(source==original);
    return out;
}

int main() {
    assert(isWorld(L"tw004004",8) && isWorld(u"fd002007",8) && isWorld(u"bg005001",8));
    assert(!isWorld(u"default",7) && !isWorld(u"dark_gameplay",13) && !isWorld(u"pb_ma0101001",12));
    assert(!isWorld(u"tw00400X",8) && !isWorld(u"tw123",5) && !isWorld(u"fd002007a",9));
    assert((Settings{4096,150,100}.valid() && Settings{0,0,0}.valid()));
    assert((!Settings{1025,100,0}.valid() && !Settings{0,151,0}.valid() && !Settings{0,100,-1}.valid()));

    const Settings high{2048,115,30}, ultra{4096,125,100};
    const Vector light{.7f,.5f,2.f,-1.f}, gamma{1.f,1.f,1.f,0.f};
    update(high,1,false,resolve);
    assert(!writes && render<true>(71,light)==light && render<false>(84,gamma)==gamma);
    update(high,2,true,resolve);
    assert(atlas==2048 && writes==1);
    const auto adjusted=render<true>(71,light);
    assert(std::abs(adjusted[0]-.805f)<.0001f && adjusted[1]==.5f && adjusted[2]==2.f && adjusted[3]==-1.f);
    assert(render<true>(71,gamma)[0]==1.f && render<true>(71,Vector{})[0]==0.f);
    // Another vector or a matching integer in the wrong property set is untouched.
    assert(render<true>(70,light)==light && render<true>(84,gamma)==gamma && render<false>(71,light)==light);
    const auto curve=render<false>(84,gamma);
    assert(curve[0]>.9f && curve[0]<1 && curve[1]==curve[0] && curve[2]==curve[1] && curve[3]==0);
    assert(std::pow(0.f,curve[0])==0 && std::pow(1.f,curve[0])==1 && std::pow(.05f,curve[0])>.05f);

    for (int i=0;i<140;++i) update(high,2,true,resolve);
    assert(writes==1);
    update(ultra,2,true,resolve);
    assert(atlas==4096);
    update(high,3,false,resolve);
    assert(atlas==1024 && render<true>(71,light)==light && render<false>(84,gamma)==gamma);
    update({0,0,30},4,true,resolve);
    assert(atlas==1024 && render<true>(71,light)[0]==0 && render<false>(84,gamma)==curve);
    limit=2048;
    update(ultra,4,true,resolve);
    assert(atlas==2048);
    atlas=512; // a preset change by the game
    for (int i=0;i<60;++i) update(ultra,4,true,resolve);
    assert(atlas==2048);
    update({},4,true,resolve);
    assert(atlas==512);
    limit=1024;
    update(high,4,true,resolve);
    assert(atlas==512);
    type=12; // an incompatible field type
    limit=4096;
    update(ultra,4,true,resolve);
    assert(atlas==512);
    type=8;
    current=nullptr;
    update(high,5,true,resolve);
    assert(atlas==512);
    current=&atlas;
    update(high,6,true,resolve);
    assert(atlas==2048);
    int replacement=1024;
    current=&replacement;
    update({},7,false,resolve);
    assert(replacement==1024);

    const Vector hsv{.3f,.9f,.95f,1};
    hdr::Levels levels{900,260,210,0,144,25,120,115};
    assert(hdr::updateLevels(levels));
    auto color=hdr::sceneColors();
    assert(color.pack()==levels.colors().pack());
    update({0,100,0,color},8,true,resolve);
    auto mixed=render<false>(90,hsv);
    assert(std::abs(mixed[0]+.3f)<.0001f && mixed[1]==0 &&
           std::abs(mixed[2]-1.14f)<.0001f && mixed[3]==1);
    auto warm=render<false>(91,gamma);
    assert(warm[0]>1 && warm[1]<1 && warm[2]<warm[1] && warm[3]==0);
    assert(std::abs(render<false>(84,gamma)[0]-.94f)<.0001f);
    update({0,100,25,color},8,true,resolve);
    assert(render<false>(84,gamma)[0]<.94f);
    update({0,100,0,color},9,false,resolve);
    assert(render<false>(90,hsv)==hsv && render<false>(91,gamma)==gamma);
    hdr::presenting=true; // HDR applies the grade after mapping to display nits.
    update({0,100,25,hdr::sceneColors()},10,true,resolve);
    assert(render<false>(90,hsv)==hsv && render<false>(91,gamma)==gamma);
    assert(std::abs(render<false>(84,gamma)[0]-.96f)<.0001f);
    hdr::presenting=false;
    assert(hdr::sceneColors().pack()==color.pack());
    assert(!hdr::updateLevels({900,260,210,201}));
    assert(hdr::sceneColors().pack()==color.pack());
    assert(hdr::takeLevels()->hue==144 && !hdr::takeLevels());
}
