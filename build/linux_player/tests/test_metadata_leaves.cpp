// The IL2CPP metadata getters the Linux player reads itself (metadata_leaves.h),
// without the game: which instruction patterns are single-field getters, what
// reading them returns, the export table, and the subclass check cache.
//   tests/run.sh BUNKER    (Linux)
#include "../metadata_leaves.h"
#include "../../native_player/class-hierarchy.h"
#include <cstdio>
#include <map>

namespace {
int failures=0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#condition); ++failures; } } while (0)
std::map<uint64_t,uint32_t> image;
uint32_t read32(uint64_t address) { auto it=image.find(address); return it==image.end() ? 0 : it->second; }
constexpr uint32_t RET=0xd65f03c0;
uint32_t ldr(uint32_t base,uint32_t imm) { return base | (imm << 10); }   // Rn=x0, Rt=x0/w0
uint32_t branch(int32_t words) { return 0x14000000 | (uint32_t(words) & 0x03ffffff); }
}

int main() {
    using metadata_leaves::Leaf;
    // il2cpp_method_get_param_count: LDRB w0,[x0,#74]; RET
    image[0x1000]=ldr(0x39400000,74); image[0x1004]=RET;
    // il2cpp_array_length: LDR w0,[x0,#24]; RET (imm scaled by 4)
    image[0x2000]=ldr(0xb9400000,6); image[0x2004]=RET;
    // il2cpp_object_get_class: LDR x0,[x0]; RET
    image[0x3000]=ldr(0xf9400000,0); image[0x3004]=RET;
    // il2cpp_string_chars: ADD x0,x0,#20; RET, reached through a B
    image[0x4000]=branch(4); image[0x4010]=0x91000000 | (20u << 10); image[0x4014]=RET;
    // Not a leaf: a load followed by more work, or a load from another register.
    image[0x5000]=ldr(0xf9400000,1); image[0x5004]=0xaa0103e0;
    image[0x6000]=ldr(0xf9400000,1) | (1u << 5); image[0x6004]=RET;

    Leaf leaf;
    CHECK(metadata_leaves::decode(read32,0x1000,leaf) && leaf.width==1 && leaf.offset==74);
    CHECK(metadata_leaves::decode(read32,0x2000,leaf) && leaf.width==4 && leaf.offset==24);
    CHECK(metadata_leaves::decode(read32,0x3000,leaf) && leaf.width==8 && leaf.offset==0);
    CHECK(metadata_leaves::decode(read32,0x4000,leaf) && leaf.width==0 && leaf.offset==20 && leaf.pc==0x4000);
    CHECK(!metadata_leaves::decode(read32,0x5000,leaf));
    CHECK(!metadata_leaves::decode(read32,0x6000,leaf));
    CHECK(!metadata_leaves::decode(read32,0x7000,leaf));

    // Reading: the loaded width only, zero-extended; an ADD returns the address.
    struct alignas(8) Object { uint8_t bytes[96]; } object{};
    for (int i=0;i<96;++i) object.bytes[i]=uint8_t(0xA0+i);
    const auto base=reinterpret_cast<uintptr_t>(&object);
    CHECK(metadata_leaves::read(Leaf{1,1,74,0},base)==object.bytes[74]);
    uint32_t expected4; std::memcpy(&expected4,object.bytes+24,4);
    CHECK(metadata_leaves::read(Leaf{1,4,24,0},base)==expected4);
    CHECK(metadata_leaves::read(Leaf{1,0,20,0},base)==base+20);

    // The export table: each leaf found by address, unknown addresses not.
    metadata_leaves::Table table;
    for (uint32_t pc:{0x1000u,0x2000u,0x3000u,0x4000u}) { CHECK(metadata_leaves::decode(read32,pc,leaf)); CHECK(table.add(leaf)); }
    CHECK(table.size()==4);
    CHECK(table.find(0x2000) && table.find(0x2000)->width==4);
    CHECK(table.find(0x4000) && table.find(0x4000)->index==3);
    CHECK(!table.find(0x5000) && !table.find(0x2004));
    // Collisions: many leaves land in their own slots; at most 64 fit the mask.
    metadata_leaves::Table full;
    for (uint32_t i=0;i<64;++i) CHECK(full.add(Leaf{0x80000000u+i*1024,8,0,0}));
    CHECK(!full.add(Leaf{0x90000000u,8,0,0}));
    for (uint32_t i=0;i<64;++i) CHECK(full.find(0x80000000u+i*1024) && full.find(0x80000000u+i*1024)->index==i);

    // The subclass cache: one original call per pair, the cached answer after.
    using class_hierarchy::Query;
    class_hierarchy::Cache cache;
    int calls=0;
    int a=0,b=0,c=0;
    auto yes=[&]{ ++calls; return true; };
    auto no=[&]{ ++calls; return false; };
    CHECK(cache.check(&a,&b,Query::Subclass,yes) && calls==1);
    CHECK(cache.check(&a,&b,Query::Subclass,no) && calls==1);
    CHECK(!cache.check(&a,&b,Query::SubclassOrInterface,no) && calls==2);
    CHECK(!cache.check(&a,&c,Query::Subclass,no) && calls==3);
    CHECK(!cache.check(nullptr,&c,Query::Subclass,no) && calls==4);
    cache.clear();
    CHECK(!cache.check(&a,&b,Query::Subclass,no) && calls==5);
    // A type is its own parent in HasParent, never its own subclass.
    CHECK(!cache.check(&a,&a,Query::Subclass,no) && calls==6);
    CHECK(cache.check(&a,&a,Query::HasParent,yes) && calls==7);
    CHECK(!cache.check(&a,&a,Query::Subclass,yes) && calls==7);
    CHECK(cache.check(&a,&a,Query::HasParent,no) && calls==7);
    CHECK(!cache.check(&a,nullptr,Query::HasParent,no) && calls==8);
    CHECK(cache.check(&a,nullptr,Query::HasParent,yes) && calls==9);
    // Two distinct classes hashing to the same slot cannot share an answer.
    alignas(8192) unsigned char types[8192]{};
    CHECK(cache.check(types,&a,Query::HasParent,yes) && calls==10);
    CHECK(!cache.check(types+4104,&a,Query::HasParent,no) && calls==11);
    CHECK(cache.check(types,&a,Query::HasParent,yes) && calls==12);

    if (failures) { std::fprintf(stderr,"%d failure(s)\n",failures); return 1; }
    std::puts("PASS metadata leaves: single-load getters are found, read and looked up; subclass checks are cached");
    return 0;
}
