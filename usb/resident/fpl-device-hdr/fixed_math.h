#ifndef FPL_FIXED_MATH_H
#define FPL_FIXED_MATH_H
#include <stdint.h>
/* Divisors must be nonzero; caller validates limits. No ARM divide helpers. */
static inline uint64_t fpl_udiv64(uint64_t a,uint64_t b){uint64_t q=0;unsigned shift=0;while(b<=(a>>1)){b<<=1;shift++;}do{if(a>=b){a-=b;q|=(uint64_t)1<<shift;}b>>=1;}while(shift--);return q;}
static inline uint32_t fpl_udiv32(uint32_t a,uint32_t b){return (uint32_t)fpl_udiv64(a,b);}
/* log2 of a Q16 ratio >=1, clamped to 8. Returned EV Q16. */
static inline uint32_t fpl_log_gain(uint32_t ratio){if(ratio<=65536)return 0;if(ratio>=524288)return 196608;unsigned integer=0;while(ratio>=131072){ratio>>=1;integer++;}uint64_t y=(uint64_t)ratio<<14;uint32_t fraction=0;for(unsigned i=0;i<16;i++){y=(y*y)>>30;if(y>=((uint64_t)2<<30)){y>>=1;fraction|=1u<<(15-i);}}return (integer<<16)|fraction;}
#endif
