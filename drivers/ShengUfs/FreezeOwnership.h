// Persistent GPU ownership records; include after freeze_adapter.h/platform_atomic.h.
// No drain worker, allocator, scheduler, unload qualification, or canFree claim.
#pragma once

#include "freeze_adapter.h"
#include "platform_atomic.h"

#include <stdint.h>
#include <stddef.h>

#if defined(__cplusplus)
static_assert(__atomic_always_lock_free(sizeof(uint32_t), nullptr),
              "ownership state requires lock-free 32-bit compiler atomics");
static_assert(sizeof(uint32_t) == 4, "ownership state ABI requires 32-bit word");
#endif

// POD-only process-lifetime storage. Its owner must keep both this pool and the
// referenced gf_core alive; do not reset/reinitialize or free/reuse either.
struct FreezeOwnershipRecord {
  uint32_t state; // 0 Free, 1 Reserved, 2 Live, 3 Retained
  gf_core *core;
  gf_operation operation;
  gf_host_lease lease;
  uint32_t hasOperation;
  uint32_t hasLease;
};

struct FreezeOwnershipPool {
  static constexpr uint32_t Capacity = 8;
  static constexpr uint32_t Free = 0;
  static constexpr uint32_t Reserved = 1;
  static constexpr uint32_t Live = 2;
  static constexpr uint32_t Retained = 3;
};

// Per-translation-unit POD zero-initialized static data; no constructors,
// std::atomic, dynamic allocation, or destructor-based pool/core reclamation.
// Integration must include this once in the sole command-path translation unit;
// this is not a process-wide registry or a cross-TU shared pool.
static FreezeOwnershipRecord gFreezeOwnershipRecords[FreezeOwnershipPool::Capacity] = {};
static uint32_t gFreezeOwnershipClosed = 0;

// THREAD CONTRACT: one synchronous, non-reentrant owner only; never share this
// scope across threads. All destructor exits must also occur after hostUnlock.
// No async cancellation/longjmp/exception may skip the caller's unlock sequence.
class FreezeOwnedCommand {
public:
  FreezeOwnedCommand() = default;
  ~FreezeOwnedCommand() { (void)finish(); }

  FreezeOwnedCommand(const FreezeOwnedCommand &) = delete;
  FreezeOwnedCommand &operator=(const FreezeOwnedCommand &) = delete;
  FreezeOwnedCommand(FreezeOwnedCommand &&) = delete;
  FreezeOwnedCommand &operator=(FreezeOwnedCommand &&) = delete;

  // Reserve capacity before protocol admission. This scope represents only a
  // normal-thread GF_OK-owned operation; GF_CONTEXT bypass belongs to caller.
  bool begin(gf_core *core) {
    if (started_ || done_) return false;
    if (!core || loadClosed()) {
      done_ = true;
      result_ = false;
      return false;
    }

    FreezeOwnershipRecord *record = nullptr;
    for (uint32_t i = 0; i < FreezeOwnershipPool::Capacity; ++i) {
      uint32_t expected = FreezeOwnershipPool::Free;
      if (__atomic_compare_exchange_n(&gFreezeOwnershipRecords[i].state,
                                      &expected, FreezeOwnershipPool::Reserved,
                                      false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
        record = &gFreezeOwnershipRecords[i];
        break;
      }
    }
    if (!record) {
      done_ = true;
      result_ = false;
      return false; // bounded backpressure; never fall through untracked
    }

    record_ = record;
    record->core = core;
    record->operation = {};
    record->lease = {};
    record->hasOperation = 0;
    record->hasLease = 0;
    started_ = true;

    if (loadClosed()) {
      releaseUnownedReservation();
      return false;
    }

    const gf_result admitted = gf_admit(core, &record->operation);
    if (admitted != GF_OK) {
      // This API's non-OK admission contract creates no operation token.
      releaseUnownedReservation();
      return false;
    }

    record->hasOperation = 1;
    storeState(record, FreezeOwnershipPool::Live);
    if (loadClosed()) {
      closePool();
      (void)finish();
      return false;
    }

    const gf_result entered = gf_host_enter(core, record->operation, &record->lease);
    if (entered != GF_OK) {
      // No successful enter means no lease ownership was established. Preserve
      // the admitted operation for normal-thread finish or permanent retention.
      closePool();
      (void)finish();
      return false;
    }
    record->hasLease = 1;

    if (loadClosed()) {
      closePool();
      (void)finish();
      return false;
    }
    return true;
  }

  // Caller must hold the actual host lock before this check, and must perform
  // no host/DMA/UCD access unless it returns true. This is a point check only.
  bool allowedLocked() const {
    if (!record_ || done_ || !recordHasOperation() || !recordHasLease() || loadClosed()) return false;
    return gf_host_validate(record_->core, record_->lease) == GF_OK && !loadClosed();
  }

  // Caller must release the actual host lock before calling finish().
  // Retirement order is host_exit then gf_release; any non-OK preserves exact
  // ownership in Retained and permanently closes admission. Idempotent.
  bool finish() {
    if (done_) return result_;
    if (!record_) {
      done_ = true;
      result_ = !started_;
      return result_;
    }

    if (!recordHasOperation()) {
      closePool();
      storeState(record_, FreezeOwnershipPool::Retained);
      done_ = true;
      result_ = false;
      return false;
    }

    if (recordHasLease()) {
      const gf_result exited = gf_host_exit(record_->core, record_->lease);
      if (exited != GF_OK) {
        retainAndClose();
        done_ = true;
        result_ = false;
        return false;
      }
      record_->hasLease = 0;
      record_->lease = {};
    }

    const gf_result released = gf_release(record_->core, record_->operation);
    if (released != GF_OK) {
      retainAndClose();
      done_ = true;
      result_ = false;
      return false;
    }

    record_->hasOperation = 0;
    record_->operation = {};
    record_->core = nullptr;
    storeState(record_, FreezeOwnershipPool::Free); // final record access by this owner
    record_ = nullptr;
    done_ = true;
    result_ = true;
    return true;
  }

private:
  FreezeOwnershipRecord *record_ = nullptr;
  bool started_ = false;
  bool done_ = false;
  bool result_ = false;

  static uint32_t loadClosed() {
    return __atomic_load_n(&gFreezeOwnershipClosed, __ATOMIC_SEQ_CST);
  }
  static void closePool() {
    __atomic_store_n(&gFreezeOwnershipClosed, 1U, __ATOMIC_SEQ_CST);
  }
  static void storeState(FreezeOwnershipRecord *record, uint32_t state) {
    __atomic_store_n(&record->state, state, __ATOMIC_SEQ_CST);
  }
  // Only this live scope reads/writes payload. Retained has no reader/worker;
  // observing state does not authorize concurrent payload inspection or reuse.
  bool recordHasOperation() const { return record_->hasOperation != 0; }
  bool recordHasLease() const { return record_->hasLease != 0; }
  void releaseUnownedReservation() {
    record_->core = nullptr;
    record_->hasOperation = 0;
    record_->hasLease = 0;
    storeState(record_, FreezeOwnershipPool::Free); // final record access by this owner
    record_ = nullptr;
    done_ = true;
    result_ = false;
  }
  void retainAndClose() {
    closePool();
    storeState(record_, FreezeOwnershipPool::Retained);
  }
};
