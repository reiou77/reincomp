#include "../../game/guest.h"
// Octo prepares requests when Unity starts their coroutines. Its LateUpdate
// executor subsequently admits prepared requests from the queue.
namespace field_load_queue {
// Unity invokes the loading curtain and the Octo executor on the player thread.
static bool loading;
static bool titleLoad;
static int64_t prepareTicks;
// Octo first enumerates cache shards and signals its startup waiter. Its next
// loop inventories every asset directory for eviction. Foreground requests
// can resolve their own entries while that maintenance runs.
static std::atomic<ULONGLONG> titleScanDeadline{};
constexpr ULONGLONG maxTitleScanPacingMs = 3 * 60 * 1000;
static void prewarm(bool titleTapped){
    using Start=void(*)(bool);
    auto start=reinterpret_cast<Start>(GetProcAddress(GetModuleHandleW(L"EngineCalls.dll"),"StartOctoLoginPrewarm"));
    if(start)start(titleTapped);
}
static void finishPrewarm(){
    using Finish=void(*)();
    auto finish=reinterpret_cast<Finish>(GetProcAddress(GetModuleHandleW(L"EngineCalls.dll"),"FinishOctoLoginPrewarm"));
    if(finish)finish();
}
extern "C" Memory *GAME_SUB(83d9921c)(State &,addr_t,Memory *);
static Memory *paceInventory(State &s,addr_t pc,Memory *memory){
    constexpr addr_t inventoryLoop=GAME_PC(83d98904);
    const auto deadline = titleScanDeadline.load(std::memory_order_relaxed);
    if(deadline && s.gpr.x30.qword==inventoryLoop && GetCurrentThreadId()!=owner &&
       GetTickCount64()<deadline){
        // This check is between entries, before Octo takes its storage lock.
        // Keep the scan progressing even if a title flow waits for completion.
        Sleep(32);
    }
    return GAME_SUB(83d9921c)(s,pc,memory);
}
extern "C" Memory *GAME_SUB(83d8edcc)(State &,addr_t,Memory *);
// Request starts AssetBundleLoadRequest.Prepare as a Unity coroutine before
// LateUpdate can budget its execution. A fresh iterator has a null Current
// and state zero. Returning true leaves it queued for the next Unity frame.
static Memory *prepare(State &s, addr_t pc, Memory *memory) {
    constexpr addr_t unityMoveNextReturn = GAME_PC(84d78500); // SetupCoroutine.InvokeMoveNext
    const auto caller = s.gpr.x30.qword;
    if (GetCurrentThreadId() != owner || !titleLoad || !loading || caller != unityMoveNextReturn ||
        field_metadata::read<int32_t>(s.gpr.x0.qword + 0x10) != 0)
        return GAME_SUB(83d8edcc)(s,pc,memory);
    static const int64_t budget = [] {
        LARGE_INTEGER hz; QueryPerformanceFrequency(&hz);
        return hz.QuadPart / 200; // 5 ms per frame for title cache checks.
    }();
    if (prepareTicks >= budget) {
        s.gpr.x0.qword = 1;
        s.gpr.pc.qword = caller;
        return memory;
    }
    LARGE_INTEGER begin, end;
    QueryPerformanceCounter(&begin);
    auto result = GAME_SUB(83d8edcc)(s,pc,memory);
    QueryPerformanceCounter(&end);
    prepareTicks += end.QuadPart - begin.QuadPart;
    return result;
}
extern "C" Memory *GAME_SUB(83da6318)(State &,addr_t,Memory *);
static Memory *canExecute(State &s,addr_t pc,Memory *memory){
    const auto caller=s.gpr.x30.qword;
    const auto executor=s.gpr.x0.qword;
    auto result=GAME_SUB(83da6318)(s,pc,memory);
    if((caller!=GAME_PC(83da6ccc) && caller!=GAME_PC(83da6dec)) || s.gpr.pc.qword!=caller ||
       GetCurrentThreadId()!=owner)return result;
    static addr_t active=0;
    static int64_t start=0;
    static unsigned admitted=0;
    if(caller==GAME_PC(83da6ccc)){
        active=0;
        const auto loaded=loadingOut.load(std::memory_order_relaxed);
        const auto now=GetTickCount64();
        if(!s.gpr.x0.dword || field_metadata::read<int32_t>(executor+0x2c)<2)return result;
        if(!loading && (!loaded || now-loaded<3000 ||
           now-actorUpdated.load(std::memory_order_relaxed)>=500 ||
           !(actorConditions.load(std::memory_order_relaxed)&1)))return result;
        // The first request always runs. Limit further admissions in the same
        // frame so the loading screen can still render and process input.
        active=executor;
        admitted=0;
        LARGE_INTEGER at;QueryPerformanceCounter(&at);start=at.QuadPart;
    }else if(active==executor){
        ++admitted;
        if(!s.gpr.x0.dword || !field_metadata::read<int32_t>(executor+0x2c))return result;
        static auto frequency=[]{LARGE_INTEGER f;QueryPerformanceFrequency(&f);return f.QuadPart;}();
        LARGE_INTEGER at;QueryPerformanceCounter(&at);
        const int64_t budgetMicros=loading?12000:750;
        if((at.QuadPart-start)*1000000<frequency*budgetMicros)return result;
        s.gpr.x0.qword=0;
        active=0;
        if(std::getenv("REINCOMP_PROFILE_STORY_WORK")){
            static FILE *log=std::fopen("field-load-queue.tsv","w");
            if(log){std::fprintf(log,"%.4f\t%.3f\t%u\t%d\n",1000.*start/frequency,1000.*(at.QuadPart-start)/frequency,
                admitted,field_metadata::read<int32_t>(executor+0x2c));std::fflush(log);}
        }
    }
    return result;
}
}
