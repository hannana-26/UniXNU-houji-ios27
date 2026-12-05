#ifndef GF_XNU_PROBE_PLATFORM_ATOMIC_H
#define GF_XNU_PROBE_PLATFORM_ATOMIC_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* ABI candidate only. This member is reserved; never read/write it directly.
 * Ordinary cacheable coherent RAM, natural >=4 byte alignment, no packed parent,
 * no MMIO/NC/DMA alias. Owner starts this POD's lifetime before init, initializes
 * exactly once before publishing, and retires all IRQ/thread readers before
 * destroying/reusing storage. No allocation, locking or lifetime management here.
 * Invalid pointers/alignment/lifetime are caller errors, not runtime-checked.
 */
typedef struct gf_xnu_atomic_u32 { uint32_t reserved_word; } gf_xnu_atomic_u32;
void gf_xnu_atomic_init(gf_xnu_atomic_u32 *, uint32_t);
uint32_t gf_xnu_atomic_load(const gf_xnu_atomic_u32 *);
void gf_xnu_atomic_store(gf_xnu_atomic_u32 *, uint32_t);
/* Strong CAS, seq_cst on BOTH success and failure, as std::atomic's one-order
 * compare_exchange_strong(..., seq_cst). On failure updates *expected to the
 * value actually observed by this CAS; success leaves *expected unchanged.
 * expected must be valid nonshared normal RAM and must not alias atomic storage.
 * Returns 1 success, 0 failure. No bounded-time / IRQ-safety claim.
 */
int gf_xnu_atomic_cas(gf_xnu_atomic_u32 *, uint32_t *expected, uint32_t desired);
#ifdef __cplusplus
}
#endif
#endif
