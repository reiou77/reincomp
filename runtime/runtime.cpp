#ifdef _WIN32
#include <windows.h>
#endif
#include <algorithm>
#include <atomic>
#include <cfenv>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <stdexcept>

#include "runtime.h"
#include "fast_tls.h"
#include "fast_fenv.h"
#include "aarch64_fallback.h"
#include <functional>
#include <unordered_map>

namespace {
// ARM IDC is not x86's denormal-operand status bit. Instructions that flush
// an input explicitly raise IDC; ordinary subnormal inputs must not set it.
struct DenormalTag; constexpr recomp::ThreadLocalRef<int, DenormalTag> explicit_denormal{};
// See __bunker_set_fpsr_unobserved. Written before guest code runs.
bool fpsr_unobserved = false;
[[noreturn]] void fail(const char *reason, addr_t pc) {
  std::fprintf(stderr, "recomp: %s at %#llx\n", reason, static_cast<unsigned long long>(pc));
  std::abort();
}

constexpr addr_t kReservationGranule = 64;
struct Reservation {
  addr_t address = 0;
  uint64_t size = 0;
  uint128_t value = 0;
  uint64_t epoch = 0;
  bool pair = false;
  bool held = false;
};
struct GuestCallFrame {
  GuestCallFrame *previous;
  addr_t expected_pc;
  addr_t caller_sp;
  bool root;
};
struct PendingGuestTransfer {
  bool active = false;
  addr_t pc = 0;
  addr_t sp = 0;
  Memory *memory = nullptr;
};
constexpr bool kNoTerminalPending = false;
// The first fields are read and written inline by lifted call sites
// (poll_instrument --direct-calls); their offsets are fixed below.
struct ExecutionContext {
  GuestCallFrame *calls = nullptr;
  const bool *terminal_pending = &kNoTerminalPending;  // &terminal->requested_
  PendingGuestTransfer transfer{};
  bool call_protocol_used = false;
  // This thread's poll binding (PollFastView) while the context runs; read by
  // --inline-poll=state sites through State::_1 (SetExecutionPollView).
  void *poll_view = nullptr;
  State *state = nullptr;
  ExecutionContext *previous = nullptr;
  recomp::ThreadExitDomain *terminal = nullptr;
  Reservation reservation{};
  recomp::Runtime *runtime = nullptr;
};
static_assert(offsetof(GuestCallFrame, previous) == 0 && offsetof(GuestCallFrame, expected_pc) == 8 &&
              offsetof(GuestCallFrame, caller_sp) == 16 && offsetof(GuestCallFrame, root) == 24 &&
              sizeof(GuestCallFrame) == 32, "inline guest-call frame layout");
static_assert(offsetof(ExecutionContext, calls) == 0 && offsetof(ExecutionContext, terminal_pending) == 8 &&
              offsetof(ExecutionContext, transfer) == 16 && offsetof(PendingGuestTransfer, active) == 0 &&
              offsetof(ExecutionContext, call_protocol_used) == 48 && offsetof(ExecutionContext, poll_view) == 56 &&
              offsetof(ExecutionContext, state) == 64,
              "inline guest-call context layout");
// --direct-calls=state / --inline-poll=state read the running ExecutionContext
// from this unused State word (Remill padding after the GPRs).
static_assert(offsetof(State, _1) == 1064 && offsetof(State, gpr.pc) == 1056 && offsetof(State, gpr.sp) == 1040,
              "inline State context slot");
struct ExecutionTag; constexpr recomp::ThreadLocalRef<ExecutionContext *, ExecutionTag> execution{};
struct PollViewTag; constexpr recomp::ThreadLocalRef<void *, PollViewTag> current_poll_view{};

bool returns_to(const State &state, const GuestCallFrame &frame) {
  return state.gpr.pc.qword == frame.expected_pc && state.gpr.sp.qword == frame.caller_sp;
}
GuestCallFrame *matching_return(ExecutionContext &context, addr_t pc, addr_t sp) {
  for (auto *frame=context.calls; frame; frame=frame->previous)
    if (frame->expected_pc==pc && frame->caller_sp==sp) return frame;
  return nullptr;
}
Memory *finish_guest_call(ExecutionContext &context, GuestCallFrame &frame,
                          State &state, Memory *memory) {
  for (;;) {
    if (context.terminal && context.terminal->Pending()) {
      if (memory!=context.terminal->MemoryToken())
        fail("terminal thread exit changed its Memory token",state.gpr.pc.qword);
      return memory; // The caller's existing IR guard retires this native frame.
    }
    if (context.transfer.active) {
      if (state.gpr.pc.qword!=context.transfer.pc || state.gpr.sp.qword!=context.transfer.sp ||
          memory!=context.transfer.memory)
        fail("pending guest transfer State/token changed during propagation",state.gpr.pc.qword);
    } else {
      if (returns_to(state,frame)) return memory;
      context.transfer={true,state.gpr.pc.qword,state.gpr.sp.qword,memory};
    }
    auto *destination=matching_return(context,context.transfer.pc,context.transfer.sp);
    if (destination==&frame) {
      context.transfer={};
      return memory;
    }
    if (destination) return memory; // The caller's IR guard unwinds one host frame.
    if (frame.caller_sp!=context.transfer.sp) {
      if (frame.root) fail("guest transfer has no owner in this Run",context.transfer.pc);
      return memory;
    }
    const auto resume=context.transfer;
    if (!context.runtime->HasGuestTrace(resume.pc))
      fail("unselectable guest resume target",resume.pc);
    // The intervening native guest frames have already returned via their
    // guards. Dispatch only at the frame with the restored caller SP, without
    // resetting FENV, constructing a new Run, or changing architectural State.
    context.transfer={};
    memory=context.runtime->Dispatch(state,resume.pc,memory);
    if (!context.transfer.active && state.gpr.pc.qword==resume.pc && state.gpr.sp.qword==resume.sp)
      fail("guest resume returned without a continuation",resume.pc);
    // A nested rethrow may have installed a distinct pending transfer while
    // this landing body was running. The same loop handles it independently.
  }
}
// Exclusive operations and provider callbacks share this lock. Plain guest
// stores update reservation epochs atomically. The Windows slim lock spins
// briefly before parking, which suits these short sections.
class TrackingLock {
 public:
#ifdef _WIN32
  void lock() noexcept { AcquireSRWLockExclusive(&lock_); }
  void unlock() noexcept { ReleaseSRWLockExclusive(&lock_); }
  void lock_shared() noexcept { AcquireSRWLockShared(&lock_); }
  void unlock_shared() noexcept { ReleaseSRWLockShared(&lock_); }
 private:
  SRWLOCK lock_ = SRWLOCK_INIT;
#else
  void lock() { lock_.lock(); }
  void unlock() noexcept { lock_.unlock(); }
  void lock_shared() { lock(); }
  void unlock_shared() noexcept { unlock(); }
 private:
  std::mutex lock_;
#endif
};
// Each reservation granule hashes to one epoch in a fixed table. Writes bump
// the epochs of the granules they touch; a store-exclusive succeeds only if
// its granule's epoch is unchanged since the load-exclusive. Two granules that
// share a slot can only make a store-exclusive fail spuriously, which AArch64
// permits (guest code retries). Unlike per-granule heap records, this
// allocates nothing on the exclusive path. 64-bit epochs never wrap in practice.
constexpr size_t kEpochTableBits = 16;
struct MemoryTracking {
  TrackingLock lock;
  // Atomic so plain guest stores can bump them without the lock (see
  // invalidate_if_reserved). Exclusive operations still run under the lock.
  std::atomic<uint64_t> epochs[size_t(1) << kEpochTableBits] = {};
};
MemoryTracking &memory_tracking() {
  static MemoryTracking tracking;
  return tracking;
}
inline std::atomic<uint64_t> &granule_epoch_unlocked(addr_t granule) {
  return memory_tracking().epochs[size_t((granule / kReservationGranule) * UINT64_C(0x9E3779B97F4A7C15) >> (64 - kEpochTableBits))];
}
// Check a small page counter before writing epoch cache lines. A reservation
// on an audio queue should not make every unrelated renderer store update
// the epoch table. Pages that share a bucket only cause extra invalidations.
constexpr size_t kReservationPageBuckets = 1024;
constexpr unsigned kReservationPageShift = 12;
std::atomic<size_t> reserved_pages[kReservationPageBuckets]{};
std::atomic<size_t> &page_reservations(addr_t address) {
  return reserved_pages[(address >> kReservationPageShift) & (kReservationPageBuckets - 1)];
}
void check_range(addr_t address, size_t size) {
  if (size && size - 1 > std::numeric_limits<addr_t>::max() - address)
    throw std::invalid_argument("guest memory range overflows address space");
}
void invalidate_unlocked(addr_t address, size_t size) {
  if (!size) return;
  const addr_t first = address & ~(kReservationGranule - 1);
  const addr_t last = (address + size - 1) & ~(kReservationGranule - 1);
  if ((last - first) / kReservationGranule >= (size_t(1) << kEpochTableBits)) {
    for (auto &epoch : memory_tracking().epochs) epoch.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  for (addr_t granule = first;; granule += kReservationGranule) {
    granule_epoch_unlocked(granule).fetch_add(1, std::memory_order_relaxed);
    if (granule == last) break;
  }
}
void clear_reservation_unlocked(Reservation &reservation) {
  if (reservation.held) page_reservations(reservation.address).fetch_sub(1, std::memory_order_seq_cst);
  reservation = Reservation{};
}
void clear_reservation(ExecutionContext *current) {
  if (!current || !current->reservation.held) return;
  std::lock_guard<TrackingLock> lock(memory_tracking().lock);
  clear_reservation_unlocked(current->reservation);
}
ExecutionContext &exclusive_context(State &state, addr_t address, uint64_t size, bool pair = false) {
  auto *current = execution.get();
  if (!current || current->state != &state) fail("exclusive access outside active execution", address);
  if (pair ? (size != 8 && size != 16) : (size != 1 && size != 2 && size != 4 && size != 8))
    fail("unsupported exclusive access width", address);
  if (address % size) fail("unaligned exclusive access", address);
  return *current;
}

template <typename T> uint64_t exclusive_load_unlocked(addr_t address) {
  return __atomic_load_n(reinterpret_cast<const T *>(address), __ATOMIC_SEQ_CST);
}
template <typename T> bool exclusive_store_unlocked(addr_t address, uint64_t expected, uint64_t desired) {
  T previous = static_cast<T>(expected);
  return __atomic_compare_exchange_n(reinterpret_cast<T *>(address), &previous, static_cast<T>(desired),
                                     false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}
// The page's live count is raised before the value is loaded, so a concurrent
// lock-free plain store either precedes the load or observes the live
// reservation and invalidates it. Returns the granule's current epoch.
uint64_t publish_granule_unlocked(addr_t address) {
  page_reservations(address).fetch_add(1, std::memory_order_seq_cst);
  return granule_epoch_unlocked(address & ~(kReservationGranule - 1)).load(std::memory_order_seq_cst);
}
void reserve_unlocked(ExecutionContext &context, uint64_t epoch,
                      addr_t address, uint64_t size, uint128_t value, bool pair) {
  context.reservation = {address, size, value, epoch, pair, true};
}
bool reservation_current_unlocked(const Reservation &reservation) {
  return reservation.held && granule_epoch_unlocked(reservation.address & ~(kReservationGranule - 1)).load(std::memory_order_seq_cst) == reservation.epoch;
}
// Typed guest accesses compile to single moves: aligned 1/2/4/8-byte accesses
// stay single-copy atomic as on AArch64, and take no lock.
template <typename T> T load(addr_t address) {
  T value;
  std::memcpy(&value, reinterpret_cast<const void *>(address), sizeof(value));
  return value;
}
// A plain store's data is written before this runs, outside any lock, so the
// tracking lock never ordered it against a store-exclusive; it only serialized
// the epoch bump. A failed compare-and-swap leaves a reservation held, so some
// thread almost always has one and every guest store took the lock (3% of
// UnityMain). Atomic bumps keep the same semantics without it: the
// store-exclusive's compare-and-swap still fails on any changed value, and an
// epoch bump is never lost.
void invalidate_if_reserved(addr_t address, size_t size) {
  if (!size) return;
  const addr_t last = address + size - 1;
  if (!page_reservations(address).load(std::memory_order_relaxed)) {
    const addr_t first_page = address >> kReservationPageShift;
    const addr_t distance = (last >> kReservationPageShift) - first_page;
    if (!distance) return;
    // Scan each additional bucket at most once, even for a large allocation.
    const addr_t count = std::min<addr_t>(distance, kReservationPageBuckets - 1);
    addr_t i = 1;
    while (!reserved_pages[(first_page + i) & (kReservationPageBuckets - 1)].load(std::memory_order_relaxed)) {
      if (i == count) return;
      ++i;
    }
  }
#if !(defined(__x86_64__) || defined(_M_X64))
  // The x86-64 locked epoch increment already orders the data store.
  std::atomic_thread_fence(std::memory_order_seq_cst);
#endif
  invalidate_unlocked(address, size);
}
// Keep the usual scalar store a leaf on Windows. A store that reaches an
// actively reserved page takes the full range invalidation path.
__attribute__((noinline)) Memory *invalidate_store(Memory *memory, addr_t address, size_t size) {
#if !(defined(__x86_64__) || defined(_M_X64))
  std::atomic_thread_fence(std::memory_order_seq_cst);
#endif
  invalidate_unlocked(address, size);
  return memory;
}
template <typename T> Memory *store(Memory *memory, addr_t address, T value) {
  std::memcpy(reinterpret_cast<void *>(address), &value, sizeof(value));
  constexpr size_t page_size = size_t(1) << kReservationPageShift;
  static_assert(sizeof(T) <= page_size);
  if (page_reservations(address).load(std::memory_order_relaxed))
    return invalidate_store(memory, address, sizeof(T));
  if constexpr (sizeof(T) > 1) {
    if ((address & (page_size - 1)) > page_size - sizeof(T) &&
        page_reservations(address + sizeof(T) - 1).load(std::memory_order_relaxed))
      return invalidate_store(memory, address, sizeof(T));
  }
  return memory;
}
Memory *dispatch(State &state, addr_t address, Memory *memory) {
  auto *current = execution.get();
  if (!current) fail("no active runtime for indirect target", address);
  return current->runtime->Dispatch(state, address, memory);
}
inline __attribute__((always_inline)) int host_exceptions(int mask) {
  int flags = 0;
  if (mask & kFPUExceptionInvalid) flags |= FE_INVALID;
  if (mask & kFPUExceptionDivByZero) flags |= FE_DIVBYZERO;
  if (mask & kFPUExceptionOverflow) flags |= FE_OVERFLOW;
  if (mask & kFPUExceptionUnderflow) flags |= FE_UNDERFLOW;
  if (mask & kFPUExceptionPrecision) flags |= FE_INEXACT;
  return flags;
}
inline __attribute__((always_inline)) int guest_exceptions(int flags) {
  int mask = 0;
  if (flags & FE_INVALID) mask |= kFPUExceptionInvalid;
  if (flags & FE_DIVBYZERO) mask |= kFPUExceptionDivByZero;
  if (flags & FE_OVERFLOW) mask |= kFPUExceptionOverflow;
  if (flags & FE_UNDERFLOW) mask |= kFPUExceptionUnderflow;
  if (flags & FE_INEXACT) mask |= kFPUExceptionPrecision;
  return mask;
}
int host_rounding(int mode) {
  switch (mode) {
    case kFPURoundToNearestEven: return FE_TONEAREST;
    case kFPURoundUpInf: return FE_UPWARD;
    case kFPURoundDownNegInf: return FE_DOWNWARD;
    case kFPURoundToZero: return FE_TOWARDZERO;
    default: fail("invalid guest floating-point rounding mode", mode);
  }
}
}  // namespace

void recomp::ReadGuestMemory(void *destination, addr_t address, size_t size) {
  check_range(address, size);
  if (!size) return;
  std::memmove(destination, reinterpret_cast<const void *>(address), size);
}
void recomp::WithGuestMemoryRead(const std::function<void()> &read) {
  std::lock_guard<TrackingLock> lock(memory_tracking().lock);
  read();
}
void recomp::WriteGuestMemory(addr_t address, const void *source, size_t size) {
  check_range(address, size);
  if (!size) return;
  std::memmove(reinterpret_cast<void *>(address), source, size);
  invalidate_if_reserved(address, size);
}
void recomp::WithGuestMemoryWrite(addr_t address, size_t size, const std::function<void()> &write) {
  check_range(address, size);
  std::lock_guard<TrackingLock> lock(memory_tracking().lock);
  // Invalidate before invoking the write, including its partial effects if it
  // throws. The callback must not reenter this non-recursive memory protocol.
  // The lock also prevents a new reservation from being published between
  // the page check and the completion of the callback.
  invalidate_if_reserved(address, size);
  write();
}
bool recomp::WithGuestMemoryMutation(addr_t address, size_t size,
    const std::function<bool()> &prepare, const std::function<void()> &commit) {
  if (!size || !prepare || !commit) throw std::invalid_argument("guest memory mutation requires a nonempty range and native callbacks");
  check_range(address, size);
  std::lock_guard<TrackingLock> lock(memory_tracking().lock);
  if (!prepare()) return false;
  invalidate_unlocked(address, size);
  commit();
  return true;
}
void recomp::InvalidateGuestMemory(addr_t address, size_t size) {
  check_range(address, size);
  std::lock_guard<TrackingLock> lock(memory_tracking().lock);
  invalidate_unlocked(address, size);
}

void recomp::Runtime::AddImport(addr_t address, std::function<void(State &)> bridge) {
  if (!bridge || HasGuestTrace(address) || !imports_.emplace(address, std::move(bridge)).second)
    throw std::invalid_argument("duplicate or invalid guest import");
}
std::vector<State *> recomp::CurrentExecutionFrames(State &top) {
  if (!execution || execution->state != &top)
    throw std::invalid_argument("execution frames requested outside current target State");
  std::vector<State *> frames;
  for (ExecutionContext *frame = execution; frame; frame = frame->previous) frames.push_back(frame->state);
  return frames;
}
bool recomp::IsOnlyExecutionState(const State &state) noexcept {
  const auto *frame = execution.get();
  return frame && frame->state == &state && !frame->previous;
}
State *recomp::CurrentExecutionState() noexcept { return execution ? execution->state : nullptr; }
void recomp::SetExecutionPollView(void *view) noexcept {
  current_poll_view = view;
  for (ExecutionContext *frame = execution; frame; frame = frame->previous) frame->poll_view = view;
}
Memory *recomp::Runtime::Run(State &state, addr_t address, Memory *memory) {
  return RunInDomain(state,address,memory,nullptr);
}
Memory *recomp::Runtime::RunWithThreadExit(State &state,addr_t address,ThreadExitDomain &domain,Memory *memory) {
  return RunInDomain(state,address,memory,&domain);
}
bool recomp::Runtime::RequestThreadExit(State &state,ThreadExitDomain &domain,uint64_t value) {
  auto *current = execution.get();
  if (!current || current->runtime!=this || current->state!=&state || current->terminal!=&domain)
    return false;
  if (domain.owner_!=std::this_thread::get_id() || domain.runtime_!=this || domain.requested_)
    throw std::logic_error("terminal thread exit has a foreign or pending domain");
  size_t count=0;
  for (ExecutionContext *frame=current;frame;frame=frame->previous) {
    if (frame->terminal!=&domain || !frame->call_protocol_used || frame->transfer.active ||
        !frame->calls || frame->calls->root || frame->calls->expected_pc!=frame->state->gpr.x30.qword ||
        frame->calls->caller_sp!=frame->state->gpr.sp.qword)
      return false; // Never grant a capability across an ordinary/opaque Run.
    ++count;
  }
  if (!count || count!=domain.active_frames_)
    throw std::logic_error("terminal thread exit domain frame ownership differs");
  domain.value_=value;domain.requested_=true;return true;
}
uint64_t recomp::Runtime::ConsumeThreadExit(ThreadExitDomain &domain) {
  if (execution || domain.active_frames_ || !domain.requested_ || domain.owner_!=std::this_thread::get_id() || domain.runtime_!=this)
    throw std::logic_error("terminal thread exit consumed before actual Runtime retirement");
  const auto value=domain.value_;domain.value_=0;domain.memory_=nullptr;domain.requested_=false;return value;
}
Memory *recomp::Runtime::RunInDomain(State &state,addr_t address,Memory *memory,ThreadExitDomain *terminal) {
  auto *previous = execution.get();
  for (ExecutionContext *frame=previous;frame;frame=frame->previous)
    if (frame->terminal && frame->terminal->Pending())
      throw std::logic_error("new Runtime Run entered during terminal thread exit propagation");
  clear_reservation(previous);
  if (terminal) {
    if (terminal->requested_ || (terminal->owner_!=std::thread::id{} && terminal->owner_!=std::this_thread::get_id()) ||
        (terminal->runtime_ && terminal->runtime_!=this) ||
        (terminal->active_frames_ && terminal->memory_!=memory))
      throw std::logic_error("terminal worker Run has a pending/foreign domain or different Memory token");
    if (!terminal->active_frames_) {terminal->owner_=std::this_thread::get_id();terminal->runtime_=this;terminal->memory_=memory;}
    ++terminal->active_frames_;
  }
  ExecutionContext context{};
  context.state=&state;
  context.runtime=this;
  context.previous=previous;
  context.terminal=terminal;
  context.poll_view=current_poll_view;
  if (terminal) context.terminal_pending=&terminal->requested_;
  GuestCallFrame root_call{nullptr,state.gpr.x30.qword,state.gpr.sp.qword,true};
  context.calls=&root_call;
  struct Scope {
    ExecutionContext &current;
    int denormal;
    recomp::fpenv::Saved environment;
    ThreadExitDomain *terminal;
    State &state;
    uint64_t previous_context;  // State::_1: a nested Run can share the State
    Scope(ExecutionContext &ctx, ThreadExitDomain *t, State &s) : current(ctx), denormal(explicit_denormal), environment(recomp::fpenv::Save()), terminal(t),
        state(s), previous_context(s._1) {}
    ~Scope() {
      clear_reservation(&current);
      state._1 = previous_context;
      execution = current.previous;
      explicit_denormal = denormal;
      recomp::fpenv::Restore(environment);
      if (terminal) --terminal->active_frames_;
    }
  } scope(context, terminal, state);
  execution = &context;
  state._1 = reinterpret_cast<uintptr_t>(&context);
  recomp::fpenv::Clear(FE_ALL_EXCEPT);
  explicit_denormal = 0;
  recomp::fpenv::SetRound(host_rounding(state.fpcr.rmode));
  auto *result=Dispatch(state,address,memory);
  if (context.transfer.active || context.call_protocol_used || (terminal && terminal->Pending()))
    result=finish_guest_call(context,root_call,state,result);
  return result;
}
const recomp::Trace *recomp::Runtime::FindTrace(addr_t address) const noexcept {
  auto found = std::lower_bound(traces_.begin(), traces_.end(), address,
      [](const Trace &t, addr_t pc) { return t.address < pc; });
  return found != traces_.end() && found->address == address ? &*found : nullptr;
}
bool recomp::Runtime::HasGuestTrace(addr_t address) const noexcept {
  return FindTrace(address) != nullptr;
}
namespace {
// Direct-mapped, lock-free caches in front of the trace table and import map,
// one per dispatching Runtime (both the main and bridge Runtimes dispatch).
// Common traces fit their guest PC and native entry in one atomic slot.
// Other traces and imports use pointers into their owning tables. Each form
// validates the full guest address, so a racing overwrite only misses.
using ImportNode = const std::pair<const addr_t, std::function<void(State &)>>;
// Only hook publication needs to visit other caches. The hot path reads
// its own slots directly without searching a process-wide owner table.
recomp::Runtime *cached_runtimes = nullptr;
std::mutex dispatch_cache_claims;
static_assert(alignof(recomp::Trace) >= 4 && alignof(ImportNode) >= 4);
constexpr uintptr_t kCompactTrace = 2;
uintptr_t trace_entry_base() {
  return reinterpret_cast<uintptr_t>(&cached_runtimes) - UINT32_C(0x80000000);
}
uintptr_t trace_cache_value(const recomp::Trace &trace) {
  if constexpr (sizeof(uintptr_t) == 8) {
    // AArch64 instructions are four-byte aligned. The two unused PC bits
    // distinguish this encoding from the aligned node pointer and import tag.
    const uintptr_t offset = reinterpret_cast<uintptr_t>(trace.entry) - trace_entry_base();
    if (trace.address <= UINT32_MAX && !(trace.address & 3) && offset <= UINT32_MAX)
      return (uint64_t(offset) << 32) | trace.address | kCompactTrace;
  }
  return reinterpret_cast<uintptr_t>(&trace);
}
inline size_t dispatch_slot(addr_t address, unsigned bits) {
  return size_t((address >> 2) * UINT64_C(0x9E3779B97F4A7C15) >> (64 - bits));
}
}  // namespace
recomp::Runtime::Slot *recomp::Runtime::AllocateCache() {
  std::lock_guard lock(dispatch_cache_claims);
  if (auto *existing = slots_.load(std::memory_order_relaxed)) return existing;
  // A 3D frame dispatches to tens of thousands of distinct targets.
  // Use 8 MiB for the main trace set and 32 KiB for small bridge sets.
  slot_bits_ = traces_.size() >= 65536 ? 20 : 12;
  const size_t count = size_t(1) << slot_bits_;
  auto *slots = new Slot[count];
  for (size_t i = 0; i < count; ++i) slots[i].store(0, std::memory_order_relaxed);
  next_cached_ = cached_runtimes;
  cached_runtimes = this;
  slots_.store(slots, std::memory_order_release);
  return slots;
}
void recomp::Runtime::ReleaseCache() noexcept {
  auto *slots = slots_.load(std::memory_order_relaxed);
  if (!slots) return;
  {
    std::lock_guard lock(dispatch_cache_claims);
    auto **link = &cached_runtimes;
    while (*link != this) link = &(*link)->next_cached_;
    *link = next_cached_;
    next_cached_ = nullptr;
    slots_.store(nullptr, std::memory_order_relaxed);
  }
  delete[] slots;
}
void recomp::Runtime::AddTraces(const Trace *traces, size_t count) {
  if (!count) return;
  if (!traces) throw std::invalid_argument("missing guest traces");
  AddTraces(std::vector<Trace>(traces, traces + count));
}
void recomp::Runtime::AddTraces(std::vector<Trace> traces) {
  if (traces.empty()) return;
  // The player installs ~600k generated entries at once, normally in PC order.
  // Take ownership of that buffer instead of allocating one tree node per PC.
  auto before = [](const Trace &a, const Trace &b) { return a.address < b.address; };
  if (!std::is_sorted(traces.begin(), traces.end(), before))
    std::sort(traces.begin(), traces.end(), before);
  if (!traces_.empty()) {
    std::vector<Trace> combined;
    combined.reserve(traces_.size() + traces.size());
    std::merge(traces_.begin(), traces_.end(), traces.begin(), traces.end(),
               std::back_inserter(combined), before);
    traces.swap(combined);
  }
  for (size_t i = 0; i < traces.size(); ++i) {
    const auto &t = traces[i];
    if (!t.entry || (i && traces[i-1].address == t.address) || imports_.count(t.address))
      throw std::invalid_argument("duplicate or invalid guest trace");
  }
  // Registration is single-threaded. Clear any pointers warmed between batches.
  ReleaseCache();
  traces_.swap(traces);
}
recomp::Runtime::Runtime(const Runtime &other) : traces_(other.traces_), imports_(other.imports_) {}
recomp::Runtime::Runtime(Runtime &&other) noexcept : traces_(std::move(other.traces_)), imports_(std::move(other.imports_)) {
  other.ReleaseCache();
}
recomp::Runtime &recomp::Runtime::operator=(const Runtime &other) {
  if (this != &other) { ReleaseCache(); traces_ = other.traces_; imports_ = other.imports_; }
  return *this;
}
recomp::Runtime &recomp::Runtime::operator=(Runtime &&other) noexcept {
  if (this != &other) {
    ReleaseCache(); other.ReleaseCache();
    traces_ = std::move(other.traces_); imports_ = std::move(other.imports_);
  }
  return *this;
}
recomp::Runtime::~Runtime() { ReleaseCache(); }
namespace {
// Host replacements for guest function entries (see recomp::AddGuestOverride).
// Registered before guest execution starts and never removed, so lookups need
// no lock once the flag is published.
std::atomic<bool> guest_overrides_active{false};
// A probe observes the entry and then runs the original trace; an override
// replaces it; a redirect edits State and continues at the guest address it
// returns (a guest tail call, the caller's LR is kept).
// A direct entry substitutes another lifted body for the trace (both direct
// lifted calls and dispatch reach it, through the same guest-call protocol).
struct GuestHook {
  std::function<void(State &)> bridge;
  bool probe;
  std::function<addr_t(State &)> redirect;
  recomp::Entry direct = nullptr;
  std::function<bool(State &)> intercept;
};
std::unordered_map<addr_t, GuestHook> &guest_overrides() {
  static std::unordered_map<addr_t, GuestHook> map;
  return map;
}
std::mutex guest_override_registration;
// Every lifted call checks for an override, so a 64Ki-bit (8 KiB) filter keyed
// by the instruction index keeps the common miss to two loads; it is sized so
// a few hundred probes/overrides rarely alias a hot function into the map lookup.
constexpr size_t kOverrideFilterBits = 65536;
}  // namespace
// Read inline by lifted direct-call sites (poll_instrument --direct-calls).
#ifdef _WIN32
extern "C" uint64_t __bunker_guest_override_filter[kOverrideFilterBits / 64];
#else
// Lifted -fPIC code reads it PC-relative: it must not be preemptible.
extern "C" __attribute__((visibility("hidden"))) uint64_t __bunker_guest_override_filter[kOverrideFilterBits / 64];
#endif
uint64_t __bunker_guest_override_filter[kOverrideFilterBits / 64];
namespace {
uint64_t (&guest_override_filter)[kOverrideFilterBits / 64] = __bunker_guest_override_filter;
inline size_t override_filter_bit(addr_t address) { return size_t(address >> 2) & (kOverrideFilterBits - 1); }
// The filter test is inline at every call site; the map lookup is not.
__attribute__((noinline)) const GuestHook *find_guest_override_slow(addr_t address) {
  auto &map = guest_overrides();
  auto found = map.find(address);
  return found == map.end() ? nullptr : &found->second;
}
inline const GuestHook *find_guest_override(addr_t address) {
  if (!guest_overrides_active.load(std::memory_order_acquire)) return nullptr;
  const auto bit = override_filter_bit(address);
  if (!(guest_override_filter[bit / 64] >> (bit % 64) & 1)) return nullptr;
  return find_guest_override_slow(address);
}
struct ImportTailCall { addr_t target, argument; };
addr_t run_host_import(State &state, const std::function<void(State &)> &bridge) {
  // A nested Run restores this context before returning or unwinding.
  struct ImportReservationScope {
    ExecutionContext *current = execution.get();
    ImportReservationScope() { clear_reservation(current); }
    ~ImportReservationScope() { clear_reservation(current); }
  } import_reservation_scope;
  // Guest instructions have already accumulated their flags in State. A
  // guest MSR FPSR may have cleared those flags since the last host FP op.
  // Attribute only exceptions from this import to the guest call.
  recomp::fpenv::Clear(FE_ALL_EXCEPT);
  if (explicit_denormal) explicit_denormal = 0;
  addr_t tailTarget = 0;
  try {
    bridge(state);
  } catch (const ImportTailCall &call) {
    state.gpr.x0.qword = call.argument;
    tailTarget = call.target;
  }
  const int raised = recomp::fpenv::Test(FE_ALL_EXCEPT);
  const int denormal = explicit_denormal;
  if (raised || denormal) {
    const int mask = guest_exceptions(raised) | denormal;
    state.sr.ioc |= (mask & kFPUExceptionInvalid) != 0;
    state.sr.dzc |= (mask & kFPUExceptionDivByZero) != 0;
    state.sr.ofc |= (mask & kFPUExceptionOverflow) != 0;
    state.sr.ufc |= (mask & kFPUExceptionUnderflow) != 0;
    state.sr.ixc |= (mask & kFPUExceptionPrecision) != 0;
    state.sr.idc |= (mask & kFPUExceptionDenormal) != 0;
  }
  return tailTarget;
}
Memory *invoke_host_bridge(recomp::Runtime &runtime, State &state, const std::function<void(State &)> &bridge, Memory *memory) {
  if (const auto target = run_host_import(state, bridge)) {
    state.gpr.pc.qword = target;
    return runtime.Dispatch(state, target, memory);
  }
  state.gpr.pc.qword = state.gpr.x30.qword;
  return memory;
}
}  // namespace
[[noreturn]] void recomp::TailCallFromHostImport(addr_t target, addr_t argument) {
  if (!target) fail("missing import tail-call target", target);
  throw ImportTailCall{target, argument};
}
static void add_guest_hook(addr_t address, std::function<void(State &)> bridge, bool probe,
                           std::function<addr_t(State &)> redirect = {}, recomp::Entry direct = nullptr) {
  if (!bridge && !redirect && !direct) fail("guest override requires a bridge", address);
  std::lock_guard lock(guest_override_registration);
  if (guest_overrides_active.load(std::memory_order_relaxed))
    fail("guest overrides must be registered before guest execution", address);
  if (!guest_overrides().emplace(address, GuestHook{std::move(bridge), probe, std::move(redirect), direct, {}}).second) fail("duplicate guest override", address);
  const auto bit = override_filter_bit(address);
  guest_override_filter[bit / 64] |= uint64_t(1) << (bit % 64);
}
void recomp::AddGuestOverride(addr_t address, std::function<void(State &)> bridge) {
  add_guest_hook(address, std::move(bridge), false);
}
void recomp::AddGuestProbe(addr_t address, std::function<void(State &)> observer) {
  add_guest_hook(address, std::move(observer), true);
}
void recomp::AddGuestRedirect(addr_t address, std::function<addr_t(State &)> redirect) {
  if (!redirect) fail("guest redirect requires a callback", address);
  add_guest_hook(address, {}, false, std::move(redirect));
}
void recomp::AddGuestDirectEntry(addr_t address, Entry entry) {
  if (!entry) fail("guest direct entry requires an entry", address);
  add_guest_hook(address, {}, false, {}, entry);
}
bool recomp::TryGuestInterceptor(addr_t address, std::function<bool(State &)> callback) {
  std::lock_guard lock(guest_override_registration);
  if (!callback || guest_overrides_active.load(std::memory_order_relaxed) ||
      !guest_overrides().emplace(address, GuestHook{{}, false, {}, nullptr, std::move(callback)}).second) return false;
  const auto bit = override_filter_bit(address);
  guest_override_filter[bit / 64] |= uint64_t(1) << (bit % 64);
  return true;
}
void recomp::PublishGuestOverrides() {
  std::lock_guard lock(guest_override_registration);
  if (guest_overrides().empty() || guest_overrides_active.load(std::memory_order_relaxed)) return;
  // Hooks are published once, before guest execution. Discard any entries
  // warmed during setup so a hit can never bypass a published hook.
  std::lock_guard caches(dispatch_cache_claims);
  for (auto *runtime = cached_runtimes; runtime; runtime = runtime->next_cached_) {
    auto *slots = runtime->slots_.load(std::memory_order_relaxed);
    for (const auto &hook : guest_overrides())
      slots[dispatch_slot(hook.first, runtime->slot_bits_)].store(0, std::memory_order_relaxed);
  }
  guest_overrides_active.store(true, std::memory_order_release);
}
Memory *recomp::Runtime::Dispatch(State &state, addr_t address, Memory *memory) {
  if (auto *slots = slots_.load(std::memory_order_acquire)) {
    if (const uintptr_t hit = slots[dispatch_slot(address, slot_bits_)].load(std::memory_order_acquire)) {
      if (hit & kCompactTrace) {
        if ((uint32_t(hit) & ~uint32_t(3)) == address) {
          const auto entry = reinterpret_cast<Entry>(trace_entry_base() + (uint64_t(hit) >> 32));
          return entry(state, address, memory);
        }
      } else if (hit & 1) {
        auto *node = reinterpret_cast<ImportNode *>(hit & ~uintptr_t(1));
        if (node->first == address) return invoke_host_bridge(*this, state, node->second, memory);
      } else if (auto *node = reinterpret_cast<const Trace *>(hit); node->address == address) {
        return node->entry(state, address, memory);
      }
    }
  }
  return DispatchMiss(state, address, memory);
}
Memory *recomp::Runtime::DispatchMiss(State &state, addr_t address, Memory *memory) {
  // Cache only unhooked targets. In particular a probe must observe every
  // invocation, including when its original target is a host import.
  std::atomic<uintptr_t> *slot = nullptr;
  if (auto *hook = find_guest_override(address)) {
    if (hook->direct) return hook->direct(state, address, memory);
    if (hook->redirect) {
      const addr_t target = hook->redirect(state);
      if (target == address) fail("guest redirect to itself", address);
      state.gpr.pc.qword = target;
      return Dispatch(state, target, memory);
    }
    if (hook->intercept) {
      if (hook->intercept(state)) {
        state.gpr.pc.qword = state.gpr.x30.qword;
        return memory;
      }
    } else {
      if (!hook->probe) return invoke_host_bridge(*this, state, hook->bridge, memory);
      hook->bridge(state);
    }
  } else {
    auto *slots = slots_.load(std::memory_order_acquire);
    if (!slots) slots = AllocateCache();
    slot = &slots[dispatch_slot(address, slot_bits_)];
  }
  if (auto *found = FindTrace(address)) {
    if (slot) slot->store(trace_cache_value(*found), std::memory_order_release);
    return found->entry(state, address, memory);
  }
  if (auto found = imports_.find(address); found != imports_.end()) {
    if (slot) slot->store(reinterpret_cast<uintptr_t>(&*found) | 1, std::memory_order_release);
    return invoke_host_bridge(*this, state, found->second, memory);
  }
  std::fprintf(stderr, "recomp: unresolved indirect context target=%#llx StatePC=%#llx LR=%#llx SP=%#llx\n", static_cast<unsigned long long>(address), static_cast<unsigned long long>(state.gpr.pc.qword), static_cast<unsigned long long>(state.gpr.x30.qword), static_cast<unsigned long long>(state.gpr.sp.qword));
  fail("unresolved indirect target", address);
}

extern "C" Memory *__bunker_guest_call(State &state,addr_t target,Memory *memory,
                                      addr_t expected_pc,addr_t caller_sp,
                                      recomp::Entry direct_entry) noexcept {
  auto *const current=execution.get();
  if (!current || current->state!=&state)
    fail("guest call outside its active Run/State",target);
  auto &context=*current;
  if (context.transfer.active || state.gpr.sp.qword!=caller_sp)
    fail("guest call entered with pending transfer or wrong captured SP",target);
  context.call_protocol_used=true;
  GuestCallFrame frame{context.calls,expected_pc,caller_sp,false};
  context.calls=&frame;
  struct Unlink {
    ExecutionContext &context;GuestCallFrame *previous;
    ~Unlink(){context.calls=previous;}
  } unlink{context,frame.previous};
  try {
    // A direct call to an overridden entry must reach the host replacement;
    // a direct-entry substitution replaces the lifted body directly.
    if(direct_entry)if(auto *hook=find_guest_override(target))direct_entry=hook->direct;
    auto *result=direct_entry?direct_entry(state,target,memory):context.runtime->Dispatch(state,target,memory);
    // Ordinary return to this frame: exactly finish_guest_call's first exit.
    if (!*context.terminal_pending && !context.transfer.active && returns_to(state,frame)) return result;
    return finish_guest_call(context,frame,state,result);
  } catch (const std::exception &error) {
    std::fprintf(stderr,"recomp: native exception at explicit guest-call boundary: %s\n",error.what());
    fail("native exception cannot cross lifted nounwind call",target);
  } catch (...) {
    fail("unknown native exception cannot cross lifted nounwind call",target);
  }
}
// Slow half of an inline direct call (poll_instrument --direct-calls): the
// site linked `frame` around a direct call to the lifted callee, unlinked it,
// and saw a pending transfer or a return elsewhere. Relink the same frame and
// finish exactly as __bunker_guest_call would have.
extern "C" Memory *__bunker_guest_call_finish(State &state,Memory *memory,void *raw_frame) noexcept {
  auto *const current=execution.get();
  if (!current || current->state!=&state)
    fail("inline guest call finished outside its active Run/State",state.gpr.pc.qword);
  auto &frame=*static_cast<GuestCallFrame *>(raw_frame);
  if (current->calls!=frame.previous || frame.root)
    fail("inline guest call frame is not the innermost call",frame.expected_pc);
  auto &context=*current;
  context.call_protocol_used=true;
  context.calls=&frame;
  struct Unlink {
    ExecutionContext &context;GuestCallFrame *previous;
    ~Unlink(){context.calls=previous;}
  } unlink{context,frame.previous};
  try {
    return finish_guest_call(context,frame,state,memory);
  } catch (...) {
    fail("native exception cannot cross lifted nounwind call",frame.expected_pc);
  }
}
#ifdef _WIN32
// TEB byte offset of this thread's ExecutionContext pointer for inline call
// sites; 0 keeps every site on __bunker_guest_call.
extern "C" uint64_t __bunker_exec_tls_offset;
uint64_t __bunker_exec_tls_offset = [] {
  const auto index = execution.slot().index();
  return index < 64 ? uint64_t(0x1480 + index * 8) : uint64_t(0);
}();
#endif
extern "C" uint32_t __bunker_guest_transfer_pending(State &state) noexcept {
  auto *const current=execution.get();
  if (!current || current->state!=&state)
    fail("guest transfer query outside its active Run/State",state.gpr.pc.qword);
  return current->transfer.active || *current->terminal_pending ? 1U : 0U;
}

extern "C" {
uint64_t __remill_aarch64_load_exclusive(State &state, addr_t address, uint64_t size, uint64_t) {
  auto &context = exclusive_context(state, address, size);
  // Loads publish into their own execution context. The shared page counters
  // are atomic, and the read lock excludes provider writes and store-exclusive.
  std::shared_lock<TrackingLock> lock(memory_tracking().lock);
  clear_reservation_unlocked(context.reservation);
  const auto epoch = publish_granule_unlocked(address);
  uint64_t value = 0;
  switch (size) {
    case 1: value = exclusive_load_unlocked<uint8_t>(address); break;
    case 2: value = exclusive_load_unlocked<uint16_t>(address); break;
    case 4: value = exclusive_load_unlocked<uint32_t>(address); break;
    case 8: value = exclusive_load_unlocked<uint64_t>(address); break;
  }
  reserve_unlocked(context, epoch, address, size, value, false);
  return value;
}
uint32_t __remill_aarch64_store_exclusive(State &state, addr_t address, uint64_t value, uint64_t size, uint64_t) {
  auto &context = exclusive_context(state, address, size);
  std::lock_guard<TrackingLock> lock(memory_tracking().lock);
  const auto &reservation = context.reservation;
  bool success = !reservation.pair && reservation.address == address && reservation.size == size &&
                 reservation_current_unlocked(reservation);
  if (success) {
    switch (size) {
      case 1: success = exclusive_store_unlocked<uint8_t>(address, static_cast<uint64_t>(reservation.value), value); break;
      case 2: success = exclusive_store_unlocked<uint16_t>(address, static_cast<uint64_t>(reservation.value), value); break;
      case 4: success = exclusive_store_unlocked<uint32_t>(address, static_cast<uint64_t>(reservation.value), value); break;
      case 8: success = exclusive_store_unlocked<uint64_t>(address, static_cast<uint64_t>(reservation.value), value); break;
    }
    if (success) invalidate_unlocked(address, size);
  }
  clear_reservation_unlocked(context.reservation);
  return success ? 0 : 1;
}
void __remill_aarch64_clear_exclusive(State &state) {
  auto *current = execution.get();
  if (!current || current->state != &state) fail("clear exclusive outside active execution", state.gpr.pc.qword);
  clear_reservation(current);
}
void __remill_aarch64_load_exclusive_pair(State &state, addr_t address, uint64_t element_size, uint64_t,
                                         uint64_t *first, uint64_t *second) {
  if (element_size != 4 && element_size != 8) fail("unsupported exclusive pair element width", address);
  if (!first || !second) fail("invalid exclusive pair output", address);
  auto &context = exclusive_context(state, address, element_size * 2, true);
  std::shared_lock<TrackingLock> lock(memory_tracking().lock);
  clear_reservation_unlocked(context.reservation);
  const auto epoch = publish_granule_unlocked(address);
  uint128_t value = 0;
  if (element_size == 4) value = exclusive_load_unlocked<uint64_t>(address);
  else __atomic_load(reinterpret_cast<const uint128_t *>(address), &value, __ATOMIC_SEQ_CST);
  reserve_unlocked(context, epoch, address, element_size * 2, value, true);
  const unsigned bits = element_size * 8;
  const uint64_t mask = element_size == 4 ? UINT64_C(0xffffffff) : ~UINT64_C(0);
  *first = static_cast<uint64_t>(value) & mask;
  *second = static_cast<uint64_t>(value >> bits) & mask;
}
uint32_t __remill_aarch64_store_exclusive_pair(State &state, addr_t address, uint64_t first, uint64_t second,
                                              uint64_t element_size, uint64_t) {
  if (element_size != 4 && element_size != 8) fail("unsupported exclusive pair element width", address);
  auto &context = exclusive_context(state, address, element_size * 2, true);
  std::lock_guard<TrackingLock> lock(memory_tracking().lock);
  const auto &reservation = context.reservation;
  bool success = reservation.pair && reservation.address == address &&
                 reservation.size == element_size * 2 && reservation_current_unlocked(reservation);
  if (success) {
    if (element_size == 4) {
      const uint64_t desired = uint64_t(static_cast<uint32_t>(first)) | (uint64_t(static_cast<uint32_t>(second)) << 32);
      success = exclusive_store_unlocked<uint64_t>(address, static_cast<uint64_t>(reservation.value), desired);
    } else {
      uint128_t expected = reservation.value;
      uint128_t desired = uint128_t(first) | (uint128_t(second) << 64);
      success = __atomic_compare_exchange(reinterpret_cast<uint128_t *>(address), &expected, &desired,
                                          false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    }
    if (success) invalidate_unlocked(address, element_size * 2);
  }
  clear_reservation_unlocked(context.reservation);
  return success ? 0 : 1;
}
// Opt-in for programs whose guest code never reads or writes FPSR (no
// MRS/MSR FPSR anywhere in translated text). Remill only ORs per-operation
// exception results into the sticky State.sr bits and never derives a value
// from them, so the per-operation MXCSR clear is skipped: the test then
// reports the accumulated host flags, a superset that nothing observes.
// Import bridges still attribute exceptions exactly (they clear around the
// host call). Set once before any guest code runs.
extern "C" void __bunker_set_fpsr_unobserved(bool value) noexcept { fpsr_unobserved = value; }
int32_t __remill_fpu_exception_test(int32_t mask) {
  return (guest_exceptions(recomp::fpenv::Test(FE_ALL_EXCEPT)) | explicit_denormal) & mask;
}
void __remill_fpu_exception_clear(int32_t mask) {
  // Called around nearly every lifted FP instruction. LDMXCSR is costly and
  // the result only feeds sticky FPSR bits, so skip it when FPSR is unobserved.
  if (fpsr_unobserved) return;
  // Write the thread-local only when the explicit denormal flag changes.
  recomp::fpenv::Clear(host_exceptions(mask));
  const int denormal = explicit_denormal;
  if (denormal & mask) explicit_denormal = denormal & ~mask;
}
void __remill_fpu_exception_raise(int32_t mask) {
  recomp::fpenv::Raise(host_exceptions(mask));
  explicit_denormal |= mask & kFPUExceptionDenormal;
}
void __remill_fpu_set_rounding(int32_t mode) { recomp::fpenv::SetRound(host_rounding(mode)); }
int32_t __remill_fpu_get_rounding() {
  switch (recomp::fpenv::GetRound()) {
    case FE_TONEAREST: return kFPURoundToNearestEven;
    case FE_UPWARD: return kFPURoundUpInf;
    case FE_DOWNWARD: return kFPURoundDownNegInf;
    case FE_TOWARDZERO: return kFPURoundToZero;
    default: fail("invalid host floating-point rounding mode", 0);
  }
}
#define MEMORY(bits, type) \
type __remill_read_memory_##bits(Memory *, addr_t a) { return load<type>(a); } \
Memory *__remill_write_memory_##bits(Memory *m, addr_t a, type v) { return store(m, a, v); }
MEMORY(8, uint8_t)
MEMORY(16, uint16_t)
MEMORY(32, uint32_t)
MEMORY(64, uint64_t)
MEMORY(f32, float32_t)
MEMORY(f64, float64_t)
#undef MEMORY
Memory *__remill_read_memory_f80(Memory *m, addr_t a, float80_t &value) { value = load<float80_t>(a); return m; }
float128_t __remill_read_memory_f128(Memory *, addr_t a) { return load<float128_t>(a); }
Memory *__remill_write_memory_f80(Memory *m, addr_t a, const float80_t &v) { return store(m, a, v); }
Memory *__remill_write_memory_f128(Memory *m, addr_t a, float128_t v) { return store(m, a, v); }

uint8_t __remill_undefined_8() { return 0; }
uint16_t __remill_undefined_16() { return 0; }
uint32_t __remill_undefined_32() { return 0; }
uint64_t __remill_undefined_64() { return 0; }
float32_t __remill_undefined_f32() { return 0; }
float64_t __remill_undefined_f64() { return 0; }
bool __remill_flag_computation_zero(bool r, ...) { return r; }
bool __remill_flag_computation_sign(bool r, ...) { return r; }
bool __remill_flag_computation_overflow(bool r, ...) { return r; }
bool __remill_flag_computation_carry(bool r, ...) { return r; }
#define COMPARE(name) bool __remill_compare_##name(bool r) { return r; }
COMPARE(eq) COMPARE(neq) COMPARE(sle) COMPARE(slt) COMPARE(sge) COMPARE(sgt)
COMPARE(ule) COMPARE(ult) COMPARE(uge) COMPARE(ugt)
#undef COMPARE

// Lifted error blocks report the instruction after the unsupported one. Known
// encodings are emulated on State and execution resumes at the next
// instruction, which is lifted as its own trace head.
Memory *__remill_error(State &s, addr_t pc, Memory *m) {
  uint32_t word = 0;
  std::memcpy(&word, reinterpret_cast<const void *>(pc - 4), sizeof(word));
  if (recomp::aarch64_fallback::Emulate(s, word)) {
    s.gpr.pc.qword = pc;
    return dispatch(s, pc, m);
  }
  std::fprintf(stderr, "recomp: unsupported instruction %08x at %#llx\n", word, static_cast<unsigned long long>(pc - 4));
  fail("unliftable instruction", pc);
}
Memory *__remill_missing_block(State &, addr_t pc, Memory *) { fail("missing block", pc); }
Memory *__remill_function_return(State &, addr_t, Memory *m) { return m; }
Memory *__remill_function_call(State &s, addr_t pc, Memory *m) { return dispatch(s, pc, m); }
Memory *__remill_jump(State &s, addr_t pc, Memory *m) { return dispatch(s, pc, m); }
Memory *__remill_async_hyper_call(State &, addr_t pc, Memory *) { fail("async hyper call", pc); }
Memory *__remill_sync_hyper_call(State &s, Memory *, SyncHyperCall::Name) { fail("sync hyper call", s.gpr.pc.qword); }

Memory *__remill_barrier_load_load(Memory *m) { std::atomic_thread_fence(std::memory_order_seq_cst); return m; }
Memory *__remill_barrier_load_store(Memory *m) { std::atomic_thread_fence(std::memory_order_seq_cst); return m; }
Memory *__remill_barrier_store_load(Memory *m) { std::atomic_thread_fence(std::memory_order_seq_cst); return m; }
Memory *__remill_barrier_store_store(Memory *m) { std::atomic_thread_fence(std::memory_order_seq_cst); return m; }
Memory *__remill_atomic_begin(Memory *m) { return m; }
Memory *__remill_atomic_end(Memory *m) { return m; }
Memory *__remill_delay_slot_begin(Memory *m) { return m; }
Memory *__remill_delay_slot_end(Memory *m) { return m; }

#define CMPXCHG(bits) \
Memory *__remill_compare_exchange_memory_##bits(Memory *m, addr_t a, uint##bits##_t &expected, uint##bits##_t desired) { \
  std::lock_guard<TrackingLock> lock(memory_tracking().lock); \
  if (__atomic_compare_exchange_n(reinterpret_cast<uint##bits##_t *>(a), &expected, desired, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) \
    invalidate_unlocked(a, sizeof(desired)); \
  return m; }
CMPXCHG(8) CMPXCHG(16) CMPXCHG(32) CMPXCHG(64)
#undef CMPXCHG
Memory *__remill_compare_exchange_memory_128(Memory *m, addr_t a, uint128_t &expected, uint128_t &desired) {
  std::lock_guard<TrackingLock> lock(memory_tracking().lock);
  if (__atomic_compare_exchange(reinterpret_cast<uint128_t *>(a), &expected, &desired, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST))
    invalidate_unlocked(a, sizeof(desired));
  return m;
}
#define FETCH(op, bits) \
Memory *__remill_fetch_and_##op##_##bits(Memory *m, addr_t a, uint##bits##_t &value) { \
  std::lock_guard<TrackingLock> lock(memory_tracking().lock); \
  value = __atomic_fetch_##op(reinterpret_cast<uint##bits##_t *>(a), value, __ATOMIC_SEQ_CST); \
  invalidate_unlocked(a, sizeof(value)); return m; }
#define FETCH_ALL(op) FETCH(op, 8) FETCH(op, 16) FETCH(op, 32) FETCH(op, 64)
FETCH_ALL(add) FETCH_ALL(sub) FETCH_ALL(and) FETCH_ALL(or) FETCH_ALL(xor) FETCH_ALL(nand)
#undef FETCH_ALL
#undef FETCH
}
