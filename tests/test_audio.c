/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Synthetic PCM + real mixer/device, sample-rate conversion and D-009 isolation. */
#define _POSIX_C_SOURCE 200809L
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/stat.h>
#include <math.h>

#include "sa/audio.h"
#include "sa/dialog.h"
#include "sa/music.h"
#include "fmt/mission.h"
#include "fmt/shell.h"
#include "fmt/stream.h"
#include "vfs/mods.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static void put32(uint8_t *b, uint32_t v)
{
  for (int i = 0; i < 4; i++) b[i] = (uint8_t)(v >> (8 * i));
}

static int write_wave(const char *dir, const char *name, uint32_t rate)
{
  char path[1024];
  snprintf(path, sizeof path, "%s/%s.wav", dir, name);
  FILE *f = fopen(path, "wb");
  CHECK(f);
  uint8_t b[44 + 128];
  memset(b, 0, sizeof b);
  memcpy(b, "RIFF", 4); put32(b + 4, sizeof b - 8);
  memcpy(b + 8, "WAVEfmt ", 8); put32(b + 16, 16);
  b[20] = 1; b[22] = 1; put32(b + 24, rate); put32(b + 28, rate * 2);
  b[32] = 2; b[34] = 16; memcpy(b + 36, "data", 4); put32(b + 40, 128);
  for (int i = 0; i < 64; i++) {
    int16_t sample = (i & 4) ? 10000 : -10000;
    b[44 + i * 2] = (uint8_t)sample;
    b[45 + i * 2] = (uint8_t)((uint16_t)sample >> 8);
  }
  CHECK(fwrite(b, 1, sizeof b, f) == sizeof b);
  CHECK(fclose(f) == 0);
  return 0;
}

static void stream_bit(uint8_t *data,size_t *bit,unsigned value,unsigned count)
{
  for(unsigned i=0;i<count;i++,(*bit)++)data[*bit/8]|=((value>>i)&1u)<<(*bit%8);
}
static int test_stream_decoder(void)
{
  uint8_t cmp[128]={0};memcpy(cmp,"DNSE",4);put32(cmp+4,0x100);
  put32(cmp+12,346);put32(cmp+20,16);size_t bit=32*8;
  stream_bit(cmp,&bit,1,1);stream_bit(cmp,&bit,1,4); /* Switch to one-bit steps. */
  for(int i=0;i<173;i++){stream_bit(cmp,&bit,0,1);stream_bit(cmp,&bit,1,1);}
  size_t bytes=(bit+7)/8;put32(cmp+8,(uint32_t)(bytes-32));
  const unsigned rates[]={11025,22050,44100};
  for(int r=0;r<3;r++) {
    put32(cmp+16,rates[r]);struct swat3_pcm pcm={0};CHECK(!swat3_fmt_load_cmp(cmp,bytes,&pcm));
    struct swat3_pcm_stream s;CHECK(!swat3_pcm_stream_init(&s,cmp,bytes,SWAT3_AUDIO_RATE));
    int16_t got[400],again[400];size_t n=0;
    while(n<s.output_samples) {
      size_t count=1+n%13;if(count>s.output_samples-n)count=s.output_samples-n;
      CHECK(swat3_pcm_stream_read(&s,got+n,count)==count);n+=count;
    }
    CHECK(n==pcm.nsamples*SWAT3_AUDIO_RATE/pcm.sample_rate);
    for(size_t i=0;i<n;i++) {
      uint64_t phase=(uint64_t)i*pcm.sample_rate;size_t at=phase/SWAT3_AUDIO_RATE;
      size_t next=at+1<pcm.nsamples?at+1:at;int64_t frac=phase%SWAT3_AUDIO_RATE;
      CHECK(got[i]==(int16_t)((pcm.samples[at]*(SWAT3_AUDIO_RATE-frac)+pcm.samples[next]*frac)/SWAT3_AUDIO_RATE));
    }
    swat3_pcm_stream_rewind(&s);CHECK(swat3_pcm_stream_read(&s,again,n)==n&&!memcmp(got,again,n*sizeof *got));
    CHECK(!swat3_pcm_stream_read(&s,again,1));swat3_fmt_free_pcm(&pcm);
  }
  struct swat3_pcm_stream bad;CHECK(swat3_pcm_stream_init(&bad,cmp,bytes-1,SWAT3_AUDIO_RATE)!=0);
  put32(cmp+8,1);CHECK(!swat3_pcm_stream_init(&bad,cmp,33,SWAT3_AUDIO_RATE));
  int16_t scratch[400];CHECK(swat3_pcm_stream_read(&bad,scratch,400)<bad.output_samples&&bad.failed);
  return 0;
}

static int test_music_streams(struct swat3_vfs *v)
{
  struct swat3_music m={0},control={0};int16_t lr[1470],expected[1470];
  struct swat3_music_track *t=swat3_music_load(v,"","Click",.25f,1,.1f,.2f);CHECK(t);
  swat3_music_select(&m,t,"A");CHECK(!swat3_music_can_select(&m,"A"));
  t=swat3_music_load(v,"","Click",.25f,1,.1f,.2f);CHECK(t);swat3_music_select(&control,t,"A");
  for(int tick=0;tick<40;tick++) {
    swat3_music_pump(&m);swat3_music_pump(&control);memset(lr,0,sizeof lr);memset(expected,0,sizeof expected);
    swat3_music_mix(&m,lr,735);
    for(int off=0;off<735;) {int n=1+off%97;if(n>735-off)n=735-off;swat3_music_mix(&control,expected+off*2,(size_t)n);off+=n;}
    CHECK(!memcmp(lr,expected,sizeof lr));
    struct swat3_music_stats s=swat3_music_stats(&m);
    CHECK(s.streams==1&&s.loops>0&&!s.underruns&&s.buffered_frames<=SWAT3_MUSIC_RING);
    CHECK(s.encoded_bytes==172&&s.gain[0]>=0&&s.gain[0]<=.25f);
  }
  swat3_music_reset(&control);
  CHECK(swat3_music_can_select(&m,"B"));
  t=swat3_music_load(v,"","Gunshot_MP5_SUP",.5f,1,.1f,.2f);CHECK(t);
  swat3_music_select(&m,t,"B");CHECK(!swat3_music_can_select(&m,"C"));
  for(int tick=0;tick<6;tick++) {
    memset(lr,0,sizeof lr);swat3_music_pump(&m);swat3_music_mix(&m,lr,735);
    struct swat3_music_stats s=swat3_music_stats(&m);
    CHECK(s.streams==(tick==5?1u:2u));
    CHECK(fabsf(s.gain[0]-.25f*(5-tick)/6)<.0001f);
    CHECK(fabsf(s.gain[1]-.5f*fminf(1,(tick+1)/3.f))<.0001f);
    CHECK(!s.underruns&&s.buffered_frames<=2*SWAT3_MUSIC_RING);
  }
  swat3_music_collect(&m);CHECK(swat3_music_can_select(&m,"C"));
  /* One-shot completion must not restart merely because the route is unchanged. */
  swat3_music_reset(&m);t=swat3_music_load(v,"","Click",1,0,0,0);CHECK(t);
  swat3_music_select(&m,t,"ONCE");memset(lr,0,sizeof lr);swat3_music_mix(&m,lr,735);
  CHECK(lr[0]!=0&&lr[256]==0&&!swat3_music_stats(&m).streams);
  swat3_music_collect(&m);CHECK(!swat3_music_can_select(&m,"ONCE"));
  /* Silence fades the current track using its own outgoing duration. */
  t=swat3_music_load(v,"","Click",1,1,0,.1f);CHECK(t);swat3_music_select(&m,t,"LOOP");
  swat3_music_select(&m,NULL,"");
  memset(lr,0,sizeof lr);swat3_music_mix(&m,lr,735);
  CHECK(fabsf(swat3_music_stats(&m).gain[0]-2.f/3)<.0001f);
  /* Selecting a new cue during the fade to silence preserves its end frame. */
  CHECK(swat3_music_can_select(&m,"RETURN"));
  t=swat3_music_load(v,"","Gunshot_MP5_SUP",.5f,1,0,0);CHECK(t);
  swat3_music_select(&m,t,"RETURN");
  memset(lr,0,sizeof lr);swat3_music_mix(&m,lr,735);
  CHECK(fabsf(swat3_music_stats(&m).gain[0]-1.f/3)<.0001f);
  memset(lr,0,sizeof lr);swat3_music_mix(&m,lr,734);
  CHECK(swat3_music_stats(&m).streams==2);
  swat3_music_mix(&m,lr+1468,1);
  CHECK(swat3_music_stats(&m).streams==1&&swat3_music_stats(&m).gain[0]==0);
  swat3_music_reset(&m);
  CHECK(!swat3_music_load(v,"","MissingMusic",1,1,0,0));
  CHECK(!swat3_music_load(v,"","Click",NAN,1,0,0));return 0;
}

static uint64_t digest(const struct swat3_sim *sim)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_sim_mix_replay(sim, &r);
  return swat3_replay_digest(&r);
}

/* One stored entry, used without external ZIP tools. */
static uint8_t *make_entry(const char *name, const void *data, size_t len, size_t *size)
{
  size_t nl=strlen(name),cd=30+nl+len,total=cd+46+nl+22;
  if (nl >= 256 || len >= UINT32_MAX) return NULL;
  uint8_t *b=calloc(1,total);
  if (!b) return NULL;
  put32(b,0x04034b50);b[4]=20;put32(b+18,(uint32_t)len);put32(b+22,(uint32_t)len);
  b[26]=(uint8_t)nl;memcpy(b+30,name,nl);memcpy(b+30+nl,data,len);
  put32(b+cd,0x02014b50);put32(b+cd+20,(uint32_t)len);put32(b+cd+24,(uint32_t)len);
  b[cd+28]=(uint8_t)nl;memcpy(b+cd+46,name,nl);
  size_t end=cd+46+nl;put32(b+end,0x06054b50);b[end+8]=b[end+10]=1;
  put32(b+end+12,(uint32_t)(46+nl));put32(b+end+16,(uint32_t)cd);
  *size = total;
  return b;
}

static int mount_entry(struct swat3_vfs *v,const char *label,const char *name,
                        const void *data,size_t len)
{
  size_t total;
  uint8_t *b = make_entry(name, data, len, &total);
  CHECK(b);
  int rc=swat3_vfs_mount_zip_mem(v,b,total,label);free(b);CHECK(!rc);return 0;
}

static int test_mod_profile(const char *dir)
{
  const char *config = getenv("XDG_CONFIG_HOME");
  char *old_config = config ? strdup(config) : NULL;
  CHECK(!config || old_config);
  CHECK(!setenv("XDG_CONFIG_HOME", dir, 1));
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs);
  size_t size;
  uint8_t *zip = make_entry("Sound/Override.wav", "A", 1, &size);
  CHECK(zip && !mount_entry(vfs, "base.res", "Mods/Alpha.zip", zip, size));
  free(zip);
  zip = make_entry("Sound/Override.wav", "B", 1, &size);
  CHECK(zip && !mount_entry(vfs, "base.res", "Mods/Beta.zip", zip, size));
  free(zip);
  CHECK(!mount_entry(vfs, "base.res", "Mods/This is broken.zip", "bad", 3));
  CHECK(!mount_entry(vfs, "base.res", "Mods/nested/Hidden.zip", "bad", 3));

  struct swat3_mods mods = {0};
  CHECK(!swat3_mods_open(&mods, vfs) && mods.files.count == 3 && !mods.saved.count);
  CHECK(!strcmp(mods.files.paths[0], "mods/alpha.zip"));
  CHECK(!strcmp(mods.files.paths[1], "mods/beta.zip"));
  struct swat3_mod_order order = {0};
  CHECK(!swat3_mods_toggle(&order, 0) && !swat3_mods_toggle(&order, 1));
  swat3_mods_move(&order, 1, 1);
  CHECK(!swat3_mods_toggle(&order, 2));
  CHECK(!swat3_mods_save(&mods, &order) && !mods.active.count);
  struct swat3_mod_order invalid = order;
  invalid.indices[1] = invalid.indices[0];
  CHECK(swat3_mods_save(&mods, &invalid) < 0);
  swat3_mods_free(&mods);

  CHECK(!swat3_mods_open(&mods, vfs) && mods.saved.count == 3);
  CHECK(swat3_mods_rank(&mods.saved, 1) == 1 && swat3_mods_rank(&mods.saved, 0) == 2);
  swat3_mods_mount(&mods, vfs, dir);
  CHECK(mods.active.count == 2 && strstr(mods.notice, "could not open"));
  uint8_t *data = NULL;
  CHECK(!swat3_vfs_slurp(vfs, "sound/override.wav", &data, &size));
  CHECK(size == 1 && data[0] == 'A');
  free(data);
  CHECK(!unlink(mods.profile));
  swat3_mods_free(&mods);
  swat3_vfs_destroy(vfs);

  char config_dir[1024];
  snprintf(config_dir, sizeof config_dir, "%s/swat3port", dir);
  CHECK(!rmdir(config_dir));
  CHECK(old_config ? !setenv("XDG_CONFIG_HOME", old_config, 1) : !unsetenv("XDG_CONFIG_HOME"));
  free(old_config);
  return 0;
}

static int test_shared_audio(const char *dir)
{
  static const char shared[] = "ELEMENT STEALTH\n  FALL_IN\n   SPCOMMON.001 \"Shared reply.\"\n";
  static const char mission[] = "ELEMENT ALL\n  FALL_IN\n   SPLOCAL1.001 \"Mission reply.\"\n";
  struct swat3_vfs *v = swat3_vfs_create();
  struct swat3_sim *s = calloc(1, sizeof *s);
  CHECK(v && s && !swat3_vfs_mount_gamedata(v, dir));
  CHECK(!swat3_sim_init(s, NULL) && !swat3_sim_load_mission(s, "synthetic"));
  s->sa.cells[0].reverb = 0;
  struct swat3_mission_entry *missions = realloc(s->missions, 3 * sizeof *s->missions);
  CHECK(missions);
  s->missions = missions;
  memset(s->missions + 1, 0, 2 * sizeof *s->missions);
  s->nmissions = 3;
  strcpy(s->missions[0].map_name, "First");
  strcpy(s->missions[1].map_name, "Second");
  strcpy(s->missions[2].map_name, "Third");

  uint8_t *pcm = NULL;
  size_t len;
  CHECK(!swat3_vfs_slurp(v, "Gunshot_AR15.wav", &pcm, &len) && len == 172);
  for (size_t i = 44; i + 3 < len; i += 4)
    put32(pcm + i, 0x10001000);
  CHECK(!mount_entry(v, "shared.res", "shared/presentation/v1/audio/Gunshot_AR15.wav", pcm, len));
  CHECK(!mount_entry(v, "shared.res", "shared/presentation/v1/audio/SPCOMMON001.wav", pcm, len));
  CHECK(!mount_entry(v, "shared.res", "shared/presentation/v1/audio/dialog.dat", shared, sizeof shared - 1));

  for (size_t i = 44; i + 3 < len; i += 4)
    put32(pcm + i, 0xf000f000);
  CHECK(!mount_entry(v, "missions/First.zip", "sound/Gunshot_AR15.wav", pcm, len));
  CHECK(!mount_entry(v, "missions/First.zip", "sound/SPLOCAL1001.wav", pcm, len));
  CHECK(!mount_entry(v, "missions/First.zip", "data/missiondialog.dat", mission, sizeof mission - 1));
  CHECK(!mount_entry(v, "missions/Third.zip", "sound/Gunshot_AR15.wav", "damaged", 7));
  free(pcm);

  struct swat3_audio *a = swat3_audio_create(v);
  CHECK(a);
  int16_t effect[128];
  for (size_t map = 0; map < s->nmissions; map++) {
    s->current_mission = map;
    s->roe_mode = SWAT3_ROE_STEALTH;
    uint64_t before = digest(s);
    swat3_audio_event(a, SWAT3_SA_GUNSHOT_UNSUPPRESSED, s->player.pos, -1, NULL);
    swat3_audio_update(a, s, 1, 0);
    swat3_audio_mix(a, effect, 64);
    CHECK(map == 0 ? effect[0] < 0 : effect[0] > 0);
    swat3_audio_event(a, SWAT3_SA_RADIO, s->player.pos, -1, "Element: fall in");
    swat3_audio_update(a, s, 1, 0);
    CHECK(!strcmp(swat3_audio_caption(a), map == 0 ? "Mission reply." : "Shared reply."));
    swat3_audio_mix(a, effect, 64);
    CHECK(map == 0 ? effect[0] < 0 : effect[0] > 0);
    CHECK(digest(s) == before);
  }
  swat3_audio_event(a, SWAT3_SA_GUNSHOT_SUPPRESSED, s->player.pos, -1, NULL);
  swat3_audio_update(a, s, 1, 0);
  swat3_audio_mix(a, effect, 64);
  CHECK(effect[0] < 0); /* This sample exists only in the compatibility layer. */
  swat3_audio_destroy(a);
  swat3_sim_shutdown(s);
  free(s);
  swat3_vfs_destroy(v);
  return 0;
}

static int test_catalog(const char *dir)
{
  static const char maps[] = "MapLoadData\n{\n"
    "default 0 0 LoadingDefault\nMissing 0 1 LoadingMissing\n"
    "TrainingBay 2 0 LoadingOther\ntrainingbay 0 1 LoadingBay\n}\n";
  static const char sse[] = "Mission_Info\r\n{\r\nMapName TrainingBay\r\n"
    "ShortName \"Bay exercise\"\r\n[FullDesc]\r\nCatalog briefing.\r\n\r\n"
    "Second paragraph.\r\n[End]\r\n}\r\n";
  struct swat3_vfs *v = swat3_vfs_create();
  struct swat3_sim *s = calloc(1, sizeof *s);
  CHECK(v && s);
  CHECK(!mount_entry(v, "core.res", "SWATDATA/Data/Global/Maps.dat", maps, sizeof maps - 1));
  CHECK(!mount_entry(v, "core.res", "TrainingBay.scn", "shape", 5));
  size_t len;
  uint8_t *zip = make_entry("mission/Annex.scn", "shape", 5, &len);
  CHECK(zip);
  CHECK(!mount_entry(v, "core.res", "MiSSions/Annex.ZIP", zip, len));
  free(zip);
  CHECK(!mount_entry(v, "core.res", "missions/broken.zip", "invalid", 7));
  CHECK(!mount_entry(v, "core.res", "Scenarios/NEW CASE.SSE", "old", 3));
  CHECK(!mount_entry(v, "overlay.res", "Scenarios\\New Case.sse", sse, sizeof sse - 1));
  CHECK(!mount_entry(v, "core.res", "Scenarios/subdir/Unlisted.sse", sse, sizeof sse - 1));
  CHECK(!mount_entry(v, "core.res", "CAMPAIGNS/User Career.DAT", "career", 6));
  CHECK(!mount_entry(v, "core.res", "Mods/Custom.ZIP", "inactive", 8));
  CHECK(!swat3_vfs_mount_gamedata(v, dir));
  CHECK(!swat3_sim_init(s, v));
  CHECK(s->nmissions == 2 && !strcmp(s->missions[0].map_name, "TrainingBay") &&
        !strcmp(s->missions[1].map_name, "annex"));
  CHECK(s->missions[0].training && !s->missions[1].training);
  CHECK(!strcmp(s->missions[0].title, "Bay exercise"));
  CHECK(!strcmp(s->missions[1].title, "annex") && !s->missions[1].briefing);
  CHECK(!strcmp(s->missions[0].slide_bmp, "LoadingBay.bmp"));
  CHECK(s->missions[0].briefing &&
        !strcmp(s->missions[0].briefing, "Catalog briefing.\r\n\r\nSecond paragraph."));
  CHECK(s->scenarios.count == 1 && !strcmp(s->scenarios.paths[0], "scenarios/new case.sse"));
  CHECK(s->campaigns.count == 1 && !strcmp(s->campaigns.paths[0], "campaigns/user career.dat"));
  CHECK(s->mods.count == 1 && !strcmp(s->mods.paths[0], "mods/custom.zip"));
  swat3_sim_shutdown(s);
  free(s);
  swat3_vfs_destroy(v);
  return 0;
}

static int test_dialog_parser(void)
{
  const char *text="// synthetic sequence\r\nHIGHGROUND START_MISSION\r\n  ALL\r\n"
    "   1 TOC \"Entry\r\n   TESTCUE1.001 authorized.\"\r\n"
    "   2 ELEMENT \"Copy.\"\r\n   TESTCUE1.001\r\n"
    "TRIGGER TRIGGER_1\n  ALL\n   1 TOC \"Room\n   TESTCUE1.001 clear.\"\n";
  struct swat3_dialog d;CHECK(!swat3_dialog_parse(text,strlen(text),&d));
  CHECK(d.count==3&&swat3_dialog_matches(&d.cues[0],"highground","all","start_mission"));
  CHECK(!strcmp(d.cues[0].wave,"TESTCUE1001")&&!strcmp(d.cues[0].text,"Entry authorized."));
  CHECK(!strcmp(d.cues[1].text,"Copy.")&&!strcmp(d.cues[2].text,"Room clear."));
  CHECK(!swat3_dialog_matches(&d.cues[2],"TRIGGER","ALL","TRIGGER_2"));swat3_dialog_free(&d);
  const char *bad="NOUN CASE\n  ALL\n   BAD!CUE1.001\n";
  CHECK(swat3_dialog_parse(bad,strlen(bad),&d)!=0&&d.count==0&&d.cues==NULL);
  const char *digits="NOUN CASE\n  ALL\n   1 TOC \"Proceed to\n"
    "   123 Main Street\n   TESTCUE1.001 at\n   0900 hours.\"\n"
    "   2 ELEMENT \"Copy.\"\n   TESTCUE1.001\n";
  CHECK(!swat3_dialog_parse(digits,strlen(digits),&d)&&d.count==2);
  CHECK(!strcmp(d.cues[0].text,"Proceed to 123 Main Street at 0900 hours."));
  CHECK(!strcmp(d.cues[1].text,"Copy."));swat3_dialog_free(&d);
  /* Shipped tables include unterminated quotes; structural headers recover. */
  const char *unclosed="OLD CASE\n  ALL\n   1 TOC \"Unclosed\n   TESTCUE1.001\n"
    "   [FOLLOW ALL CASE]\n"
    "NEW CASE\n  ALL\n   1 TOC \"New.\"\n   TESTCUE1.001\n";
  CHECK(!swat3_dialog_parse(unclosed,strlen(unclosed),&d)&&d.count==2);
  CHECK(d.ninstructions==1&&!strcmp(d.cues[0].text,"Unclosed"));
  CHECK(swat3_dialog_matches(&d.cues[1],"NEW","ALL","CASE"));swat3_dialog_free(&d);
  const char *script="NOUN CASE\n  ALL\n   1 ACTOR [S] \"At\n"
    "   123 Main.\"\n   TESTCUE1.001\n   [FOLLOW ALL CASE]\n"
    "   2 TOC [N] \"Copy.\"\n   TESTCUE1.001\n   [OTHER NEXT ALL]\n";
  CHECK(!swat3_dialog_parse(script,strlen(script),&d)&&d.count==2&&d.ninstructions==2);
  CHECK(!strcmp(d.cues[0].speaker,"ACTOR")&&!strcmp(d.cues[0].delivery,"[S]"));
  CHECK(!strcmp(d.cues[0].text,"At 123 Main.")&&!strcmp(d.cues[1].speaker,"TOC"));
  CHECK(d.instructions[0].after_cue==0&&!strcmp(d.instructions[0].noun,"FOLLOW"));
  CHECK(d.instructions[1].after_cue==1&&!strcmp(d.instructions[1].verb,"NEXT"));
  swat3_dialog_free(&d);
  return 0;
}

enum { FIXTURE_KEYS = 8 };

static int make_entities(struct swat3_scn *scene,uint32_t count)
{
  scene->entities=calloc(count,sizeof *scene->entities);
  scene->entity_kv=calloc(count*FIXTURE_KEYS,sizeof *scene->entity_kv);
  CHECK(scene->entities&&scene->entity_kv);
  for(uint32_t i=0;i<count;i++)scene->entities[i].kv=scene->entity_kv+i*FIXTURE_KEYS;
  scene->nentities=count;
  return 0;
}

static void kv(struct swat3_scn_entity *e,const char *key,const char *val)
{
  for(uint32_t i=0;i<e->nkv;i++)if(!strcmp(e->kv[i].key,key)){
    e->kv[i].val=val;
    e->kv[i].val_len=(uint16_t)(strlen(val)+1);
    return;
  }
  if(e->nkv==FIXTURE_KEYS)abort();
  e->kv[e->nkv++]=(struct swat3_scn_kv){key,val,(uint16_t)(strlen(key)+1),(uint16_t)(strlen(val)+1)};
}

static int test_mod_weapon_audio(const char *dir)
{
  static const char early[] = "Sounds\n{\n eventAlias MissingMusic 100 0 0 0\n"
                              " Effect0 MissingMusic 100 0 0 0\n"
                              " Effect2 Gunshot_MP5_SUP 100 0 0 0\n}\n";
  static const char late[] = "Sounds\n{\n EVENTALIAS Click 50 0 0 0\n"
                             " effect0 Click 100 0 0 0\n"
                             " Gunshot_MP5_SUP MissingMusic 100 0 0 0\n"
                             " MuteEffect Click 0 0 0 0\n}\n";
  struct swat3_vfs *vfs = swat3_vfs_create();
  struct swat3_vfs *plain = swat3_vfs_create();
  CHECK(vfs && plain && !swat3_vfs_mount_dir(vfs, dir) && !swat3_vfs_mount_dir(plain, dir));
  CHECK(!mount_entry(vfs, "early-pack.zip", "Sounds/ModSounds.dat", early, sizeof early - 1));
  CHECK(!mount_entry(vfs, "late-pack.zip", "MODSOUNDS.DAT", late, sizeof late - 1));
  struct swat3_audio *audio = swat3_audio_create(vfs);
  struct swat3_audio *control = swat3_audio_create(plain);
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(audio && control && sim);
  CHECK(!swat3_sim_init(sim, NULL) && !swat3_sim_load_mission(sim, "synthetic"));
  sim->loaded = 1;
  sim->sa.cells[0].reverb = 0;
  const struct { const char *event, *reference; int gain_percent; } cases[] = {
    {"Click", "Click", 100},
    {"EventAlias", "Click", 50},
    {"Effect*", "Click", 100},
    {"Effect*", "Gunshot_MP5_SUP", 100},
    {"Effect*", "Click", 100},
    {"Gunshot_MP5_SUP", "Gunshot_MP5_SUP", 100},
    {"MuteEffect", "Click", 0}
  };
  for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
    const uint64_t before = digest(sim);
    int16_t actual[640], expected[640];
    swat3_audio_event(audio, SWAT3_SA_GUNSHOT_UNSUPPRESSED, sim->player.pos, 0, cases[i].event);
    swat3_audio_event(control, SWAT3_SA_GUNSHOT_UNSUPPRESSED, sim->player.pos, 0, cases[i].reference);
    swat3_audio_update(audio, sim, 1, 0);
    swat3_audio_update(control, sim, 1, 0);
    swat3_audio_mix(audio, actual, 320);
    swat3_audio_mix(control, expected, 320);
    CHECK(expected[0] != 0 && digest(sim) == before);
    for (size_t sample = 0; sample < 640; sample++)
    if (abs(actual[sample] - expected[sample] * cases[i].gain_percent / 100) > 1) {
      fprintf(stderr, "mod sound case %zu (%s) at sample %zu: got %d from expected source %d at %d%%\n",
              i, cases[i].event, sample, actual[sample], expected[sample], cases[i].gain_percent);
      return 1;
    }
    sim->tick++;
  }
  swat3_audio_destroy(audio);
  swat3_audio_destroy(control);
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(vfs);
  swat3_vfs_destroy(plain);
  return 0;
}

static int test_scene_music(const char *dir)
{
  struct swat3_vfs *v=swat3_vfs_create();CHECK(v&&!swat3_vfs_mount_dir(v,dir));
  char table[10000]="Sounds\n{\n";size_t used=strlen(table);
  for(int i=0;i<150;i++)used+=(size_t)snprintf(table+used,sizeof table-used," Effect%d Click 100 0 0 0\n",i);
  snprintf(table+used,sizeof table-used," A Gunshot_AR15 25 0 0 1 .1 .2\n B Gunshot_MP5_SUP 25 0 0 1 .1 .2\n}\n");
  CHECK(!mount_entry(v,"global","SWATDATA/Data/Global/SOUNDS.DAT",table,strlen(table)));
  const char *mission="Sounds\n{\n A Click 50 0 0 1 .1 .2\n}\n";
  CHECK(!mount_entry(v,"missions/Music.zip","data/missionsounds.dat",mission,strlen(mission)));
  const char *other="Sounds\n{\n A MissingMusic 100 0 0 1 0 0\n}\n";
  CHECK(!mount_entry(v,"missions/Other.zip","data/missionsounds.dat",other,strlen(other)));
  const char early[] = "Sounds\n{\n A MissingMusic 100 0 0 1\n B MissingMusic 60 0 0 1\n"
                       " EarlyCue Click 50 0 0 0\n}\n";
  const char late[] = "Sounds\n{\n b Click 75 0 0 1 .1 .2\n}\n";
  CHECK(!mount_entry(v, "early-pack.zip", "Effects/ModData/ModSounds.dat", early, sizeof early - 1));
  CHECK(!mount_entry(v, "late-pack.zip", "ModSounds.dat", late, sizeof late - 1));
  struct swat3_sim *s=calloc(1,sizeof *s);CHECK(s);
  CHECK(!swat3_sim_init(s,NULL)&&!swat3_sim_load_mission(s,"synthetic"));
  snprintf(s->missions[0].map_name,sizeof s->missions[0].map_name,"Music");
  s->loaded=1;CHECK(!make_entities(&s->scn,3));
  kv(&s->scn.entities[0],"classname","worldspawn");
  kv(&s->scn.entities[0],"music","A");kv(&s->scn.entities[0],"dynamicmusic","B");
  for(int i=1;i<3;i++) {
    kv(&s->scn.entities[i],"classname","cell");kv(&s->scn.entities[i],"targetname",i==1?"room":"quiet");
    kv(&s->scn.entities[i],"origin","50 0 0");
  }
  kv(&s->scn.entities[2],"music","None");kv(&s->scn.entities[2],"dynamicmusic","0");
  /* Room origins and bounds overlap, but each floor labels its own cell. */
  const struct swat3_vec3 verts[] = {
    {-40, 0, -40}, {40, 0, -40}, {40, 0, 40}, {-40, 0, 40},
    {60, 0, -40}, {140, 0, -40}, {140, 0, 40}, {60, 0, 40}
  };
  const uint32_t indices[] = {0, 1, 2, 3, 4, 5, 6, 7};
  const struct swat3_plane floor = {0, 1, 0, 0};
  const struct swat3_scn_poly polys[] = {
    {.num_verts = 4, .first_corner = 0, .cell_id = 0},
    {.num_verts = 4, .first_corner = 4, .cell_id = 1}
  };
  s->scn.verts = malloc(sizeof verts);
  s->scn.indices = malloc(sizeof indices);
  s->scn.planes = malloc(sizeof floor);
  s->scn.polys = malloc(sizeof polys);
  CHECK(s->scn.verts && s->scn.indices && s->scn.planes && s->scn.polys);
  s->scn.nverts = s->scn.ncorners = 8;
  s->scn.nplanes = 1;
  s->scn.npolys = 2;
  memcpy(s->scn.verts, verts, sizeof verts);
  memcpy(s->scn.indices, indices, sizeof indices);
  *s->scn.planes = floor;
  memcpy(s->scn.polys, polys, sizeof polys);
  swat3_sa_build_from_scn(&s->sa, &s->scn);
  s->player.pos=(struct swat3_vec3){0};s->npcs[0].pos=(struct swat3_vec3){100,0,0};
  CHECK(swat3_sa_cell_at(&s->sa,s->npcs[0].pos)==0);
  CHECK(swat3_sa_floor_cell_at(&s->sa,&s->scn,100,0,0)==1);
  struct swat3_audio *a=swat3_audio_create(v);CHECK(a);
  struct swat3_music control={0};
  struct swat3_music_track *t=swat3_music_load(v,"Music","Click",.5f,1,.1f,.2f);CHECK(t);
  swat3_music_select(&control,t,"A");int16_t lr[1470],expected[1470];
  for(int tick=0;tick<4;tick++) {
    s->tick++;uint64_t before=digest(s);swat3_audio_update(a,s,1,0);CHECK(digest(s)==before);
    swat3_audio_mix(a,lr,735);memset(expected,0,sizeof expected);swat3_music_pump(&control);
    swat3_music_mix(&control,expected,735);CHECK(!memcmp(lr,expected,sizeof lr));
  }
  /* Co-op listener enters a silent cell while the lead stays in the room. */
  swat3_music_select(&control,NULL,"");
  for(int tick=0;tick<7;tick++) {
    s->tick++;swat3_audio_update(a,s,1,1);swat3_audio_mix(a,lr,735);
    memset(expected,0,sizeof expected);swat3_music_pump(&control);swat3_music_mix(&control,expected,735);
    CHECK(!memcmp(lr,expected,sizeof lr));
  }
  for(int i=0;i<1470;i++)CHECK(!lr[i]);
  s->roe_mode=SWAT3_ROE_DYNAMIC;
  swat3_music_reset(&control);t=swat3_music_load(v,"Music","Click",.75f,1,.1f,.2f);CHECK(t);
  swat3_music_select(&control,t,"B");s->tick++;swat3_audio_update(a,s,1,0);swat3_audio_mix(a,lr,735);
  memset(expected,0,sizeof expected);swat3_music_mix(&control,expected,735);CHECK(!memcmp(lr,expected,sizeof lr));
  swat3_audio_update(a,s,0,0);swat3_audio_mix(a,lr,735);for(int i=0;i<1470;i++)CHECK(!lr[i]);
  s->tick=0;swat3_audio_update(a,s,1,0);swat3_audio_mix(a,lr,735);CHECK(!memcmp(lr,expected,sizeof lr));
  /* Loading uses the selected archive's cue without starting mission audio. */
  swat3_music_reset(&control);
  t = swat3_music_load(v, "Music", "Click", .5f, 1, .1f, .2f);
  CHECK(t && swat3_audio_begin_loading(a, "Music", "A"));
  swat3_music_select(&control, t, "A");
  uint64_t before_loading = digest(s);
  swat3_audio_update(a, s, 0, 0);
  swat3_audio_mix(a, lr, 735);
  memset(expected, 0, sizeof expected);
  swat3_music_mix(&control, expected, 735);
  CHECK(digest(s) == before_loading && !memcmp(lr, expected, sizeof lr));
  swat3_audio_end_loading(a);
  swat3_audio_mix(a, lr, 735);
  for (int i = 0; i < 1470; i++) CHECK(!lr[i]);

  /* Classic mission tables also store loading rows without a block label. */
  const char legacy_loading[] = "{\n LegacyCue Click 50 0 0 0\n}\n";
  CHECK(!mount_entry(v, "legacy-loading", "SWATDATA/Data/Mission/Sound/A_Sounds.dat",
                     legacy_loading, sizeof legacy_loading - 1));
  CHECK(swat3_audio_begin_loading(a, "MissionA", "LegacyCue"));
  swat3_audio_end_loading(a);

  /* References from the first mod survive unrelated entries in later mods. */
  CHECK(swat3_audio_begin_loading(a, "Music", "EarlyCue"));
  swat3_audio_end_loading(a);

  /* A raw cue name is accepted when the sound table has no mapping. */
  CHECK(swat3_audio_begin_loading(a, "Music", "Click"));
  swat3_audio_mix(a, lr, 735);
  size_t nonzero = 0;
  for (int i = 0; i < 1470; i++) nonzero += lr[i] != 0;
  CHECK(nonzero > 0);
  CHECK(!swat3_audio_begin_loading(a, "Music", "none"));
  swat3_audio_mix(a, lr, 735);
  for (int i = 0; i < 1470; i++) CHECK(!lr[i]);
  swat3_audio_end_loading(a);
  CHECK(!swat3_audio_begin_loading(a, "Other", "A"));
  swat3_audio_end_loading(a);

  /* Real callback consumes the same rings while main-thread pumps continue. */
  CHECK(!swat3_audio_open(a));
  for(int tick=0;tick<32;tick++){s->tick++;swat3_audio_update(a,s,1,0);SDL_Delay(2);}
  swat3_audio_destroy(a);swat3_music_reset(&control);
  uint8_t *raw=NULL;size_t bytes=0;
  CHECK(swat3_vfs_slurp_audio_limit(v,"Music","Click.wav",171,&raw,&bytes)!=0&&!raw);
  CHECK(!swat3_vfs_slurp_audio_limit(v,"Music","Click.wav",172,&raw,&bytes)&&bytes==172);
  CHECK(!mount_entry(v,"limit","Bound.wav",raw,bytes));
  uint8_t *bounded=NULL;size_t bounded_bytes=0;
  CHECK(swat3_vfs_slurp_audio_limit(v,"Music","Bound.wav",171,&bounded,&bounded_bytes)!=0&&!bounded);
  CHECK(!swat3_vfs_slurp_audio_limit(v,"Music","Bound.wav",172,&bounded,&bounded_bytes)&&bounded_bytes==172);
  free(bounded);
  struct swat3_pcm_stream stream;struct swat3_pcm pcm={0};
  CHECK(!swat3_pcm_stream_init(&stream,raw,bytes,SWAT3_AUDIO_RATE)&&!swat3_fmt_load_wav(raw,bytes,&pcm));
  int16_t decoded[128];CHECK(swat3_pcm_stream_read(&stream,decoded,128)==128);
  for(int i=0;i<128;i++) {
    int at=i/2,next=at<63?at+1:at;
    CHECK(decoded[i]==(int16_t)((pcm.samples[at]*(2-i%2)+pcm.samples[next]*(i%2))/2));
  }
  swat3_fmt_free_pcm(&pcm);free(raw);
  swat3_sim_shutdown(s);free(s);swat3_vfs_destroy(v);return 0;
}

static int test_trigger_ready(const char *dir)
{
  const char *text="TRIGGER CASE\n  ALL\n   TESTCUE1.001\n";
  struct swat3_vfs *v=swat3_vfs_create();CHECK(v&&!swat3_vfs_mount_dir(v,dir));
  CHECK(!mount_entry(v,"missions/Ready.zip","data/missiondialog.dat",text,strlen(text)));
  for(int state=1;state<=2;state++)for(int reverse=0;reverse<2;reverse++) {
    struct swat3_sim *s=calloc(1,sizeof *s);CHECK(s);
    CHECK(!swat3_sim_init(s,NULL)&&!swat3_sim_load_mission(s,"synthetic"));
    snprintf(s->missions[0].map_name,sizeof s->missions[0].map_name,"Ready");
    CHECK(!make_entities(&s->scn,1));
    s->scn.nsubmodels=1;s->scn.submodels=calloc(1,sizeof *s->scn.submodels);CHECK(s->scn.submodels);
    s->scn.submodels[0].bmin=(struct swat3_vec3){100,0,-5};
    s->scn.submodels[0].bmax=(struct swat3_vec3){110,80,5};
    struct swat3_scn_entity *e=s->scn.entities;e->model_idx=1;
    kv(e,"classname","Trigger");kv(e,"State",state==1?"1":"2");kv(e,"spawnflags","1");
    kv(e,"TriggerDelay",reverse?".2":".1");kv(e,"ResetDelay",reverse?".1":".2");
    kv(e,"Dialog","TRIGGER ALL CASE");
    struct swat3_audio *a=swat3_audio_create(v);CHECK(a);swat3_audio_update(a,s,1,0);
    unsigned delay=reverse?6:3,reset=reverse?3:6;
    if(state==2) {
      /* A touch before ResetDelay expires must not arm the trigger. */
      s->tick=reset-2;s->player.pos.x=100;swat3_audio_update(a,s,1,0);
      s->tick=reset-1;s->player.pos.x=0;swat3_audio_update(a,s,1,0);
      CHECK(swat3_audio_dialog_stats(a).triggers==0);
      s->tick=reset;s->player.pos.x=100;swat3_audio_update(a,s,1,0);
    }
    s->tick=(state==2?reset:0)+delay-1;swat3_audio_update(a,s,1,0);
    CHECK(swat3_audio_dialog_stats(a).triggers==0);
    s->tick++;uint64_t before=digest(s);swat3_audio_update(a,s,1,0);
    CHECK(swat3_audio_dialog_stats(a).triggers==1&&digest(s)==before);
    swat3_audio_destroy(a);
    /* Synthetic scenes (loaded=2) do not transfer fixture arrays to sim. */
    swat3_fmt_free_scn(&s->scn);swat3_sim_shutdown(s);free(s);
  }
  swat3_vfs_destroy(v);return 0;
}

static int test_failed_radio(const char *dir)
{
  const char *text="TEST ALL\n  SEQUENCE\n   TESTCUE1.001\n   CORRUPT1.001\n"
    "TEST ALL\n  BAD\n   CORRUPT1.001\nTEST ALL\n  MISSING\n   MISSING1.001\n";
  struct swat3_vfs *v=swat3_vfs_create();CHECK(v&&!swat3_vfs_mount_dir(v,dir));
  CHECK(!mount_entry(v,"missions/Failure.zip","data/missiondialog.dat",text,strlen(text)));
  CHECK(!mount_entry(v,"bad.res","CORRUPT1001.cmp","corrupt",7));
  CHECK(!mount_entry(v,"bad.res","CORRUPT1001.wav","corrupt",7));
  struct swat3_sim *s=calloc(1,sizeof *s);CHECK(s);
  CHECK(!swat3_sim_init(s,NULL)&&!swat3_sim_load_mission(s,"synthetic"));
  snprintf(s->missions[0].map_name,sizeof s->missions[0].map_name,"Failure");
  struct swat3_audio *a=swat3_audio_create(v);CHECK(a);swat3_audio_update(a,s,1,0);
  CHECK(swat3_audio_dialog(a,"TEST","SEQUENCE","ALL")==2);
  swat3_audio_update(a,s,1,0);CHECK(swat3_audio_dialog_stats(a).load_attempts==1);
  /* Without mixing, the first voice remains active across every tick. */
  for(int i=0;i<1000;i++){s->tick++;swat3_audio_update(a,s,1,0);}
  CHECK(swat3_audio_dialog_stats(a).load_attempts==1);
  int16_t lr[130];swat3_audio_mix(a,lr,65);
  s->tick++;swat3_audio_update(a,s,1,0);
  CHECK(swat3_audio_dialog_stats(a).load_attempts==2&&swat3_audio_dialog_stats(a).failed==1);
  for(int i=0;i<1000;i++) {
    /* The same failed cue remains failed until a mission/reset reload. */
    CHECK(swat3_audio_dialog(a,"TEST","SEQUENCE","ALL")==2);
    swat3_audio_update(a,s,1,0);swat3_audio_mix(a,lr,65);
    swat3_audio_update(a,s,1,0);
  }
  CHECK(swat3_audio_dialog_stats(a).load_attempts==1002&&swat3_audio_dialog_stats(a).failed==1);
  CHECK(swat3_audio_dialog(a,"TEST","MISSING","ALL")==1);swat3_audio_update(a,s,1,0);
  CHECK(swat3_audio_dialog_stats(a).failed==2);
  for(int i=0;i<1000;i++) {
    CHECK(swat3_audio_dialog(a,"TEST","MISSING","ALL")==1);swat3_audio_update(a,s,1,0);
  }
  CHECK(swat3_audio_dialog_stats(a).load_attempts==1003);
  size_t loads=swat3_audio_dialog_stats(a).clip_load_attempts;
  CHECK(swat3_audio_dialog(a,"TEST","BAD","ALL")==1);swat3_audio_update(a,s,1,0);
  CHECK(swat3_audio_dialog_stats(a).load_attempts==1004);
  CHECK(swat3_audio_dialog_stats(a).failed==3);
  CHECK(swat3_audio_dialog_stats(a).clip_load_attempts==loads); /* Same corrupt wave, different cue. */
  swat3_audio_destroy(a);swat3_sim_shutdown(s);free(s);swat3_vfs_destroy(v);return 0;
}

static int test_negative_effects(void)
{
  struct swat3_vfs *v=swat3_vfs_create();CHECK(v);
  CHECK(!mount_entry(v,"broken.res","Movement_HardwoodFloor_1.cmp","bad",3));
  CHECK(!mount_entry(v,"broken.res","Movement_HardwoodFloor_1.wav","bad",3));
  struct swat3_sim *s=calloc(1,sizeof *s);CHECK(s);
  CHECK(!swat3_sim_init(s,NULL)&&!swat3_sim_load_mission(s,"synthetic"));
  struct swat3_audio *a=swat3_audio_create(v);CHECK(a);swat3_audio_update(a,s,1,0);
  for(int i=0;i<1000;i++) {
    swat3_audio_event(a,SWAT3_SA_DOOR,s->player.pos,0,NULL);
    swat3_audio_event(a,SWAT3_SA_FOOTSTEP_RUN,s->player.pos,0,NULL);
    s->tick++;swat3_audio_update(a,s,1,0);
  }
  CHECK(swat3_audio_dialog_stats(a).clip_load_attempts==2);
  CHECK(swat3_audio_dialog_stats(a).negative_hits==1998);
  /* A new mission/reset lifetime may resolve assets again. */
  s->tick=0;swat3_audio_update(a,s,1,0);
  swat3_audio_event(a,SWAT3_SA_DOOR,s->player.pos,0,NULL);
  swat3_audio_event(a,SWAT3_SA_FOOTSTEP_RUN,s->player.pos,0,NULL);
  swat3_audio_update(a,s,1,0);
  CHECK(swat3_audio_dialog_stats(a).clip_load_attempts==2);
  CHECK(swat3_audio_dialog_stats(a).negative_hits==0);
  swat3_audio_destroy(a);swat3_sim_shutdown(s);free(s);swat3_vfs_destroy(v);
  return 0;
}

static int test_coop_touch(void)
{
  struct swat3_vfs *v=swat3_vfs_create();struct swat3_sim *s=calloc(1,sizeof *s);CHECK(v&&s);
  CHECK(!swat3_sim_init(s,NULL)&&!swat3_sim_load_mission(s,"synthetic"));
  CHECK(!make_entities(&s->scn,2));
  s->scn.nsubmodels=1;s->scn.submodels=calloc(1,sizeof *s->scn.submodels);CHECK(s->scn.submodels);
  s->scn.submodels[0].bmin=(struct swat3_vec3){100,0,-5};
  s->scn.submodels[0].bmax=(struct swat3_vec3){110,80,5};
  for(int i=0;i<2;i++) {
    struct swat3_scn_entity *e=&s->scn.entities[i];e->model_idx=1;
    kv(e,"classname","Trigger");kv(e,"spawnflags",i?"2":"1");
    kv(e,"ResetDelay","-1");
  }
  CHECK(s->npcs[0].role==SWAT3_ROLE_OFFICER);
  for(int remote=0;remote<2;remote++) {
    /* Local slot is human even before the first co-op sim step sets its flag;
     * remote humans are identified by the replicated human_controlled flag. */
    int local_slot=remote?0:1;
    s->npcs[0].human_controlled=remote;
    s->npcs[0].pos.x=s->npcs[1].pos.x=-40;
    struct swat3_audio *a=swat3_audio_create(v);CHECK(a);
    swat3_audio_update(a,s,1,local_slot);CHECK(swat3_audio_dialog_stats(a).triggers==0);
    s->npcs[0].pos.x=100;s->npcs[0].pos.z=0;
    s->tick++;uint64_t before=digest(s);swat3_audio_update(a,s,1,local_slot);
    CHECK(swat3_audio_dialog_stats(a).triggers==1&&digest(s)==before);
    /* Officer-only remains ready until an actual AI officer enters. */
    s->npcs[1].pos=s->npcs[0].pos;s->tick++;swat3_audio_update(a,s,1,local_slot);
    CHECK(swat3_audio_dialog_stats(a).triggers==2);
    swat3_audio_destroy(a);
  }
  swat3_fmt_free_scn(&s->scn);swat3_sim_shutdown(s);free(s);
  swat3_vfs_destroy(v);return 0;
}

static int test_cache_pressure(const char *dir)
{
  struct swat3_vfs *v=swat3_vfs_create();CHECK(v&&!swat3_vfs_mount_dir(v,dir));
  const char *text="PRESSURE ALL\n  LINE\n   PRESSURE.001\n";
  CHECK(!mount_entry(v,"missions/Pressure.zip","data/missiondialog.dat",text,strlen(text)));
  size_t samples=SWAT3_AUDIO_RATE*100u,len=44+samples*2;
  uint8_t *wave=calloc(1,len);CHECK(wave);
  memcpy(wave,"RIFF",4);put32(wave+4,(uint32_t)len-8);memcpy(wave+8,"WAVEfmt ",8);
  put32(wave+16,16);wave[20]=wave[22]=1;put32(wave+24,SWAT3_AUDIO_RATE);
  put32(wave+28,SWAT3_AUDIO_RATE*2);wave[32]=2;wave[34]=16;
  memcpy(wave+36,"data",4);put32(wave+40,(uint32_t)samples*2);
  for(size_t i=44;i<len;i+=2){wave[i]=0xe8;wave[i+1]=3;}
  const char *names[]={"Gunshot_AR15.wav","Gunshot_MP5_SUP.wav","Gunshot_Semtex.wav","PRESSURE001.wav"};
  for(size_t i=0;i<4;i++)CHECK(!mount_entry(v,"pressure.res",names[i],wave,len));
  free(wave);
  struct swat3_sim *s=calloc(1,sizeof *s);CHECK(s);
  CHECK(!swat3_sim_init(s,NULL)&&!swat3_sim_load_mission(s,"synthetic"));
  snprintf(s->missions[0].map_name,sizeof s->missions[0].map_name,"Pressure");
  struct swat3_audio *a=swat3_audio_create(v);CHECK(a);swat3_audio_update(a,s,1,0);
  swat3_audio_event(a,SWAT3_SA_GUNSHOT_UNSUPPRESSED,s->player.pos,swat3_weapon_find(&s->weapons,"m4"),NULL);
  swat3_audio_event(a,SWAT3_SA_GUNSHOT_SUPPRESSED,s->player.pos,0,NULL);
  swat3_audio_event(a,SWAT3_SA_BREACH_C2,s->player.pos,0,NULL);
  swat3_audio_update(a,s,1,0);CHECK(swat3_audio_dialog(a,"PRESSURE","LINE","ALL")==1);
  swat3_audio_update(a,s,1,0);
  CHECK(swat3_audio_dialog_stats(a).cache_waits==1&&swat3_audio_dialog_stats(a).failed==0);
  size_t attempts=swat3_audio_dialog_stats(a).clip_load_attempts;
  for(int i=0;i<29;i++){s->tick++;swat3_audio_update(a,s,1,0);}
  CHECK(swat3_audio_dialog_stats(a).clip_load_attempts==attempts);
  int16_t lr[2048];
  for(size_t i=0;i<samples;i+=1024)swat3_audio_mix(a,lr,1024);
  s->tick++;swat3_audio_update(a,s,1,0);
  CHECK(swat3_audio_dialog_stats(a).started==1&&swat3_audio_dialog_stats(a).failed==0);
  swat3_audio_mix(a,lr,1);CHECK(lr[0]!=0);
  swat3_audio_destroy(a);
  /* Ambient PCM stays pinned even out of range and without active voices.
   * Two queued long lines must both progress despite permanent pressure. */
  const char *sounds="Sounds\n{\none Gunshot_AR15 100 1 10 1\n"
    "two Gunshot_MP5_SUP 100 1 10 1\nthree Gunshot_Semtex 100 1 10 1\n}\n";
  CHECK(!mount_entry(v,"missions/Pressure.zip","data/missionsounds.dat",sounds,strlen(sounds)));
  s->loaded=1;CHECK(!make_entities(&s->scn,3));
  const char *keys[]={"one","two","three"};
  for(int i=0;i<3;i++) {
    struct swat3_scn_entity *e=&s->scn.entities[i];
    kv(e,"classname","soundent");kv(e,"spawnflags","1");
    kv(e,"SoundName",keys[i]);kv(e,"origin","1000 0 0");
  }
  a=swat3_audio_create(v);CHECK(a);s->tick=0;swat3_audio_update(a,s,1,0);
  CHECK(swat3_audio_dialog(a,"PRESSURE","LINE","ALL")==1);
  CHECK(swat3_audio_dialog(a,"PRESSURE","LINE","ALL")==1);
  for(s->tick=0;s->tick<=60;s->tick++) {
    uint64_t before=digest(s);swat3_audio_update(a,s,1,0);CHECK(digest(s)==before);
    CHECK(swat3_audio_dialog_stats(a).started==(s->tick==60?1u:0u));
  }
  CHECK(swat3_audio_dialog_stats(a).cache_waits==2);
  swat3_audio_mix(a,lr,1);CHECK(lr[0]!=0);
  for(size_t i=0;i<samples;i+=1024)swat3_audio_mix(a,lr,1024);
  for(;s->tick<=121;s->tick++)swat3_audio_update(a,s,1,0);
  CHECK(swat3_audio_dialog_stats(a).started==2&&swat3_audio_dialog_stats(a).failed==0);
  swat3_audio_mix(a,lr,1);CHECK(lr[0]!=0);
  swat3_audio_destroy(a);swat3_sim_shutdown(s);free(s);swat3_vfs_destroy(v);return 0;
}

static int test_activation_graph(const char *dir)
{
  const char *text="TRIGGER PRIMARY\n  ALL\n   TESTCUE1.001\n"
    "TRIGGER CHAIN\n  ALL\n   TESTCUE1.001\nTRIGGER TOOL\n  ALL\n   TESTCUE1.001\n";
  struct swat3_vfs *v=swat3_vfs_create();CHECK(v&&!swat3_vfs_mount_dir(v,dir));
  CHECK(!mount_entry(v,"missions/Graph.zip","data/missiondialog.dat",text,strlen(text)));
  struct swat3_sim *s=calloc(1,sizeof *s);CHECK(s);
  CHECK(!swat3_sim_init(s,NULL)&&!swat3_sim_load_mission(s,"synthetic"));
  snprintf(s->missions[0].map_name,sizeof s->missions[0].map_name,"Graph");
  CHECK(!make_entities(&s->scn,5));
  for(int i=0;i<5;i++) {
    struct swat3_scn_entity *e=&s->scn.entities[i];e->model_idx=-1;
    kv(e,"classname",i==3?"Trigger_Device":"Info_Trigger");
    kv(e,"ResetDelay",i==0||i==1?"-1":"0");
  }
  struct swat3_scn_entity *e=s->scn.entities;
  kv(e,"targetname","tool");kv(e,"TriggerDelay",".1");kv(e,"Dialog","TRIGGER ALL TOOL");
  e++;kv(e,"targetname","primary");kv(e,"target","chain");kv(e,"Dialog","TRIGGER ALL PRIMARY");
  e++;kv(e,"targetname","chain");kv(e,"target","primary");kv(e,"Dialog","TRIGGER ALL CHAIN");
  e++;kv(e,"spawnflags","56");kv(e,"target","primary");kv(e,"Target2","tool");
  e++;kv(e,"spawnflags","8");kv(e,"State","3");kv(e,"Dialog","TRIGGER ALL PRIMARY");
  struct swat3_audio *a=swat3_audio_create(v);CHECK(a);swat3_audio_update(a,s,1,0);
  swat3_audio_activate(a,0,SWAT3_AUDIO_SHOT);swat3_audio_activate(a,4,SWAT3_AUDIO_SHOT);
  swat3_audio_update(a,s,1,0);CHECK(swat3_audio_dialog_stats(a).triggers==0);
  uint64_t before=digest(s);swat3_audio_activate(a,3,SWAT3_AUDIO_SHOT);swat3_audio_update(a,s,1,0);
  CHECK(digest(s)==before&&swat3_audio_dialog_stats(a).triggers==3);
  CHECK(swat3_audio_dialog_stats(a).queued==2); /* Backward target + cycle. */
  s->tick=1;swat3_audio_activate(a,3,SWAT3_AUDIO_TOOLKIT);swat3_audio_update(a,s,1,0);
  CHECK(swat3_audio_dialog_stats(a).triggers==4&&swat3_audio_dialog_stats(a).queued==2);
  s->tick=3;swat3_audio_update(a,s,1,0);CHECK(swat3_audio_dialog_stats(a).triggers==4);
  s->tick=4;swat3_audio_update(a,s,1,0);CHECK(swat3_audio_dialog_stats(a).triggers==5);
  CHECK(swat3_audio_dialog_stats(a).queued==3);
  s->tick=5;swat3_audio_activate(a,3,SWAT3_AUDIO_USE);swat3_audio_update(a,s,1,0);
  CHECK(swat3_audio_dialog_stats(a).triggers==6&&swat3_audio_dialog_stats(a).queued==3);
  s->tick=0;swat3_audio_update(a,s,1,0);CHECK(swat3_audio_dialog_stats(a).triggers==0);
  swat3_audio_activate(a,3,SWAT3_AUDIO_TARGET);swat3_audio_update(a,s,1,0);
  CHECK(swat3_audio_dialog_stats(a).triggers==3);
  swat3_audio_destroy(a);swat3_fmt_free_scn(&s->scn);swat3_sim_shutdown(s);free(s);
  swat3_vfs_destroy(v);return 0;
}

struct scene_probe { unsigned count,cause;uint32_t entity; };
static void record_scene(void *ctx,uint32_t entity,unsigned cause)
{
  struct scene_probe *probe=ctx;probe->count++;probe->entity=entity;probe->cause=cause;
}

static int test_trigger_ray(const char *dir)
{
  struct swat3_sim *s=calloc(1,sizeof *s),*control=malloc(sizeof *control);CHECK(s&&control);
  CHECK(!swat3_sim_init(s,NULL)&&!swat3_sim_load_mission(s,"synthetic"));
  s->loaded=1;s->nnpcs=0;s->ndoors=0;s->player.pos=(struct swat3_vec3){0};
  s->player.yaw_rad=s->player.pitch_rad=0;
  CHECK(!make_entities(&s->scn,2));
  s->scn.nsubmodels=2;
  s->scn.submodels=calloc(2,sizeof *s->scn.submodels);CHECK(s->scn.submodels);
  for(int i=0;i<2;i++) {
    struct swat3_scn_entity *e=&s->scn.entities[i];e->model_idx=i+1;
    kv(e,"classname","Trigger");kv(e,"spawnflags","24");
    float x=i?50:80;s->scn.submodels[i].bmin=(struct swat3_vec3){x,0,-5};
    s->scn.submodels[i].bmax=(struct swat3_vec3){x+10,100,5};
  }
  struct scene_probe probe={0};s->scene_sink=record_scene;s->scene_ctx=&probe;
  uint64_t before=digest(s);swat3_sim_use_interact(s);
  CHECK(probe.count==1&&probe.entity==1&&probe.cause==16&&digest(s)==before);
  /* A solid actor in front occludes the use ray. */
  s->nnpcs=1;s->npcs[0]=(struct swat3_npc){0};s->npcs[0].active=1;
  s->npcs[0].pos.x=25;s->npcs[0].health=100;
  swat3_sim_use_interact(s);CHECK(probe.count==1);
  s->nnpcs=0;s->player.yaw_rad=3.14159265f;
  swat3_sim_use_interact(s);CHECK(probe.count==1);
  s->player.yaw_rad=0;
  *control=*s;control->scene_sink=NULL;control->scene_ctx=NULL;
  struct swat3_input_state in={0};in.actions=SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE);
  swat3_sim_step(s,&in);swat3_sim_step(control,&in);
  CHECK(probe.count==2&&probe.entity==1&&probe.cause==8);
  CHECK(digest(s)==digest(control));
  struct swat3_sim_snapshot *one=malloc(sizeof *one),*two=malloc(sizeof *two);CHECK(one&&two);
  swat3_sim_export_snapshot(s,one);swat3_sim_export_snapshot(control,two);
  CHECK(!memcmp(one,two,sizeof *one));free(one);free(two);
  /* Exercise the actual scheduler, including a spent/disabled/pending front
   * volume and its cooldown becoming ready at the notification tick. */
  struct swat3_vfs *v=swat3_vfs_create();CHECK(v&&!swat3_vfs_mount_dir(v,dir));
  struct swat3_audio *a=swat3_audio_create(v);CHECK(a);
  s->scene_sink=swat3_audio_scene_event;s->scene_ready=swat3_audio_scene_ready;s->scene_ctx=a;
  kv(&s->scn.entities[1],"ResetDelay","-1");
  swat3_audio_update(a,s,1,0);
  swat3_sim_use_interact(s);swat3_audio_update(a,s,1,0);
  CHECK(swat3_audio_dialog_stats(a).triggers==1);
  CHECK(!swat3_audio_scene_ready(a,1,16,s->tick));
  swat3_sim_use_interact(s);swat3_audio_update(a,s,1,0);
  CHECK(swat3_audio_dialog_stats(a).triggers==2); /* Ready volume behind spent front. */
  const char *states[]={"1","2","3"};
  for(size_t i=0;i<sizeof states/sizeof states[0];i++) {
    kv(&s->scn.entities[1],"State",states[i]);
    kv(&s->scn.entities[1],"TriggerDelay","10");kv(&s->scn.entities[1],"ResetDelay","10");
    swat3_audio_update(a,s,0,0);swat3_audio_update(a,s,1,0);
    CHECK(!swat3_audio_scene_ready(a,1,16,s->tick));
    swat3_sim_use_interact(s);swat3_audio_update(a,s,1,0);
    CHECK(swat3_audio_dialog_stats(a).triggers==1);
  }
  swat3_audio_destroy(a);swat3_vfs_destroy(v);
  swat3_sim_shutdown(s);free(s);free(control);return 0;
}

static int test_trigger_work_budget(void)
{
  struct swat3_vfs *v=swat3_vfs_create();struct swat3_sim *s=calloc(1,sizeof *s);CHECK(v&&s);
  CHECK(!swat3_sim_init(s,NULL)&&!swat3_sim_load_mission(s,"synthetic"));
  CHECK(!make_entities(&s->scn,65));
  for(unsigned i=0;i<65;i++) {
    struct swat3_scn_entity *e=&s->scn.entities[i];e->model_idx=-1;
    kv(e,"classname","Info_Trigger");kv(e,"State","1");kv(e,"ResetDelay","-1");
  }
  struct swat3_audio *a=swat3_audio_create(v);CHECK(a);
  swat3_audio_update(a,s,1,0);CHECK(swat3_audio_dialog_stats(a).triggers==64);
  s->tick++;swat3_audio_update(a,s,1,0);CHECK(swat3_audio_dialog_stats(a).triggers==65);
  s->tick++;swat3_audio_update(a,s,1,0);CHECK(swat3_audio_dialog_stats(a).triggers==65);
  swat3_audio_destroy(a);swat3_fmt_free_scn(&s->scn);swat3_sim_shutdown(s);free(s);
  swat3_vfs_destroy(v);return 0;
}

struct ray_work { size_t calls,comparisons; uint32_t hit; };
static int ray_ready_budget(void *ctx,uint32_t entity,unsigned cause,uint64_t tick)
{
  struct ray_work *w=ctx;(void)cause;(void)tick;w->calls++;
  /* Model the scheduler's linear trigger lookup, counting actual work. */
  for(uint32_t i=0;i<1024;i++){w->comparisons++;if(i==entity)return 1;}
  return 0;
}
static void ray_hit_budget(void *ctx,uint32_t entity,unsigned cause)
{
  struct ray_work *w=ctx;(void)cause;w->hit=entity;
}
static int test_ray_work_budget(void)
{
  struct swat3_sim *s=calloc(1,sizeof *s);CHECK(s);
  CHECK(!swat3_sim_init(s,NULL)&&!swat3_sim_load_mission(s,"synthetic"));
  s->loaded=1;s->nnpcs=s->ndoors=0;s->player.pos=(struct swat3_vec3){0};
  s->player.yaw_rad=s->player.pitch_rad=0;
  CHECK(!make_entities(&s->scn,2048));
  s->scn.nsubmodels=2048;
  s->scn.submodels=calloc(2048,sizeof *s->scn.submodels);CHECK(s->scn.submodels);
  for(uint32_t i=0;i<2048;i++) {
    struct swat3_scn_entity *e=&s->scn.entities[i];e->model_idx=(int)i+1;
    kv(e,"classname",i<1024?"Trigger":"soundent");kv(e,"spawnflags","24");
    /* Most triggers miss; some are on the ray beyond its use limit. */
    float z=i%2?100:0;
    s->scn.submodels[i].bmin=(struct swat3_vec3){200,0,z};
    s->scn.submodels[i].bmax=(struct swat3_vec3){210,100,z+5};
  }
  s->scn.submodels[1023].bmin=(struct swat3_vec3){50,0,-5};
  s->scn.submodels[1023].bmax=(struct swat3_vec3){60,100,5};
  struct ray_work w={0};s->scene_ready=ray_ready_budget;s->scene_sink=ray_hit_budget;s->scene_ctx=&w;
  swat3_sim_use_interact(s);CHECK(w.hit==1023&&w.calls==1&&w.comparisons==1024);
  /* Backwards ray: even with thousands of entities, zero table comparisons. */
  s->player.yaw_rad=3.14159265f;w=(struct ray_work){0};
  swat3_sim_use_interact(s);CHECK(!w.calls&&!w.comparisons);
  swat3_sim_shutdown(s);free(s);return 0;
}

static int test_failed_device(struct swat3_vfs *v)
{
  const char *text="PROBE ALL\n LINES\n  1 TOC \"First.\"\n  TESTCUE1.001\n"
    "  2 ELEMENT \"Second.\"\n  TESTCUE1.001\n";
  CHECK(!mount_entry(v,"failure","SWATDATA/Data/Global/dialog.dat",text,strlen(text)));
  struct swat3_audio *a=swat3_audio_create(v);CHECK(a);
  CHECK(!SDL_setenv("SDL_AUDIODRIVER","swat3-no-device",1));
  CHECK(swat3_audio_open(a)!=0);
  struct swat3_sim *s=calloc(1,sizeof *s);CHECK(s);
  CHECK(!swat3_sim_init(s,NULL)&&!swat3_sim_load_mission(s,"synthetic"));
  swat3_audio_update(a,s,1,0);CHECK(swat3_audio_dialog(a,"PROBE","LINES","ALL")==2);
  uint64_t before=digest(s);swat3_audio_update(a,s,1,0);
  CHECK(!strcmp(swat3_audio_caption(a),"First.")&&digest(s)==before);
  swat3_audio_update(a,s,1,0);CHECK(!strcmp(swat3_audio_caption(a),"First."));
  s->tick++;before=digest(s);swat3_audio_update(a,s,1,0);
  CHECK(!strcmp(swat3_audio_caption(a),"Second.")&&digest(s)==before);
  s->tick++;swat3_audio_update(a,s,1,0);
  CHECK(!*swat3_audio_caption(a)&&swat3_audio_dialog_stats(a).started==2);
  swat3_audio_destroy(a);swat3_sim_shutdown(s);free(s);
  CHECK(!SDL_setenv("SDL_AUDIODRIVER","dummy",1));return 0;
}

static int test_dialog_execution(const char *dir)
{
 const char *text="FLOW ALL\n  START\n   1 TOC R . \"First\"\n   TESTCUE1.001\n"
   "   [FLOW BRANCH ALL]\n   2 TOC R . \"Last\"\n   TESTCUE1.001\n"
   "FLOW ALL\n  BRANCH\n   1 Witness . \"Branch\"\n   TESTCUE1.001\n"
   "FLOW ALL\n  CYCLE\n   1 TOC R . \"Cycle\"\n   TESTCUE1.001\n   [FLOW CYCLE ALL]\n"
   "FLOW ALL\n  MISSING\n   1 TOC R . \"Missing\"\n   NOFILE00.001\n   [FLOW BRANCH ALL]\n";
 struct swat3_vfs *v=swat3_vfs_create();CHECK(v&&!swat3_vfs_mount_dir(v,dir));
 CHECK(!mount_entry(v,"missions/ExecTest.zip","data/missiondialog.dat",text,strlen(text)));
 struct swat3_sim *s=calloc(1,sizeof *s);CHECK(s);
 CHECK(!swat3_sim_init(s,NULL)&&!swat3_sim_load_mission(s,"synthetic"));
 s->loaded=1;s->nmissions=1;strcpy(s->missions[0].map_name,"ExecTest");
 s->nnpcs=1;s->npcs[0].active=1;s->npcs[0].state=SWAT3_NPC_IDLE;
 strcpy(s->npcs[0].name,"Witness");s->npcs[0].pos=s->player.pos;s->npcs[0].pos.z+=56;
 s->player.yaw_rad=0;
 struct swat3_audio *a=swat3_audio_create(v);CHECK(a);swat3_audio_update(a,s,1,0);
 CHECK(swat3_audio_dialog(a,"FLOW","START","ALL")==2);
 uint64_t before=digest(s);swat3_audio_update(a,s,1,0);CHECK(digest(s)==before);
 CHECK(!strcmp(swat3_audio_caption(a),"First"));
 int16_t lr[130];
 swat3_audio_set_paused(a,1);
 for(size_t i=0;i<130;i++)lr[i]=1;
 swat3_audio_mix(a,lr,65);
 for(size_t i=0;i<130;i++)CHECK(lr[i]==0);
 swat3_audio_set_paused(a,0);
 swat3_audio_mix(a,lr,32);swat3_audio_update(a,s,1,0);
 CHECK(!strcmp(swat3_audio_caption(a),"First")&&swat3_audio_dialog_stats(a).script_requests==0);
 swat3_audio_mix(a,lr,33);swat3_audio_update(a,s,1,0);
 CHECK(!strcmp(swat3_audio_caption(a),"Branch")&&swat3_audio_dialog_stats(a).script_requests==1);
 CHECK(swat3_audio_dialog_stats(a).actor_lines==1);
 swat3_audio_mix(a,lr,65);CHECK(abs(lr[0])!=abs(lr[1]));swat3_audio_update(a,s,1,0);
 CHECK(!strcmp(swat3_audio_caption(a),"Last"));swat3_audio_mix(a,lr,65);
 swat3_audio_update(a,s,1,0);CHECK(!*swat3_audio_caption(a));
 CHECK(swat3_audio_dialog(a,"FLOW","CYCLE","ALL")==1);
 for(unsigned i=0;i<12;i++){swat3_audio_update(a,s,1,0);swat3_audio_mix(a,lr,65);}
 CHECK(swat3_audio_dialog_stats(a).script_requests==9);
 CHECK(swat3_audio_dialog_stats(a).script_dropped==1&&! *swat3_audio_caption(a));
 CHECK(swat3_audio_dialog(a,"FLOW","MISSING","ALL")==1);
 swat3_audio_update(a,s,1,0);swat3_audio_update(a,s,1,0);
 CHECK(!strcmp(swat3_audio_caption(a),"Branch")&&digest(s)==before);
 /* Rewind clears continuations and actor routing along with the voice. */
 s->tick=2;swat3_audio_update(a,s,1,0);s->tick=0;swat3_audio_update(a,s,1,0);
 CHECK(!*swat3_audio_caption(a)&&swat3_audio_dialog_stats(a).script_requests==0);
 swat3_audio_destroy(a);swat3_sim_shutdown(s);free(s);swat3_vfs_destroy(v);return 0;
}

static int test_scripted_dialog(const char *dir)
{
  const char *text="HIGHGROUND START_MISSION\n  ALL\n"
    "   1 TOC \"Entry authorized.\"\n   TESTCUE1.001\n"
    "   2 ELEMENT \"Copy.\"\n   TESTCUE1.001\n"
    "TRIGGER TRIGGER_1\n  ALL\n   1 TOC \"Touch stealth.\"\n   TESTCUE1.001\n"
    "TRIGGER TRIGGER_2\n  ALL\n   1 TOC \"Touch dynamic.\"\n   TESTCUE1.001\n";
  const char *other="ENTER_MISSION ProbeTwo\n  ALL\n   1 TOC \"Other mission.\"\n   TESTCUE1.001\n";
  struct swat3_vfs *v=swat3_vfs_create();CHECK(v&&!swat3_vfs_mount_dir(v,dir));
  CHECK(!mount_entry(v,"missions/ProbeOne.zip","data/missiondialog.dat",text,strlen(text)));
  CHECK(!mount_entry(v,"missions/ProbeTwo.zip","data/missiondialog.dat",other,strlen(other)));
  CHECK(!mount_entry(v,"core.res","sound/shared.cmp","C",1));
  CHECK(!mount_entry(v,"missions/ProbeOne.zip","sound/shared.cmp","A",1));
  CHECK(!mount_entry(v,"missions/ProbeTwo.zip","sound/shared.cmp","B",1));
  uint8_t *bytes=NULL;size_t len=0;
  CHECK(!swat3_vfs_slurp_audio(v,"ProbeOne","shared.cmp",&bytes,&len)&&len==1&&bytes[0]=='A');free(bytes);
  CHECK(!swat3_vfs_slurp_audio(v,"ProbeTwo","shared.cmp",&bytes,&len)&&bytes[0]=='B');free(bytes);
  CHECK(!swat3_vfs_slurp_audio(v,"Other","shared.cmp",&bytes,&len)&&bytes[0]=='C');free(bytes);
  struct swat3_sim *s=calloc(1,sizeof *s);CHECK(s);
  CHECK(!swat3_sim_init(s,NULL)&&!swat3_sim_load_mission(s,"synthetic"));
  free(s->missions[0].briefing);
  free(s->missions);
  s->missions=calloc(2,sizeof *s->missions);CHECK(s->missions);
  s->loaded=1;s->nmissions=2;
  snprintf(s->missions[0].map_name,sizeof s->missions[0].map_name,"ProbeOne");
  snprintf(s->missions[1].map_name,sizeof s->missions[1].map_name,"ProbeTwo");
  CHECK(!make_entities(&s->scn,2));
  struct swat3_scn_entity *e=&s->scn.entities[0];e->model_idx=-1;
  kv(e,"classname","Info_Trigger");kv(e,"State","1");kv(e,"TriggerDelay",".1");kv(e,"ResetDelay","-1");
  kv(e,"Dialog","HIGHGROUND ALL START_MISSION");kv(e,"DynamicDialog","HIGHGROUND ALL START_MISSION");
  e++;e->model_idx=1;kv(e,"classname","Trigger");kv(e,"spawnflags","1");kv(e,"ResetDelay","-1");
  kv(e,"Dialog","TRIGGER ALL TRIGGER_1");kv(e,"DynamicDialog","TRIGGER ALL TRIGGER_2");
  s->scn.nsubmodels=1;s->scn.submodels=calloc(1,sizeof *s->scn.submodels);CHECK(s->scn.submodels);
  s->scn.submodels[0].bmin=(struct swat3_vec3){100,0,-5};s->scn.submodels[0].bmax=(struct swat3_vec3){110,80,5};
  s->sa.cells[0].reverb=0;
  struct swat3_audio *a=swat3_audio_create(v);CHECK(a);int16_t lr[130];
  uint64_t before=digest(s);swat3_audio_update(a,s,1,0);CHECK(digest(s)==before);
  struct swat3_audio_dialog_stats stats=swat3_audio_dialog_stats(a);
  CHECK(stats.mission_cues==4&&stats.queued==0&&stats.started==0);
  s->tick=2;swat3_audio_update(a,s,1,0);CHECK(swat3_audio_dialog_stats(a).queued==0);
  s->tick=3;before=digest(s);swat3_audio_update(a,s,1,0);CHECK(digest(s)==before);
  stats=swat3_audio_dialog_stats(a);CHECK(stats.triggers==1&&stats.queued==2&&stats.started==1);
  CHECK(!strcmp(swat3_audio_caption(a),"Entry authorized."));
  swat3_audio_mix(a,lr,65);CHECK(lr[0]!=0&&lr[128]==0);
  s->tick++;swat3_audio_update(a,s,1,0);CHECK(swat3_audio_dialog_stats(a).started==2);
  CHECK(!strcmp(swat3_audio_caption(a),"Copy."));swat3_audio_mix(a,lr,65);
  s->tick++;swat3_audio_update(a,s,1,0);CHECK(!*swat3_audio_caption(a));
  s->player.pos.x=100;s->tick++;before=digest(s);swat3_audio_update(a,s,1,0);CHECK(digest(s)==before);
  CHECK(!strcmp(swat3_audio_caption(a),"Touch stealth."));swat3_audio_mix(a,lr,65);
  for(int t=0;t<5;t++){s->tick++;swat3_audio_update(a,s,1,0);}
  CHECK(swat3_audio_dialog_stats(a).queued==3&&swat3_audio_dialog_stats(a).triggers==2);
  s->player.pos.x=0;s->tick++;swat3_audio_update(a,s,1,0);
  s->player.pos.x=100;s->tick++;swat3_audio_update(a,s,1,0);CHECK(swat3_audio_dialog_stats(a).queued==3);
  for(int i=0;i<63;i++)CHECK(swat3_audio_dialog(a,"TRIGGER","ALL","TRIGGER_1")==1);
  size_t queued=swat3_audio_dialog_stats(a).queued;
  CHECK(swat3_audio_dialog(a,"HIGHGROUND","ALL","START_MISSION")==0);
  CHECK(swat3_audio_dialog_stats(a).queued==queued); /* No truncated sequence. */
  /* Rewind resets presentation latches/queue without mutating replay state. */
  s->player.pos.x=0;s->tick=0;s->roe_mode=SWAT3_ROE_DYNAMIC;
  before=digest(s);swat3_audio_update(a,s,1,0);CHECK(digest(s)==before);
  CHECK(swat3_audio_dialog_stats(a).queued==0);swat3_audio_mix(a,lr,65);CHECK(lr[0]==0);
  s->tick=3;swat3_audio_update(a,s,1,0);swat3_audio_mix(a,lr,65);
  s->tick=4;swat3_audio_update(a,s,1,0);swat3_audio_mix(a,lr,65);
  s->player.pos.x=100;s->tick=5;swat3_audio_update(a,s,1,0);
  CHECK(!strcmp(swat3_audio_caption(a),"Touch dynamic."));
  CHECK(swat3_audio_dialog(a,"UNKNOWN","ALL","NONE")==0);
  s->current_mission=1;s->tick=0;before=digest(s);swat3_audio_update(a,s,1,0);CHECK(digest(s)==before);
  CHECK(swat3_audio_dialog_stats(a).mission_cues==1&&!strcmp(swat3_audio_caption(a),"Other mission."));
  swat3_audio_update(a,s,0,0);CHECK(!*swat3_audio_caption(a));swat3_audio_mix(a,lr,65);CHECK(lr[0]==0);
  swat3_audio_destroy(a);swat3_sim_shutdown(s);free(s);swat3_vfs_destroy(v);return 0;
}

static int test_dialog_cache(const char *dir)
{
  char table[32768],name[32],base[32];size_t used=0;
  for(int i=0;i<130;i++) {
    snprintf(base,sizeof base,"CACHE%03d001",i);CHECK(!write_wave(dir,base,22050));
    int n=snprintf(table+used,sizeof table-used,"CACHE ALL\n  LINE_%d\n   CACHE%03d.001\n",i,i);
    CHECK(n>0&&(size_t)n<sizeof table-used);used+=(size_t)n;
  }
  struct swat3_vfs *v=swat3_vfs_create();CHECK(v&&!swat3_vfs_mount_dir(v,dir));
  CHECK(!mount_entry(v,"missions/CacheTest.zip","data/missiondialog.dat",table,used));
  /* Keep a separate voice alive through eviction. Its PCM allocation must
   * remain pinned even though the radio scheduler does not own that voice. */
  size_t wave_size=44+16384*2;uint8_t *wave=calloc(1,wave_size);CHECK(wave);
  memcpy(wave,"RIFF",4);put32(wave+4,(uint32_t)wave_size-8);memcpy(wave+8,"WAVEfmt ",8);
  put32(wave+16,16);wave[20]=wave[22]=1;put32(wave+24,22050);put32(wave+28,44100);
  wave[32]=2;wave[34]=16;memcpy(wave+36,"data",4);put32(wave+40,16384*2);
  for(size_t i=44;i<wave_size;i+=2){wave[i]=0xe8;wave[i+1]=3;}
  CHECK(!mount_entry(v,"long-menu.res","sound/Click.wav",wave,wave_size));free(wave);
  struct swat3_sim *s=calloc(1,sizeof *s);CHECK(s);
  CHECK(!swat3_sim_init(s,NULL)&&!swat3_sim_load_mission(s,"synthetic"));s->sa.cells[0].reverb=0;
  snprintf(s->missions[0].map_name,sizeof s->missions[0].map_name,"CacheTest");
  struct swat3_audio *a=swat3_audio_create(v);CHECK(a);swat3_audio_update(a,s,1,0);
  CHECK(swat3_audio_dialog_stats(a).mission_cues==130);
  swat3_audio_menu(a,1);
  for(int i=0;i<130;i++) {
    snprintf(name,sizeof name,"LINE_%d",i);CHECK(swat3_audio_dialog(a,"CACHE",name,"ALL")==1);
    uint64_t before=digest(s);swat3_audio_update(a,s,1,0);int16_t lr[130];swat3_audio_mix(a,lr,65);
    if(!lr[0]||swat3_audio_dialog_stats(a).started!=(size_t)i+1)
      fprintf(stderr,"cache cue %d: first=%d tail=%d started=%zu\n",i,lr[0],lr[128],swat3_audio_dialog_stats(a).started);
    CHECK(lr[0]!=0&&swat3_audio_dialog_stats(a).started==(size_t)i+1&&digest(s)==before);
  }
  swat3_audio_destroy(a);swat3_sim_shutdown(s);free(s);swat3_vfs_destroy(v);
  for(int i=0;i<130;i++) {
    char path[1024];snprintf(path,sizeof path,"%s/CACHE%03d001.wav",dir,i);CHECK(!unlink(path));
  }
  return 0;
}

static int test_voice_generations(void)
{
  struct swat3_sa_world mixer;swat3_sa_init(&mixer);
  int16_t samples[2]={1000,-1000},lr[8];
  struct swat3_pcm pcm={SWAT3_AUDIO_RATE,2,samples};
  struct swat3_vec3 zero={0};
  int slot=swat3_sa_trigger_voice(&mixer,&pcm,SWAT3_SA_RADIO,zero,zero,0);
  CHECK(slot==0);uint64_t first=mixer.voices[slot].generation;CHECK(first!=0);
  mixer.voices[slot].loop=1;swat3_sa_mix_stereo(&mixer,lr,4);
  CHECK(mixer.voices[slot].active&&mixer.voices[slot].generation==first);
  mixer.voices[slot].loop=0;swat3_sa_mix_stereo(&mixer,lr,1);
  CHECK(!mixer.voices[slot].active);
  CHECK(swat3_sa_trigger_voice(&mixer,&pcm,SWAT3_SA_RADIO,zero,zero,0)==slot);
  CHECK(mixer.voices[slot].generation!=first);
  uint64_t reused=mixer.voices[slot].generation;
  for(int i=1;i<SWAT3_SA_MAX_VOICES;i++)
    CHECK(swat3_sa_trigger_voice(&mixer,&pcm,SWAT3_SA_RADIO,zero,zero,0)==i);
  CHECK(swat3_sa_trigger_voice(&mixer,&pcm,SWAT3_SA_RADIO,zero,zero,0)==slot);
  CHECK(mixer.voices[slot].generation!=reused);
  return 0;
}

static int test_voice_pan_slew(void)
{
  struct swat3_sa_world mixer;
  swat3_sa_init(&mixer);
  int16_t sample = 12000;
  struct swat3_pcm pcm = {SWAT3_AUDIO_RATE, 1, &sample};
  struct swat3_vec3 zero = {0};
  int slot = swat3_sa_trigger_voice(&mixer, &pcm, SWAT3_SA_RADIO, zero, zero, 0);
  CHECK(slot >= 0);
  struct swat3_sa_voice *voice = &mixer.voices[slot];
  voice->loop = 1;
  voice->gain_l = 1.0f;
  voice->gain_r = 0.0f;
  voice->reverb_send = 0.0f;
  int16_t lr[256];
  swat3_sa_mix_stereo(&mixer, lr, 1);
  CHECK(lr[0] == sample && lr[1] == 0);

  voice->gain_l = 0.0f;
  voice->gain_r = 1.0f;
  swat3_sa_mix_stereo(&mixer, lr, 128);
  CHECK(lr[0] > sample * 9 / 10 && lr[1] > 0 && lr[1] < sample / 10);
  CHECK(lr[254] < 10 && lr[255] > sample - 10);
  return 0;
}

static int test_sparse_voice_mix(void)
{
  struct swat3_sa_world block, split;
  swat3_sa_init(&block);
  block.eax_active_preset = SWAT3_EAX_HALLWAY;
  const int16_t samples[] = {12000, -4000, 8000};
  const int last = SWAT3_SA_MAX_VOICES - 1;
  block.voices[1] = (struct swat3_sa_voice){
    .active = 1, .pcm = samples, .nsamples = 3, .gain_l = 0.8f,
    .gain_r = 0.1f, .lowpass_cutoff = 0.4f, .reverb_send = 0.18f
  };
  block.voices[last] = (struct swat3_sa_voice){
    .active = 1, .loop = 1, .pcm = samples, .nsamples = 3, .gain_l = 0.2f,
    .gain_r = 0.7f, .lowpass_cutoff = 0.7f, .reverb_send = 0.09f
  };
  split = block;

  int16_t actual[512], expected[512];
  swat3_sa_mix_stereo(&block, actual, 256);
  swat3_sa_mix_stereo(&split, expected, 4);
  swat3_sa_mix_stereo(&split, expected + 8, 252);
  CHECK(!memcmp(actual, expected, sizeof actual));
  CHECK(!block.voices[1].active && block.voices[1].cursor == 3);
  CHECK(block.voices[last].active && block.voices[last].cursor == 1);

  block.voices[last].loop = split.voices[last].loop = 0;
  swat3_sa_mix_stereo(&block, actual, 256);
  swat3_sa_mix_stereo(&split, expected, 3);
  swat3_sa_mix_stereo(&split, expected + 6, 253);
  CHECK(!memcmp(actual, expected, sizeof actual));
  CHECK(!block.voices[last].active && block.voices[last].cursor == 3);
  int has_tail = 0;
  for (size_t i = 6; i < sizeof actual / sizeof actual[0]; i++)
    has_tail |= actual[i] != 0;
  CHECK(has_tail);
  return 0;
}

static int test_ambient(const char *dir, struct swat3_vfs *vfs)
{
  const char *parts[] = {"SWATDATA", "SWATDATA/Data", "SWATDATA/Data/Mission", "SWATDATA/Data/Mission/Sound"};
  char path[1024];
  for(size_t i=0;i<4;i++){snprintf(path,sizeof path,"%s/%s",dir,parts[i]);CHECK(!mkdir(path,0700));}
  snprintf(path,sizeof path,"%s/SWATDATA/Data/Mission/Sound/a_Sounds.dat",dir);
  FILE *f=fopen(path,"w");CHECK(f);
  fputs("Sounds\n{\nprobe Gunshot_AR15 25 20 100 1\nonce Gunshot_AR15 25 20 100 0\n"
        "huge Gunshot_AR15 25 20 100 9999999999999999999999999999999\n"
        "negative Gunshot_AR15 25 20 100 -9999999999999999999999999999999\n"
        "garbage Gunshot_AR15 25 20 100 1junk\n}\n",f);CHECK(!fclose(f));
  struct swat3_sim *sim=calloc(1,sizeof *sim);CHECK(sim);
  CHECK(!swat3_sim_init(sim,NULL)&&!swat3_sim_load_mission(sim,"synthetic"));
  snprintf(sim->missions[0].map_name,sizeof sim->missions[0].map_name,"MissionA");
  sim->loaded=1;CHECK(!make_entities(&sim->scn,2));
  sim->scn.nentities=1;
  struct swat3_scn_entity *e=sim->scn.entities;
  kv(e,"classname","soundent");kv(e,"spawnflags","1");
  kv(e,"SoundName","probe");kv(e,"origin","0 0 0");
  sim->sa.cells[0].reverb=0;
  struct swat3_audio *a=swat3_audio_create(vfs);CHECK(a);
  uint64_t before=digest(sim);swat3_audio_update(a,sim,1,0);
  int16_t lr[640];swat3_audio_mix(a,lr,320);
  CHECK(lr[0]!=0&&lr[256*2]!=0); /* Five complete cycles, no frame-boundary gap. */
  CHECK(abs(lr[0])<2500&&digest(sim)==before); /* 25% volume. */
  sim->player.pos.x=101;before=digest(sim);swat3_audio_update(a,sim,1,0);swat3_audio_mix(a,lr,320);
  for(int i=0;i<640;i++)CHECK(lr[i]==0);
  CHECK(digest(sim)==before);
  sim->player.pos.x=0;swat3_audio_update(a,sim,1,0);swat3_audio_mix(a,lr,320);CHECK(lr[0]!=0);
  swat3_audio_update(a,sim,0,0);swat3_audio_mix(a,lr,320);for(int i=0;i<640;i++)CHECK(lr[i]==0);
  swat3_audio_destroy(a);
  const char *flag_tests[]={"9999999999999999999999999999999","-9999999999999999999999999999999","1junk","garbage","1","1","1"};
  const char *cue_tests[]={"probe","probe","probe","probe","huge","negative","garbage"};
  for(size_t k=0;k<7;k++) {
    kv(e,"spawnflags",flag_tests[k]);
    kv(e,"SoundName",cue_tests[k]);
    a=swat3_audio_create(vfs);CHECK(a);before=digest(sim);
    swat3_audio_update(a,sim,1,0);swat3_audio_mix(a,lr,65);
    CHECK((lr[0]!=0)==(k==0||k>=4));
    CHECK((lr[128]!=0)==(k==0||k==4));
    CHECK(digest(sim)==before);swat3_audio_destroy(a);
  }
  kv(e,"spawnflags","1");kv(e,"SoundName","once");
  /* A finishes, then B reuses its slot with the very same PCM and loop flag.
   * A's stale handle must neither stop B out of range nor adopt it on return. */
  sim->scn.nentities=2;
  kv(&e[1],"classname","soundent");kv(&e[1],"spawnflags","1");
  kv(&e[1],"SoundName","once");kv(&e[1],"origin","150 0 0");
  a=swat3_audio_create(vfs);CHECK(a);
  sim->player.pos.x=0;swat3_audio_update(a,sim,1,0);swat3_audio_mix(a,lr,65);
  CHECK(lr[0]!=0&&lr[128]==0);
  sim->player.pos.x=75;swat3_audio_update(a,sim,1,0);
  swat3_audio_mix(a,lr,1);CHECK(lr[0]!=0);
  sim->player.pos.x=150;
  swat3_audio_update(a,sim,1,0);swat3_audio_mix(a,lr,1);
  CHECK(lr[0]!=0); /* A cannot stop B while A is out of range. */
  sim->player.pos.x=0;swat3_audio_update(a,sim,1,0);swat3_audio_mix(a,lr,65);
  for(int i=0;i<130;i++)CHECK(lr[i]==0); /* Neither one-shot restarts. */
  swat3_audio_destroy(a);swat3_sim_shutdown(sim);free(sim);CHECK(!unlink(path));
  for(int i=3;i>=0;i--){snprintf(path,sizeof path,"%s/%s",dir,parts[i]);CHECK(!rmdir(path));}
  return 0;
}

static int test_room_ambience(const char *dir)
{
  const char legacy[] = "Sounds\n{\n lobby Gunshot_AR15 0 0 0 1\n legacyfan Gunshot_AR15 25 0 0 1\n}\n";
  const char mission[] = "Sounds\n{\n lobby Gunshot_AR15 75 0 0 1\n"
                         " study Gunshot_AR15 75 0 0 1\n}\n"
                         "SoundEnvironments\n{\n study 0 0 0 0\n}\n";
  const char mod[] = "SoundEnvironments\n{\n study 2 4 2 .1\n testprofile 3 2 2 .04\n}\n";
  struct swat3_vfs *v = swat3_vfs_create();
  struct swat3_sim *s = calloc(1, sizeof *s);
  CHECK(v && s && !swat3_vfs_mount_dir(v, dir));
  CHECK(!mount_entry(v, "core.res", "SWATDATA/Data/Mission/Sound/j_Sounds.dat",
                     legacy, sizeof legacy - 1));
  CHECK(!mount_entry(v, "missionj.zip", "data/missionsounds.dat", mission, sizeof mission - 1));
  CHECK(!mount_entry(v, "acoustics-pack.zip", "ModData/ModSounds.dat", mod, sizeof mod - 1));
  CHECK(!swat3_sim_init(s, NULL) && !swat3_sim_load_mission(s, "synthetic"));
  strcpy(s->missions[0].map_name, "MissionJ");
  s->loaded = 1;
  swat3_sa_init(&s->sa);
  CHECK(swat3_sa_add_cell(&s->sa, "study", (struct swat3_vec3){-96,-10,-96},
                          (struct swat3_vec3){0,100,96}, .8f, 20, .35f) == 0);
  CHECK(swat3_sa_add_cell(&s->sa, "lobby", (struct swat3_vec3){0,-10,-96},
                          (struct swat3_vec3){96,100,96}, .8f, 20, .35f) == 1);
  CHECK(swat3_sa_add_portal(&s->sa, 0, 1, -1, 1.f, (struct swat3_vec3){0,48,0}) >= 0);
  s->sa.cells[0].sound_environment = "study";
  s->sa.cells[1].sound_environment = "Lobby";
  CHECK(swat3_sa_add_cell(&s->sa, "service", (struct swat3_vec3){96,-10,-96},
                          (struct swat3_vec3){172,100,96}, .8f, 20, .35f) == 2);
  s->sa.cells[2].sound_environment = "legacyfan";
  CHECK(swat3_sa_add_cell(&s->sa, "rear room", (struct swat3_vec3){172,-10,-96},
                          (struct swat3_vec3){260,100,96}, .8f, 20, .35f) == 3);
  s->sa.cells[3].sound_environment = "TestProfile";
  const struct swat3_vec3 src = {180, 0, 0}, listener = {220, 0, 0};
  struct swat3_sa_hearing original, updated;
  swat3_sa_propagate(&s->sa, SWAT3_SA_DOOR, src, listener, 0, &original);
  struct swat3_dat_table tables[SWAT3_SOUND_TABLE_COUNT] = {{0}};
  swat3_sim_read_sound_tables(v, "MissionJ", tables);
  for (int i = 0; i < SWAT3_SOUND_TABLE_COUNT; i++) {
    swat3_sa_apply_sound_environments(&s->sa, &tables[i]);
    swat3_fmt_free_dat(&tables[i]);
  }
  CHECK(s->sa.cells[0].has_reverb_preset && !s->sa.cells[0].echo.count);
  CHECK(s->sa.cells[3].has_reverb_preset && s->sa.cells[3].echo.count == 3);
  CHECK(s->sa.cells[3].echo.delay_frames == 882);
  swat3_sa_propagate(&s->sa, SWAT3_SA_DOOR, src, listener, 0, &updated);
  CHECK(original.heard && updated.heard && updated.perceived_db == original.perceived_db);
  CHECK(!original.echo.count && updated.echo.count == 3);

  struct swat3_audio *a = swat3_audio_create(v);
  CHECK(a);
  int16_t stereo[640];
  for (int step = 0; step < 7; step++) {
    s->player.pos.x = step == 6 ? 130 : (step & 1 ? 30 : -30);
    int coop = step == 5; /* The selected co-op officer is still in the study. */
    const int audible = step == 6 || ((step & 1) && !coop);
    uint64_t before = digest(s);
    swat3_audio_update(a, s, 1, coop);
    swat3_audio_mix(a, stereo, 320);
    CHECK(digest(s) == before);
    for (int i = 0; i < 640; i += 2) CHECK(stereo[i] == stereo[i + 1]);
    if (audible) {
      CHECK(stereo[0] != 0 && stereo[512] == stereo[0]);
    } else {
      for (int i = 0; i < 640; i++) CHECK(stereo[i] == 0);
    }
  }
  swat3_audio_destroy(a);
  swat3_sim_shutdown(s);
  free(s);
  swat3_vfs_destroy(v);
  return 0;
}

static int test_radio_reuse(const char *dir,struct swat3_vfs *vfs)
{
  const char *parts[]={"SWATDATA","SWATDATA/Data","SWATDATA/Data/Global"};
  char path[1024];
  for(int i=0;i<3;i++){snprintf(path,sizeof path,"%s/%s",dir,parts[i]);CHECK(!mkdir(path,0700));}
  snprintf(path,sizeof path,"%s/SWATDATA/Data/Global/dialog.dat",dir);
  FILE *f=fopen(path,"w");CHECK(f);
  fputs("ELEMENT ALL\n  FALL_IN\n   TESTCUE1.001\n",f);CHECK(!fclose(f));
  struct swat3_audio *a=swat3_audio_create(vfs),*control=swat3_audio_create(vfs);CHECK(a&&control);
  struct swat3_sim *sim = calloc(1, sizeof *sim);CHECK(sim);CHECK(!swat3_sim_init(sim,NULL)&&!swat3_sim_load_mission(sim,"synthetic"));
  sim->sa.cells[0].reverb=0;
  swat3_audio_event(a,SWAT3_SA_RADIO,sim->player.pos,0,"Element: fall in");
  swat3_audio_update(a,sim,1,0);
  int16_t lr[130],expected[130];swat3_audio_mix(a,lr,65);CHECK(lr[0]!=0&&lr[128]==0);
  uint64_t before=digest(sim);
  struct swat3_audio *outputs[]={a,control};
  for(int i=0;i<2;i++) {
    swat3_audio_event(outputs[i],SWAT3_SA_GUNSHOT_UNSUPPRESSED,sim->player.pos,0,NULL);
    swat3_audio_event(outputs[i],SWAT3_SA_RADIO,sim->player.pos,0,"Element: fall in");
    swat3_audio_update(outputs[i],sim,1,0);
  }
  /* The shot reuses the finished radio's slot. The next radio cue must start
   * immediately, just as it does in the control with no stale radio handle. */
  swat3_audio_mix(a,lr,65);swat3_audio_mix(control,expected,65);
  CHECK(!memcmp(lr,expected,sizeof lr)&&digest(sim)==before);
  swat3_audio_destroy(a);swat3_audio_destroy(control);swat3_sim_shutdown(sim);free(sim);
  CHECK(!unlink(path));for(int i=2;i>=0;i--){snprintf(path,sizeof path,"%s/%s",dir,parts[i]);CHECK(!rmdir(path));}
  return 0;
}

/* Optional owner-data integration: no assets copied into the source tree. */
static int test_gamedata(void)
{
  const char *root = getenv("SWAT3_TEST_GAMEDATA");
  if (!root || !*root) return 0;
  struct swat3_vfs *v = swat3_vfs_create();
  CHECK(v && swat3_vfs_mount_gamedata(v, root) == 0);
  struct swat3_sim sim;
  CHECK(swat3_sim_init(&sim, NULL) == 0);
  CHECK(swat3_sim_load_mission(&sim, "synthetic") == 0);
  const enum swat3_sa_event_kind kinds[] = {
    SWAT3_SA_GUNSHOT_UNSUPPRESSED, SWAT3_SA_SHOUT, SWAT3_SA_RADIO
  };
  for (size_t k = 0; k < 4; k++) {
    struct swat3_audio *a = swat3_audio_create(v);
    CHECK(a);
    if (k == 3) swat3_audio_menu(a, 1);
    else {
      swat3_audio_event(a, kinds[k], sim.player.pos, sim.weapons.primary,
                         k == 2 ? "Element: fall in" : NULL);
      swat3_audio_update(a, &sim, 1, 0);
    }
    uint64_t before = digest(&sim);
    int nonzero = 0;
    for (int j = 0; j < 32; j++) {
      int16_t lr[2048];
      swat3_audio_mix(a, lr, 1024);
      for (size_t i = 0; i < 2048; i++) nonzero |= lr[i] != 0;
    }
    CHECK(nonzero && digest(&sim) == before);
    swat3_audio_destroy(a);
  }
  swat3_sim_shutdown(&sim);
  swat3_vfs_destroy(v);
  return 0;
}

static int check_catalog_text(struct swat3_vfs *v, const struct swat3_sim *s)
{
  uint8_t *data;
  size_t len;
  struct swat3_dat_table maps;
  struct swat3_shell_strings strings, menus;
  CHECK(!swat3_vfs_slurp(v, "SWATDATA/Data/Global/maps.dat", &data, &len));
  CHECK(!swat3_fmt_parse_dat((const char *)data, len, &maps));
  free(data);
  CHECK(!swat3_vfs_slurp(v, "strings.dat", &data, &len));
  CHECK(!swat3_fmt_parse_shell_strings((const char *)data, len, &strings, NULL));
  free(data);
  CHECK(!swat3_vfs_slurp(v, "SWATDATA/Data/Global/MenuStrings.dat", &data, &len));
  CHECK(!swat3_fmt_parse_shell_strings((const char *)data, len, &menus, NULL));
  free(data);

  size_t core = 0, archived = 0;
  for (size_t i = 0; i < s->nmissions; i++) {
    const struct swat3_mission_entry *m = &s->missions[i];
    const char *title = NULL, *brief = NULL, *bitmap = NULL;
    struct swat3_mission_text local = {0};
    for (size_t r = 0; r < maps.nrows; r++) {
      const struct swat3_dat_row *row = &maps.rows[r];
      if (strcasecmp(row->block, "Maps") || row->ncols < 11 ||
          strcasecmp(row->cols[0], m->map_name))
        continue;
      const struct swat3_shell_string *entry = swat3_shell_find_string(&strings, row->cols[9]);
      CHECK(entry && strlen(m->map_name) == 8);
      title = entry->value;
      bitmap = row->cols[10];
      char key[] = "MissionInfoA";
      key[sizeof key - 2] = m->map_name[7];
      entry = swat3_shell_find_string(&menus, key);
      CHECK(entry);
      brief = entry->value;
      core++;
      break;
    }
    if (!brief) {
      CHECK(!swat3_vfs_slurp_mission(v, m->map_name, "data/missioninfo.dat", &data, &len));
      CHECK(!swat3_fmt_parse_mission_text((const char *)data, len, SWAT3_MISSION_INFO, &local, NULL));
      free(data);
      for (size_t r = 0; r < local.nrows; r++) {
        const char *const *fields = &local.fields[local.rows[r].first_field];
        if (!strcasecmp(fields[0], "ShortName")) title = fields[1];
        if (!strcasecmp(fields[0], "[FullDesc]")) brief = fields[1];
        if (!strcasecmp(fields[0], "Estab_Bmp")) bitmap = fields[1];
      }
      archived++;
    }
    if (!title || strcmp(m->title, title) || !brief ||
        !m->briefing || strcmp(m->briefing, brief))
      fprintf(stderr, "%s: title or briefing differs from the installed data\n", m->map_name);
    CHECK(title && *title && !strcmp(m->title, title));
    CHECK(brief && *brief && m->briefing && !strcmp(m->briefing, brief));
    CHECK(bitmap && *bitmap);
    char name[sizeof m->estab_bmp];
    CHECK(snprintf(name, sizeof name, "%s.bmp", bitmap) < (int)sizeof name);
    CHECK(!strcasecmp(m->estab_bmp, name) && swat3_vfs_has_basename(v, name));
    swat3_fmt_free_mission_text(&local);
  }
  swat3_fmt_free_shell_strings(&menus);
  swat3_fmt_free_shell_strings(&strings);
  swat3_fmt_free_dat(&maps);
  CHECK(core == 17 && archived == 11);
  return 0;
}

static int test_mission_cue_coverage(void)
{
  const char *root=getenv("SWAT3_TEST_GAMEDATA");if(!root||!*root)return 0;
  /* Counts are format facts from the owner's GOTY tables, not bundled data.
   * MissionW has no mission-specific dialog table in that installation. */
  static const struct {const char *map;size_t cues;} expected[]={
    {"MissionA",48},{"MissionB",82},{"MissionL",54},{"MissionD",113},
    {"MissionN",142},{"MissionG",62},{"MissionC",199},{"MissionI",141},
    {"MissionM",89},{"MissionX",53},{"MissionP",38},{"MissionF",60},
    {"MissionO",195},{"MissionS",260},{"MissionR",129},{"MissionY",90},
    {"MissionW",0},{"MissionE",49},{"MissionH",389},{"MissionJ",183},
    {"MissionK",1},{"MissionQGOTY",243},{"MissionT",272},{"MissionUGOTY",1},
    {"MissionV",1},{"MissionZGOTY",1},{"AbandonedGOTY",67},{"CivilUnrest",1}
  };
  struct swat3_vfs *v=swat3_vfs_create();struct swat3_sim *s=calloc(1,sizeof *s);CHECK(v&&s);
  CHECK(!swat3_vfs_mount_gamedata(v,root)&&!swat3_sim_init(s,v)&&!swat3_sim_load_mission(s,"synthetic"));
  struct swat3_audio *a=swat3_audio_create(v);CHECK(a);
  CHECK(s->nmissions==sizeof expected/sizeof expected[0]);
  CHECK(s->scenarios.count == 8 && s->campaigns.count == 1 && s->mods.count == 4);
  CHECK(!check_catalog_text(v, s));
  for(size_t i=0;i<sizeof expected/sizeof expected[0];i++) {
    size_t m = 0;
    while (m < s->nmissions && strcasecmp(s->missions[m].map_name, expected[i].map)) m++;
    CHECK(m < s->nmissions);
    CHECK(s->missions[m].training == !strcmp(expected[i].map, "MissionW"));
    s->current_mission=m;
    uint64_t before=digest(s);swat3_audio_update(a,s,1,0);CHECK(digest(s)==before);
    struct swat3_audio_dialog_stats stats=swat3_audio_dialog_stats(a);
    if(stats.mission_cues!=expected[i].cues)fprintf(stderr,"%s: got %zu cues, expected %zu\n",expected[i].map,stats.mission_cues,expected[i].cues);
    CHECK(stats.mission_cues==expected[i].cues);
  }
  swat3_audio_destroy(a);swat3_sim_shutdown(s);free(s);swat3_vfs_destroy(v);return 0;
}

static int64_t room_ambience_energy(struct swat3_audio *a, struct swat3_sim *sim,
                                    struct swat3_vec3 listener)
{
  sim->player.pos = listener;
  swat3_audio_update(a, sim, 1, 0);
  int16_t stereo[2048];
  for (int i = 0; i < 64; i++)
    swat3_audio_mix(a, stereo, 1024);
  int64_t energy = 0;
  for (size_t i = 0; i < sizeof stereo / sizeof stereo[0]; i++)
    energy += abs(stereo[i]);
  return energy;
}

static int room_listener_position(const struct swat3_sim *sim, int slot,
                                   struct swat3_vec3 *out)
{
  const struct swat3_sa_cell *cell = &sim->sa.cells[slot];
  if (swat3_sa_perception_cell_at(&sim->sa, cell->center) == slot) {
    *out = cell->center;
    return 1;
  }
  /* A stock cell's center may be outside its compound floor. Verify a
   * listener position on one of its compiled floor polygons. */
  for (uint32_t i = 0; i < sim->scn.npolys; i++) {
    const struct swat3_scn_poly *face = &sim->scn.polys[i];
    if (face->cell_id != (uint32_t)cell->cell_index || face->num_verts < 3 ||
        face->plane_idx >= sim->scn.nplanes || sim->scn.planes[face->plane_idx].ny < .65f)
      continue;
    struct swat3_vec3 center = {0};
    for (uint16_t j = 0; j < face->num_verts; j++) {
      struct swat3_vec3 v = sim->scn.verts[sim->scn.indices[face->first_corner + j]];
      center.x += v.x; center.y += v.y; center.z += v.z;
    }
    center.x /= face->num_verts;
    center.y = center.y / face->num_verts + 1.f;
    center.z /= face->num_verts;
    if (swat3_sa_perception_cell_at(&sim->sa, center) == slot) {
      *out = center;
      return 1;
    }
  }
  return 0;
}

static int test_owner_room_ambience(const char *game_data)
{
  const struct { const char *map, *cue; } cases[] = {
    {"civilunrest", "HotelLobby"}, {"missionj", "SubwayCar"}
  };
  struct swat3_vfs *vfs = swat3_vfs_create();
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(vfs && sim && !swat3_vfs_mount_gamedata(vfs, game_data) && !swat3_sim_init(sim, vfs));
  const char silence[] = "\n";
  CHECK(!mount_entry(vfs, "room-test.res", "SWATDATA/Data/Global/dialog.dat", silence, sizeof silence - 1));
  for (size_t m = 0; m < sizeof cases / sizeof cases[0]; m++) {
    CHECK(!swat3_sim_load_mission(sim, cases[m].map));
    int selected = 0, outside = 0;
    struct swat3_vec3 in, out;
    for (int c = 0; c < sim->sa.ncells; c++) {
      const struct swat3_sa_cell *cell = &sim->sa.cells[c];
      if (!selected && cell->sound_environment && !strcasecmp(cell->sound_environment, cases[m].cue))
        selected = room_listener_position(sim, c, &in);
      if (!outside && (!cell->sound_environment || cell->has_reverb_preset))
        outside = room_listener_position(sim, c, &out);
    }
    if (!selected || !outside)
      fprintf(stderr, "Missing room audio test positions for %s / %s\n", cases[m].map, cases[m].cue);
    CHECK(selected && outside);
    char archive[64];
    snprintf(archive, sizeof archive, "%s.zip", cases[m].map);
    CHECK(!mount_entry(vfs, archive, "data/missiondialog.dat", silence, sizeof silence - 1));
    uint32_t nentities = sim->scn.nentities;
    /* Isolate the room cue while retaining the complete floor and portal geometry. */
    sim->scn.nentities = 0;
    struct swat3_audio *audio = swat3_audio_create(vfs);
    CHECK(audio);
    CHECK(room_ambience_energy(audio, sim, out) == 0);
    CHECK(room_ambience_energy(audio, sim, in) > 0);
    CHECK(room_ambience_energy(audio, sim, out) == 0);
    CHECK(room_ambience_energy(audio, sim, in) > 0);
    swat3_audio_destroy(audio);
    sim->scn.nentities = nentities;
    printf("%s: %s audible inside, silent outside, restarts on entry\n", cases[m].map, cases[m].cue);
  }
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(vfs);
  return 0;
}

struct radio_log_probe {
  unsigned count;
  char msgs[16][64];
};
static void record_radio_cue(void *ctx, enum swat3_sa_event_kind kind,
                             struct swat3_vec3 pos, int weapon, const char *msg)
{
  (void)pos; (void)weapon;
  if (kind != SWAT3_SA_RADIO || !msg)
    return;
  struct radio_log_probe *p = ctx;
  if (p->count < 16u)
    snprintf(p->msgs[p->count], sizeof p->msgs[0], "%s", msg);
  p->count++;
}

static int test_officer_radio_cues(const char *dir)
{
  const char *dlg =
    "PLAYER RANDOM_1\n  SHOT\n   1 PLAYER [A] \"Lead hit.\"\n   TESTCUE1.001\n"
    "PLAYER RANDOM_2\n  SHOT\n   1 PLAYER [A] \"Lead hit.\"\n   TESTCUE1.001\n"
    "PLAYER RANDOM_3\n  SHOT\n   1 PLAYER [A] \"Lead hit.\"\n   TESTCUE1.001\n"
    "RED_TEAM RED_1\n  SHOT\n   1 RED_TEAM [A] \"Red one hit.\"\n   TESTCUE1.001\n"
    "RED_TEAM RED_2\n  SHOT\n   1 RED_TEAM [A] \"Red two hit.\"\n   TESTCUE1.001\n"
    "BLUE_TEAM BLUE_1\n  SHOT\n   1 BLUE_TEAM [A] \"Blue one hit.\"\n   TESTCUE1.001\n"
    "BLUE_TEAM BLUE_2\n  SHOT\n   1 BLUE_TEAM [A] \"Blue two hit.\"\n   TESTCUE1.001\n"
    "RED_TEAM RESPECT\n  SHOT_OFFICER\n   1 RED_TEAM [A] \"Check fire red.\"\n   TESTCUE1.001\n"
    "BLUE_TEAM RESPECT\n  SHOT_OFFICER\n   1 BLUE_TEAM [A] \"Check fire blue.\"\n   TESTCUE1.001\n"
    "ELEMENT RESPECT\n  SHOT_OFFICER\n   1 ELEMENT [A] \"Check fire element.\"\n   TESTCUE1.001\n"
    "RED_TEAM2 STEALTH\n  OFFICER_DOWN\n   1 RED_TEAM R [N] \"Red two.\"\n   TESTCUE1.001\n   [RED_TEAM1 OFFICER_DOWN STEALTH]\n"
    "RED_TEAM1 STEALTH\n  OFFICER_DOWN\n   1 RED_TEAM [N] \"Red one reporting down.\"\n   TESTCUE1.001\n"
    "BLUE_TEAM1 STEALTH\n  OFFICER_DOWN\n   1 BLU_TEAM [N] \"Blue one reporting down.\"\n   TESTCUE1.001\n"
    "PLAYER STEALTH\n  OFFICER_DOWN\n   1 PLAYER [N] \"Lead reporting down.\"\n   TESTCUE1.001\n"
    "PLAYER STEALTH\n  OFFICER_EVAC\n   1 PLAYER [N] \"Request evac.\"\n   TESTCUE1.001\n"
    "   2 LT [N] \"Copy evac.\"\n   TESTCUE1.001\n"
    "RED_TEAM STEALTH\n  OFFICER_EVAC\n   1 RED_TEAM [N] \"Red evac.\"\n   TESTCUE1.001\n"
    "   2 LT [N] \"Copy evac.\"\n   TESTCUE1.001\n";

  struct swat3_vfs *v = swat3_vfs_create();
  CHECK(v && !swat3_vfs_mount_dir(v, dir));
  CHECK(!mount_entry(v, "officer-dlg.res", "SWATDATA/Data/Global/dialog.dat", dlg, strlen(dlg)));

  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && !swat3_sim_init(sim, NULL) && !swat3_sim_load_mission(sim, "synthetic"));
  /* Configure full 5-slot squad: Lead + Red1, Red2, Blue1, Blue2 */
  sim->nnpcs = 4;
  for (int i = 0; i < 4; i++) {
    memset(&sim->npcs[i], 0, sizeof sim->npcs[i]);
    sim->npcs[i].active = 1;
    sim->npcs[i].role = SWAT3_ROLE_OFFICER;
    sim->npcs[i].health = 100;
    sim->npcs[i].officer_id = sim->squad_slots[i + 1];
    sim->npcs[i].pos = sim->player.pos;
  }
  sim->player.health = 100;

  /* 1. Single-emission radio log probe for injured + FF + evac */
  struct radio_log_probe probe = {0};
  sim->sound_sink = record_radio_cue;
  sim->sound_ctx = &probe;
  swat3_sim_note_officer_injured(sim, 0, sim->player.pos);
  swat3_sim_note_officer_injured(sim, 0, sim->player.pos); /* suppressed repeat */
  swat3_sim_note_officer_injured(sim, 1, sim->npcs[0].pos);
  swat3_sim_note_officer_injured(sim, 2, sim->npcs[1].pos);
  swat3_sim_note_officer_injured(sim, 3, sim->npcs[2].pos);
  swat3_sim_note_officer_injured(sim, 4, sim->npcs[3].pos);
  CHECK(probe.count == 5u);
  CHECK(strncmp(probe.msgs[0], "@DLG:PLAYER:SHOT:RANDOM_", 24) == 0);
  CHECK(strcmp(probe.msgs[1], "@DLG:RED_TEAM:SHOT:RED_1") == 0);
  CHECK(strcmp(probe.msgs[2], "@DLG:RED_TEAM:SHOT:RED_2") == 0);
  CHECK(strcmp(probe.msgs[3], "@DLG:BLUE_TEAM:SHOT:BLUE_1") == 0);
  CHECK(strcmp(probe.msgs[4], "@DLG:BLUE_TEAM:SHOT:BLUE_2") == 0);

  swat3_sim_note_officer_ff(sim, 1, sim->npcs[0].pos);
  swat3_sim_note_officer_ff(sim, 1, sim->npcs[0].pos); /* suppressed repeat */
  swat3_sim_note_officer_ff(sim, 3, sim->npcs[2].pos);
  swat3_sim_note_officer_ff(sim, 0, sim->player.pos);
  CHECK(probe.count == 8u);
  CHECK(strcmp(probe.msgs[5], "@DLG:RED_TEAM:SHOT_OFFICER:RESPECT") == 0);
  CHECK(strcmp(probe.msgs[6], "@DLG:BLUE_TEAM:SHOT_OFFICER:RESPECT") == 0);
  CHECK(strcmp(probe.msgs[7], "@DLG:ELEMENT:SHOT_OFFICER:RESPECT") == 0);

  /* 2. Living-speaker checks for OFFICER_DOWN across audio mixer */
  struct swat3_audio *a = swat3_audio_create(v);
  CHECK(a);
  sim->sa.cells[0].reverb = 0.f;
  sim->sound_sink = swat3_audio_event;
  sim->sound_ctx = a;
  swat3_audio_update(a, sim, 1, 0);

  /* Lead goes down while Red1+Red2 alive -> RED_TEAM2 chains to RED_TEAM1 */
  sim->player.health = 0;
  swat3_sim_note_officer_down(sim, 0, sim->player.pos);
  swat3_audio_update(a, sim, 1, 0);
  CHECK(strcmp(swat3_audio_caption(a), "Red two.") == 0);
  int16_t lr[130];
  swat3_audio_mix(a, lr, 65);
  sim->tick++;
  swat3_audio_update(a, sim, 1, 0);
  CHECK(strcmp(swat3_audio_caption(a), "Red one reporting down.") == 0);
  swat3_audio_mix(a, lr, 65);
  sim->tick++;
  swat3_audio_update(a, sim, 1, 0);
  CHECK(!*swat3_audio_caption(a));

  /* Revive Lead, down last Red officers one by one -> PLAYER speaks when all Red down */
  sim->player.health = 100;
  sim->officer_down_mask = 0;
  sim->npcs[1].health = 0;
  sim->npcs[1].state = SWAT3_NPC_INCAPACITATED;
  swat3_sim_note_officer_down(sim, 2, sim->npcs[1].pos);
  sim->tick++;
  swat3_audio_update(a, sim, 1, 0);
  CHECK(strcmp(swat3_audio_caption(a), "Red one reporting down.") == 0);
  swat3_audio_mix(a, lr, 65);
  sim->tick++;
  swat3_audio_update(a, sim, 1, 0);

  sim->npcs[0].health = 0;
  sim->npcs[0].state = SWAT3_NPC_INCAPACITATED;
  swat3_sim_note_officer_down(sim, 1, sim->npcs[0].pos);
  sim->tick++;
  swat3_audio_update(a, sim, 1, 0);
  CHECK(strcmp(swat3_audio_caption(a), "Lead reporting down.") == 0);
  swat3_audio_mix(a, lr, 65);
  sim->tick++;
  swat3_audio_update(a, sim, 1, 0);

  /* Evacuate downed Red 1 by Lead -> OFFICER_EVAC + LT reply */
  CHECK(swat3_sim_evacuate_downed_officer(sim, 0, &sim->npcs[0], &sim->player.report) == 1);
  CHECK(sim->npcs[0].reported_toc == 1 && swat3_sim_officers_evacuated(sim) == 1u);
  sim->tick++;
  swat3_audio_update(a, sim, 1, 0);
  CHECK(strcmp(swat3_audio_caption(a), "Request evac.") == 0);
  swat3_audio_mix(a, lr, 65);
  sim->tick++;
  swat3_audio_update(a, sim, 1, 0);
  CHECK(strcmp(swat3_audio_caption(a), "Copy evac.") == 0);
  swat3_audio_mix(a, lr, 65);
  sim->tick++;
  swat3_audio_update(a, sim, 1, 0);

  /* Down all remaining officers cleanly: dead squad never speaks */
  size_t started_before = swat3_audio_dialog_stats(a).started;
  sim->player.health = 0;
  sim->npcs[2].health = 0;
  sim->npcs[2].state = SWAT3_NPC_INCAPACITATED;
  sim->npcs[3].health = 0;
  sim->npcs[3].state = SWAT3_NPC_INCAPACITATED;
  sim->officer_down_mask = 0x1fu & ~(1u << 4);
  swat3_sim_note_officer_down(sim, 4, sim->npcs[3].pos);
  sim->tick++;
  swat3_audio_update(a, sim, 1, 0);
  CHECK(swat3_audio_dialog_stats(a).started == started_before);

  swat3_audio_destroy(a);
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(v);
  return 0;
}

static int test_owner_officer_dialog(const char *game_data)
{
  struct swat3_vfs *vfs = swat3_vfs_create();
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(vfs && sim && !swat3_vfs_mount_gamedata(vfs, game_data) && !swat3_sim_init(sim, vfs));
  CHECK(!swat3_sim_load_mission(sim, "MissionA"));
  uint32_t saved_nentities = sim->scn.nentities;
  sim->scn.nentities = 0; /* Isolate global dialog cues from MissionA startup triggers. */
  struct swat3_audio *audio = swat3_audio_create(vfs);
  CHECK(audio);
  sim->sound_sink = swat3_audio_event;
  sim->sound_ctx = audio;
  swat3_audio_update(audio, sim, 1, 0);
  int16_t pcm[2048];
  for (int i = 0; i < 800 && (*swat3_audio_caption(audio) ||
       swat3_audio_dialog_stats(audio).started + swat3_audio_dialog_stats(audio).failed <
       swat3_audio_dialog_stats(audio).queued); i++) {
    swat3_audio_mix(audio, pcm, 1024);
    sim->tick++;
    swat3_audio_update(audio, sim, 1, 0);
  }
  size_t base_started = swat3_audio_dialog_stats(audio).started;
  sim->player.health = 0;
  swat3_sim_note_officer_down(sim, 0, sim->player.pos);
  /* Tick 1 consumes the unvoiced RED_TEAM2 stub; tick 2 runs the chained RED_TEAM1 cue. */
  sim->tick++;
  swat3_audio_update(audio, sim, 1, 0);
  sim->tick++;
  swat3_audio_update(audio, sim, 1, 0);
  CHECK(swat3_audio_dialog_stats(audio).started == base_started + 1u &&
        *swat3_audio_caption(audio));
  for (int i = 0; i < 600 && *swat3_audio_caption(audio); i++) {
    swat3_audio_mix(audio, pcm, 1024);
    sim->tick++;
    swat3_audio_update(audio, sim, 1, 0);
  }
  CHECK(!*swat3_audio_caption(audio));
  sim->player.health = 100;
  sim->npcs[0].health = 0;
  sim->npcs[0].state = SWAT3_NPC_INCAPACITATED;
  size_t evac_base = swat3_audio_dialog_stats(audio).started;
  CHECK(swat3_sim_evacuate_downed_officer(sim, 0, &sim->npcs[0], &sim->player.report) == 1);
  sim->tick++;
  swat3_audio_update(audio, sim, 1, 0);
  for (int i = 0; i < 600 && swat3_audio_dialog_stats(audio).started < evac_base + 2u; i++) {
    swat3_audio_mix(audio, pcm, 1024);
    sim->tick++;
    swat3_audio_update(audio, sim, 1, 0);
  }
  CHECK(swat3_audio_dialog_stats(audio).started >= evac_base + 2u);
  swat3_audio_destroy(audio);
  sim->scn.nentities = saved_nentities;
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(vfs);
  return 0;
}

static int test_owner_audio_fixes(const char *game_data)
{
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_gamedata(vfs, game_data) == 0);

  const char *cmps[2] = { "BriefingDay.cmp", "Click.cmp" };
  for (size_t i = 0; i < 2u; i++) {
    uint8_t *buf = NULL;
    size_t len = 0;
    CHECK(swat3_vfs_slurp_audio(vfs, "MissionA", cmps[i], &buf, &len) == 0);
    struct swat3_pcm pcm = {0};
    int rc = swat3_fmt_load_cmp(buf, len, &pcm);
    free(buf);
    CHECK(rc == 0 && pcm.nsamples > 64u);
    double sum = 0.0, sq = 0.0;
    size_t clips = 0;
    for (size_t s = 0; s < pcm.nsamples; s++) {
      int v = pcm.samples[s];
      sum += (double)v;
      sq += (double)v * (double)v;
      if (v >= 32766 || v <= -32767)
        clips++;
    }
    double dc = sum / (double)pcm.nsamples;
    double rms = sqrt(sq / (double)pcm.nsamples);
    swat3_fmt_free_pcm(&pcm);
    CHECK(clips == 0u && fabs(dc) < 500.0 && rms > 100.0);
  }

  const char *s4 = getenv("SWAT4_TEST_GAMEDATA");
  if (!s4 || !*s4)
    s4 = getenv("SWAT4_GAMEDATA");
  if (!s4 || !*s4) {
    struct stat st;
    if (stat("/srv/storage/games/swat4-gold/Content/System/SwatMissions.ini", &st) == 0)
      s4 = "/srv/storage/games/swat4-gold";
  }
  if (s4 && *s4) {
    struct swat3_sim *sim = calloc(1, sizeof *sim);
    struct swat3_audio *aud = swat3_audio_create(vfs);
    CHECK(sim && aud && swat3_sim_init(sim, vfs) == 0);
    CHECK(swat3_sim_mount_swat4(sim, s4) == 0);
    CHECK(swat3_audio_mount_swat4(aud, s4) == 0);
    sim->sound_sink = swat3_audio_event;
    sim->sound_ctx = aud;

    swat3_audio_shell_music(aud, "MainMenu");
    swat3_audio_update(aud, sim, 0, 0);
    int16_t lr[1024];
    double menu_sq = 0.0;
    size_t menu_clips = 0;
    for (int b = 0; b < 32; b++) {
      swat3_audio_mix(aud, lr, 512u);
      for (int k = 0; k < 1024; k++) {
        menu_sq += (double)lr[k] * (double)lr[k];
        if (lr[k] >= 32767 || lr[k] <= -32767)
          menu_clips++;
      }
    }
    CHECK(menu_clips == 0u && sqrt(menu_sq / (32.0 * 1024.0)) > 5.0);

    CHECK(swat3_sim_load_mission(sim, "SP-FoodWall") == 0);
    swat3_audio_update(aud, sim, 1, 0);
    struct swat3_vec3 ev_pos = {
      sim->player.pos.x + 280.0f, sim->player.pos.y, sim->player.pos.z
    };
    swat3_audio_event(aud, SWAT3_SA_FOOTSTEP_RUN, ev_pos, -1, "");
    swat3_audio_event(aud, SWAT3_SA_DOOR, ev_pos, -1, "");
    swat3_audio_update(aud, sim, 1, 0);
    double gp_sq = 0.0;
    size_t gp_clips = 0;
    for (int b = 0; b < 24; b++) {
      swat3_audio_mix(aud, lr, 512u);
      for (int k = 0; k < 1024; k++) {
        gp_sq += (double)lr[k] * (double)lr[k];
        if (lr[k] >= 32767 || lr[k] <= -32767)
          gp_clips++;
      }
    }
    CHECK(sqrt(gp_sq / (24.0 * 1024.0)) > 50.0 && gp_clips == 0u);

    swat3_audio_destroy(aud);
    swat3_sim_shutdown(sim);
    free(sim);
  }

  swat3_vfs_destroy(vfs);
  return 0;
}

int main(int argc, char **argv)
{
  const char *owner_data = getenv("SWAT3_TEST_GAMEDATA");
  if (argc == 2 && !strcmp(argv[1], "--owner-room-ambience")) {
    if (!owner_data || !*owner_data) return 77;
    return test_owner_room_ambience(owner_data);
  }
  if (argc != 1) return 2;
  CHECK(!test_dialog_parser());
  CHECK(!test_stream_decoder());
  CHECK(!test_voice_generations());
  CHECK(!test_voice_pan_slew());
  CHECK(!test_sparse_voice_mix());
  char dir[256];
  snprintf(dir, sizeof dir, "%s/swat3_audio_XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : ".");
  CHECK(mkdtemp(dir));
  CHECK(!test_catalog(dir));
  CHECK(!test_mod_profile(dir));
  CHECK(write_wave(dir, "Click", 11025) == 0);
  CHECK(write_wave(dir, "Gunshot_AR15", 22050) == 0);
  CHECK(write_wave(dir, "Gunshot_MP5_SUP", 44100) == 0);
  CHECK(write_wave(dir, "TESTCUE1001", 22050) == 0);
  CHECK(!test_shared_audio(dir));
  CHECK(!test_scene_music(dir));
  CHECK(!test_mod_weapon_audio(dir));
  CHECK(!test_trigger_ready(dir));
  CHECK(!test_failed_radio(dir));
  CHECK(!test_negative_effects());
  CHECK(!test_coop_touch());
  CHECK(!test_cache_pressure(dir));
  CHECK(!test_activation_graph(dir));
  CHECK(!test_trigger_ray(dir));
  CHECK(!test_trigger_work_budget());
  CHECK(!test_ray_work_budget());
  CHECK(!test_scripted_dialog(dir));
  CHECK(!test_dialog_execution(dir));
  CHECK(!test_dialog_cache(dir));
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_dir(vfs, dir) == 0);
  CHECK(!test_music_streams(vfs));
  CHECK(!test_ambient(dir,vfs));
  CHECK(!test_room_ambience(dir));
  CHECK(!test_radio_reuse(dir,vfs));
  CHECK(!test_failed_device(vfs));
  CHECK(!test_officer_radio_cues(dir));
  struct swat3_audio *a = swat3_audio_create(vfs);
  CHECK(a);
  int16_t lr[4096];
  swat3_audio_menu(a, 1);
  swat3_audio_mix(a, lr, 160);
  CHECK(lr[0] != 0 && lr[0] == lr[1]); /* Nonspatial menu channel. */
  CHECK(lr[127 * 2] != 0 && lr[128 * 2] == 0); /* 64 frames @ 11025 -> 128 @ 22050. */
  for (int i = 0; i < 160; i++) CHECK(lr[2 * i] == lr[2 * i + 1]);
  struct swat3_sim *sim = calloc(1, sizeof *sim), *control = calloc(1, sizeof *control);
  CHECK(sim && control);
  CHECK(swat3_sim_init(sim, NULL) == 0 && swat3_sim_init(control, NULL) == 0);
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(swat3_sim_load_mission(control, "synthetic") == 0);
  sim->sa.cells[0].reverb = 0.0f;
  swat3_audio_update(a, sim, 1, 0);
  uint64_t before = digest(sim);
  swat3_audio_event(a, SWAT3_SA_GUNSHOT_SUPPRESSED, sim->player.pos, swat3_weapon_find(&sim->weapons,"mp5s"), NULL);
  swat3_audio_update(a, sim, 1, 0);
  swat3_audio_mix(a, lr, 64);
  CHECK(lr[0] != 0 && lr[31 * 2] != 0 && lr[32 * 2] == 0); /* Downsampling. */
  CHECK(digest(sim) == before);
  /* Mixer never consumes or changes the sim's SA world/voices. */
  CHECK(sim->sa.voices[0].active == 0);

  sim->sound_sink = swat3_audio_event;
  sim->sound_ctx = a;
  for (int t = 0; t < 120; t++) {
    struct swat3_input_state in = {0};
    if (t % 9 == 0) in.actions = SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE);
    if (t == 30) in.actions |= SWAT3_ACT_EXT_FLASHBANG;
    if (t == 60) in.actions |= SWAT3_ACT_EXT_SHOUT;
    swat3_sim_step(sim, &in);
    swat3_sim_step(control, &in);
    swat3_audio_update(a, sim, 1, 0);
    swat3_audio_mix(a, lr, (size_t)(t * 31 % 2048)); /* Uneven callback scheduling. */
    CHECK(digest(sim) == digest(control));
  }
  /* Mission/menu transition must kill gameplay voices and reverb tails. */
  swat3_audio_event(a, SWAT3_SA_GUNSHOT_UNSUPPRESSED, sim->player.pos, 0, NULL);
  swat3_audio_update(a, sim, 1, 0);
  swat3_audio_update(a, sim, 0, 0);
  swat3_audio_mix(a, lr, 1024);
  for (int i = 0; i < 2048; i++) CHECK(lr[i] == 0);
  /* Exercise SDL callback lifetime, device locking and close-before-free. */
  CHECK(swat3_audio_open(a) == 0);
  for (int i = 0; i < 32; i++) swat3_audio_menu(a, 1);
  SDL_Delay(60);
  swat3_audio_destroy(a);
  swat3_sim_shutdown(sim);
  swat3_sim_shutdown(control);
  free(sim); free(control);
  swat3_vfs_destroy(vfs);
  const char *files[] = {"Click", "Gunshot_AR15", "Gunshot_MP5_SUP", "TESTCUE1001"};
  for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s.wav", dir, files[i]);
    CHECK(unlink(path) == 0);
  }
  CHECK(rmdir(dir) == 0);
  CHECK(test_gamedata() == 0);
  CHECK(!test_mission_cue_coverage());
  if (owner_data && *owner_data) CHECK(!test_owner_room_ambience(owner_data));
  if (owner_data && *owner_data) CHECK(!test_owner_officer_dialog(owner_data));
  if (owner_data && *owner_data) CHECK(!test_owner_audio_fixes(owner_data));
  SDL_Quit();
  puts("test_audio OK");
  return 0;
}
