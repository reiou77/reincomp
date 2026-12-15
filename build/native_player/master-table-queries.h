#pragma once
#include "../../game/guest.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <unordered_map>
#include <vector>
// These TableBase<T>.All consumers filter on an integer master-data key.
// Restrict their enumerator bounds before running the original LINQ predicates.
namespace master_table_queries {
extern "C" Memory *GAME_SUB(847c006c)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(827bf094)(State &,addr_t,Memory *);
extern "C" Memory *GAME_SUB(8307e034)(State &,addr_t,Memory *);
constexpr addr_t firstRow=GAME_PC(827bf158),groupRows=GAME_PC(827bf21c);
// CalculatorQuest.IsValidEventQuestTerm filters schedule rows by QuestId,
// then evaluates the date and cron rules for all matching rows.
constexpr addr_t eventQuestSchedule=GAME_PC(8273de30);
// MainStoryHierarchy.GenerateQuestAndSceneTable filters EntityMQuestScene
// by QuestId (row+0x14) for the EntityMQuest captured by its delegate in x22.
constexpr addr_t scenesForQuest=GAME_PC(8307e2a0);
static thread_local bool compareOriginal=false;
using VerifyQuery = void (*)(uint32_t);
static VerifyQuery verifyQuery=nullptr;
static std::thread::id verificationThread;
static thread_local uint64_t originalRows=0,candidateRows=0;
static thread_local bool sweepStarted=false;
static thread_local std::vector<int32_t> verifyIds;
struct Range { addr_t array; int32_t first,last; uint8_t ascending,hasValue; };
template<class T> static T read(addr_t at){T v;std::memcpy(&v,reinterpret_cast<void *>(at),sizeof(v));return v;}

struct Bounds { int32_t first=0,last=-1; };
static void setBounds(addr_t destination,Bounds bounds){
    const uint8_t hasValue=bounds.last>=bounds.first;
    std::memcpy(reinterpret_cast<void *>(destination+8),&bounds.first,sizeof(bounds.first));
    std::memcpy(reinterpret_cast<void *>(destination+12),&bounds.last,sizeof(bounds.last));
    std::memcpy(reinterpret_cast<void *>(destination+0x11),&hasValue,1);
}

// The scene table is immutable throughout this synchronous hierarchy build.
// Store only positions, and discard them when the original method returns.
struct SceneIndex {
    inline static thread_local SceneIndex *current=nullptr;
    SceneIndex *previous=current;
    addr_t array=0;
    int32_t last=-1;
    bool valid=false;
    std::unordered_map<int32_t,Bounds> byQuest;

    SceneIndex(){current=this;}
    ~SceneIndex(){current=previous;}
    SceneIndex(const SceneIndex &)=delete;
    SceneIndex &operator=(const SceneIndex &)=delete;

    void narrow(addr_t destination,const Range &view,int32_t quest){
        if(view.array!=array || view.last!=last){
            array=view.array;
            last=view.last;
            byQuest.clear();
            valid=true;
            for(size_t i=0;i<=size_t(last);++i){
                const auto row=read<addr_t>(array+0x20+sizeof(addr_t)*i);
                if(!row){valid=false;break;} // Preserve the managed predicate's exception.
                auto &bounds=byQuest[read<int32_t>(row+0x14)];
                if(bounds.last<0)bounds.first=int32_t(i);
                bounds.last=int32_t(i);
            }
        }
        if(valid){
            const auto match=byQuest.find(quest);
            setBounds(destination,match==byQuest.end()?Bounds{}:match->second);
        }
    }
};
static Memory *generateScenes(State &s,addr_t pc,Memory *memory){
    SceneIndex index;
    return GAME_SUB(8307e034)(s,pc,memory);
}

static Memory *all(State &s,addr_t pc,Memory *memory){
    const auto caller=s.gpr.x30.qword;
    const bool weaponQuery=caller==firstRow || caller==groupRows;
    const bool story=caller==scenesForQuest;
    if(!story && caller!=eventQuestSchedule && (!weaponQuery || compareOriginal))return GAME_SUB(847c006c)(s,pc,memory);
    const auto destination=s.gpr.x8.qword,closure=story?s.gpr.x22.qword:s.gpr.x19.qword;
    auto result=GAME_SUB(847c006c)(s,pc,memory);
    if(s.gpr.pc.qword!=caller || !destination || !closure)return result;
    auto view=read<Range>(destination);
    if(!view.array || !view.hasValue || !view.ascending || view.first!=0 || view.last<0)return result;
    if(story){
        const auto quest=read<addr_t>(closure+0x10);
        if(SceneIndex::current && quest)SceneIndex::current->narrow(destination,view,read<int32_t>(quest+0x10));
        return result;
    }
    const bool first=caller==firstRow;
    const auto keyObject=caller==groupRows?read<addr_t>(closure+0x18):closure;
    if(!keyObject)return result;
    const auto key=read<int32_t>(keyObject+0x10);
    int32_t left=-1,right=-1;
    const size_t count=size_t(view.last)+1;
    if(verifyQuery && first && !sweepStarted && verifyIds.empty() && std::this_thread::get_id()==verificationThread){
        for(size_t i=0;i<count;++i){
            auto row=read<addr_t>(view.array+0x20+sizeof(addr_t)*i);
            if(row)verifyIds.push_back(read<int32_t>(row+0x18));
        }
        verifyIds.push_back(-1);
        std::sort(verifyIds.begin(),verifyIds.end());
        verifyIds.erase(std::unique(verifyIds.begin(),verifyIds.end()),verifyIds.end());
    }
    for(size_t i=0;i<count;++i){
        const auto row=read<addr_t>(view.array+0x20+sizeof(addr_t)*size_t(i));
        if(!row)return result; // Keep the original predicate's null exception.
        if(read<int32_t>(row+(first?0x18:0x10))==key){
            if(left<0)left=int32_t(i);
            right=int32_t(i);
            if(first)break;
        }
    }
    view.hasValue=left>=0;
    if(verifyQuery && weaponQuery){
        originalRows+=uint64_t(view.last)+1;
        if(view.hasValue)candidateRows+=uint64_t(right-left)+1;
    }
    setBounds(destination,{view.hasValue?left:0,right});
    return result;
}

static std::vector<int32_t> values(addr_t list){
    if(!list)return {};
    const auto array=read<addr_t>(list+0x10);
    const auto count=read<int32_t>(list+0x18);
    if(count<0 || !array || size_t(count)>read<size_t>(array+0x18))std::abort();
    auto *begin=reinterpret_cast<const int32_t *>(array+0x20);
    return {begin,begin+count};
}
static Memory *verify(State &s,addr_t pc,Memory *memory){
    State initial=s;
    compareOriginal=true;
    auto result=GAME_SUB(827bf094)(s,pc,memory);
    compareOriginal=false;
    if(s.gpr.pc.qword!=initial.gpr.x30.qword)return result;
    const bool existed=s.gpr.x0.qword!=0;
    const auto expected=values(s.gpr.x0.qword);
    originalRows=candidateRows=0;
    s=initial;
    result=GAME_SUB(827bf094)(s,pc,memory);
    const bool equal=s.gpr.pc.qword==initial.gpr.x30.qword && existed==bool(s.gpr.x0.qword) && expected==values(s.gpr.x0.qword);
    static FILE *log=std::fopen("weapon-query-check.tsv","w");
    if(log){
        std::fprintf(log,"%u\t%d\t%zu\t%d\t%llu\t%llu\n",initial.gpr.x0.dword,existed,expected.size(),equal,
            (unsigned long long)originalRows,(unsigned long long)candidateRows);
        std::fflush(log);
    }
    if(!equal)std::abort();
    if(!sweepStarted && !verifyIds.empty()){
        sweepStarted=true;
        for(auto id:verifyIds)verifyQuery(uint32_t(id));
        verifyIds.clear();
    }
    return result;
}
static void install(VerifyQuery run=nullptr){
    recomp::AddGuestDirectEntry(GAME_PC(8307e034),generateScenes);
    recomp::AddGuestDirectEntry(GAME_PC(847c006c),all);
    if(run && std::getenv("REINCOMP_VERIFY_WEAPON_QUERY")){
        verifyQuery=run;
        verificationThread=std::this_thread::get_id();
        recomp::AddGuestDirectEntry(GAME_PC(827bf094),verify);
    }
}
}
