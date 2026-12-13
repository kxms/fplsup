#ifndef FPL_USB_LIFECYCLE_H
#define FPL_USB_LIFECYCLE_H
#include <stdint.h>
#include <stdatomic.h>
#include "../fpl-device-hdr/loader_api.h"
typedef struct {
 void *ctx;
 int (*run_once)(void *); /* bounded native wait, max50ms; <0 transport fault */
 void (*request_stop)(void *); /* atomic only, callable in power-off task */
 int (*drained)(void *); /* true only no armed EP, no outstanding native IO */
 uint32_t (*now_ms)(void);
 void (*delay_ms)(uint32_t);
 int (*start_task)(void (*)(void *),void *);
 void (*exit_task)(void);
 void (*publish)(void);
} FplUsbLifecycleOps;
typedef struct {
 FplUsbLifecycleOps ops;
 _Atomic uint32_t stop,ack,state,rounds,error,timeout;
 int task_id;
 /* Optional progress on the original native caller only; never on the worker. */
 int (*owner_step)(void *); /* 1: pending native GUI event must run */
 _Atomic unsigned deferred;
} FplUsbLifecycle;
/* All ctx/ops/code must be owned, durable, executable at actual heap address.
   Caller pins firmware APIs and keeps original three descriptor words journaled. */
int fpl_usb_lifecycle_start(FplUsbLifecycle *,const FplUsbLifecycleOps *,FplLoaderApi *);
void fpl_usb_lifecycle_worker(void *);
void fpl_usb_lifecycle_stop(void *);
void fpl_usb_lifecycle_resume(FplUsbLifecycle *);
void fpl_usb_lifecycle_grace(void *);
int fpl_usb_lifecycle_stopped(const FplUsbLifecycle *);
int fpl_usb_lifecycle_confirm(void *);
#endif
