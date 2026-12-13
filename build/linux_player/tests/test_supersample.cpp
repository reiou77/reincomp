// Supersampling's rules (supersample_rules.h), without the engine: which Display values draw the scene larger,
// which command buffers are the post-processing stack's and the final blit, and when the stack's picture is copied.
//   tests/run.sh BUNKER    (Linux)
#include "../supersample_rules.h"
#include <cstdio>

namespace {
int failures=0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#condition); ++failures; } } while (0)
}

int main() {
    using namespace linux_supersample;
    // One and a half or two times the window; anything else is off.
    CHECK(percent(150)==150 && percent(200)==200);
    CHECK(percent(0)==0 && percent(100)==0 && percent(300)==0 && percent(-200)==0);

    // The game names its passes; case and the words around them vary.
    CHECK(postProcessing(u"Render PostProcessing Effects"));
    CHECK(postProcessing(u"UI PostProcessing"));
    CHECK(!postProcessing(u"Final Blit Pass") && !postProcessing(u""));
    CHECK(finalBlit(u"Final Blit Pass") && finalBlit(u"final blit"));
    CHECK(!finalBlit(u"Final Pass") && !finalBlit(u"Blit") && !finalBlit(u"Render PostProcessing Effects"));

    // LWRP makes the colour texture int(size*scale) wide: the stack's picture fills size of that.
    CHECK(corner(1280,200)==0.5f && corner(720,200)==0.5f);
    CHECK(corner(1280,150)==1280/1920.f && corner(721,150)==721/1081.f);

    // The stack's buffer is known by its first draw; its picture is copied when it runs, once, and only if it drew.
    int stackBuffer=0, uiBuffer=0, other=0;
    Stack stack;
    auto named=[](const char16_t *text) { return [text] { return std::u16string(text); }; };
    stack.draw(&other,named(u"Opaque"));
    CHECK(!stack.executed(&other));
    stack.draw(&stackBuffer,named(u"Render PostProcessing Effects"));
    stack.draw(&stackBuffer,named(u"Render PostProcessing Effects"));
    CHECK(!stack.executed(&other));        // another buffer runs first: the stack's is still to come
    stack.draw(&stackBuffer,named(u"Render PostProcessing Effects"));
    CHECK(stack.executed(&stackBuffer));
    CHECK(!stack.executed(&stackBuffer));  // not twice
    CHECK(!stack.executed(nullptr));       // a submit is no buffer
    // The name is asked once for a run of draws on one buffer.
    int asked=0;
    auto counted=[&asked] { ++asked; return std::u16string(u"UI PostProcessing"); };
    stack.draw(&uiBuffer,counted); stack.draw(&uiBuffer,counted); stack.draw(&uiBuffer,counted);
    CHECK(asked==1);
    CHECK(stack.executed(&uiBuffer));
    // A stack buffer that drew nothing has no picture to copy.
    Stack empty;
    CHECK(!empty.executed(&stackBuffer));

    if (failures) return 1;
    std::puts("PASS supersampling: Display values, pass names, and the stack's picture copied once when its buffer ran");
    return 0;
}
