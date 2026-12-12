#pragma once
#include "../native_player/hdr-output.h"

namespace hdr {
inline const bool requested=std::getenv("REINCOMP_HDR")!=nullptr;
inline std::atomic<bool> menu{true}, bypass{};
inline std::atomic<void *> pipeline{};
inline std::atomic<Issue> issue{};
inline std::atomic<Record> record{};
}
