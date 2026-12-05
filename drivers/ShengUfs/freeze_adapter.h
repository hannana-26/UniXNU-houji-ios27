#ifndef GPU_FREEZE_ADAPTER_H
#define GPU_FREEZE_ADAPTER_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    GF_RUNNING = 0,
    GF_CLOSING,
    GF_FLUSHING,
    GF_FROZEN,
    GF_FAILED
} gf_phase;

typedef enum {
    GF_OK = 0,
    GF_DISABLED,
    GF_BUSY,
    GF_CLOSED,
    GF_STALE,
    GF_NOT_READY,
    GF_MISSING,
    GF_TIMEOUT,
    GF_ERROR,
    GF_TOKEN,
    GF_CONTEXT,
    GF_UNSUPPORTED
} gf_result;

typedef enum {
    GF_OBS_OK = 0,
    GF_OBS_MISSING,
    GF_OBS_TIMEOUT,
    GF_OBS_ERROR
} gf_observation;

typedef struct gf_core gf_core;
size_t gf_core_size(void);
/* Caller-owned normal cacheable RAM must satisfy both size and alignment.
 * Initialize once before publishing to IRQ/workers; never reinitialize live storage. */
size_t gf_core_alignment(void);
typedef struct {
    const gf_core *owner;
    uint64_t epoch;
    uint64_t serial;
    uint32_t slot;
} gf_operation;
typedef struct {
    gf_operation operation;
    uint64_t serial;
} gf_host_lease;

/* Deliberately distinct from gf_host_lease: cannot be passed to ordinary APIs. */
typedef struct {
    const gf_core *owner;
    uint64_t epoch;
    uint64_t serial;
    uint64_t thread_cookie;
} gf_coordinator_sink;

typedef struct {
    gf_phase phase;
    gf_result failure;
    uint64_t epoch;
    uint32_t inflight;
    uint32_t ready_mask;
    uint32_t drained_mask;
    uint8_t enabled;
    uint8_t abort_pending;
} gf_snapshot;

typedef struct {
    void *context;
    /* These callbacks must be bounded by the adapter and must not use UFS logging. */
    gf_observation (*dirty_flush_private)(void *, const gf_coordinator_sink *);
    gf_observation (*host_sync_private)(void *, const gf_coordinator_sink *);
    gf_observation (*inspect_private)(void *, const gf_coordinator_sink *, uint32_t *evidence);
} gf_coordinator_ops;

#define GF_E_DOORBELL_CLEAR  (1u << 0)
#define GF_E_NO_POISON       (1u << 1)
#define GF_E_NO_FATAL        (1u << 2)
#define GF_E_NO_HOST_ACTIVE  (1u << 3)
#define GF_E_NO_RETAINED_DMA (1u << 4)
#define GF_E_ALL (GF_E_DOORBELL_CLEAR | GF_E_NO_POISON | GF_E_NO_FATAL | GF_E_NO_HOST_ACTIVE | GF_E_NO_RETAINED_DMA)

/* Platform lock hooks. lock() is only for short state transitions.
 * Every lock path first rejects detected IRQ/panic; this is a point check,
 * not protection against later panic or a guarantee of lock liveness.
 * lock() must actually acquire mutual exclusion; it must never silently skip. */
typedef struct {
    void *context;
    void (*lock)(void *);
    void (*unlock)(void *);
    void (*irq_abort_latch)(void *);
    /* Optional nonblocking readback for platforms whose IRQ hook owns a second latch. */
    uint8_t (*irq_abort_latch_read)(void *);
    /* Both context and current-thread hooks are required by gf_init in r6.
     * Trusted platform identity, never a caller-provided cookie; nonzero, stable
     * for a live thread, distinct across simultaneously live threads. No locks,
     * blocking, protocol reentry or UFS logging; called before protocol locking.
     * This contract trusts the platform implementation, not thread authentication. */
    uint8_t (*is_irq_or_panic)(void *);
    uint64_t (*current_thread_cookie)(void *);
} gf_platform;

/* No implicit enable: enabled must be zero for production default construction. */
gf_result gf_init(gf_core *core, const gf_platform *platform, uint64_t epoch,
                 uint32_t participants, uint8_t enabled);
/* All locking APIs require normal-thread context. On GF_CONTEXT cleanup leaves
 * operation/lease ownership intact: retain tokens for a later normal thread.
 * Never report drained until real retirement. A finish-internal context failure
 * atomically aborts, stops callbacks/ACK, and defers protected FAILED state to
 * normal-thread snapshot/cleanup; it does not retire any operation/lease. */
gf_result gf_snapshot_read(gf_core *core, gf_snapshot *out);
/* Admission must happen before any host/window/pool/range lock or DMA/UCD write. */
gf_result gf_admit(gf_core *core, gf_operation *out);
gf_result gf_release(gf_core *core, gf_operation operation);
gf_result gf_host_enter(gf_core *core, gf_operation operation, gf_host_lease *out);
/* Recheck after taking the actual host lock, before host/DMA work. Read-only:
 * leaves the lease available for exit/release even after abort. A point-in-time
 * check cannot prevent a new IRQ after validation or guarantee hardware quiet. */
gf_result gf_host_validate(gf_core *core, gf_host_lease lease);
gf_result gf_host_exit(gf_core *core, gf_host_lease lease);
gf_result gf_close(gf_core *core, uint64_t epoch);
gf_result gf_participant_ready(gf_core *core, uint64_t epoch, uint32_t bit);
gf_result gf_participant_drained(gf_core *core, uint64_t epoch, uint32_t bit);
gf_result gf_begin_flush(gf_core *core, uint64_t epoch, gf_coordinator_sink *out,
                          uint64_t thread_cookie);
gf_result gf_finish(gf_core *core, gf_coordinator_sink sink, const gf_coordinator_ops *ops);
/* Private synchronous callback entry guard: checks owner/epoch/serial, active
 * callback, busy, trusted current thread, FLUSHING phase and abort. Call before
 * private host/DMA work. GF_OK is a point-in-time software check, not an
 * irrevocable hardware lease. Copied sinks outside the callback are rejected.
 * An ordinary gf_operation/gf_host_lease is never a private sink. */
gf_result gf_coordinator_validate(gf_core *core, gf_coordinator_sink sink);
/* IRQ/panic candidate latch only. Callback boundedness, RAM/lifetime, PAC and
 * final target linking remain unqualified; this is not an IRQ-safety guarantee. */
gf_result gf_abort_latch(gf_core *core, uint64_t epoch, gf_result why);
gf_result gf_gpu_authorized(gf_core *core, uint64_t epoch);

#ifdef __cplusplus
}
#endif

#endif
