#pragma once
#include "hdr-profile.h"

namespace hdr {
#ifdef _WIN32
using Event = void (WINAPI *)(int);
void prepareSurface(HWND owner);
#else
using Event = void (*)(int);
#endif
using Issue = void (*)(Event, int);
using Record = void (*)(void *, Event, int);
void postProcess(Record record, void *command);
void afterCamera(Issue issue, bool menuScene);
void toggle();
void shutdown();
}
