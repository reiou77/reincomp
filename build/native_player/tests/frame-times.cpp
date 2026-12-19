// Compile with MinGW: g++ -std=c++17 frame-times.cpp -o frame-times.exe
#include "../frame-times.h"
#include <cassert>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

static std::string read(const char *path) {
    std::ifstream in(path);
    std::stringstream text;
    text<<in.rdbuf();
    return text.str();
}

static int count(const std::string &text,const char *word) {
    int n=0;
    for (size_t at=text.find(word); at!=std::string::npos; at=text.find(word,at+1)) ++n;
    return n;
}

int main() {
    using namespace frame_times;
    // 60 FPS: one missed frame (33 ms) is late, a slow 24 ms one is not.
    assert(late(33.4,expected(60)) && !late(24,expected(60)));
    // 165 FPS still needs 25 ms before a frame counts as a drop.
    assert(!late(20,expected(165)) && late(26,expected(165)));
    // "As fast as it can" is judged against 60 FPS.
    assert(expected(0)==expected(60) && expected(-1)==expected(60));

    const char *path="frame-times-test.log", *previous="frame-times-test.prev.log";
    DeleteFileA(path); DeleteFileA(previous);
    {
        Log log(path,previous);
        log.enterScene(7,L"dark_gameplay",13);
        double now=0;
        for (int id=1; id<=120; ++id) {         // two seconds at 60 FPS, one 80 ms hitch
            const double ms=id==70 ? 80 : 1000.0/60;
            now+=ms;
            log.frame(id,ms,now,60);
        }
    }
    auto text=read(path);
    assert(count(text,"scene ")==1 && text.find("scene=7 dark_gameplay")!=std::string::npos);
    assert(count(text,"drop ")==1 && text.find("frame=70 ms=80.0 expected=16.7")!=std::string::npos);
    assert(count(text,"second ")==2 && text.find("worst=80.0 late=1")!=std::string::npos);
    // A new run keeps the last one beside it.
    { Log again(path,previous); }
    assert(read(previous)==text && read(path).empty());
    DeleteFileA(path); DeleteFileA(previous);
    return 0;
}
