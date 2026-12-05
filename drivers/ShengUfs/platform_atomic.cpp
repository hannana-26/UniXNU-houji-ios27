#include "platform_atomic.h"
#include <os/atomic_private.h>
static_assert(OS_ATOMIC_USES_CXX == 0, "pinned kernel C atomic branch required");
static_assert(OS_ATOMIC_CONFIG_SMP == 1, "do not weaken SMP ordering");
static_assert(sizeof(gf_xnu_atomic_u32) == 4, "ABI storage width");
static_assert(alignof(gf_xnu_atomic_u32) >= 4, "ABI storage alignment");
static_assert(__atomic_always_lock_free(4, nullptr), "compiler u32 capability only");
extern "C" void gf_xnu_atomic_init(gf_xnu_atomic_u32 *p, uint32_t value) {
    os_atomic_init(&p->reserved_word, value);
}
extern "C" uint32_t gf_xnu_atomic_load(const gf_xnu_atomic_u32 *p) {
    return os_atomic_load(&p->reserved_word, seq_cst);
}
extern "C" void gf_xnu_atomic_store(gf_xnu_atomic_u32 *p, uint32_t value) {
    os_atomic_store(&p->reserved_word, value, seq_cst);
}
extern "C" int gf_xnu_atomic_cas(gf_xnu_atomic_u32 *p, uint32_t *expected, uint32_t desired) {
    /* os_atomic_cmpxchgv(...,seq_cst) is NOT equivalent: failure is relaxed.
     * Use pinned os/atomic.h's C atomic adapter for explicit dual ordering.
     * Its strong-CAS writes expected on failure, leaves it on success.
     * No added load after failure (which could observe a different value).
     */
    return os_atomic_std(atomic_compare_exchange_strong_explicit)(
        os_cast_to_atomic_pointer(&p->reserved_word), expected, desired,
        os_atomic_std(memory_order_seq_cst), os_atomic_std(memory_order_seq_cst));
}
