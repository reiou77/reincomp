// LWRP reuses its command buffers. Record a render event at the end of the
// named post-processing pass, before the UI and the final SDR blit. Leave
// the upscaler's ExecuteCommandBuffer handler in the chain when enabled.
namespace hdr_engine {
using Record = void(*)(P);
static thread_local P post{};
static Call bind(const char *key, Call next) {
    static auto record=std::getenv("REINCOMP_HDR") ?
        reinterpret_cast<Record>(GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"),"DesktopHdrPostProcess")) : nullptr;
    if(!record)return next;
    if(!std::strcmp(key,"UnityEngine.Rendering.CommandBuffer::set_name"))return [](State& s,void *fn){
        auto cmd=reinterpret_cast<P>(s.gpr.x0.qword);
        if(managedStringView(reinterpret_cast<P>(s.gpr.x1.qword))==L"Render PostProcessing Effects")post=cmd;
        else if(post==cmd)post=nullptr;
        invoke<void,P,P>(s,fn);
    };
    if(!std::strcmp(key,"UnityEngine.Rendering.ScriptableRenderContext::ExecuteCommandBuffer_Internal_Injected")){
        static const Call execute=next ? next : invoke<void,P,P>;
        return [](State& s,void *fn){
            auto cmd=reinterpret_cast<P>(s.gpr.x1.qword);
            if(cmd && cmd==post){
                post=nullptr;
                record(cmd);
            }
            execute(s,fn);
        };
    }
    return next;
}
}
