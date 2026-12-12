#pragma once
#include <cassert>
#include <cstddef>
#include <cstring>

// Minimal IL2CPP metadata and callbacks for the desktop lighting tests.
namespace lighting_test {
using P=void *;
inline int runtime, resolution, atlas=1024, limit=4096, writes=0, type=8;
inline P current=&atlas;
inline int property(P string) {
    auto name=static_cast<const char *>(string);
    if (!std::strcmp(name,"_MainLightShadowData")) return 71;
    if (!std::strcmp(name,"_InvGamma")) return 84;
    if (!std::strcmp(name,"_HueSatCon")) return 90;
    if (!std::strcmp(name,"_ColorFilter")) return 91;
    return -1;
}
inline P resolve(const char *name) {
    if (!std::strcmp(name,"UnityEngine.SystemInfo::GetMaxTextureSize"))
        return reinterpret_cast<P>(+[]{return limit;});
    if (!std::strcmp(name,"UnityEngine.Shader::PropertyToID")) return reinterpret_cast<P>(property);
    return nullptr;
}
extern "C" {
P il2cpp_domain_get() { return &runtime; }
P *il2cpp_domain_get_assemblies(P,size_t *count) {
    static P image=&runtime;
    *count=1;
    return &image;
}
P il2cpp_assembly_get_image(P p) { return p; }
P il2cpp_class_from_name(P image,const char *ns,const char *name) {
    return !std::strcmp(ns,"UnityEngine.Rendering.PostProcessing") &&
           !std::strcmp(name,"LightingExtension") ? image : nullptr;
}
P il2cpp_class_get_field_from_name(P cls,const char *name) {
    if (cls==&runtime && !std::strcmp(name,"runtimeData")) return &runtime;
    if (cls==&resolution && !std::strcmp(name,"mainLightShadowmapResolution")) return &resolution;
    return nullptr;
}
P il2cpp_object_get_class(P data) { return data==current?&resolution:nullptr; }
int il2cpp_field_get_flags(P field) { return field==&runtime?0x10:0; }
P il2cpp_field_get_type(P field) { return field; }
int il2cpp_type_get_type(P field) { return field==&runtime?0x12:type; }
void il2cpp_field_static_get_value(P field,P out) {
    assert(field==&runtime);
    *static_cast<P *>(out)=current;
}
void il2cpp_field_get_value(P data,P field,P out) {
    assert(data==current && field==&resolution);
    std::memcpy(out,data,sizeof(int));
}
void il2cpp_field_set_value(P data,P field,P in) {
    assert(data==current && field==&resolution);
    ++writes;
    std::memcpy(data,in,sizeof(int));
}
P il2cpp_string_new(const char *s) { return const_cast<char *>(s); }
}
}
