#include "scene-shadows.h"
#include <cstddef>

namespace scene_shadows {
using P=void *;
extern "C" {
P il2cpp_domain_get();
P *il2cpp_domain_get_assemblies(P,size_t *);
P il2cpp_assembly_get_image(P);
P il2cpp_class_from_name(P,const char *,const char *);
P il2cpp_class_get_field_from_name(P,const char *);
P il2cpp_object_get_class(P);
int il2cpp_field_get_flags(P);
P il2cpp_field_get_type(P);
int il2cpp_type_get_type(P);
void il2cpp_field_static_get_value(P,P);
void il2cpp_field_get_value(P,P,P);
void il2cpp_field_set_value(P,P,P);
P il2cpp_string_new(const char *);
}

ShaderState shader;
#ifdef _WIN32
// Windows builds EngineCalls separately. Linux links it into GameAssembly.
extern "C" __declspec(dllexport) const ShaderState *DesktopSceneShadows() { return &shader; }
#endif

namespace {
// This game's LightweightRenderPipelineAsset getter reads LightingExtension's
// runtimeData, ignoring the resolution serialized in the pipeline asset.
P runtimeField() {
    size_t count=0;
    const auto assemblies=il2cpp_domain_get_assemblies(il2cpp_domain_get(),&count);
    for (size_t i=0;assemblies && i<count;++i) {
        auto type=il2cpp_class_from_name(il2cpp_assembly_get_image(assemblies[i]),
                                         "UnityEngine.Rendering.PostProcessing","LightingExtension");
        if (!type) continue;
        P field=il2cpp_class_get_field_from_name(type,"runtimeData");
        if (field && (il2cpp_field_get_flags(field)&0x10) &&
            il2cpp_type_get_type(il2cpp_field_get_type(field))==0x12) return field; // static class reference
        break;
    }
    return nullptr;
}

struct Atlas {
    uintptr_t owner=0;
    int original=0, applied=0;

    void apply(int requested, Resolve engine) {
        if (!requested && !applied) return;
        static const auto limit=reinterpret_cast<int(*)()>(engine("UnityEngine.SystemInfo::GetMaxTextureSize"));
        static const auto field=runtimeField();
        if (!limit || !field) return;
        P data=nullptr;
        il2cpp_field_static_get_value(field,&data);
        if (!data) return;
        auto type=il2cpp_object_get_class(data);
        P resolution=type?il2cpp_class_get_field_from_name(type,"mainLightShadowmapResolution"):nullptr;
        if (!resolution || (il2cpp_field_get_flags(resolution)&0x10) ||
            il2cpp_type_get_type(il2cpp_field_get_type(resolution))!=8) return; // instance Int32
        int current=0;
        il2cpp_field_get_value(data,resolution,&current);
        if (current<1) return;

        // Never dereference a managed object from a previous frame. A replacement
        // or a change by the game establishes a new baseline for Reset.
        if (owner!=reinterpret_cast<uintptr_t>(data) || current!=applied) {
            original=current;
            owner=reinterpret_cast<uintptr_t>(data);
        }
        const int maximum=limit();
        if (requested>maximum) requested=maximum>=2048 ? 2048 : 0;
        int target=std::max(original,requested);
        if (target!=current) il2cpp_field_set_value(data,resolution,&target);
        applied=target!=original?target:0;
    }
};
}

// Called only from the main-thread player frame. Recheck periodically in case
// a lighting preset changed without a scene transition.
void update(Settings settings,int handle,bool world,Resolve engine) {
    static Atlas atlas;
    static int scene=0;
    static unsigned frames=0;
    static Settings previous;
    if (!world || !settings.valid()) settings={};
    if (previous==settings && handle==scene) {
        if ((!settings.map && !atlas.applied) || ++frames<60) return;
    }
    frames=0;
    scene=handle;
    previous=settings;
    atlas.apply(settings.map,engine);
    if (settings.strength==100 && settings.detail==0 && settings.colors.pack()==hdr::Colors{}.pack()) {
        shader.configure(-1,-1,-1,-1,{});
        return;
    }
    static const auto property=reinterpret_cast<int(*)(P)>(engine("UnityEngine.Shader::PropertyToID"));
    auto id=[](const char *name) {
        auto key=property?il2cpp_string_new(name):nullptr;
        return key?property(key):-1;
    };
    static const int shadow=id("_MainLightShadowData"), gamma=id("_InvGamma");
    static const int hsv=id("_HueSatCon"), filter=id("_ColorFilter");
    shader.configure(shadow,gamma,hsv,filter,settings);
}
}
