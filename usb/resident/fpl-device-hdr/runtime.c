#include <stddef.h>
/* Freestanding ARM EABI memory primitives. Compile with -fno-builtin to keep
   these leaf byte loops independent of the camera's libc and private ABI. */
void __aeabi_memcpy(void*d,const void*s,size_t n){unsigned char*out=d;const unsigned char*in=s;for(size_t i=0;i<n;i++)out[i]=in[i];}
void __aeabi_memcpy4(void*d,const void*s,size_t n){__aeabi_memcpy(d,s,n);}
void __aeabi_memcpy8(void*d,const void*s,size_t n){__aeabi_memcpy(d,s,n);}
void __aeabi_memset(void*d,size_t n,int c){unsigned char*out=d;for(size_t i=0;i<n;i++)out[i]=(unsigned char)c;}
void __aeabi_memset4(void*d,size_t n,int c){__aeabi_memset(d,n,c);}
void __aeabi_memset8(void*d,size_t n,int c){__aeabi_memset(d,n,c);}
void __aeabi_memclr(void*d,size_t n){__aeabi_memset(d,n,0);}
void __aeabi_memclr4(void*d,size_t n){__aeabi_memset(d,n,0);}
void __aeabi_memclr8(void*d,size_t n){__aeabi_memset(d,n,0);}
