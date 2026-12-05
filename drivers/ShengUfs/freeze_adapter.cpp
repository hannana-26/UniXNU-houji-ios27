#include "freeze_adapter.h"
#include "platform_atomic.h"

/* Freestanding XNU C++ placement-new declaration; no <new> dependency. */
extern "C++" void *operator new(size_t, void *) noexcept;

struct gf_core {
    gf_platform platform{};
    gf_phase phase = GF_RUNNING;
    gf_result failure = GF_OK;
    uint64_t epoch = 0, next_serial = 0, coordinator_serial = 0, coordinator_thread = 0;
    uint32_t participants = 0, ready = 0, drained = 0, inflight = 0;
    bool enabled = false, coordinator_busy = false, callback_active = false;
    /* 0=open, 1=abort, 2=ACK. seq_cst is the software linearization arbiter. */
    gf_xnu_atomic_u32 terminal;
    uint64_t slots[64]{}, host_serial[64]{};
};
extern "C" size_t gf_core_size(void) { return sizeof(gf_core); }
extern "C" size_t gf_core_alignment(void) { return alignof(gf_core); }
static void lock(gf_core *c) { c->platform.lock(c->platform.context); }
static void unlock(gf_core *c) { c->platform.unlock(c->platform.context); }
static bool valid_op(const gf_core *c, gf_operation op) { return op.owner==c&&op.epoch==c->epoch&&op.serial&&op.slot<64&&c->slots[op.slot]==op.serial; }
static bool valid_sink(const gf_core *c,gf_coordinator_sink s) { return s.owner==c&&s.epoch==c->epoch&&s.serial&&s.serial==c->coordinator_serial&&s.thread_cookie==c->coordinator_thread; }
static bool normal(gf_core*c){return !c->platform.is_irq_or_panic(c->platform.context);}
static bool external_abort(const gf_core *c) { return c->platform.irq_abort_latch_read&&c->platform.irq_abort_latch_read(c->platform.context); }
static bool aborted(const gf_core *c) { return gf_xnu_atomic_load(&c->terminal)==1 || external_abort(c); }
static gf_result fail_locked(gf_core*c,gf_result r){if(c->phase!=GF_FAILED){c->phase=GF_FAILED;c->failure=r;}return c->failure;}
static gf_result abort_locked(gf_core*c,gf_result why){gf_xnu_atomic_store(&c->terminal,1);return fail_locked(c,(why==GF_TIMEOUT||why==GF_MISSING)?why:GF_ERROR);}
/* Only a normal thread may reconcile deferred failure; never retire tokens here. */
static void reconcile_locked(gf_core*c){if(aborted(c)){fail_locked(c,GF_ERROR);c->coordinator_busy=false;c->callback_active=false;}}
extern "C" gf_result gf_init(gf_core*c,const gf_platform*p,uint64_t epoch,uint32_t participants,uint8_t enabled){if(!c||reinterpret_cast<uintptr_t>(c)%alignof(gf_core)||!p||!p->lock||!p->unlock||!p->irq_abort_latch||!epoch||!participants||participants==UINT32_MAX)return GF_CONTEXT;if(!p->is_irq_or_panic||!p->current_thread_cookie)return GF_UNSUPPORTED;if(p->is_irq_or_panic(p->context))return GF_CONTEXT;new(c)gf_core{};gf_xnu_atomic_init(&c->terminal,0);c->platform=*p;c->epoch=epoch;c->participants=participants;c->enabled=enabled!=0;return GF_OK;}
extern "C" gf_result gf_snapshot_read(gf_core*c,gf_snapshot*out){if(!c||!out||!normal(c))return GF_CONTEXT;lock(c);reconcile_locked(c);*out={c->phase,c->failure,c->epoch,c->inflight,c->ready,c->drained,(uint8_t)c->enabled,(uint8_t)aborted(c)};unlock(c);return GF_OK;}
extern "C" gf_result gf_admit(gf_core*c,gf_operation*out){if(!c||!out)return GF_CONTEXT;if(!normal(c))return GF_CONTEXT;lock(c);gf_result r=GF_CLOSED;if(aborted(c))fail_locked(c,GF_ERROR);if(c->phase==GF_RUNNING){for(uint32_t i=0;i<64;i++)if(!c->slots[i]){if(++c->next_serial==0){r=fail_locked(c,GF_ERROR);break;}c->slots[i]=c->next_serial;c->inflight++;*out={c,c->epoch,c->next_serial,i};r=GF_OK;break;}if(r==GF_CLOSED)r=GF_BUSY;}unlock(c);return r;}
extern "C" gf_result gf_release(gf_core*c,gf_operation op){if(!c||!normal(c))return GF_CONTEXT;lock(c);reconcile_locked(c);gf_result r=valid_op(c,op)?GF_OK:GF_TOKEN;if(r==GF_OK&&c->host_serial[op.slot])r=GF_BUSY;else if(r==GF_OK){c->slots[op.slot]=0;c->inflight--;}unlock(c);return r;}
extern "C" gf_result gf_host_enter(gf_core*c,gf_operation op,gf_host_lease*out){if(!c||!out||!normal(c))return GF_CONTEXT;lock(c);gf_result r=valid_op(c,op)?GF_OK:GF_TOKEN;if(aborted(c))fail_locked(c,GF_ERROR);if(r==GF_OK&&c->phase!=GF_RUNNING&&c->phase!=GF_CLOSING)r=GF_CLOSED;if(r==GF_OK&&c->host_serial[op.slot])r=GF_BUSY;if(r==GF_OK){if(++c->next_serial==0)r=fail_locked(c,GF_ERROR);else{c->host_serial[op.slot]=c->next_serial;*out={op,c->next_serial};}}unlock(c);return r;}
extern "C" gf_result gf_host_validate(gf_core*c,gf_host_lease h){if(!c||!normal(c))return GF_CONTEXT;lock(c);gf_result r=valid_op(c,h.operation)&&h.serial&&c->host_serial[h.operation.slot]==h.serial?GF_OK:GF_TOKEN;if(r==GF_OK&&(aborted(c)||(c->phase!=GF_RUNNING&&c->phase!=GF_CLOSING)))r=GF_CLOSED;unlock(c);return r;}
extern "C" gf_result gf_host_exit(gf_core*c,gf_host_lease h){if(!c||!normal(c))return GF_CONTEXT;lock(c);reconcile_locked(c);gf_result r=valid_op(c,h.operation)&&h.serial&&c->host_serial[h.operation.slot]==h.serial?GF_OK:GF_TOKEN;if(r==GF_OK)c->host_serial[h.operation.slot]=0;unlock(c);return r;}
extern "C" gf_result gf_close(gf_core*c,uint64_t e){if(!c||!normal(c))return GF_CONTEXT;lock(c);reconcile_locked(c);gf_result r=e!=c->epoch?GF_STALE:(!c->enabled?GF_DISABLED:(c->phase==GF_RUNNING?(c->phase=GF_CLOSING,GF_OK):GF_CLOSED));unlock(c);return r;}
static gf_result part(gf_core*c,uint64_t e,uint32_t bit,bool drain){if(!c||!bit||(bit&(bit-1))||(bit&~c->participants)||!normal(c))return GF_CONTEXT;lock(c);reconcile_locked(c);gf_result r=e!=c->epoch?GF_STALE:GF_OK;if(r==GF_OK&&!drain){if(c->phase!=GF_RUNNING)r=GF_CLOSED;else c->ready|=bit;}if(r==GF_OK&&drain){if(c->phase!=GF_CLOSING||c->inflight||!(c->ready&bit))r=GF_NOT_READY;else c->drained|=bit;}unlock(c);return r;}
extern "C" gf_result gf_participant_ready(gf_core*c,uint64_t e,uint32_t b){return part(c,e,b,false);}extern "C" gf_result gf_participant_drained(gf_core*c,uint64_t e,uint32_t b){return part(c,e,b,true);}
/* Read only the trusted platform hook, never infer identity from a sink. */
static bool worker(gf_core*c,uint64_t cookie){return normal(c)&&cookie&&c->platform.current_thread_cookie(c->platform.context)==cookie;}
extern "C" gf_result gf_begin_flush(gf_core*c,uint64_t e,gf_coordinator_sink*out,uint64_t cookie){if(!c||!out||!worker(c,cookie))return GF_CONTEXT;lock(c);gf_result r=e!=c->epoch?GF_STALE:GF_OK;if(r==GF_OK&&aborted(c))r=fail_locked(c,GF_ERROR);if(r==GF_OK&&(c->phase!=GF_CLOSING||c->inflight||c->ready!=c->participants||c->drained!=c->participants))r=GF_NOT_READY;if(r==GF_OK){if(++c->next_serial==0)r=fail_locked(c,GF_ERROR);else{c->coordinator_serial=c->next_serial;c->coordinator_thread=cookie;c->phase=GF_FLUSHING;*out={c,e,c->coordinator_serial,cookie};}}unlock(c);return r;}
extern "C" gf_result gf_abort_latch(gf_core*c,uint64_t e,gf_result why){if(!c)return GF_CONTEXT;if(e!=c->epoch)return GF_STALE;if(c->platform.is_irq_or_panic&&c->platform.is_irq_or_panic(c->platform.context)){gf_xnu_atomic_store(&c->terminal,1);c->platform.irq_abort_latch(c->platform.context);return GF_OK;}lock(c);gf_result r=c->phase==GF_FROZEN?GF_CLOSED:abort_locked(c,why);unlock(c);return r;}
extern "C" gf_result gf_coordinator_validate(gf_core*c,gf_coordinator_sink s){
    if(!c||!worker(c,s.thread_cookie))return GF_CONTEXT;
    lock(c);
    gf_result r=valid_sink(c,s)&&c->coordinator_busy&&c->callback_active?GF_OK:GF_TOKEN;
    if(r==GF_OK&&(c->phase!=GF_FLUSHING||aborted(c)))r=GF_CLOSED;
    unlock(c);return r;
}
/* Internal finish rejection latches closure without touching protected state.
 * The normal-thread snapshot/cleanup later reconciles FAILED; tokens stay owned. */
static bool finish_worker(gf_core*c,gf_coordinator_sink s){if(worker(c,s.thread_cookie))return true;gf_xnu_atomic_store(&c->terminal,1);c->platform.irq_abort_latch(c->platform.context);return false;}
/* No protocol lock is held over callbacks. callback_active grants no use on
 * other threads, nor before/after the synchronous callback's dynamic extent. */
static gf_result callback_enter(gf_core*c,gf_coordinator_sink s){
    /* A context rejection must not acquire a potentially blocking lock.
     * If the platform changes context here, busy stays closed (no ACK). */
    if(!finish_worker(c,s))return GF_CONTEXT;
    lock(c);gf_result r=valid_sink(c,s)&&c->coordinator_busy&&!c->callback_active?GF_OK:GF_TOKEN;
    if(r==GF_OK&&(c->phase!=GF_FLUSHING||aborted(c)))r=fail_locked(c,GF_ERROR);
    if(r==GF_OK)c->callback_active=true;else c->coordinator_busy=false;
    unlock(c);return r;
}
static gf_result recheck(gf_core*c,gf_coordinator_sink s){
    if(!finish_worker(c,s))return GF_CONTEXT;
    lock(c);c->callback_active=false;
    if(!valid_sink(c,s)||!c->coordinator_busy){unlock(c);return GF_TOKEN;}
    if(aborted(c)||c->phase!=GF_FLUSHING){gf_result r=fail_locked(c,GF_ERROR);c->coordinator_busy=false;unlock(c);return r;}
    unlock(c);return GF_OK;
}
extern "C" gf_result gf_finish(gf_core*c,gf_coordinator_sink s,const gf_coordinator_ops*o){if(!c||!o||!o->dirty_flush_private||!o->host_sync_private||!o->inspect_private)return GF_MISSING;if(!worker(c,s.thread_cookie))return GF_CONTEXT;lock(c);if(!valid_sink(c,s)||c->phase!=GF_FLUSHING||c->coordinator_busy||aborted(c)){unlock(c);return GF_TOKEN;}c->coordinator_busy=true;unlock(c);
    gf_result r=callback_enter(c,s);if(r!=GF_OK)return r;
    gf_observation x=o->dirty_flush_private(o->context,&s); r=recheck(c,s); if(r!=GF_OK)return r; if(x!=GF_OBS_OK){if(!finish_worker(c,s))return GF_CONTEXT;lock(c);r=abort_locked(c,x==GF_OBS_TIMEOUT?GF_TIMEOUT:GF_ERROR);c->coordinator_busy=false;unlock(c);return r;}
    r=callback_enter(c,s);if(r!=GF_OK)return r;
    x=o->host_sync_private(o->context,&s); r=recheck(c,s); if(r!=GF_OK)return r; if(x!=GF_OBS_OK){if(!finish_worker(c,s))return GF_CONTEXT;lock(c);r=abort_locked(c,x==GF_OBS_TIMEOUT?GF_TIMEOUT:GF_ERROR);c->coordinator_busy=false;unlock(c);return r;}
    r=callback_enter(c,s);if(r!=GF_OK)return r;
    uint32_t ev=0; x=o->inspect_private(o->context,&s,&ev); r=recheck(c,s); if(r!=GF_OK)return r; if(!finish_worker(c,s))return GF_CONTEXT; lock(c); if(x!=GF_OBS_OK||ev!=GF_E_ALL){r=abort_locked(c,x==GF_OBS_TIMEOUT?GF_TIMEOUT:(x==GF_OBS_OK?GF_MISSING:GF_ERROR));c->coordinator_busy=false;unlock(c);return r;} uint32_t expected=0; if(!gf_xnu_atomic_cas(&c->terminal,&expected,2)){r=abort_locked(c,GF_ERROR);c->coordinator_busy=false;unlock(c);return r;} if(aborted(c)){r=abort_locked(c,GF_ERROR);c->coordinator_busy=false;unlock(c);return r;} c->phase=GF_FROZEN;c->coordinator_busy=false;unlock(c);return GF_OK;}
extern "C" gf_result gf_gpu_authorized(gf_core*c,uint64_t e){if(!c||!normal(c))return GF_CONTEXT;lock(c);gf_result r=c->enabled&&c->phase==GF_FROZEN&&c->epoch==e&&!aborted(c)?GF_OK:GF_CLOSED;unlock(c);return r;}
