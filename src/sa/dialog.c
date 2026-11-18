/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sa/dialog.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int equal(const char *a,const char *b)
{
  while(*a&&*b)if(toupper((unsigned char)*a++)!=toupper((unsigned char)*b++))return 0;
  return *a==*b;
}

int swat3_dialog_matches(const struct swat3_dialog_cue *cue,
                          const char *noun,const char *verb,const char *variant)
{
  return cue&&noun&&verb&&variant&&equal(cue->noun,noun)&&
         equal(cue->verb,verb)&&equal(cue->variant,variant);
}

static void append_text(char *dst,size_t capacity,const char *text)
{
  while(isspace((unsigned char)*text))text++;
  size_t n=strlen(dst);
  if(n&&*text&&n+1<capacity)dst[n++]=' ';
  for(;*text&&n+1<capacity;text++)if(*text!='"'&&*text!='\r')dst[n++]=*text;
  while(n&&isspace((unsigned char)dst[n-1]))n--;
  dst[n]=0;
}

/* Caption prose can start with digits. Only a numbered actor followed by a
 * delivery marker (or a quote) starts a new speaker record. */
static int speaker_line(const char *p,char *speaker,char *delivery)
{
  if(!isdigit((unsigned char)*p))return 0;
  while(isdigit((unsigned char)*p))p++;
  if(!isspace((unsigned char)*p))return 0;
  while(isspace((unsigned char)*p))p++;
  size_t n=0;while(p[n]&&!isspace((unsigned char)p[n]))n++;
  if(!n||n>=32)return 0;
  const char *q=p+n;while(isspace((unsigned char)*q))q++;
  if(*q!='['&&*q!='"'&&*q!='.'&&!(q[0]=='R'&&isspace((unsigned char)q[1])))return 0;
  memcpy(speaker,p,n);speaker[n]=0;
  const char *end=strchr(q,'"');if(!end)end=q+strlen(q);
  n=(size_t)(end-q);while(n&&isspace((unsigned char)q[n-1]))n--;
  if(n>=16)n=15;
  memcpy(delivery,q,n);delivery[n]=0;return 1;
}

int swat3_dialog_parse(const char *text,size_t len,struct swat3_dialog *out)
{
  if(!out)return -1;
  memset(out,0,sizeof *out);
  if(!text)return -1;
  char noun[32]="",variant[32]="",verb[32]="",pending[512]="";
  char speaker[32]="",delivery[16]="";
  size_t capacity=0;
  struct swat3_dialog_cue *last=NULL;
  int caption_open=0;
  for(size_t pos=0;pos<len;) {
    size_t end=pos;while(end<len&&text[end]!='\n')end++;
    size_t n=end-pos;
    /* A partial long line must not masquerade as a valid header/token. */
    if(n>=2048)goto fail;
    char line[2048],one[64]="",two[64]="";
    memcpy(line,text+pos,n);line[n]=0;pos=end<len?end+1:end;
    char *p=line;while(isspace((unsigned char)*p))p++;
    if(!*p||*p=='/'||*p==';')continue;
    int nt=sscanf(p,"%63s %63s",one,two);
    int wave=strlen(one)==12&&one[8]=='.';
    if(caption_open&&!wave&&*p!='['&&(p!=line||isdigit((unsigned char)*p))) {
      append_text(last?last->text:pending,sizeof pending,p);
    } else if(p==line) {
      if(nt!=2||strlen(one)>=sizeof noun||strlen(two)>=sizeof variant)goto fail;
      strcpy(noun,one);strcpy(variant,two);verb[0]=pending[0]=0;last=NULL;caption_open=0;
      speaker[0]=delivery[0]=0;
    } else if(wave) {
      int valid=1;
      for(size_t k=0;k<12;k++)if(k!=8&&!isalnum((unsigned char)one[k])&&one[k]!='_')valid=0;
      if(!valid||!*noun||!*verb)goto fail;
      if(out->count==8192)goto fail;
      if(out->count==capacity) {
        capacity=capacity?capacity*2:64;
        void *next=realloc(out->cues,capacity*sizeof *out->cues);
        if(!next)goto fail;
        out->cues=next;
      }
      last=&out->cues[out->count++];memset(last,0,sizeof *last);
      strcpy(last->noun,noun);strcpy(last->verb,verb);strcpy(last->variant,variant);
      strcpy(last->speaker,speaker);strcpy(last->delivery,delivery);
      memcpy(last->wave,one,8);memcpy(last->wave+8,one+9,3);
      strcpy(last->text,pending);pending[0]=0;
      append_text(last->text,sizeof last->text,p+12);
    } else if(speaker_line(p,speaker,delivery)) {
      pending[0]=0;last=NULL;
      const char *quote=strchr(p,'"');
      if(quote)append_text(pending,sizeof pending,quote);
    } else if(p-line<=2&&nt==1&&*p!='['&&*p!='"'&&strlen(one)<sizeof verb) {
      strcpy(verb,one);pending[0]=0;last=NULL;
      speaker[0]=delivery[0]=0;
    } else if(*p=='[') {
      /* Retain script requests separately from subtitles. Their execution
       * must not depend on the audio device or decoder completion time. */
      struct swat3_dialog_instruction instruction={0};char extra[2];
      char *end=strchr(p,']');
      if(!end||!last||out->ninstructions==8192)goto fail;
      if(end[1]&&strchr(end+1,'"')) {
        append_text(last->text,sizeof last->text,strchr(end+1,'"'));
        for(const char *q=end+1;*q;q++)if(*q=='"')caption_open=!caption_open;
        continue;
      }
      *end=0;
      if(sscanf(p+1,"%31s %31s %31s %1s",instruction.noun,instruction.verb,
                instruction.variant,extra)!=3)goto fail;
      instruction.after_cue=out->count-1;
      void *next=realloc(out->instructions,(out->ninstructions+1)*sizeof instruction);
      if(!next)goto fail;
      out->instructions=next;out->instructions[out->ninstructions++]=instruction;
    } else {
      if(last)append_text(last->text,sizeof last->text,p);
      else if(*pending)append_text(pending,sizeof pending,p);
    }
    for(const char *q=p;*q;q++)if(*q=='"')caption_open=!caption_open;
  }
  return 0;
fail:
  swat3_dialog_free(out);return -1;
}

void swat3_dialog_free(struct swat3_dialog *dialog)
{
  if(!dialog)return;
  free(dialog->cues);free(dialog->instructions);memset(dialog,0,sizeof *dialog);
}
