#include "../../game/guest.h"
// The bulk download button checks every localized bundle before it can show
// the size. Octo's cache supports worker reads (its own warmup uses them).
// Prepare the private download queue there as well. Unity publishes the result.
extern "C" Memory *GAME_SUB(82bc85b8)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(8328d8f8)(State &,addr_t,Memory *);
#ifndef REINCOMP_JP
extern "C" Memory *sub_8328e50c(State &,addr_t,Memory *);
#endif
extern "C" Memory *GAME_SUB(83d95984)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(84c2c130)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(84c2c644)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(84c2c76c)(State &,addr_t,Memory *);
static native_gc::Thread &enterPlayerCallback(const char *);

namespace download_menu {
static HANDLE worker, request;
static uint32_t menuHandle, downloaderHandle;
static addr_t queryMethod, domain;
static std::atomic<uint32_t> resultHandle{};
static std::atomic<bool> cancel{};
static std::atomic<bool> ready{};
static std::atomic<DWORD> workerId{};
static bool resuming;
static uint32_t queueHandle;
static addr_t addMethod, pruneMethod, bytesMethod;
// The worker publishes the queue and its size through ready before the UI reads them.
static bool prepared;
static uint64_t bytes;
static addr_t replayQueue, replayNames;

static addr_t api(const char *name,std::initializer_list<addr_t> args={}) {
    return threads->Run(modules->Symbol(handle,name),args);
}
static addr_t target(uint32_t ref) {
    return ref ? api("il2cpp_gchandle_get_target",{ref}) : 0;
}
static void release(uint32_t ref) {
    if(ref)api("il2cpp_gchandle_free",{ref});
}
static void releaseHandles() {
    release(resultHandle.exchange(0));
    release(queueHandle);
    queueHandle=0;
    release(menuHandle);
    release(downloaderHandle);
    menuHandle=downloaderHandle=0;
}
static void showConnecting(bool visible) {
    // HeadUpDisplayRequestParameter.GetConnecting[In/Out]Parameter and
    // HeadUpDisplayRequester.Send are the game's normal modal input blocker.
    auto request=threads->Run(visible?GAME_PC(82c49420):GAME_PC(82c49484),{0});
    if(request)threads->Run(GAME_PC(82f94c74),{request,0});
}
static void prepareQueue(addr_t names) {
    const auto queue=target(queueHandle);
    addr_t exception=0;
    uint8_t bundle=1;
    addr_t args[]={names,addr_t(&bundle)};
    api("il2cpp_runtime_invoke",{addMethod,queue,addr_t(args),addr_t(&exception)});
    if(exception || cancel.load())return;
    api("il2cpp_runtime_invoke",{pruneMethod,queue,0,addr_t(&exception)});
    if(exception || cancel.load())return;
    auto boxed=api("il2cpp_runtime_invoke",{bytesMethod,queue,0,addr_t(&exception)});
    if(exception || !boxed)return;
    auto data=api("il2cpp_object_unbox",{boxed});
    if(!data)return;
    std::memcpy(&bytes,reinterpret_cast<const void *>(data),sizeof(bytes));
    prepared=true;
}
static void allocateQueue() {
    prepared=false;
    auto queue=threads->Run(GAME_PC(83d95984),{0}); // BulkDownloaderFactory.CreateMix
    if(!queue)return;
    queueHandle=uint32_t(api("il2cpp_gchandle_new",{queue,0}));
    if(!queueHandle)return;
    if(addMethod && pruneMethod && bytesMethod)return;
    auto type=api("il2cpp_object_get_class",{queue});
    if(!type)return;
    addr_t iter=0;
    while(auto method=api("il2cpp_class_get_methods",{type,addr_t(&iter)})) {
        addr_t entry=0;
        std::memcpy(&entry,reinterpret_cast<const void *>(method),sizeof(entry));
        if(entry==GAME_PC(84c2c130))addMethod=method;
        if(entry==GAME_PC(84c2c644))pruneMethod=method;
        if(entry==GAME_PC(84c2c76c))bytesMethod=method;
    }
}
static void scan() {
    native_gc::GuestScope scope(enterPlayerCallback("Download Data cache check").depth);
    if(!workerId.load(std::memory_order_relaxed)) {
        api("il2cpp_thread_attach",{domain});
        workerId.store(GetCurrentThreadId(),std::memory_order_relaxed);
    }
    addr_t exception=0;
    const auto result=api("il2cpp_runtime_invoke",{queryMethod,target(downloaderHandle),0,addr_t(&exception)});
    if(result && !exception && !cancel.load()) {
        resultHandle.store(uint32_t(api("il2cpp_gchandle_new",{result,0})));
        if(resultHandle.load() && queueHandle && addMethod && pruneMethod && bytesMethod)
            prepareQueue(result);
    }
}
static DWORD WINAPI run(void *) {
    // A registered native thread owns a GC slot until the process exits.
    // Reuse it across checks, waiting outside guest code between requests.
    while(WaitForSingleObject(request,INFINITE)==WAIT_OBJECT_0 && !cancel.load()) {
        scan();
        ready.store(true,std::memory_order_release);
    }
    return 0;
}
static bool queueScan() {
    if(!worker) {
        cancel.store(false);
        request=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if(!request)return false;
        worker=CreateThread(nullptr,0,run,nullptr,0,nullptr);
        if(!worker) {
            CloseHandle(request);
            request=nullptr;
            return false;
        }
    }
    return SetEvent(request)!=0;
}
static bool start(addr_t menu) {
    domain=api("il2cpp_domain_get");
    size_t count=0;
    auto assemblies=reinterpret_cast<const addr_t *>(api("il2cpp_domain_get_assemblies",{domain,addr_t(&count)}));
    addr_t type=0;
    for(size_t i=0;!type && i<count;++i) {
        auto image=api("il2cpp_assembly_get_image",{assemblies[i]});
        type=api("il2cpp_class_from_name",{image,addr_t("Framework.Network.Download"),addr_t("AssetDownloader")});
    }
    if(!type)return false;
    queryMethod=api("il2cpp_class_get_method_from_name",{type,addr_t("GetAllAssetBundleNamesToDownload"),0});
    if(!queryMethod)return false;
    auto downloader=api("il2cpp_object_new",{type});
    if(!downloader)return false;
    downloaderHandle=uint32_t(api("il2cpp_gchandle_new",{downloader,0}));
    menuHandle=uint32_t(api("il2cpp_gchandle_new_weakref",{menu,0}));
    if(downloaderHandle && menuHandle) {
        threads->Run(GAME_PC(8328ea80),{downloader,0}); // AssetDownloader constructor
        allocateQueue();
        if(queueScan()) {
            showConnecting(true);
            return true;
        }
    }
    releaseHandles();
    return false;
}
static Memory *tap(State &s,addr_t pc,Memory *memory) {
    if(GetCurrentThreadId()!=owner || resuming || (!menuHandle && !start(s.gpr.x0.qword)))
        return GAME_SUB(82bc85b8)(s,pc,memory);
    s.gpr.pc.qword=s.gpr.x30.qword;
    return memory;
}
static Memory *bundleNames(State &s,addr_t pc,Memory *memory) {
    if(GetCurrentThreadId()==owner && resuming) {
        if(auto list=target(resultHandle.load())) {
            s.gpr.x0.qword=list;
            s.gpr.pc.qword=s.gpr.x30.qword;
            return memory;
        }
    }
    return GAME_SUB(8328d8f8)(s,pc,memory);
}
#ifndef REINCOMP_JP // Only Global checks the optional localized asset catalog.
static Memory *localizedAsset(State &s,addr_t pc,Memory *memory) {
    // On shutdown let the private, discarded query leave its catalog loop
    // without starting more disk operations. Other callers keep their filter.
    if(cancel.load(std::memory_order_relaxed) && workerId.load(std::memory_order_relaxed)==GetCurrentThreadId()) {
        s.gpr.x0.qword=0;
        s.gpr.pc.qword=s.gpr.x30.qword;
        return memory;
    }
    return sub_8328e50c(s,pc,memory);
}
#endif
static Memory *returnValue(State &s,Memory *memory,addr_t value) {
    s.gpr.x0.qword=value;
    s.gpr.pc.qword=s.gpr.x30.qword;
    return memory;
}
// Initialize still installs its original completion callbacks. Substitute the ready
// queue only for the factory call inside that method during this menu replay.
static Memory *createQueue(State &s,addr_t pc,Memory *memory) {
    if(GetCurrentThreadId()==owner && replayQueue && s.gpr.x30.qword==GAME_PC(8328d79c))
        return returnValue(s,memory,replayQueue);
    return GAME_SUB(83d95984)(s,pc,memory);
}
static bool isReplayQueue(State &s) {
    return GetCurrentThreadId()==owner && replayQueue && s.gpr.x0.qword==replayQueue;
}
static Memory *addNames(State &s,addr_t pc,Memory *memory) {
    if(isReplayQueue(s) && s.gpr.x30.qword==GAME_PC(8328d744) &&
       s.gpr.x1.qword==replayNames && s.gpr.x2.dword==1)
        return returnValue(s,memory,0);
    return GAME_SUB(84c2c130)(s,pc,memory);
}
static Memory *pruneQueue(State &s,addr_t pc,Memory *memory) {
    if(isReplayQueue(s) && s.gpr.x30.qword==GAME_PC(8328dc3c))
        return returnValue(s,memory,0);
    return GAME_SUB(84c2c644)(s,pc,memory);
}
static Memory *totalBytes(State &s,addr_t pc,Memory *memory) {
    if(isReplayQueue(s))return returnValue(s,memory,bytes);
    return GAME_SUB(84c2c76c)(s,pc,memory);
}
static void poll() {
    if(GetCurrentThreadId()!=owner || !menuHandle || resuming || !ready.load(std::memory_order_acquire))return;
    ready.store(false,std::memory_order_relaxed);
    native_gc::GuestScope scope(enterPlayerCallback("Download Data completion").depth);
    replayNames=target(resultHandle.load());
    replayQueue=prepared && replayNames?target(queueHandle):0;
    resuming=true;
    showConnecting(false);
    auto menu=target(menuHandle);
    if(nativeUnityObjectAlive(reinterpret_cast<void *>(menu))) {
        // The original button runs its usual Yes/No flow with the completed
        // list. A failed worker query follows the original synchronous path.
        threads->Run(GAME_PC(82bc85b8),{menu,0});
    }
    resuming=false;
    replayQueue=replayNames=0;
    releaseHandles();
}
static void shutdown() {
    if(GetCurrentThreadId()!=owner || !worker)return;
    cancel.store(true);
    SetEvent(request);
    WaitForSingleObject(worker,INFINITE);
    CloseHandle(worker);
    CloseHandle(request);
    worker=request=nullptr;
    workerId.store(0,std::memory_order_relaxed);
    ready.store(false,std::memory_order_relaxed);
    native_gc::GuestScope scope(enterPlayerCallback("Download Data shutdown").depth);
    releaseHandles();
}
}
