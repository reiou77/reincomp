#ifdef REINCOMP_TEST_LIBRARY
#include "../../../sdk/reincomp_mod.h"
#include <cstring>

// A loopback probe for the host ABI. Reject unexpected identifiers or settings.
extern "C" REINCOMP_EXPORT int reincomp_init(const ReincompHost *host, ReincompMod *out) {
    if (host->api != REINCOMP_MOD_API || std::strcmp(host->id, "probe") ||
        host->option("missing") || !host->option("token") || std::strcmp(host->option("token"), "test")) return 0;
    out->battle = [](ReincompBattle *b) {
        b->dodge = b->warning == 17;
        b->change = b->warning;
    };
    return 1;
}
#else
#include "../external-mods.h"
#include <cassert>

// The library and its test client are compiled from the same source.
static Memory *original(State &s, addr_t, Memory *memory) {
    s.gpr.x0.qword += 1;
    s.gpr.pc.qword = s.gpr.x30.qword;
    return memory;
}

static int interceptCall(ReincompCall *call) {
    assert(call->pc == 0x4000 && call->caller == 0x8000);
    call->x[0] += 4;
    call->v[0][0] = 17;
    return call->x[1] != 0;
}

int main() {
    recomp::Runtime runtime;
    runtime.AddTraces({{0x4000,original}});
    external_mods::install(runtime,{}, {});
    assert(external_mods::filters.size() == 1);
    bunker::battle::Display d;
    bunker::battle::Input input;
    for (int remaining : {17, 0, 1, -1}) {
        d.warning = remaining;
        input = {};
        external_mods::battle(d,input);
        assert(input.dodge == (remaining == 17));
        assert(input.change == (remaining > 0) - (remaining < 0));
    }
    d.warning = 17;
    input = {};
    input.cancel = true;
    external_mods::battle(d,input);
    assert(!input.dodge && !input.change);

    auto enter = [](State &s){return external_mods::intercept(s,{0x4000,interceptCall});};
    assert(recomp::TryGuestInterceptor(0x4000,enter));
    assert(!recomp::TryGuestInterceptor(0x4000,enter));
    recomp::PublishGuestOverrides();
    assert(!recomp::TryGuestInterceptor(0x6000,enter));
    for (int replace : {0,1,0}) {
        State s{};
        s.gpr.x30.qword = 0x8000;
        s.gpr.x1.qword = replace;
        runtime.Run(s,0x4000);
        assert(s.gpr.pc.qword == 0x8000 && s.gpr.x0.qword == (replace ? 4u : 5u));
        assert(reinterpret_cast<unsigned char *>(s.simd.v)[0] == 17);
    }
}
#endif
