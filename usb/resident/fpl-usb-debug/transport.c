#include "transport.h"
static uint32_t rd32(const uint8_t*p){return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static void wr32(uint8_t*p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(i*8));}
static unsigned rd16(const uint8_t*p){return p[0]|((unsigned)p[1]<<8);}
static void wr16(uint8_t*p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
uint32_t fpl_usb_crc(const uint8_t*p,unsigned n){uint32_t c=~0u;for(unsigned i=0;i<n;i++){c^=p[i];for(unsigned k=0;k<8;k++)c=(c>>1)^(0xedb88320u&-(c&1));}return ~c;}
int fpl_usb_transport_init(struct fpl_usb_transport*s,const struct fpl_usb_io*io,void*frame,uint32_t cpu,unsigned bytes){if(!s||!io||!frame||bytes<1024||(cpu&63)||cpu<0x40000000u||cpu>0x7ffffc00u||!io->admitted||!io->arm||!io->done||!io->wait||!io->cancel||!io->sync||!io->read)return -1;*s=(struct fpl_usb_transport){0};s->io=*io;s->frame=frame;s->frame_cpu=cpu;atomic_init(&s->stop,0);return 0;}
void fpl_usb_transport_request_stop(void*p){struct fpl_usb_transport*s=p;atomic_store_explicit(&s->stop,1,memory_order_release);}
int fpl_usb_transport_drained(void*p){struct fpl_usb_transport*s=p;return atomic_load_explicit(&s->stop,memory_order_acquire)&&!s->armed&&s->stage==0;}
int fpl_usb_window_add(struct fpl_usb_transport*s,uint32_t a,uint32_t n,const void*p){if(!s||!p||!n||n>4096||s->window_count>=4||s->stage||a<0x40000000u||a>0x80000000u-n)return -1;for(unsigned i=0;i<s->window_count;i++){struct fpl_usb_read_window*w=&s->windows[i];if(a<w->base+w->bytes&&w->base<a+n)return -1;}s->windows[s->window_count++]=(struct fpl_usb_read_window){a,n,p};return 0;}
static int snapshot_read(struct fpl_usb_transport*s,uint32_t a,uint8_t*d,unsigned n){for(unsigned i=0;i<s->window_count;i++){struct fpl_usb_read_window*w=&s->windows[i];if(a>=w->base&&n<=w->bytes&&a-w->base<=w->bytes-n){if(!s->generation)return -1;const uint8_t*p=w->view+(a-w->base);for(unsigned j=0;j<n;j++)d[j]=p[j];return 0;}}return s->io.read(s->io.ctx,a,d,n);}
/* Run on the sole transport owner, once at observed loss and again at
   stop if the driver still owned the transfer. Never send on a lost link. */
static int retire_offline(struct fpl_usb_transport*s){
 unsigned ep=s->armed;
 if(!ep)return 1;
 if(!s->io.retired){s->drain_code=14;return 0;}
 unsigned stopping=atomic_load_explicit(&s->stop,memory_order_acquire);
 int reason=s->io.retired(s->io.ctx,ep,s->frame_cpu,stopping);
 if(reason==16 && stopping && ep==1)s->drain_code=4;
 else if(reason==3 && ep==1)s->drain_code=3;
 else if(!reason)s->drain_code=ep;
 else{s->drain_code=reason>=5&&reason<=15?(unsigned)reason:14;return 0;}
 s->stream_remaining=0;s->armed=0;s->stage=0;
 return 1;
}
static int cancel(struct fpl_usb_transport*s){
 s->stream_remaining=0;
 unsigned ep=s->armed;
 if(!ep)return 1;
 if(!s->io.admitted(s->io.ctx)){
  return retire_offline(s);
 }else{
  if(s->io.cancel(s->io.ctx,ep)){s->drain_code=14;return 0;}
  s->drain_code=15;
 }
 s->armed=0;s->stage=0;return 1;
}
static void finish_reply(uint8_t*f,unsigned wire,unsigned status,const uint8_t*payload,unsigned n){
 for(unsigned i=0;i<wire-20;i++)f[20+i]=i<n?payload[i]:0;
 wr32(f,0x48535046u);f[4]=wire==1024?2:1;wr16(f+6,0);wr16(f+12,n);wr16(f+14,status);
 wr32(f+16,0);wr32(f+16,fpl_usb_crc(f,wire));
}
static void stream_advance(struct fpl_usb_transport*s,unsigned bytes){
 s->stream_remaining-=bytes;
 wr32(s->stream_request+8,rd32(s->stream_request+8)+bytes);
}
static void stream_reply(struct fpl_usb_transport*s){
 uint8_t payload[1004];unsigned n=0;
 unsigned bytes=s->stream_remaining<988u?s->stream_remaining:988u;
 wr32(s->stream_request+12,bytes);
 int failed=s->test_command(s->test_ctx,24,s->stream_request,16,payload,sizeof payload,&n)||n!=bytes+16;
 if(failed){s->stream_remaining=0;n=0;}else stream_advance(s,bytes);
 finish_reply(s->frame,1024,failed?6:0,payload,n);
}
static void response(struct fpl_usb_transport*s){uint8_t*f=s->frame;unsigned status=0,n=0;uint8_t payload[1004]={0};unsigned wire=s->message_bytes==1024?1024:64;unsigned version=wire==1024?2:1;uint32_t crc=rd32(f+16);wr32(f+16,0);
 if(rd32(f)!=0x48535046u||f[4]!=version||rd16(f+6)||rd16(f+12)>wire-20||rd16(f+14)||crc!=fpl_usb_crc(f,wire)){status=1;}
 else if(version==2&&f[5]!=11&&f[5]!=19&&!(f[5]>=20&&f[5]<=27)&&f[5]!=29){status=2;}
 else if(f[5]==0&&rd16(f+12)==0){wr32(payload,0x474e4f50u);n=4;}
 else if(f[5]==5&&rd16(f+12)==0){wr32(payload,0x314c5046u);wr32(payload+4,s->replies);wr32(payload+8,s->faults);wr32(payload+12,s->holds);wr32(payload+16,s->frame_cpu);n=20;}
 else if(f[5]==8&&rd16(f+12)==0){uint32_t summary[4];if(s->plugin_control&&s->plugin_control(s->plugin_ctx,16,summary))status=6;else{wr32(payload,0x21455942u);n=4;s->stop_after_reply=1;}}
 else if(f[5]==9&&rd16(f+12)==0){if(s->refresh&&s->refresh(s->refresh_ctx))status=4;else{if(++s->generation==0)s->generation=1;wr32(payload,0x31414944u);wr32(payload+4,s->window_count);wr32(payload+8,s->generation);for(unsigned i=0;i<s->window_count;i++){wr32(payload+12+8*i,s->windows[i].base);wr32(payload+16+8*i,s->windows[i].bytes);}n=12+8*s->window_count;}}
 else if(f[5]==7&&rd16(f+12)==8){uint32_t a=rd32(f+20),len=rd32(f+24);if(!len||len>36||snapshot_read(s,a,payload+8,len))status=3;else{wr32(payload,a);wr32(payload+4,len);n=8+len;}}
 else if(f[5]>=10&&f[5]<=13&&s->upload_locked&&s->upload_locked(s->test_ctx)){status=6;}
 else if(f[5]==10&&rd16(f+12)==8&&s->upload.begin){if(s->upload.begin(s->upload.ctx,rd32(f+20),rd32(f+24)))status=5;else{wr32(payload,0x31475055u);n=4;}}
 else if(f[5]==11&&rd16(f+12)>=5&&s->upload.chunk){unsigned length=rd16(f+12)-4;if(s->upload.chunk(s->upload.ctx,rd32(f+20),f+24,length))status=5;else{wr32(payload,rd32(f+20)+length);n=4;}}
 else if(f[5]==12&&!rd16(f+12)&&s->upload.seal){uint32_t summary[3];if(s->upload.seal(s->upload.ctx,summary))status=5;else{for(unsigned j=0;j<3;j++)wr32(payload+4*j,summary[j]);n=12;}}
 else if(f[5]==13&&!rd16(f+12)&&s->upload.abort){s->upload.abort(s->upload.ctx);wr32(payload,0x54524241u);n=4;}
 else if(((f[5]>=15&&f[5]<=17)||f[5]==28||f[5]==FPL_USB_PLUGIN_IDENTITY)&&!rd16(f+12)&&s->plugin_control){uint32_t summary[4];if(s->plugin_control(s->plugin_ctx,f[5],summary))status=6;else{for(unsigned j=0;j<4;j++)wr32(payload+4*j,summary[j]);n=16;}}
 else if(f[5]==FPL_USB_PLUGIN_RETIRE&&rd16(f+12)==8&&s->plugin_retire){
  uint32_t base=rd32(f+20),generation=rd32(f+24),summary[4];
  if(base<0x40000000u||base>=0x80000000u||(base&3u)||!generation||
     s->plugin_retire(s->plugin_ctx,base,generation,summary))status=6;
  else{for(unsigned j=0;j<4;j++)wr32(payload+4*j,summary[j]);n=16;}
 }
 else if(f[5]==19&&rd16(f+12)==8&&s->plugin_read){uint32_t at=rd32(f+20),len=rd32(f+24);if(!len||len>(wire-28)||s->plugin_read(s->plugin_ctx,at,payload+8,len))status=6;else{wr32(payload,at);wr32(payload+4,len);n=8+len;}}
 else if(f[5]==18&&!rd16(f+12)){wr32(payload,0x31504143u);wr32(payload+4,(s->upload.begin?2u:0)|(s->plugin_control?4u:0)|1u|8u);wr32(payload+8,2097152);wr32(payload+12,FPL_USB_PLUGIN_MAX_BYTES);n=16;}
 else if(f[5]==29&&version==2&&rd16(f+12)==16&&s->test_command){
  for(unsigned j=0;j<16;j++)s->stream_request[j]=f[20+j];
  unsigned bytes=rd32(s->stream_request+12);
  unsigned first=bytes<988u?bytes:988u;
  if(!bytes||bytes>65536u||s->test_command(s->test_ctx,29,s->stream_request,16,payload,wire-20,&n)||n!=first+16){
   status=6;n=0;
  }else{s->stream_remaining=bytes;stream_advance(s,first);}
 }
 else if(f[5]>=20&&f[5]<=27&&s->test_command){if(s->test_command(s->test_ctx,f[5],f+20,rd16(f+12),payload,wire-20,&n))status=6;}
 else status=2;
 finish_reply(f,wire,status,payload,n);
}
static void arm_reply(struct fpl_usb_transport*s){
 struct fpl_usb_io*i=&s->io;
 i->sync(i->ctx);s->armed=2;s->stage=2;s->in_slices=0;
 int e=i->arm(i->ctx,2,s->frame_cpu,s->message_bytes);
 if(e){s->faults++;s->last_error=(unsigned)e;s->stage=3;}
}
int fpl_usb_transport_run_once(void*p){struct fpl_usb_transport*s=p;struct fpl_usb_io*i=&s->io;
 if(atomic_load_explicit(&s->stop,memory_order_acquire)){(void)cancel(s);return 0;}
 if(!i->admitted(i->ctx)){
  if(!s->link_lost && !s->armed && i->idle_out)(void)i->idle_out(i->ctx,2u,s->frame_cpu);
  if(!s->link_lost && s->armed)(void)retire_offline(s);
  s->link_lost=1;s->holds++;return 0;
 }
 /* Gadget reconstruction can replace/reset TRBs. Never interpret a cleared
    old HWO as a freshly received frame after reconnect. Retain ownership until
    native cancellation is confirmed, then arm a new OUT transaction. */
 if(s->link_lost){if(!cancel(s))return 0;s->stage=0;s->in_slices=0;s->link_lost=0;return 0;}
 if(i->idle_out && (s->stage==0u || (s->stage==1u && s->armed==1u))){
  int idle=i->idle_out(i->ctx,s->stage,s->frame_cpu);
  if(idle==3 && s->stage==1u && s->armed==1u){
   s->drain_code=3;s->armed=0;s->stage=0;return 0;
  }
  if(idle!=0)return 0;
 }
 if(s->stage==0){s->drain_code=0;for(unsigned j=0;j<1024;j++)s->frame[j]=0;i->sync(i->ctx);s->armed=1;s->stage=1;int e=i->arm(i->ctx,1,s->frame_cpu,1024);if(e){s->last_error=(unsigned)e;s->faults++;s->stage=3;}return 0;}
 if(s->stage==3){(void)cancel(s);return 0;}
 unsigned ep=s->armed;int completed=i->done(i->ctx,ep);if(completed<0){i->wait(i->ctx,ep,20);
 if(ep==1 && !i->admitted(i->ctx)){
  (void)retire_offline(s);
  s->link_lost=1;s->holds++;return 0;
 }
 if(s->stage==2&&++s->in_slices>=15){s->faults++;s->stage=3;}return 0;}
 i->sync(i->ctx);s->armed=0;if(s->stage==2){s->replies++;
 if(s->stream_remaining&&completed==1024){stream_reply(s);arm_reply(s);return 0;}
 s->stream_remaining=0;s->stage=0;if(s->stop_after_reply)atomic_store_explicit(&s->stop,1,memory_order_release);return 0;}
 /* HWO cleared is authoritative; require exactly64 bytes, not stale event bits. */
 s->message_bytes=completed==1024?1024:64;if(completed!=64&&completed!=1024){for(unsigned j=0;j<1024;j++)s->frame[j]=0;}response(s);arm_reply(s);
 return 0;
}
