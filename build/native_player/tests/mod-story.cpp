// Standalone checks for the shared desktop player. No game files required.
#include "../../../host/mod_story.h"
#include <cassert>
using namespace reincomp::stories;

static void picturebook() {
    // Keep tap-delimited lines on the same page, including UTF-8 dialogue.
    auto lines=Novel::paginate("First line.\nOne more.\n\nAnother page.");
    assert(lines.size()==2 && lines[0]=="First line.\nOne more." && lines[1]=="Another page.");
    assert(Novel::paginate("a\nb\nc\nd\ne\nf").size()==2);
    assert(Novel::paginate("x\r\ny\r\n\r\nz")==Novel::paginate("x\ny\n\nz"));
    assert(Novel::paginate("hello:<TAP>")[0].find('<')==string::npos);
    string wide;
    for (int i=0;i<131;++i) wide+="\xe6\xb5\xb7";
    auto wrapped=Novel::paginate(wide);
    assert(wrapped.size()==2 && wrapped[1].size()==3);
    Walk w;
    w.width=2560; w.left=40; w.right=2480; w.spawn=220; w.height=120;
    w.stops={{"First",{},1,640},{"Signal",{},2,1650}};
    auto &p=w.picture;
    p.path={{40,550},{500,550},{900,470},{1750,470},{2480,550}};
    p.cues={{200,80,112,false},{-1,60,124,true}};
    assert(p.floor(700)==510 && p.floor(900)==470 && p.floor(0)==550 && p.floor(3000)==550);
    assert(BookMotion::markerY(w,0)==200 && BookMotion::markerY(w,1)==288);
    std::vector<bool> read(2);
    BookMotion motion;
    float at=220,cam=640,to=-1,travel=0;
    int face=1;
    auto tick=[&](Input in,float x=0,float y=0) {
        return motion.move(w,read,in,x,y,.016f,at,cam,to,face,travel);
    };
    Input right{},choose{},tap{};
    right.right=true; choose.choose=true; tap.click=tap.release=true;
    for (int i=0;i<400;++i) assert(tick(right)==-1);
    assert(std::abs(at-640)<80 && tick(choose)==0);
    read[0]=true;
    int hit=-1;
    for (int i=0;i<400 && hit<0;++i) hit=tick(right);
    assert(hit==1 && std::abs(at-1650)<=60);
    read[1]=true;
    assert(tick(choose)==-1 && tick(right)==-1);
    for (int i=0;i<90;++i) motion.track(w,at,true,.016f,cam);
    assert(motion.zoom>1.23f && cam>at && cam<1650);
    for (int i=0;i<180;++i) motion.track(w,2480,false,.016f,cam);
    assert(std::abs(cam-1920)<.1f);

    motion={}; read.assign(2,false); at=220; cam=640; to=-1; travel=0;
    assert(tick(tap,640,200)==-1);
    hit=-1;
    for (int i=0;i<200 && hit<0;++i) hit=tick({});
    assert(hit==0 && at>=560 && motion.approached<0 && to<0);
    assert(tick(tap,650,200)==0); // a nearby mark works immediately
    motion={}; at=220; cam=640;
    tap.release=false;
    tick(tap,640,200);
    tick({},400,200); // dragging away cancels the queued interaction
    tick({},400,200); // reverse after the initial acceleration
    assert(motion.approached<0 && face==-1 && to<0);
    motion={}; p.sequence=false; at=1500;
    hit=-1;
    for (int i=0;i<200 && hit<0;++i) hit=tick(right);
    assert(hit==1 && !read[0]);
}

// Round-trip the synthetic index from test_picturebook.py.
static void decodePicturebook(const Path &file) {
    auto data=bytes(file,16*1024*1024);
    auto book=Reader{data}.decode();
    assert(book.menu.size()==2 && book.menu[1].direct);
    const auto &classic=book.scenes.at(book.menu[0].target).walk;
    const auto &w=book.scenes.at(book.menu[1].target).walk;
    assert(!classic.illustrated() && w.illustrated() && !w.spatial());
    assert(w.left==180 && w.right==3400 && w.picture.path.size()==6 && w.picture.sequence);
    assert(w.picture.floor(1170)==530 && w.picture.speed==270 && w.picture.stride==128);
    assert(!w.picture.frame.empty() && w.picture.marker.empty());
    assert(w.picture.cues.size()==3 && w.picture.cues[1].enter && w.picture.cues[1].zoom==121);
    assert(w.picture.cues[2].y==308 && w.picture.cues[2].radius==125);
    assert(book.scenes.at(w.stops[0].target).choices[0].target==book.menu[1].target);
    assert(book.scenes.at(w.stops[2].target).choices.size()==2);
    auto reject=[](const string &invalid) {
        try { Reader{invalid}.decode(); assert(false); }
        catch (const std::runtime_error &) {}
    };
    reject(data+"X");
    reject(data.substr(0,data.size()-1));
    // Last four words encode marker Y + 1, radius, zoom and activation.
    for (int i=0;i<4;++i) {
        auto invalid=data;
        invalid[invalid.size()-1-4*i]=1;
        reject(invalid);
    }
}

int main(int argc,char **argv) {
    picturebook();
    if (argc>1) decodePicturebook(argv[1]);
    auto oldKey=[](int code){return code==286;};
    auto key=sample(1280,720,600,400,.016f,true,false,oldKey,oldKey);
    assert(!key.openEntry && !key.choose && !key.click && !key.back);
    Controller pad;
    pad.update(key,0,0,false,false,true);
    assert(key.openEntry);
    pad.update(key,0,0,false,false,true);
    assert(!key.openEntry);
    auto released=[](int){return false;};
    auto south=[](int code){return code=='s';};
    auto route=sample(1280,720,0,0,.016f,true,false,released,south);
    assert(route.vertical==-1 && !route.down);
    auto inactive=sample(1280,720,0,0,.016f,false,false,south,south);
    assert(inactive.inactive && !inactive.vertical && !inactive.down);
    pad.update(route,25000,23000,false,false,false);
    assert(route.right && route.gamepad && route.up && route.vertical==1);
    route={};
    pad.update(route,25000,23000,false,false,false);
    assert(!route.up && route.vertical==1);
    // An ordinary click anywhere outside the game's two screens is ignored.
    StoryEntry entry;
    key.click=true;
    assert(!entry.selected(key));
    key.release=true;
    assert(!entry.selected(key));

    Player player;
    player.book.scenes.resize(2);
    for (auto &scene:player.book.scenes) {
        scene.walk.spawn=740;
        scene.walk.width=2000;
        scene.walk.stops.push_back({"Door",{},1,740});
    }
    player.enter(0);
    player.playerX=1000;
    player.visited[0][0]=true;
    player.enter(1);
    assert(player.playerX==740 && !player.visited[1][0]);
    player.enter(0);
    assert(player.playerX==1000 && player.visited[0][0]);
    player.enter(-1);
    assert(player.locations.empty() && player.visited.empty());

    // Minimal grayscale model with a single visible triangle.
    string field="R3D2";
    auto append=[&](auto value){field.append(reinterpret_cast<const char *>(&value),sizeof(value));};
    for (int value:{1,3,3,1,9,1,1}) append(value);
    append(uint8_t(170));
    append(XYZ{-1,0,0}); append(XYZ{1,0,0}); append(XYZ{0,2,0});
    for (int i=0;i<3;++i) append(UV{0,0});
    for (int i=0;i<3;++i) append(i);
    auto parts=FieldReader{{field}}.parse(false);
    Projector p;
    uint32_t pixels[64*36]{};
    p.render(pixels,64,36,parts,{},0,0,1,0);
    assert(pixels[18*64+32]!=pixels[0]);
    field[field.size()-4]=3; // Invalid index, one past the vertex buffer.
    try { FieldReader{{field}}.parse(false); assert(false); }
    catch (const std::runtime_error &) {}
}
