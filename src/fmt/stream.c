/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fmt/stream.h"
#include <string.h>

static uint32_t u32(const uint8_t *p)
{
  return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static unsigned u16(const uint8_t *p){return p[0]|(unsigned)p[1]<<8;}

void swat3_pcm_stream_rewind(struct swat3_pcm_stream *s)
{
  s->output_pos=s->decoded=s->byte_pos=0;s->bits=0;s->bit_pos=0;
  s->nbits=s->width=s->acc=s->step=s->failed=0;
  s->previous=s->current=0;
}

int swat3_pcm_stream_init_s16(struct swat3_pcm_stream *s,const int16_t *pcm,
                              size_t nsamples,uint32_t input_rate,uint32_t output_rate)
{
  if(!s||!pcm||!nsamples||nsamples>32u*1024u*1024u||input_rate<1000||input_rate>192000||!output_rate)
    return -1;
  memset(s,0,sizeof *s);
  s->format=0;s->channels=1;s->depth=16;
  s->data=(const uint8_t *)pcm;s->bytes=nsamples*2u;
  s->samples=nsamples;s->rate=input_rate;
  uint64_t count=(uint64_t)s->samples*output_rate/s->rate;
  if(!count||count>SIZE_MAX)return -1;
  s->output_samples=(size_t)count;s->output_rate=output_rate;
  swat3_pcm_stream_rewind(s);return 0;
}

int swat3_pcm_stream_init(struct swat3_pcm_stream *s,const uint8_t *data,
                         size_t bytes,uint32_t output_rate)
{
  if(!s||!data||!output_rate)return -1;
  memset(s,0,sizeof *s);
  if(bytes>=32&&!memcmp(data,"DNSE",4)&&u32(data+4)==0x100) {
    if(u32(data+20)!=16||u32(data+8)>bytes-32||u32(data+12)%2)return -1;
    s->format=1;s->data=data+32;s->bytes=u32(data+8);
    s->samples=u32(data+12)/2;s->rate=u32(data+16);
  } else if(bytes>=12&&!memcmp(data,"RIFF",4)&&!memcmp(data+8,"WAVE",4)) {
    int pcm=0;
    for(size_t off=12;off+8<=bytes;) {
      size_t n=u32(data+off+4);if(n>bytes-off-8)return -1;
      if(!memcmp(data+off,"fmt ",4)&&n>=16) {
        pcm=u16(data+off+8)==1;s->channels=(int)u16(data+off+10);
        s->rate=u32(data+off+12);s->depth=(int)u16(data+off+22);
      } else if(!memcmp(data+off,"data",4)){s->data=data+off+8;s->bytes=n;}
      off+=8+n+(n&1);
    }
    if(!pcm||!s->data||(s->channels!=1&&s->channels!=2)||(s->depth!=8&&s->depth!=16))return -1;
    size_t frame=(size_t)s->channels*(unsigned)s->depth/8;
    if(s->bytes%frame)return -1;
    s->samples=s->bytes/frame;
  } else return -1;
  if(!s->samples||s->samples>32u*1024u*1024u||s->rate<1000||s->rate>192000)return -1;
  uint64_t count=(uint64_t)s->samples*output_rate/s->rate;
  if(!count||count>SIZE_MAX)return -1;
  s->output_samples=(size_t)count;s->output_rate=output_rate;
  swat3_pcm_stream_rewind(s);return 0;
}

static uint32_t next_bit(struct swat3_pcm_stream *s)
{
  if(s->nbits==0) {
    if(s->byte_pos>=s->bytes){s->failed=1;return 0;}
    size_t avail=s->bytes-s->byte_pos;
    size_t nbytes=avail>=4u?4u:avail;
    uint32_t w=0;
    for(size_t k=0;k<nbytes;k++)w|=(uint32_t)s->data[s->byte_pos++]<<(8u*k);
    s->bits=w;s->nbits=(int)(nbytes*8u);
  }
  uint32_t bit=s->bits&1u;s->bits>>=1;s->nbits--;return bit;
}
static uint32_t take(struct swat3_pcm_stream *s,int n)
{
  if(n<=0||n>=32)return 0;
  uint32_t v=0;
  int off=(int)(s->bit_pos&31u);
  if(off+n>32) {
    int n1=32-off,n2=n-n1;
    uint32_t hi=0,lo=0;
    for(int i=0;i<n1;i++)hi|=next_bit(s)<<i;
    for(int i=0;i<n2;i++)lo|=next_bit(s)<<i;
    v=(hi<<n2)|lo;
  } else {
    for(int i=0;i<n;i++)v|=next_bit(s)<<i;
  }
  s->bit_pos+=(uint64_t)n;
  return v;
}
static int16_t sample(struct swat3_pcm_stream *s)
{
  if(!s->format) {
    const uint8_t *p=s->data+s->decoded*(unsigned)s->channels*(unsigned)s->depth/8;
    int total=0;
    for(int c=0;c<s->channels;c++) {
      total+=s->depth==16?(int16_t)u16(p+c*2):((int)p[c]-128)*256;
    }
    return (int16_t)(total/s->channels);
  }
  unsigned sign=0,magnitude=0;
  for(int guard=0;guard<16;guard++) {
    sign=take(s,1);magnitude=take(s,s->width);
    if(s->failed)return 0;
    if(sign&&!magnitude){s->width=(int)take(s,4);continue;}
    break;
  }
  int32_t d1=sign?-(int32_t)magnitude:(int32_t)magnitude;
  int64_t step64=(int64_t)s->step+d1;
  if(step64>INT32_MAX)step64=INT32_MAX;else if(step64<INT32_MIN)step64=INT32_MIN;
  s->step=(int32_t)step64;
  int64_t acc64=(int64_t)s->acc+step64;
  if(acc64>INT32_MAX)acc64=INT32_MAX;else if(acc64<INT32_MIN)acc64=INT32_MIN;
  s->acc=(int32_t)acc64;
  int64_t scaled=(int64_t)s->acc*32;
  if(scaled>32767)scaled=32767;else if(scaled< -32768)scaled=-32768;
  return (int16_t)scaled;
}

size_t swat3_pcm_stream_read(struct swat3_pcm_stream *s,int16_t *out,size_t count)
{
  if(!s||!out||s->failed)return 0;
  size_t written=0;
  while(written<count&&s->output_pos<s->output_samples) {
    uint64_t phase=(uint64_t)s->output_pos*s->rate;
    size_t at=(size_t)(phase/s->output_rate),next=at+1<s->samples?at+1:at;
    while(s->decoded<=next) {
      s->previous=s->current;s->current=sample(s);s->decoded++;
      if(s->failed)return written;
    }
    int16_t lo=next==at?s->current:s->previous;
    int64_t frac=(int64_t)(phase%s->output_rate);
    out[written++]=(int16_t)((lo*(s->output_rate-frac)+s->current*frac)/s->output_rate);
    s->output_pos++;
  }
  return written;
}
