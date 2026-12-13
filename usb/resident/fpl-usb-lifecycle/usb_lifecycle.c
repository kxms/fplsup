#include "usb_lifecycle.h"
static uint32_t stop_begun_ms;
#define STOP_LIMIT_MS 800u
#if defined(__arm__)
extern void fpl_usb_worker_entry(void*);
#define WORKER_ENTRY fpl_usb_worker_entry
#else
#define WORKER_ENTRY fpl_usb_lifecycle_worker
#endif
int fpl_usb_lifecycle_stopped(const FplUsbLifecycle*s){return s&&atomic_load_explicit(&s->ack,memory_order_acquire);}
static int quiesced(void*ctx){return fpl_usb_lifecycle_stopped(ctx);}
int fpl_usb_lifecycle_confirm(void*ctx){return quiesced(ctx);}
static void wait_stop(FplUsbLifecycle*s,unsigned early){
 const uint32_t begun=stop_begun_ms;
 for(unsigned n=0;n<STOP_LIMIT_MS;n++){
  if(fpl_usb_lifecycle_stopped(s)){return;}
  if((uint32_t)(s->ops.now_ms()-begun)>=STOP_LIMIT_MS)break;
  if(early && s->owner_step && s->owner_step(s->ops.ctx) &&
     (uint32_t)(s->ops.now_ms()-begun)>=32u &&
     (uint32_t)(s->ops.now_ms()-begun)<STOP_LIMIT_MS){
   /* Return only from GUI preparation. Never set ACK or close either gate. */
   atomic_store_explicit(&s->deferred,1,memory_order_release);
   return;
  }
  s->ops.delay_ms(1);
 }atomic_store(&s->timeout,1); /* Failure is observable; never fake drained. */
}
void fpl_usb_lifecycle_stop(void*ctx){FplUsbLifecycle*s=ctx;if(!s)return;
 uint32_t begun=s->ops.now_ms();stop_begun_ms=begun;
 atomic_store_explicit(&s->stop,1,memory_order_release);s->ops.request_stop(s->ops.ctx);
 wait_stop(s,1);
}
void fpl_usb_lifecycle_resume(FplUsbLifecycle*s){
 /* Final stop runs before GUI disarm. Spend only the original remaining
    budget. A late or absent worker receipt is never synthesized. */
 if(atomic_load_explicit(&s->deferred,memory_order_acquire))wait_stop(s,0);
}
void fpl_usb_lifecycle_grace(void*ctx){FplUsbLifecycle*s=ctx;if(s&&!fpl_usb_lifecycle_stopped(s))atomic_store(&s->timeout,1);/* No hook veneer to drain; all storage retained to reset. */}
void fpl_usb_lifecycle_worker(void*ctx){FplUsbLifecycle*s=ctx;atomic_store(&s->state,2);
 for(;;){if(atomic_load_explicit(&s->stop,memory_order_acquire)){s->ops.request_stop(s->ops.ctx);atomic_store(&s->state,3);}
  /* Only this worker writes rounds. Avoid an exclusive-access retry loop in
     the allocator's not-yet-characterized RAM mapping. Readers stay atomic. */
  int r=s->ops.run_once(s->ops.ctx);uint32_t rounds=atomic_load_explicit(&s->rounds,memory_order_relaxed);atomic_store_explicit(&s->rounds,rounds+1,memory_order_relaxed);
  if(r<0){atomic_store(&s->error,(uint32_t)r);atomic_store(&s->stop,1);s->ops.request_stop(s->ops.ctx);}
  if(atomic_load(&s->stop)&&s->ops.drained(s->ops.ctx)){atomic_store(&s->state,4);atomic_store_explicit(&s->ack,1,memory_order_release);s->ops.exit_task();/* Exit must not return. Retain memory if it does. */for(;;)s->ops.delay_ms(100);}
  s->ops.delay_ms(1);
 }
}
int fpl_usb_lifecycle_start(FplUsbLifecycle*s,const FplUsbLifecycleOps*o,FplLoaderApi*a){if(!s||!o||!a||!o->ctx||!o->run_once||!o->request_stop||!o->drained||!o->now_ms||!o->delay_ms||!o->start_task||!o->exit_task||!o->publish||a->stop_fn||a->grace_fn)return -1;
 s->ops=*o;atomic_init(&s->stop,0);atomic_init(&s->ack,0);atomic_init(&s->state,1);atomic_init(&s->rounds,0);atomic_init(&s->error,0);atomic_init(&s->timeout,0);s->task_id=0;s->owner_step=0;atomic_init(&s->deferred,0);
 a->stop_ctx=(uint32_t)(uintptr_t)s;a->grace_fn=(uint32_t)(uintptr_t)fpl_usb_lifecycle_grace;a->quiesce_fn=(uint32_t)(uintptr_t)quiesced;a->restore_failed=0;atomic_thread_fence(memory_order_release);a->stop_fn=(uint32_t)(uintptr_t)fpl_usb_lifecycle_stop;o->publish();
 int id=o->start_task(WORKER_ENTRY,s);s->task_id=id;if(id<=0){atomic_store(&s->error,(uint32_t)id);atomic_store(&s->stop,1);atomic_store(&s->state,5);atomic_store_explicit(&s->ack,1,memory_order_release);return -1;}return 0;
}
