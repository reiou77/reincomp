#pragma once
// A hook's key is its eight-digit Global guest address. Resolve the address
// and the corresponding translated symbol together, at compile time. A JP
// hook with no reviewed mapping gives a compiler error rather than silently
// calling code at the Global address. Never remap the generated trace table.
#ifdef REINCOMP_JP
#include "jp/addresses.h"
#define REINCOMP_ENTRY(key) REINCOMP_JP_##key
#else
#define REINCOMP_ENTRY(key) key
#endif

#define REINCOMP_CONCAT_(prefix, entry, suffix) prefix##entry##suffix
#define REINCOMP_CONCAT(prefix, entry, suffix) REINCOMP_CONCAT_(prefix, entry, suffix)
#define GAME_PC(key) REINCOMP_CONCAT(0x, REINCOMP_ENTRY(key), )
#define GAME_PC64(key) REINCOMP_CONCAT(0x, REINCOMP_ENTRY(key), ULL)
#define GAME_SUB(key) REINCOMP_CONCAT(sub_, REINCOMP_ENTRY(key), )
#define GAME_WRAP(key) REINCOMP_CONCAT(__wrap_sub_, REINCOMP_ENTRY(key), )
#define GAME_REAL(key) REINCOMP_CONCAT(__real_sub_, REINCOMP_ENTRY(key), )
#define GAME_LIVENESS(key) REINCOMP_CONCAT(sub_, REINCOMP_ENTRY(key), _liveness)
