#include <stdint.h>
#include <stddef.h>
typedef uint8_t u8; typedef uint32_t u32;
/* 6bpp: dictionary + RLE. returns compressed bytes read, 0 on failure */
u32 dec6(const u8*r,u32 rl,u32 s,u32 t,u8*o,u32 n){u32 p=s,d=0;u8 last=0;
 if(t+256>rl)return 0;
 while(d<n){ if(p>=rl)return 0; u8 c=r[p++],q[2];int k=1;q[0]=c;
  if(c&0x80){q[0]=r[t+(c&127)*2];q[1]=r[t+(c&127)*2+1];k=2;}
  for(int i=0;i<k&&d<n;i++){u8 b=q[i]; if(b&0x40){int m=(b&63)+1;while(m--&&d<n)o[d++]=last;}else{last=b;o[d++]=b&63;}}}
 return p-s;}
/* 8bpp: control byte + dictionary, a repeated byte is followed by a run length */
u32 dec8(const u8*r,u32 rl,u32 s,u32 t,u8*o,u32 n){u32 p=s,d=0;int a=-2,b2=-1;
 if(t+256>rl)return 0;
 while(d<n){ if(p+9>=rl)return 0; u8 ctl=r[p++];
  for(int i=0;i<8&&d<n;i++,ctl<<=1){u8 c=r[p++],q[2];int k=1;q[0]=c;
   if(ctl&0x80){q[0]=r[(t+c*2)];q[1]=r[t+c*2+1];k=2;}
   for(int j=0;j<k&&d<n;j++){u8 v=q[j]; if(a==b2){int m=(v+1)&255;while(m--&&d<n)o[d++]=a;b2=-1;a=-2;}else{b2=a;a=v;o[d++]=v;}}}}
 return p-s;}
