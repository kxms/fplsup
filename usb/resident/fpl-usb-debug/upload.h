#ifndef FPL_USB_UPLOAD_H
#define FPL_USB_UPLOAD_H
#include <stdint.h>
#define FPL_USB_PLUGIN_MAX_BYTES 524288u
struct fpl_usb_upload {void*ctx;int(*begin)(void*,uint32_t,uint32_t);int(*chunk)(void*,uint32_t,const uint8_t*,unsigned);int(*seal)(void*,uint32_t[3]);void(*abort)(void*);};
struct fpl_usb_staging {uint8_t*data;uint32_t capacity,total,received,expected,crc,state,verify_pos,verify_crc;};
int fpl_stage_begin(struct fpl_usb_staging*,uint32_t,uint32_t);
int fpl_stage_chunk(struct fpl_usb_staging*,uint32_t,const uint8_t*,unsigned);
int fpl_stage_seal(struct fpl_usb_staging*,uint32_t[3]);
void fpl_stage_abort(struct fpl_usb_staging*);
#endif
