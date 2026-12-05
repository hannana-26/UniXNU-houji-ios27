// Single-word, process-lifetime entry barrier; include after FreezeOwnership.h.
// No reset, reopen, worker, blocking drain, or unload/reinit contract.
#pragma once

#include <stdint.h>

static_assert (__atomic_always_lock_free (sizeof (uint32_t), nullptr),
               "entry barrier requires lock-free 32-bit atomics");

struct FreezeEntryBarrier {
  static constexpr uint32_t Closed = 0x80000000U;
  static constexpr uint32_t ActiveMask = 0x7fffffffU;
};

// Zero-initialized POD: closed bit plus active legacy entry count.
static uint32_t gFreezeEntryState = 0;

// Single synchronous non-reentrant owner; never transfer across threads. Every
// exit (including destruction) must follow hostUnlock and ownership cleanup.
// No cancellation/longjmp may bypass that sequence; stopped scopes stay counted.
class FreezeLegacyEntry {
public:
  FreezeLegacyEntry () = default;
  ~FreezeLegacyEntry () { leave (); }
  FreezeLegacyEntry (const FreezeLegacyEntry &) = delete;
  FreezeLegacyEntry &operator= (const FreezeLegacyEntry &) = delete;
  FreezeLegacyEntry (FreezeLegacyEntry &&) = delete;
  FreezeLegacyEntry &operator= (FreezeLegacyEntry &&) = delete;

  bool enter ()
  {
    if (entered_ || closed_) return false;
    uint32_t observed = __atomic_load_n (&gFreezeEntryState, __ATOMIC_SEQ_CST);
    for (unsigned tries = 0; tries != 64; ++tries) {
      if (observed & FreezeEntryBarrier::Closed) { closed_ = true; return false; }
      if ((observed & FreezeEntryBarrier::ActiveMask) == FreezeEntryBarrier::ActiveMask) {
        closed_ = true;
        return false;
      }
      // Successful CAS is the registration linearization point, BEFORE selecting
      // legacy. Close's same-word fetch_or either observes it or rejects this CAS.
      if (__atomic_compare_exchange_n (&gFreezeEntryState, &observed, observed + 1U, false,
                                       __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
        entered_ = true;
        return true;
      }
    }
    closed_ = true;
    return false;
  }

  void leave ()
  {
    if (!entered_) return;
    // Unique owner, no reset/reinit, and entered_ cleared once guarantee there
    // is exactly one matching decrement; no underflow/cross-generation reuse.
    entered_ = false;
    __atomic_sub_fetch (&gFreezeEntryState, 1U, __ATOMIC_SEQ_CST);
  }

  // Permanent closure; nonzero count means busy, not permission to reopen.
  // A later activation call may retry after owners leave; never wait here.
  static bool closeAndQuiescent ()
  {
    const uint32_t old = __atomic_fetch_or (&gFreezeEntryState, FreezeEntryBarrier::Closed,
                                            __ATOMIC_SEQ_CST);
    return (old & FreezeEntryBarrier::ActiveMask) == 0;
  }

  static bool isClosed ()
  {
    return (__atomic_load_n (&gFreezeEntryState, __ATOMIC_SEQ_CST) & FreezeEntryBarrier::Closed) != 0;
  }

private:
  bool entered_ = false;
  bool closed_ = false;
};
