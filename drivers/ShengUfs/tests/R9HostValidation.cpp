// Independent r9 host-only validation. No production or existing tests modified.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cassert>
#include <new>
#include <mutex>
#include <thread>
#include <atomic>
#include <vector>
#include <string>
#include <algorithm>
#include "../freeze_adapter.h"
#include "../platform_atomic.cpp"
#include "../freeze_adapter.cpp"

static thread_local bool irq=false;
static thread_local uint64_t cookie=1;
static bool hostHeld=false, tryAllowed=true, poisonAtLock=false, irqAtLock=false, panicAtLock=false;
static bool trackEvents=false,dropLogAtLock=false;
static void invalidateLog();
static std::vector<std::string> events;
static std::mutex protocolMutex;
static unsigned admits=0, exits=0, releases=0;
static int admitFault=-1, enterFault=-1, exitFault=-1, releaseFault=-1, validateFault=-1;
static void event(const char *s) { if(trackEvents) events.emplace_back(s); }
static gf_result r9_admit(gf_core*c,gf_operation*o) { ++admits; event("admit"); return admitFault<0?gf_admit(c,o):gf_result(admitFault); }
static gf_result r9_enter(gf_core*c,gf_operation o,gf_host_lease*h) { event("enter"); return enterFault<0?gf_host_enter(c,o,h):gf_result(enterFault); }
static gf_result r9_validate(gf_core*c,gf_host_lease h) { event("validate"); return validateFault<0?gf_host_validate(c,h):gf_result(validateFault); }
static gf_result r9_exit(gf_core*c,gf_host_lease h) { ++exits; event("exit"); assert(!hostHeld); return exitFault<0?gf_host_exit(c,h):gf_result(exitFault); }
static gf_result r9_release(gf_core*c,gf_operation o) { ++releases; event("release"); assert(!hostHeld); return releaseFault<0?gf_release(c,o):gf_result(releaseFault); }
#define gf_admit r9_admit
#define gf_host_enter r9_enter
#define gf_host_validate r9_validate
#define gf_host_exit r9_exit
#define gf_release r9_release
#include "../FreezeOwnership.h"
#undef gf_admit
#undef gf_host_enter
#undef gf_host_validate
#undef gf_host_exit
#undef gf_release

// Only the Entry header CAS call is intercepted, to stop after its actual load.
static thread_local bool pauseCas=false;
static std::atomic<bool> atCas{false}, resumeCas{false};
static std::atomic<uint32_t> failedCasObserved{0};
static bool r9_cas(uint32_t*p,uint32_t*e,uint32_t d,bool weak,int success,int failure) {
  if(pauseCas) { pauseCas=false; atCas.store(true); while(!resumeCas.load()) std::this_thread::yield(); }
  const bool result=__atomic_compare_exchange_n(p,e,d,weak,success,failure);
  if(!result)failedCasObserved.store(*e);
  return result;
}
static uint32_t r9_sub(uint32_t*p,uint32_t n,int order) { assert(!hostHeld);event("leave");return __atomic_sub_fetch(p,n,order); }
#define __atomic_compare_exchange_n r9_cas
#define __atomic_sub_fetch r9_sub
#include "../FreezeEntry.h"
#undef __atomic_compare_exchange_n
#undef __atomic_sub_fetch

using IOReturn=uint32_t;
constexpr IOReturn kIOReturnSuccess=0,kIOReturnError=0xe00002bc,kIOReturnBadArgument=0xe00002c2,
  kIOReturnIOError=0xe00002ca,kIOReturnBusy=0xe00002d5,kIOReturnTimeout=0xe00002d6,kIOReturnNotReady=0xe00002d8;
#include "../RootDiagnostics.h"
#include "../TransferPoll.h"
#include "../RootTransportLayout.h"
constexpr unsigned kMicrosecondScale=1;
using IOLock=std::mutex;
static std::atomic<unsigned> allocations{0};
static IOLock singletonLock;
static bool allocationFails=false;
static IOLock* IOLockAlloc() { ++allocations; return allocationFails?nullptr:&singletonLock; }
static bool ml_at_interrupt_context() { return irq; }
static uint64_t current_thread() { return cookie; }
static uint64_t thread_tid(uint64_t t) { return t; }
#include "R9NativePrefix.inc"
static UfsRootDiagnostics gRootDiagnostic;
struct Host { uint8_t*virt; uint64_t phys; bool ready,poisoned; uintptr_t hc; void*lock; };
alignas(4096) static uint8_t memory[kDmaBytes];
static Host gHost={memory,0x100000000ULL,true,false,0,nullptr};
static uint32_t regs[64]={};
static uint64_t ticks=0;
static unsigned submissions=0,dmaReleases=0,unlocks=0;
static std::atomic<bool> atHostLock{false},resumeHostLock{false};
static thread_local bool pauseHostLock=false;
static uint8_t submittedOpcode=0;
static void setShimPanic();
static void IOLockLock(void*p) {
  if(p) { static_cast<IOLock*>(p)->lock(); return; }
  if(pauseHostLock) { pauseHostLock=false;atHostLock=true;while(!resumeHostLock.load())std::this_thread::yield(); }
  assert(!hostHeld); hostHeld=true; event("lock");
  if(poisonAtLock) { gHost.poisoned=true; gHost.ready=false; }
  if(irqAtLock) irq=true;
  if(panicAtLock) setShimPanic();
  if(dropLogAtLock)invalidateLog();
}
static bool IOLockTryLock(void*p) { if(!tryAllowed)return false; IOLockLock(p); return true; }
static void IOLockUnlock(void*p) {
  if(p) { static_cast<IOLock*>(p)->unlock(); return; }
  if(gFreezePublication==FreezeUnarmed)assert((gFreezeEntryState&FreezeEntryBarrier::ActiveMask)==1);
  assert(hostHeld); hostHeld=false; ++unlocks; event("unlock");
}
static uint32_t read32(uintptr_t,unsigned o) { return regs[o/4]; }
static void hostWrite(unsigned o,uint32_t v) {
  assert(hostHeld); event("mmio");
  if(o==0x20) regs[o/4]&=~v;
  else if(o==0x58) {
    ++submissions; regs[o/4]=0; regs[0x20/4]=1;
    *reinterpret_cast<uint32_t*>(memory+8)=0;
    uint8_t*cmd=memory+kUcdOffset; submittedOpcode=cmd[16]; uint8_t*rsp=cmd+kRspOffset;
    memset(rsp,0,512); rsp[0]=0x21; rsp[2]=cmd[2]; rsp[3]=cmd[3];
  } else regs[o/4]=v;
}
static void cacheCivac(const void*,size_t) { assert(hostHeld); ++dmaReleases; event("dma"); }
static void cacheInvalidate(const void*,size_t) { assert(hostHeld); }
static void IODelay(uint32_t us) { ticks+=us; }
static uint64_t mach_absolute_time() { return ticks; }
static void clock_interval_to_deadline(uint32_t i,unsigned s,uint64_t*d) { *d=ticks+uint64_t(i)*s; }
static IOReturn recordTransport(IOReturn r,uint32_t o) { gRootDiagnostic.result=r;gRootDiagnostic.ocs=o;return r; }
#include "../RootCommands.h"
static void setShimPanic() { __atomic_store_n(&gHostPanic,true,__ATOMIC_SEQ_CST); }
static uint64_t gLogRegionFirst=100,gLogRegionBlocks=8;
static void invalidateLog() { gLogRegionBlocks=0; }
#include "R9NativeSuffix.inc"

static uint8_t source[4096]={0xa5};
static void setup() { assert(hostStoreOpen(32,8)); assert(hostLogOpen(90,18)); assert(hostLogfsOpen(200,8)); assert(hostMiscOpen(300,8)); }
static IOReturn command(bool sync,FreezeCall call=FreezeOrdinary,uint64_t lba=32) { return sync?hostSyncCache(call):hostWrite4k(0,lba,1,source,false,call); }
static void noIO() { assert(!submissions&&!dmaReleases&&!hostHeld); assert((gFreezeEntryState&FreezeEntryBarrier::ActiveMask)==0); }
static void makeReady() { assert(freezeGateEnsure()==GF_OK); assert(gFreezePublication==FreezeReady); assert(allocations==1); }
static void protocolLock(void*) { protocolMutex.lock(); }
static void protocolUnlock(void*) { protocolMutex.unlock(); }
static void latch(void*) {}
static uint8_t context(void*) { return irq; }
static uint64_t identity(void*) { return cookie; }
static gf_core* freshCore() {
  alignas(64) static uint8_t storage[2048];
  gf_platform p={nullptr,protocolLock,protocolUnlock,latch,nullptr,context,identity};
  auto*c=reinterpret_cast<gf_core*>(storage); assert(gf_init(c,&p,1,1,0)==GF_OK);return c;
}
static FreezeOwnershipRecord* liveRecord() { for(auto&r:gFreezeOwnershipRecords)if(r.state==FreezeOwnershipPool::Live)return &r;return nullptr; }
static void retained(bool lease) { auto&r=gFreezeOwnershipRecords[0];assert(r.state==FreezeOwnershipPool::Retained&&r.hasOperation&&bool(r.hasLease)==lease);assert(gFreezeOwnershipClosed); }
int main(int argc,char**argv) {
  assert(argc>=2); std::string mode=argv[1]; bool sync=argc>2&&std::string(argv[2])=="sync";
  if(mode=="stale-cas") {
    bool entered=true; std::thread t([&]{pauseCas=true;FreezeLegacyEntry e;entered=e.enter();});
    while(!atCas.load())std::this_thread::yield(); assert(FreezeLegacyEntry::closeAndQuiescent()); resumeCas=true;t.join();
    assert(!entered&&gFreezeEntryState==FreezeEntryBarrier::Closed&&failedCasObserved==FreezeEntryBarrier::Closed);
    printf("stale CAS observed after failure=0x%x\n",failedCasObserved.load());
  } else if(mode=="close-active") {
    FreezeLegacyEntry a,b;assert(a.enter()&&b.enter());assert(!a.enter());assert(!FreezeLegacyEntry::closeAndQuiescent());
    assert(gFreezeEntryState==(FreezeEntryBarrier::Closed|2));FreezeLegacyEntry denied;assert(!denied.enter());a.leave();a.leave();assert(!FreezeLegacyEntry::closeAndQuiescent());b.leave();assert(FreezeLegacyEntry::closeAndQuiescent());
  } else if(mode=="overflow") {
    gFreezeEntryState=FreezeEntryBarrier::ActiveMask;FreezeLegacyEntry e;assert(!e.enter());assert(gFreezeEntryState==FreezeEntryBarrier::ActiveMask);
  } else if(mode=="activation") {
    FreezeLegacyEntry e;assert(e.enter());assert(freezeGateEnsure()==GF_BUSY&&allocations==0&&gFreezePublication==FreezeUnarmed);e.leave();
    std::vector<std::thread> threads;std::atomic<unsigned> ok{0};for(unsigned i=0;i<32;i++)threads.emplace_back([&]{auto r=freezeGateEnsure();assert(r==GF_OK||r==GF_NOT_READY);if(r==GF_OK)++ok;});for(auto&t:threads)t.join();
    assert(ok&&allocations==1&&gFreezePublication==FreezeReady&&gFreezeEntryState==FreezeEntryBarrier::Closed);
    gf_snapshot s{};assert(gf_snapshot_read(gFreezeGateCore,&s)==GF_OK&&!s.enabled);assert(native_ufs_freeze_close()==-1);
  } else if(mode=="activation-fail") {
    allocationFails=true;assert(freezeGateEnsure()==GF_ERROR&&gFreezePublication==FreezeFailed&&gFreezeEntryState==FreezeEntryBarrier::Closed);allocationFails=false;assert(freezeGateEnsure()==GF_NOT_READY&&allocations==1);
  } else if(mode=="context-ensure") {
    irq=true;assert(freezeGateEnsure()==GF_CONTEXT&&gFreezePublication==FreezeUnarmed&&gFreezeEntryState==0);irq=false;assert(freezeGateEnsure()==GF_OK);
  } else if(mode=="panic-irq-owner") {
    irq=true;assert(native_ufs_log_panic()==0&&gFreezePanicLogOwner==0&&gHostPanic);irq=false;cookie=42;assert(native_ufs_log_panic()==1&&gFreezePanicLogOwner==42);cookie=43;assert(native_ufs_log_panic()==0&&gFreezePanicLogOwner==42);
  } else if(mode=="race") {
    std::atomic<bool> start{false},release{false};std::atomic<unsigned> admitted{0},arrived{0},denied{0};std::vector<std::thread> ts;
    for(unsigned i=0;i<32;i++)ts.emplace_back([&]{
      FreezeLegacyEntry e;assert(e.enter());++admitted;++arrived;
      while(!start.load())std::this_thread::yield();
      FreezeLegacyEntry late;assert(!late.enter());++denied;
      while(!release.load())std::this_thread::yield();
    });
    while(arrived.load()!=32)std::this_thread::yield();
    assert(!FreezeLegacyEntry::closeAndQuiescent());
    assert(__atomic_load_n(&gFreezeEntryState,__ATOMIC_SEQ_CST)==(FreezeEntryBarrier::Closed|32));
    assert(freezeGateEnsure()==GF_BUSY&&allocations==0);start=true;
    while(denied.load()!=32)std::this_thread::yield();release=true;
    for(auto&t:ts)t.join();assert(admitted==32&&denied==32&&gFreezeEntryState==FreezeEntryBarrier::Closed);assert(freezeGateEnsure()==GF_OK);
    printf("race admitted=%u denied-after-close=%u final=0x%x\n",admitted.load(),denied.load(),gFreezeEntryState);
  } else if(mode=="owner-nonok") {
    assert(argc>2);admitFault=atoi(argv[2]);auto*c=freshCore();FreezeOwnedCommand o;assert(!o.begin(c));assert(!o.finish());assert(!exits&&!releases&&!gFreezeOwnershipClosed);for(auto&r:gFreezeOwnershipRecords)assert(r.state==0);
  } else if(mode=="owner-capacity") {
    auto*c=freshCore();FreezeOwnedCommand owners[9];for(int i=0;i<8;i++)assert(owners[i].begin(c));assert(!owners[8].begin(c)&&admits==8);for(int i=0;i<8;i++)assert(owners[i].finish());assert(exits==8&&releases==8);
  } else if(mode=="owner-exit-fail"||mode=="owner-release-fail"||mode=="owner-context") {
    auto*c=freshCore();FreezeOwnershipRecord old{};
    { FreezeOwnedCommand o;assert(o.begin(c));old=*liveRecord();
      if(mode=="owner-exit-fail")exitFault=GF_TOKEN;else if(mode=="owner-release-fail")releaseFault=GF_ERROR;else irq=true;
      assert(!o.finish());assert(!o.finish());
    } // Assert persistence after stack scope/destructor has ended.
    retained(mode!="owner-release-fail");auto&r=gFreezeOwnershipRecords[0];assert(!memcmp(&old.operation,&r.operation,sizeof(old.operation)));if(r.hasLease)assert(!memcmp(&old.lease,&r.lease,sizeof(old.lease)));
    unsigned before=admits;irq=false;FreezeOwnedCommand next;assert(!next.begin(c)&&admits==before);
  } else if(mode=="owner-enter-fail") {
    auto*c=freshCore();enterFault=GF_CONTEXT;FreezeOwnedCommand o;assert(!o.begin(c));assert(gFreezeOwnershipClosed&&releases==1&&!exits);assert(gFreezeOwnershipRecords[0].state==0);
  } else if(mode=="entry-stale"||mode=="entry-active") {
    setup();IOReturn status=0;
    std::thread caller([&]{if(mode=="entry-stale")pauseCas=true;else pauseHostLock=true;status=command(sync);});
    if(mode=="entry-stale") { while(!atCas.load())std::this_thread::yield();assert(freezeGateEnsure()==GF_OK&&gFreezeEntryState==FreezeEntryBarrier::Closed);resumeCas=true; }
    else { while(!atHostLock.load())std::this_thread::yield();assert(freezeGateEnsure()==GF_BUSY&&allocations==0&&gFreezePublication==FreezeUnarmed);assert(gFreezeEntryState==(FreezeEntryBarrier::Closed|1));resumeHostLock=true; }
    caller.join();
    if(mode=="entry-stale") { assert(status==kIOReturnNotReady);noIO();assert(failedCasObserved==FreezeEntryBarrier::Closed); }
    else { assert(status==0&&unlocks==1&&submissions==1&&gFreezeEntryState==FreezeEntryBarrier::Closed);assert(freezeGateEnsure()==GF_OK&&allocations==1); }
  } else {
    setup();trackEvents=true;
    if(mode=="legacy") { assert(command(sync)==0);assert(unlocks==1&&submissions==1&&gFreezeEntryState==0);auto u=std::find(events.begin(),events.end(),"unlock"),l=std::find(events.begin(),events.end(),"leave");assert(l>u); }
    else if(mode=="cold-boundary") {
      assert(native_ufs_log_panic()==1);unsigned completed=0;
      for(uint64_t lba:{99ULL,100ULL,107ULL,108ULL,32ULL,200ULL,300ULL}) {
        auto r=hostWrite4k(0,lba,1,source,false,FreezeLogWrite);bool valid=lba==100||lba==107;printf("log lba=%llu status=0x%x\n",(unsigned long long)lba,r);assert(valid?r==0:r!=0);completed+=valid;
      }
      assert(hostWrite4k(0,107,2,source,false,FreezeLogWrite)!=0);
      assert(hostWrite4k(0,100,0,source,false,FreezeLogWrite)==kIOReturnBadArgument);
      assert(submissions==completed&&!hostHeld&&gFreezeEntryState==0);
    }
    else if(mode=="cold-post-range") {
      assert(native_ufs_log_panic()==1);dropLogAtLock=true;assert(command(sync,sync?FreezeLogSync:FreezeLogWrite,100)==kIOReturnNotReady);noIO();assert(unlocks==1);
    }
    else if(mode=="entry-nonok") {
      assert(argc>3);makeReady();admitFault=atoi(argv[3]);assert(command(sync)==kIOReturnNotReady);noIO();assert(!exits&&!releases);
    }
    else if(mode=="irq"||mode=="panic"||mode=="cold-owner"||mode=="cold-range"||mode=="cold-other"||mode=="cold-ok"||mode=="lock-fail"||mode=="post-poison"||mode=="post-irq"||mode=="post-panic"||mode=="ready-panic"||mode=="ready-irq"||mode=="ready-closed"||mode=="tracked"||mode=="tracked-validate"||mode=="tracked-retain") {
      bool ready=mode.rfind("ready",0)==0||mode.rfind("tracked",0)==0;if(ready)makeReady();
      if(mode=="irq"||mode=="ready-irq")irq=true;
      if(mode=="panic"||mode=="ready-panic")gHostPanic=true;
      FreezeCall call=FreezeOrdinary;uint64_t lba=32;
      if(mode.rfind("cold",0)==0||mode=="lock-fail") { assert(native_ufs_log_panic()==1);call=sync?FreezeLogSync:FreezeLogWrite;lba=100; }
      if(mode=="cold-owner")cookie=2;
      if(mode=="cold-range") { lba=99; if(sync)gLogRegionBlocks=0; }
      if(mode=="cold-other")call=FreezeOrdinary;
      if(mode=="lock-fail")tryAllowed=false;
      if(mode=="post-poison")poisonAtLock=true;
      if(mode=="post-irq")irqAtLock=true;
      if(mode=="post-panic")panicAtLock=true;
      if(mode=="ready-closed")assert(FreezeLegacyEntry::isClosed());
      if(mode=="tracked-validate")validateFault=GF_CLOSED;
      if(mode=="tracked-retain")exitFault=GF_CONTEXT;
      auto status=command(sync,call,lba);
      bool success=mode=="cold-ok"||mode=="tracked"||mode=="ready-closed";
      assert(status==(success?0:kIOReturnNotReady));
      if(success||mode=="tracked-retain") { assert(submissions==1&&unlocks==1);assert(submittedOpcode==(sync?0x35:0x2a));if(mode=="cold-ok"&&sync)puts("cold log sync emits whole-LUN SYNCHRONIZE CACHE(10), no LBA range"); } else noIO();
      if(mode=="tracked"||mode=="tracked-validate"||mode=="tracked-retain") {
        auto u=std::find(events.begin(),events.end(),"unlock"),e=std::find(events.begin(),events.end(),"exit");assert(u!=events.end()&&e>u);if(mode!="tracked-retain"){auto r=std::find(events.begin(),events.end(),"release");assert(r>e);}else retained(true);
      }
      assert((gFreezeEntryState&FreezeEntryBarrier::ActiveMask)==0);
    } else { fprintf(stderr,"unknown %s\n",mode.c_str());return 2; }
    for(auto&e:events)printf("%s ",e.c_str());puts("");
  }
  printf("PASS %s %s\n",mode.c_str(),sync?"sync":"write/unit");
}
