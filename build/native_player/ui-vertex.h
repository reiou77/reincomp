#include "../../game/guest.h"
// Unity 2019 VertexHelper.AddVert appends to eight List<T> instances, one
// per vertex attribute. Only the initialized, allocation-free path runs here.
namespace ui_vertex {
extern "C" Memory *GAME_SUB(853c7cb8)(State &,addr_t,Memory *);
constexpr addr_t addVert = GAME_PC(853c7cb8);

template<class T> static T load(addr_t address) {
    T value;
    std::memcpy(&value,reinterpret_cast<const void *>(address),sizeof(value));
    return value;
}

struct AttributeList {
    addr_t list, array, destination;
    uint32_t size, version;
};

// Position, Color32, UV0 through UV3, normal, tangent and triangle indices.
constexpr unsigned components[]{3,1,2,2,2,2,3,4,1};

template<size_t N> static bool writableLists(addr_t helper,uint32_t vertices,AttributeList (&attributes)[N]) {
    static_assert(N==8 || N==9);
    for(unsigned i=0;i<N;++i) {
        const addr_t list=load<addr_t>(helper+0x10+i*sizeof(addr_t));
        if(!list)return false;
        const addr_t array=load<addr_t>(list+0x10);
        const uint32_t size=load<uint32_t>(list+0x18);
        const uint32_t count=i==8?6:vertices;
        if(!array || size>INT32_MAX-count || size+count>load<uint32_t>(array+0x18))return false;
        if(i && i<8 && size!=attributes[0].size)return false;
        for(unsigned previous=0;previous<i;++previous)
            if(attributes[previous].list==list || attributes[previous].array==array)return false;
        attributes[i]={list,array,array+0x20+addr_t(size)*components[i]*4,size,load<uint32_t>(list+0x1c)};
    }
    return true;
}

static void writeValues(const AttributeList &attribute,uint32_t count,const void *values,unsigned width) {
    const uint32_t size=attribute.size+count, version=attribute.version+count;
    recomp::WriteGuestMemory(attribute.list+0x18,&size,sizeof(size));
    recomp::WriteGuestMemory(attribute.destination,values,count*width*sizeof(uint32_t));
    recomp::WriteGuestMemory(attribute.list+0x1c,&version,sizeof(version));
}

static bool appendInitialized(State &state,addr_t helper) {
    AttributeList attributes[8];
    if(!writableLists(helper,1,attributes))return false;

    // Preserve the raw component bits. AAPCS64 puts position and UV0/UV1
    // in SIMD registers, color in X1, and pads the stack before tangent.
    uint32_t vertex[19];
    for(unsigned i=0;i<3;++i)std::memcpy(vertex+i,&state.simd.v[i],4);
    vertex[3]=state.gpr.x1.dword;
    for(unsigned i=3;i<7;++i)std::memcpy(vertex+i+1,&state.simd.v[i],4);
    const addr_t stack=state.gpr.sp.qword;
    std::memcpy(vertex+8,reinterpret_cast<const void *>(stack),7*4);
    std::memcpy(vertex+15,reinterpret_cast<const void *>(stack+32),4*4);

    // Match List<T>.Add's size, value and version writes after every list
    // has passed validation. These value types contain no managed references.
    const uint32_t *value=vertex;
    for(unsigned i=0;i<8;++i) {
        writeValues(attributes[i],1,value,components[i]);
        value+=components[i];
    }
    return true;
}

static Memory *append(State &state,addr_t pc,Memory *memory) {
    const addr_t helper=state.gpr.x0.qword;
    // Let both pinned IL2CPP methods initialize their metadata normally.
    if(GetCurrentThreadId()!=owner || !helper || !(load<uint8_t>(GAME_PC(879a4281))&1) ||
       !(load<uint8_t>(GAME_PC(879a427a))&1) || !load<uint8_t>(helper+0x58) ||
       !appendInitialized(state,helper))
        return GAME_SUB(853c7cb8)(state,pc,memory);
    state.gpr.pc.qword=state.gpr.x30.qword;
    return memory;
}

// Image.AddQuad(VertexHelper, Vector2, Vector2, Color32, Vector2, Vector2)
// emits four vertices and two triangles for a section of a sliced sprite.
extern "C" Memory *GAME_SUB(84888d04)(State &,addr_t,Memory *);
constexpr addr_t addQuad=GAME_PC(84888d04);

static addr_t initializedStatics(addr_t typePointer) {
    const auto slot=load<addr_t>(typePointer);
    if(!slot)return 0;
    const auto type=load<addr_t>(slot);
    if(!type || ((load<uint8_t>(type+0x12f)&2) && !load<uint32_t>(type+0xe0)))return 0;
    return load<addr_t>(type+0xb8);
}

static bool appendInitializedQuad(State &state,addr_t helper,addr_t zeroUV,addr_t defaults) {
    AttributeList attributes[9];
    if(!writableLists(helper,4,attributes))return false;

    // The four Vector2 arguments occupy S0 through S7. Copy component bits
    // directly, including signed zero. VertexHelper stores its default
    // tangent followed by its normal in the pinned class's static fields.
    uint32_t input[8];
    for(unsigned i=0;i<8;++i)std::memcpy(input+i,&state.simd.v[i],4);
    uint32_t position[4][3]{},color[4],uv[4][2];
    uint32_t unusedUV[4][2],normal[4][3],tangent[4][4];
    constexpr unsigned xComponents[]{0,0,2,2};
    constexpr unsigned yComponents[]{1,3,3,1};
    for(unsigned i=0;i<4;++i){
        const auto x=xComponents[i], y=yComponents[i];
        position[i][0]=input[x];
        position[i][1]=input[y];
        color[i]=state.gpr.x1.dword;
        uv[i][0]=input[x+4];
        uv[i][1]=input[y+4];
        std::memcpy(unusedUV[i],reinterpret_cast<const void *>(zeroUV),sizeof(unusedUV[i]));
        std::memcpy(normal[i],reinterpret_cast<const void *>(defaults+16),sizeof(normal[i]));
        std::memcpy(tangent[i],reinterpret_cast<const void *>(defaults),sizeof(tangent[i]));
    }
    const uint32_t start=attributes[0].size;
    const uint32_t indices[]{start,start+1,start+2,start+2,start+3,start};
    const void *values[]{position,color,uv,unusedUV,unusedUV,unusedUV,normal,tangent};
    for(unsigned i=0;i<8;++i)writeValues(attributes[i],4,values[i],components[i]);
    writeValues(attributes[8],6,indices,1);
    return true;
}

static Memory *appendQuad(State &state,addr_t pc,Memory *memory) {
    const auto helper=state.gpr.x0.qword;
    if(GetCurrentThreadId()==owner && helper && load<uint8_t>(helper+0x58)){
        // Defer to the original until get_currentVertCount, InitializeListIfRequired,
        // the AddVert overloads, AddTriangle and Vector2.get_zero have initialized.
        const addr_t flags[]{GAME_PC(879a427d),GAME_PC(879a427a),GAME_PC(879a4281),GAME_PC(879a4282),GAME_PC(879a4283),GAME_PC(879a4284),GAME_PC(879a0ef3)};
        for(auto flag:flags)if(!(load<uint8_t>(flag)&1))return GAME_SUB(84888d04)(state,pc,memory);
        const auto zero=initializedStatics(GAME_PC(873841b8)),defaults=initializedStatics(GAME_PC(87317b98));
        if(zero && defaults && appendInitializedQuad(state,helper,zero,defaults)){
            state.gpr.pc.qword=state.gpr.x30.qword;
            return memory;
        }
    }
    return GAME_SUB(84888d04)(state,pc,memory);
}
}
