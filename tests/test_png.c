/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "render/raster3d.h"

#define CHECK(x) do { if(!(x)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); return 1; } } while(0)

/* Linker interposition keeps deterministic allocation faults out of the API. */
void *__real_malloc(size_t size);
static unsigned fail_at, allocations;
void *__wrap_malloc(size_t size)
{
  if(fail_at&&++allocations==fail_at)return NULL;
  return __real_malloc(size);
}

int main(void)
{
  char path[1024];
  snprintf(path,sizeof path,"%s/swat3-png-XXXXXX",getenv("TMPDIR")?getenv("TMPDIR"):".");
  int fd=mkstemp(path);CHECK(fd>=0);
  const char prior[]="previous capture";
  CHECK(write(fd,prior,sizeof prior)==sizeof prior);CHECK(!close(fd));
  uint32_t pixel=0x123456ffu;
  /* Path buffer, encoder buffer and each of the three chunk allocations. */
  for(unsigned i=1;i<=5;i++) {
    fail_at=i;allocations=0;
    int rc=swat3_write_png(path,&pixel,1,1);fail_at=0;
    CHECK(rc==-1);
    FILE *f=fopen(path,"rb");CHECK(f);char bytes[sizeof prior+1];
    CHECK(fread(bytes,1,sizeof bytes,f)==sizeof prior);
    CHECK(!memcmp(bytes,prior,sizeof prior));CHECK(!fclose(f));
  }
  CHECK(!swat3_write_png(path,&pixel,1,1));
  FILE *f=fopen(path,"rb");CHECK(f);unsigned char signature[8];
  CHECK(fread(signature,1,8,f)==8&&signature[0]==0x89&&signature[1]=='P');
  CHECK(!fclose(f)&&!unlink(path));return 0;
}
