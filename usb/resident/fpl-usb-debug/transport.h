#ifndef FPL_USB_TRANSPORT_H
#define FPL_USB_TRANSPORT_H
#include <stdint.h>
#include <stdatomic.h>
#include "upload.h"
/* Native calls may internally spin; bounded wait slices do not bound DEPCMD. */
struct fpl_usb_io {void*ctx;int(*admitted)(void*);int(*arm)(void*,unsigned,uint32_t,unsigned);int(*done)(void*,unsigned);void(*wait)(void*,unsigned,unsigned);int(*cancel)(void*,unsigned);void(*sync)(void*);int(*read)(void*,uint32_t,uint8_t*,unsigned);int(*retired)(void*,unsigned,uint32_t,unsigned);
 /* Worker-only idle OUT: -1 pending, 0 normal, 1 parked, 3 verified end. */
 int(*idle_out)(void*,unsigned,uint32_t);};
struct fpl_usb_read_window {uint32_t base,bytes;const uint8_t*view;};
#define FPL_USB_PLUGIN_IDENTITY 63u
#define FPL_USB_PLUGIN_RETIRE 64u
struct fpl_usb_transport {struct fpl_usb_io io;uint8_t*frame;uint32_t frame_cpu;_Atomic unsigned stop,stage,armed;unsigned drain_code;unsigned replies,faults,holds,last_error,in_slices,stop_after_reply,link_lost;struct fpl_usb_read_window windows[4];unsigned window_count,generation;int(*refresh)(void*);void*refresh_ctx;struct fpl_usb_upload upload;int(*plugin_control)(void*,unsigned,uint32_t[4]);void*plugin_ctx;int(*plugin_read)(void*,uint32_t,uint8_t*,unsigned);unsigned message_bytes;uint8_t stream_request[16];unsigned stream_remaining;int(*test_command)(void*,unsigned,const uint8_t*,unsigned,uint8_t*,unsigned,unsigned*);void*test_ctx;int(*upload_locked)(void*);int(*plugin_retire)(void*,uint32_t,uint32_t,uint32_t[4]);};
/* Init-time registration only. Host can read snapshots, never register a range.
   CMD9 refreshes/freeze snapshots; CMD7 reads <=36 bytes until next CMD9. */
int fpl_usb_window_add(struct fpl_usb_transport*,uint32_t,uint32_t,const void*);
int fpl_usb_transport_init(struct fpl_usb_transport*,const struct fpl_usb_io*,void*,uint32_t,unsigned);
int fpl_usb_transport_run_once(void*);
void fpl_usb_transport_request_stop(void*);
int fpl_usb_transport_drained(void*);
uint32_t fpl_usb_crc(const uint8_t*,unsigned);
const struct fpl_usb_io*fpl_usb_native_io(void);
int fpl_usb_native_profile(void);
#endif
