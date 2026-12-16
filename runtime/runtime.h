#pragma once
#include <atomic>
#include <cstddef>
#include <functional>
#include <map>
#include <thread>
#include <vector>

#include "remill/Arch/AArch64/Runtime/State.h"
#include "remill/Arch/Runtime/Intrinsics.h"

namespace recomp {
using Entry = Memory *(*)(State &, addr_t, Memory *);
struct Trace { addr_t address; Entry entry; };

// Providers must snapshot guest input and publish guest output through these
// APIs to participate in exclusive reservations and shared-memory ordering.
void ReadGuestMemory(void *destination, addr_t address, size_t size);
void WriteGuestMemory(addr_t address, const void *source, size_t size);
// The pinned IL2CPP reference write barrier is a single 64-bit guest store.
// Use the same scalar store and reservation tracking as translated STR Xn.
inline void WriteGuestReference(void **slot, void *value) {
  static_assert(sizeof(void *) == sizeof(uint64_t));
  __remill_write_memory_64(nullptr, reinterpret_cast<addr_t>(slot), reinterpret_cast<uintptr_t>(value));
}
// Short fault-safe native read under the shared-memory lock. No epoch changes.
// Callback may only read native memory into owned host storage; no guest/runtime
// calls, waits, guest writes or allocation. It must not reenter this protocol.
void WithGuestMemoryRead(const std::function<void()> &read);
// Allocation lifetime changes invalidate stale reservations without touching
// bytes. Providers must supply the complete known allocation range.
void InvalidateGuestMemory(addr_t address, size_t size);
// The callback executes under a non-recursive memory lock. It must only do a
// short native write; no guest callbacks, runtime access, or waits on guests.
void WithGuestMemoryWrite(addr_t address, size_t size, const std::function<void()> &write);
// Conditional native mutation under the same non-recursive memory lock.
// Prepare must return false only when no native bytes, permissions or ownership
// changed; false performs no epoch invalidation. True invalidates the nonempty
// target before commit, still under the lock. Callbacks may only issue short
// native virtual-memory operations and update already-owned scalar metadata:
// no guest/runtime reentry, C++ heap allocation, guest callbacks or guest waits.
// After destructive preparation, exceptions are not an untouched-failure claim;
// the provider must diagnose its retained native state before continuing.
bool WithGuestMemoryMutation(addr_t address, size_t size,
    const std::function<bool()> &prepare, const std::function<void()> &commit);
// Target-thread-only view, innermost first. Valid only during this execution;
// includes suspended parents of nested Runtime::Run callbacks. It does not
// enumerate roots kept solely in native provider temporaries.
std::vector<State *> CurrentExecutionFrames(State &top);
bool IsOnlyExecutionState(const State &state) noexcept;
State *CurrentExecutionState() noexcept;
// This thread's poll binding view (cooperative_poll.h PollFastView, or null),
// for --inline-poll=state sites: kept in every ExecutionContext of the thread.
void SetExecutionPollView(void *view) noexcept;
// Leave a native import and enter a non-returning guest function with X0 set.
// Its unwinder must see the original guest caller's LR and stack.
[[noreturn]] void TailCallFromHostImport(addr_t target, addr_t argument);

// Replace a guest function entry with a host bridge, like an import: the bridge
// reads arguments from State, writes results, and execution returns to X30.
// Both direct lifted calls and indirect dispatch reach it. Register all
// overrides, then call PublishGuestOverrides, before any guest code runs.
void AddGuestOverride(addr_t address, std::function<void(State &)> bridge);
// Observe a guest function entry (State as at entry), then run the original.
void AddGuestProbe(addr_t address, std::function<void(State &)> observer);
// Replaces a guest entry with a guest tail call: the callback edits State
// (arguments) and returns the guest address to continue at.
void AddGuestRedirect(addr_t address, std::function<addr_t(State &)> redirect);
// Substitute another lifted-ABI body for a guest entry (direct calls and
// dispatch alike); for host-owned wrappers that run the original themselves.
void AddGuestDirectEntry(addr_t address, Entry entry);
// Optional plugin callbacks must not displace player hooks. Return true from
// the callback to supply a result, false to continue into the original trace.
bool TryGuestInterceptor(addr_t address, std::function<bool(State &)> callback);
void PublishGuestOverrides();

// Opt-in host worker/once execution only. A request terminates its owned Runs;
// it is never a guest return, restored State, signal acknowledgment or unwind.
class Runtime;
class ThreadExitDomain {
 public:
  bool Pending() const noexcept { return requested_; }
  Memory *MemoryToken() const noexcept { return memory_; }
 private:
  friend class Runtime;
  std::thread::id owner_{};
  const Runtime *runtime_=nullptr;
  size_t active_frames_=0;
  Memory *memory_=nullptr;
  bool requested_=false;
  uint64_t value_=0;
};

class Runtime {
 public:
  Runtime() = default;
  // Cached entries can point into this Runtime's trace table or imports.
  Runtime(const Runtime &);
  Runtime(Runtime &&) noexcept;
  Runtime &operator=(const Runtime &);
  Runtime &operator=(Runtime &&) noexcept;
  ~Runtime();
  void AddTraces(const Trace *traces, size_t count);
  void AddTraces(std::vector<Trace> traces);
  void AddImport(addr_t address, std::function<void(State &)> bridge);
  Memory *Run(State &state, addr_t address, Memory *memory = nullptr);
  Memory *RunWithThreadExit(State &, addr_t, ThreadExitDomain &, Memory * = nullptr);
  bool RequestThreadExit(State &, ThreadExitDomain &, uint64_t value);
  uint64_t ConsumeThreadExit(ThreadExitDomain &);
  Memory *Dispatch(State &state, addr_t address, Memory *memory);
  bool HasGuestTrace(addr_t address) const noexcept;
 private:
  Memory *RunInDomain(State &, addr_t, Memory *, ThreadExitDomain *);
  Memory *DispatchMiss(State &, addr_t, Memory *);
  const Trace *FindTrace(addr_t address) const noexcept;
  std::vector<Trace> traces_;
  std::map<addr_t, std::function<void(State &)>> imports_;

  // Trace registration and destruction require a quiescent Runtime. Dispatch
  // can run concurrently on many threads, including on the very first call.
  friend void PublishGuestOverrides();
  using Slot = std::atomic<uintptr_t>;
  Slot *AllocateCache();
  void ReleaseCache() noexcept;
  std::atomic<Slot *> slots_{nullptr};
  unsigned slot_bits_ = 0;
  Runtime *next_cached_ = nullptr;
};
}  // namespace recomp

// Explicit call protocol for pre-inlining lifted call sites. No host exception
// represents a guest transfer. An abnormal result must be returned immediately
// by the caller before it resets a local RETURN_PC or executes more guest code.
extern "C" Memory *__bunker_guest_call(State &, addr_t argument_pc, Memory *,
                                      addr_t expected_return_pc, addr_t caller_sp,
                                      recomp::Entry direct_entry) noexcept;
extern "C" uint32_t __bunker_guest_transfer_pending(State &) noexcept;

extern "C" uint64_t __remill_aarch64_load_exclusive(State &, addr_t, uint64_t size, uint64_t acquire);
extern "C" uint32_t __remill_aarch64_store_exclusive(State &, addr_t, uint64_t value, uint64_t size, uint64_t release);
extern "C" void __remill_aarch64_clear_exclusive(State &);
extern "C" void __remill_aarch64_load_exclusive_pair(State &, addr_t, uint64_t element_size, uint64_t acquire, uint64_t *first, uint64_t *second);
extern "C" uint32_t __remill_aarch64_store_exclusive_pair(State &, addr_t, uint64_t first, uint64_t second, uint64_t element_size, uint64_t release);
