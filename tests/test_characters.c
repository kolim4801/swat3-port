/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "render/raster3d.h"
#include "sim/sim.h"
#include "ui/ui.h"
#include "core/loop.h"
#define CHECK(x) do { if (!(x)) {fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x);return 1;} } while(0)

static int capture_path(const struct swat3_canvas *c,char *path,size_t capacity)
{
 const char *tmp=getenv("TMPDIR");if(!tmp||!*tmp)tmp=".";
 CHECK(snprintf(path,capacity,"%s/swat3-character-XXXXXX",tmp)<(int)capacity);
 /* mkstemp creates mode 0600 with O_EXCL; encode through that descriptor
  * without reopening a name in the shared directory. */
 int fd=mkstemp(path);CHECK(fd>=0);
 FILE *fp=fdopen(fd,"w+b");
 if(!fp){close(fd);unlink(path);return 1;}
 int rc=swat3_write_png_stream(fp,c->fb,c->w,c->h);
 if(fclose(fp))rc=-1;
 if(rc){unlink(path);return 1;}
 printf("capture: %s\n",path);return 0;
}

static int capture(const struct swat3_canvas *c)
{
 char path[1024];return capture_path(c,path,sizeof path);
}

static int test_capture(void)
{
 const char *tmp=getenv("TMPDIR");char *saved=tmp?strdup(tmp):NULL;
 char dir[1024],legacy[1100],target[1100],one[1100],two[1100];
 CHECK(snprintf(dir,sizeof dir,"%s/swat3-capture-XXXXXX",tmp&&*tmp?tmp:".")<(int)sizeof dir);
 CHECK(mkdtemp(dir));CHECK(!setenv("TMPDIR",dir,1));
 snprintf(target,sizeof target,"%s/sentinel",dir);
 snprintf(legacy,sizeof legacy,"%s/swat3-officer-missiona.png",dir);
 FILE *f=fopen(target,"wb");CHECK(f);CHECK(fputs("sentinel",f)>=0);CHECK(!fclose(f));
 CHECK(!symlink(target,legacy));
 struct swat3_canvas c;CHECK(!swat3_canvas_init(&c,2,2));
 CHECK(!capture_path(&c,one,sizeof one)&&!capture_path(&c,two,sizeof two));
 CHECK(strcmp(one,two));
 struct stat st;CHECK(!lstat(one,&st)&&S_ISREG(st.st_mode)&&(st.st_mode&0777)==0600);
 f=fopen(one,"rb");CHECK(f);unsigned char sig[8];CHECK(fread(sig,1,8,f)==8);CHECK(!fclose(f));
 CHECK(!memcmp(sig,"\211PNG\r\n\032\n",8));
 char text[9]={0};f=fopen(target,"rb");CHECK(f);CHECK(fread(text,1,8,f)==8);CHECK(!fclose(f));
 CHECK(!strcmp(text,"sentinel"));
 CHECK(!unlink(one)&&!unlink(two)&&!unlink(legacy)&&!unlink(target)&&!rmdir(dir));
 if(saved){CHECK(!setenv("TMPDIR",saved,1));free(saved);}else CHECK(!unsetenv("TMPDIR"));
 swat3_canvas_free(&c);return 0;
}
static void put16(uint8_t *b,size_t *p,unsigned v){b[(*p)++]=(uint8_t)v;b[(*p)++]=(uint8_t)(v>>8);}
static void putf(uint8_t *b,size_t *p,float v){uint32_t u;memcpy(&u,&v,4);for(int k=0;k<4;k++)b[(*p)++]=(uint8_t)(u>>(8*k));}
static int test_synthetic(void)
{
 uint8_t b[512]={0xcf,0xd0,0x09,0xa8,0x2a,0x1f,0xd2,0x11,0x87,0x49,0,0x20,0xaf,0xe6,0x36,0xee};
 size_t p=16;put16(b,&p,0x402);put16(b,&p,0);put16(b,&p,10);put16(b,&p,1);
 put16(b,&p,1);put16(b,&p,0);put16(b,&p,1);b[p++]='s';put16(b,&p,2);
 for(int i=0;i<2;i++) {
  const char *name=i?"hand":"root";put16(b,&p,(unsigned)i);put16(b,&p,4);memcpy(b+p,name,4);p+=4;
  put16(b,&p,i?0:0xffff);for(int k=0;k<7;k++)putf(b,&p,k==6?1:0);
 }
 put16(b,&p,0xffff);put16(b,&p,1);put16(b,&p,1);put16(b,&p,2);
 for(int frame=0;frame<2;frame++) {
  for(int k=0;k<10;k++)putf(b,&p,k==6?1:0);
  for(int k=0;k<4;k++)putf(b,&p,k==2&&frame?.70710678f:k==3?(frame?.70710678f:1):0);
  put16(b,&p,frame?1:0);
  if(frame){put16(b,&p,5);memcpy(b+p,"test",5);p+=5;}
 }
 struct swat3_gsa a;CHECK(!swat3_fmt_load_gsa(b,p,&a));
 CHECK(a.nframes==2&&a.ntracks==1&&a.fps==10);
 for(size_t n=0;n<p;n++){struct swat3_gsa bad;CHECK(swat3_fmt_load_gsa(b,n,&bad)!=0);}
 struct swat3_bone bones[2]={0};snprintf(bones[0].name,64,"root");snprintf(bones[1].name,64,"hand");
 bones[0].parent=-1;bones[1].parent=0;bones[0].quat[3]=bones[1].quat[3]=1;bones[1].pos.x=1;
 struct swat3_vec3 local[2]={{0},{1,0,0}},v[3];uint16_t ids[2]={0,1};
 uint8_t blend[14]={2,0,0,0,0,0,0,0,1,0,0,0,0,0};p=4;putf(blend,&p,.5f);p=10;putf(blend,&p,.5f);
 struct swat3_gsm m={0};m.nbones=2;m.npos=3;m.nrigid=2;m.bones=bones;
 m.local_pos=local;m.vertex_bone=ids;m.blend_stream=blend;m.blend_size=sizeof blend;
 struct swat3_bone_pose pose[SWAT3_MAX_BONES];swat3_gsm_bind_pose(&m,pose);
 CHECK(!swat3_gsa_sample(&a,&m,.05,0,pose));CHECK(pose[0].quat[3]==1&&pose[1].pos.x==1);
 CHECK(!swat3_gsm_skin(&m,pose,v,3));
 CHECK(fabsf(v[1].x-1.70710678f)<.0001f&&fabsf(v[1].y+.70710678f)<.0001f);
 CHECK(fabsf(v[2].x-v[1].x*.5f)<.0001f&&fabsf(v[2].y-v[1].y*.5f)<.0001f);
 CHECK(!swat3_gsa_sample(&a,&m,100,0,pose));CHECK(!swat3_gsm_skin(&m,pose,v,3));
 CHECK(fabsf(v[1].x-1)<.0001f&&fabsf(v[1].y+1)<.0001f);
 CHECK(!swat3_gsa_sample(&a,&m,.2,1,pose));CHECK(fabsf(pose[1].quat[3]-1)<.0001f);
 CHECK(swat3_gsa_sample(&a,&m,NAN,1,pose)!=0);
 CHECK(swat3_gsm_skin(&m,pose,v,2)!=0);
 struct swat3_vec3 saved[3];memcpy(saved,v,sizeof v);
 for(size_t n=0;n<sizeof blend;n++) {
  m.blend_size=n;CHECK(swat3_gsm_skin(&m,pose,v,3)!=0);
  CHECK(!memcmp(v,saved,sizeof v));
 }
 m.blend_size=sizeof blend;m.blend_stream=NULL;CHECK(swat3_gsm_skin(&m,pose,v,3)!=0);m.blend_stream=blend;
 blend[2]=2;CHECK(swat3_gsm_skin(&m,pose,v,3)!=0);blend[2]=255;
 CHECK(swat3_gsm_skin(&m,pose,v,3)!=0);blend[2]=0;
 ids[0]=2;CHECK(swat3_gsm_skin(&m,pose,v,3)!=0);ids[0]=0;
 bones[1].parent=1;CHECK(swat3_gsm_skin(&m,pose,v,3)!=0);bones[1].parent=0;
 m.nrigid=4;CHECK(swat3_gsm_skin(&m,pose,v,3)!=0);m.nrigid=2;
 p=4;putf(blend,&p,NAN);CHECK(swat3_gsm_skin(&m,pose,v,3)!=0);p=4;putf(blend,&p,.5f);
 CHECK(!memcmp(v,saved,sizeof v));
 /* Valid first track would rotate the root before the missing second name.
  * Failure must preserve every byte of an existing walk/overlay pose. */
 struct swat3_bone_pose prior[2];memcpy(prior,pose,sizeof prior);
 uint16_t tracks[2]={0,1};float rotations[16]={0,0,1,0,0,0,0,1,0,0,1,0,0,0,0,1};
 struct swat3_gsa bad=a;bad.ntracks=2;bad.tracks=tracks;bad.rotations=rotations;
 snprintf(a.bones[1].name,sizeof a.bones[1].name,"missing");
 CHECK(swat3_gsa_sample(&bad,&m,.05,0,pose)!=0);CHECK(!memcmp(pose,prior,sizeof prior));
 snprintf(a.bones[1].name,sizeof a.bones[1].name,"hand");tracks[1]=2;
 CHECK(swat3_gsa_sample(&bad,&m,.05,0,pose)!=0);CHECK(!memcmp(pose,prior,sizeof prior));
 /* Frame orientation rotates the root; frame translation is consumed by
  * sim locomotion and must never displace the presentation a second time. */
 a.tracks[0]=0;a.frames[0].orientation[2]=a.frames[0].orientation[3]=.70710678f;
 a.frames[0].position.x=1000;
 swat3_gsm_bind_pose(&m,pose);CHECK(!swat3_gsa_sample(&a,&m,0,0,pose));
 CHECK(!swat3_gsm_skin(&m,pose,v,3));
 CHECK(fabsf(v[1].x)<.0001f&&fabsf(v[1].y+2)<.0001f&&pose[0].pos.x==0);
 swat3_fmt_free_gsa(&a);return 0;
}

static int test_attachments(void)
{
 struct swat3_bone bones[2]={0},ibone={0};
 bones[0].parent=-1;bones[0].quat[3]=1;bones[0].pos.x=10;
 bones[1].parent=0;bones[1].quat[3]=1;bones[1].pos.y=5;
 ibone.parent=-1;ibone.quat[3]=1;ibone.pos.x=2;
 struct swat3_gsm_grip target={.name="Grip1",.bone=1,.axes={1,0,0,0,1,0,0,0,1,1,0,0}};
 struct swat3_gsm_grip source={.name="Grip1",.bone=0,.axes={1,0,0,0,1,0,0,0,1,3,0,0}};
 struct swat3_vec3 verts[]={{5,0,0},{6,0,0}},out[2],saved[2];
 struct swat3_gsm actor={.nbones=2,.bones=bones,.ngrippers=1,.grippers=&target};
 struct swat3_gsm item={.nbones=1,.bones=&ibone,.ngrips=1,.grips=&source,.npos=2,.pos=verts};
 struct swat3_bone_pose pose[2];swat3_gsm_bind_pose(&actor,pose);
 CHECK(!swat3_gsm_attach(&actor,pose,&item,"Grip1",out,2));
 CHECK(fabsf(out[0].x-11)<.0001f&&fabsf(out[0].y-5)<.0001f);
 CHECK(fabsf(out[1].x-12)<.0001f&&fabsf(out[1].y-5)<.0001f);
 pose[1].quat[2]=pose[1].quat[3]=.70710678f;
 CHECK(!swat3_gsm_attach(&actor,pose,&item,"Grip1",out,2));
 CHECK(fabsf(out[0].x-10)<.0001f&&fabsf(out[0].y-4)<.0001f);
 CHECK(fabsf(out[1].x-10)<.0001f&&fabsf(out[1].y-3)<.0001f);
 CHECK(verts[0].x==5&&verts[1].x==6);memcpy(saved,out,sizeof saved);
 CHECK(swat3_gsm_attach(&actor,pose,&item,"missing",out,2)!=0);
 CHECK(swat3_gsm_attach(&actor,pose,&item,"Grip1",out,1)!=0);
 target.bone=2;CHECK(swat3_gsm_attach(&actor,pose,&item,"Grip1",out,2)!=0);target.bone=1;
 source.axes[0]=0;CHECK(swat3_gsm_attach(&actor,pose,&item,"Grip1",out,2)!=0);source.axes[0]=1;
 {
  struct swat3_bone_pose bind[2];swat3_gsm_bind_pose(&actor,bind);
  struct swat3_gsm_grip psource={.name="Grip1",.bone=0,.axes={1,0,0,0,1,0,0,0,1,-3,0,0}};
  struct swat3_gsm retail=item;retail.grips=&psource;
  CHECK(!swat3_gsm_attach_preinverted(&actor,bind,&retail,"Grip1",out,2));
  CHECK(fabsf(out[0].x-11)<.0001f&&fabsf(out[0].y-5)<.0001f&&fabsf(out[0].z)<.0001f);
  CHECK(fabsf(out[1].x-12)<.0001f&&fabsf(out[1].y-5)<.0001f&&fabsf(out[1].z)<.0001f);

  /* The GSM left-handed conjugate gives −90° about Z and inv(rbone) gives +90°. */
  struct swat3_bone rbone={.parent=-1,.pos={2,0,0},.quat={0,0,.70710678f,.70710678f}};
  struct swat3_gsm_grip rsource={.name="Grip1",.bone=0,.axes={0,-1,0,1,0,0,0,0,1,0,3,0}};
  struct swat3_vec3 rotated[]={{2,-3,0},{4,-3,0}};
  retail.bones=&rbone;retail.grips=&rsource;retail.pos=rotated;
  CHECK(!swat3_gsm_attach_preinverted(&actor,bind,&retail,"Grip1",out,2));
  CHECK(fabsf(out[0].x-11)<.0001f&&fabsf(out[0].y-5)<.0001f&&fabsf(out[0].z)<.0001f);
  CHECK(fabsf(out[1].x-13)<.0001f&&fabsf(out[1].y-5)<.0001f&&fabsf(out[1].z)<.0001f);

  struct swat3_vec3 invalid[]={{3,0,0},{6,0,0}};
  retail.bones=&ibone;retail.grips=&psource;retail.pos=invalid;
  memcpy(out,saved,sizeof out);
  psource.axes[0]=0;
  CHECK(swat3_gsm_attach_preinverted(&actor,bind,&retail,"Grip1",out,2)!=0);
  CHECK(!memcmp(out,saved,sizeof out));psource.axes[0]=1;
  target.axes[0]=0;
  CHECK(swat3_gsm_attach_preinverted(&actor,bind,&retail,"Grip1",out,2)!=0);
  CHECK(!memcmp(out,saved,sizeof out));target.axes[0]=1;
  psource.axes[0]=1e38f;
  CHECK(swat3_gsm_attach_preinverted(&actor,bind,&retail,"Grip1",out,2)!=0);
  CHECK(!memcmp(out,saved,sizeof out));psource.axes[0]=1;
  invalid[1].x=NAN;
  CHECK(swat3_gsm_attach_preinverted(&actor,bind,&retail,"Grip1",out,2)!=0);
  CHECK(!memcmp(out,saved,sizeof out));
 }
 bones[1].parent=1;CHECK(swat3_gsm_attach(&actor,pose,&item,"Grip1",out,2)!=0);
 CHECK(!memcmp(out,saved,sizeof out));return 0;
}

static uint64_t digest(const struct swat3_sim *s)
{
 struct swat3_replay r;swat3_replay_init(&r);swat3_sim_mix_replay(s,&r);return swat3_replay_digest(&r);
}

static int test_death_fallback(void)
{
 struct swat3_sim *s=calloc(1,sizeof *s);CHECK(s);
 CHECK(!swat3_sim_init(s,NULL)&&!swat3_sim_load_mission(s,"synthetic"));
 s->nnpcs=1;s->ndrops=0;s->has_gsm_officer=1;s->player.pos=(struct swat3_vec3){0};
 s->player.yaw_rad=0;s->player.pitch_rad=-.15f;
 s->npcs[0]=(struct swat3_npc){.active=1,.role=SWAT3_ROLE_OFFICER,
   .state=SWAT3_NPC_INCAPACITATED,.pos={180,0,0}};
 struct swat3_vec3 vertices[3]={{-16,0,0},{16,0,0},{0,65,0}};
 struct swat3_bone bone={.name="root",.parent=-1,.quat={0,0,0,1}};
 uint16_t ids[3]={0},track=0;
 struct swat3_gsm_corner corners[3]={{0,0},{1,0},{2,0}};
 struct swat3_gsm_tri tri={0,0,1,2};
 s->gsm_officer=(struct swat3_gsm){.nbones=1,.npos=3,.ncorners=3,.ntris=1,
   .pos=vertices,.local_pos=vertices,.nrigid=3,.bones=&bone,.vertex_bone=ids,
   .corners=corners,.tris=&tri,.bmin={-16,0,0},.bmax={16,65,0}};
 struct swat3_gsa_frame anim_frame={.orientation={0,0,0,1}};
 float rotation[4]={.70710678f,0,0,.70710678f};
 s->character_anims[0][SWAT3_CHAR_DIE]=(struct swat3_gsa){.fps=10,.nframes=1,
   .nbones=1,.ntracks=1,.bones=&bone,.tracks=&track,.rotations=rotation,.frames=&anim_frame};
 struct swat3_ui ui;swat3_ui_init(&ui);ui.screen=SWAT3_UI_IN_GAME;
 struct swat3_canvas c;CHECK(!swat3_canvas_init(&c,400,300));
 size_t bytes=400*300*sizeof *c.fb;uint32_t *frame=malloc(bytes);CHECK(frame);
 uint64_t before=digest(s);swat3_ui_render(&ui,s,NULL,&c,NULL);CHECK(digest(s)==before);
 CHECK(ui.anim[0].death_bones==1);memcpy(frame,c.fb,bytes);
 s->npcs[0].active=0;swat3_ui_render(&ui,s,NULL,&c,NULL);CHECK(memcmp(frame,c.fb,bytes));
 s->npcs[0].active=1;
 s->character_anims[0][SWAT3_CHAR_DIE].fps=0; /* Sampling now fails. */
 swat3_ui_render(&ui,s,NULL,&c,NULL);CHECK(!memcmp(frame,c.fb,bytes));
 /* Also cover a missing clip on the first corpse frame: the down-state
  * fallback must be visible, and differ from the standing bind mesh. */
 swat3_ui_init(&ui);ui.screen=SWAT3_UI_IN_GAME;
 swat3_ui_render(&ui,s,NULL,&c,NULL);memcpy(frame,c.fb,bytes);
 s->npcs[0].active=0;swat3_ui_render(&ui,s,NULL,&c,NULL);
 CHECK(memcmp(frame,c.fb,bytes));
 s->npcs[0].active=1;s->npcs[0].state=SWAT3_NPC_IDLE;
 swat3_ui_render(&ui,s,NULL,&c,NULL);CHECK(memcmp(frame,c.fb,bytes));
 /* A table duration blends the old pose at the transition boundary and
  * reaches the new pose at its exact tick deadline; same-tick redraw is stable. */
 float idle[4]={0,0,0,1},walking[4]={0,0,.70710678f,.70710678f};
 struct swat3_gsa clip={.fps=10,.nframes=1,.nbones=1,.ntracks=1,
   .bones=&bone,.tracks=&track,.rotations=idle,.frames=&anim_frame};
 s->character_anims[0][SWAT3_CHAR_IDLE]=clip;clip.rotations=walking;
 s->character_anims[0][SWAT3_CHAR_WALK]=clip;
 s->character_transitions[0][SWAT3_CHAR_IDLE][SWAT3_CHAR_WALK]=.2f;
 swat3_ui_init(&ui);ui.screen=SWAT3_UI_IN_GAME;
 swat3_ui_render(&ui,s,NULL,&c,NULL);
 struct swat3_ui *control=malloc(sizeof *control);CHECK(control);
 s->tick++;s->npcs[0].pos.x+=1;*control=ui;
 before=digest(s);swat3_ui_render(&ui,s,NULL,&c,NULL);CHECK(digest(s)==before);
 memcpy(frame,c.fb,bytes);swat3_ui_render(&ui,s,NULL,&c,NULL);CHECK(!memcmp(frame,c.fb,bytes));
 s->character_transitions[0][SWAT3_CHAR_IDLE][SWAT3_CHAR_WALK]=0;
 swat3_ui_render(control,s,NULL,&c,NULL);CHECK(memcmp(frame,c.fb,bytes));
 s->character_transitions[0][SWAT3_CHAR_IDLE][SWAT3_CHAR_WALK]=.2f;
 s->tick+=6;s->npcs[0].pos.x+=1;*control=ui;
 swat3_ui_render(&ui,s,NULL,&c,NULL);memcpy(frame,c.fb,bytes);
 s->character_transitions[0][SWAT3_CHAR_IDLE][SWAT3_CHAR_WALK]=0;
 swat3_ui_render(control,s,NULL,&c,NULL);CHECK(!memcmp(frame,c.fb,bytes));
 free(control);
 free(frame);swat3_canvas_free(&c);
 memset(&s->gsm_officer,0,sizeof s->gsm_officer);
 memset(s->character_anims,0,sizeof s->character_anims);
 swat3_sim_shutdown(s);free(s);return 0;
}

static int test_poses(struct swat3_sim *s)
{
 const struct swat3_gsm *m=&s->gsm_officer;
 CHECK(m->ngrippers==3&&m->ngrips==0);
 CHECK(fabsf(s->character_transitions[0][SWAT3_CHAR_IDLE][SWAT3_CHAR_WALK]-.2f)<.0001f);
 struct swat3_bone_pose pose[SWAT3_MAX_BONES],walk[SWAT3_MAX_BONES];
 struct swat3_vec3 *p=calloc(m->npos,sizeof *p),*q=calloc(m->npos,sizeof *q);CHECK(p&&q);
 uint64_t before=digest(s);
 const struct swat3_gsm *meshes[]={m,&s->gsm_suspect,&s->gsm_hostage};
 for(int role=0;role<3;role++)for(int kind=0;kind<SWAT3_CHAR_ANIM_COUNT;kind++) {
  if((role==0&&(kind==SWAT3_CHAR_COMPLY||kind==SWAT3_CHAR_SECURED))||
     (role!=0&&kind==SWAT3_CHAR_CUFF))continue;
  CHECK(s->character_anims[role][kind].nframes>0);
  CHECK(s->character_anims[role][kind].nbones==meshes[role]->nbones);
  struct swat3_vec3 *vertices=malloc(meshes[role]->npos*sizeof *vertices);CHECK(vertices);
  CHECK(meshes[role]->bone_names);
  struct swat3_gsm unindexed = *meshes[role];
  unindexed.bone_names = NULL;
  const struct swat3_gsa *clip = &s->character_anims[role][kind];
  swat3_gsm_bind_pose(meshes[role],pose);
  swat3_gsm_bind_pose(&unindexed,walk);
  CHECK(!swat3_gsa_sample(clip,meshes[role],.2,0,pose));
  CHECK(!swat3_gsa_sample(clip,&unindexed,.2,0,walk));
  CHECK(!memcmp(pose,walk,meshes[role]->nbones*sizeof *pose));
  CHECK(!swat3_gsm_skin(meshes[role],pose,vertices,meshes[role]->npos));
  for(uint32_t i=0;i<meshes[role]->npos;i++)
   CHECK(isfinite(vertices[i].x)&&isfinite(vertices[i].y)&&isfinite(vertices[i].z));
  free(vertices);
 }
 struct swat3_gsa missing = s->character_anims[0][SWAT3_CHAR_WALK];
 struct swat3_bone names[SWAT3_MAX_BONES];
 memcpy(names,missing.bones,missing.nbones*sizeof *names);
 strcpy(names[missing.tracks[missing.ntracks-1]].name,"missing-bone");
 missing.bones = names;
 swat3_gsm_bind_pose(m,pose);
 memcpy(walk,pose,m->nbones*sizeof *pose);
 CHECK(swat3_gsa_sample(&missing,m,.2,0,pose)!=0);
 CHECK(!memcmp(pose,walk,m->nbones*sizeof *pose));
 struct swat3_canvas c;CHECK(!swat3_canvas_init(&c,300,300));
 struct swat3_tex_cache tc;swat3_tex_cache_init(&tc,s->vfs);
 uint32_t *pixels=malloc(300*300*sizeof *pixels);CHECK(pixels);
 struct swat3_camera cam={0};cam.fov_y_deg=65;cam.pos=(struct swat3_vec3){-90,32,0};
 struct swat3_vec3 foot={0};
 swat3_gsm_bind_pose(m,pose);CHECK(!swat3_gsm_skin(m,pose,p,m->npos));
 CHECK(!memcmp(p,m->pos,m->npos*sizeof *p));
 const int clips[]={SWAT3_CHAR_WALK,SWAT3_CHAR_AIM_HIGH,SWAT3_CHAR_CUFF};
 for(size_t k=0;k<3;k++) {
  const struct swat3_gsa *a=&s->character_anims[0][clips[k]];
  CHECK(a->nframes>=3&&a->nbones==m->nbones);
  swat3_gsm_bind_pose(m,pose);CHECK(!swat3_gsa_sample(a,m,0,0,pose));CHECK(!swat3_gsm_skin(m,pose,p,m->npos));
  CHECK(!swat3_gsa_sample(a,m,.2,0,pose));CHECK(!swat3_gsm_skin(m,pose,q,m->npos));
  unsigned changed=0;for(uint32_t i=0;i<m->npos;i++) {
   CHECK(isfinite(q[i].x)&&isfinite(q[i].y)&&isfinite(q[i].z));
   changed+=fabsf(p[i].x-q[i].x)+fabsf(p[i].y-q[i].y)+fabsf(p[i].z-q[i].z)>.01f;
  }
  printf("animation %d: %u moving vertices\n",clips[k],changed);CHECK(changed>100);
  struct swat3_gsm posed=*m;posed.pos=p;swat3_canvas_clear(&c,0x102030ff);
  swat3_canvas_draw_gsm_world(&c,&cam,&posed,foot,0,1,0xffffffff,&tc);
  memcpy(pixels,c.fb,300*300*sizeof *pixels);
  posed.pos=q;swat3_canvas_clear(&c,0x102030ff);
  swat3_canvas_draw_gsm_world(&c,&cam,&posed,foot,0,1,0xffffffff,&tc);
  unsigned changed_pixels=0;for(size_t i=0;i<300*300;i++)changed_pixels+=c.fb[i]!=pixels[i];
  CHECK(changed_pixels>100);
  CHECK(!capture(&c));
 }
 swat3_gsm_bind_pose(m,walk);CHECK(!swat3_gsa_sample(&s->character_anims[0][SWAT3_CHAR_WALK],m,.2,1,walk));
 memcpy(pose,walk,m->nbones*sizeof *pose);
 const struct swat3_gsa *aim=&s->character_anims[0][SWAT3_CHAR_AIM_HIGH];
 CHECK(!swat3_gsa_sample(aim,m,.2,0,pose));
 unsigned layered=0;
 for(uint32_t i=0;i<m->nbones;i++) {
  int targeted=0;for(uint16_t j=0;j<aim->ntracks;j++)targeted|=aim->tracks[j]==i;
  if(!targeted)CHECK(!memcmp(&pose[i],&walk[i],sizeof pose[i]));
  else layered+=memcmp(pose[i].quat,walk[i].quat,sizeof pose[i].quat)!=0;
 }
 CHECK(layered>5&&digest(s)==before);
 const struct swat3_gsm *item=&s->gsm_wpns[s->weapons.primary];
 CHECK(item->ngrips==2&&item->ngrippers==0);
 struct swat3_vec3 *held=malloc(item->npos*sizeof *held);CHECK(held);
 CHECK(!swat3_gsm_attach_preinverted(m,walk,item,"Grip1",held,item->npos));
 struct swat3_gsm attached=*item;attached.pos=held;attached.bmin=m->bmin;attached.bmax=m->bmax;
 swat3_canvas_clear(&c,0x102030ff);
 swat3_canvas_draw_gsm_world(&c,&cam,&attached,foot,0,1,0xffffffff,&tc);
 unsigned visible=0;for(size_t i=0;i<300*300;i++)visible+=c.fb[i]!=0x102030ff;
 CHECK(visible>20);memcpy(pixels,c.fb,300*300*sizeof *pixels);
 CHECK(!swat3_gsm_attach_preinverted(m,pose,item,"Grip1",held,item->npos));
 const struct swat3_gsm_grip *g1=NULL;
 for(unsigned i=0;i<m->ngrippers;i++)
  if(!strcmp(m->grippers[i].name,"Grip1"))g1=&m->grippers[i];
 CHECK(g1&&item->npos);
 struct swat3_vec3 *skin=q;
 CHECK(!swat3_gsm_skin(m,pose,skin,m->npos));
 struct swat3_vec3 hc={0},center={0};
 unsigned hand_count=0;
 for(unsigned i=0;i<m->nrigid;i++)if(m->vertex_bone[i]==g1->bone) {
  hc.x+=skin[i].x;hc.y+=skin[i].y;hc.z+=skin[i].z;
  hand_count++;
 }
 CHECK(hand_count);
 hc.x/=hand_count;hc.y/=hand_count;hc.z/=hand_count;
 float min_d=INFINITY;
 for(unsigned i=0;i<item->npos;i++) {
  float x=held[i].x-hc.x,y=held[i].y-hc.y,z=held[i].z-hc.z;
  min_d=fminf(min_d,sqrtf(x*x+y*y+z*z));
  center.x+=x;center.y+=y;center.z+=z;
 }
 float cent_d=sqrtf(center.x*center.x+center.y*center.y+center.z*center.z)/item->npos;
 CHECK(min_d<=5.0f&&cent_d<=18.0f);
 swat3_canvas_clear(&c,0x102030ff);
 swat3_canvas_draw_gsm_world(&c,&cam,&attached,foot,0,1,0xffffffff,&tc);
 unsigned changed=0;for(size_t i=0;i<300*300;i++)changed+=c.fb[i]!=pixels[i];
 CHECK(changed>20&&digest(s)==before);free(held);
 swat3_tex_cache_free(&tc);swat3_canvas_free(&c);free(pixels);free(p);free(q);return 0;
}

static struct swat3_tex_entry *fixture_texture(struct swat3_tex_cache *cache, const char *name)
{
  const size_t i = cache->count;
  (void)swat3_tex_cache_get(cache, name, 1);
  if (cache->count != i + 1)
    return NULL;
  struct swat3_tex_entry *entry = &cache->entries[i];
  if (entry->loaded)
    swat3_fmt_free_image(&entry->img);
  entry->loaded = 1;
  return entry;
}

static int test_hud_composition(struct swat3_sim *s)
{
 struct swat3_vfs *v=swat3_vfs_create();CHECK(v);
 struct swat3_tex_cache tc;swat3_tex_cache_init(&tc,v);
 const char *names[]={"SWATDATA/UI/ui_Hel_11pt_blue.bmp","SWATDATA/UI/ui_EKG_100.BMP",
   "SWATDATA/UI/ui_Mode_1.bmp","SWATDATA/UI/ui_Aimpoint_redical.bmp"};
 for(size_t i=0;i<4;i++) {
   struct swat3_tex_entry *e=fixture_texture(&tc,names[i]);CHECK(e);
   e->img.w=e->img.h=2;e->img.px=malloc(4*sizeof *e->img.px);CHECK(e->img.px);
   for(int k=0;k<4;k++)e->img.px[k]=0xef12abffu;
 }
 struct swat3_ui ui;swat3_ui_init(&ui);ui.screen=SWAT3_UI_IN_GAME;
 struct swat3_canvas c;CHECK(!swat3_canvas_init(&c,800,600));
 int saved=s->player.flashlight_on;s->player.flashlight_on=0;
 swat3_ui_render(&ui,s,NULL,&c,&tc);
 CHECK(c.fb[299*800+799]==0xef12abffu); /* Asset health meter. */
 uint32_t status[8*70];
 for(int y=0;y<8;y++)memcpy(status+y*70,c.fb+(576+y)*800+295,70*sizeof *status);
 s->player.flashlight_on=1;uint64_t before=digest(s);
 swat3_ui_render(&ui,s,NULL,&c,&tc);CHECK(digest(s)==before);
 int changed=0;
 for(int y=0;y<8;y++)for(int x=0;x<70;x++)changed+=status[y*70+x]!=c.fb[(576+y)*800+295+x];
 CHECK(changed>0&&c.fb[299*800+799]==0xef12abffu);
 uint32_t *frame=malloc(800*600*sizeof *frame);CHECK(frame);
 char saved_radio[sizeof s->radio_log];memcpy(saved_radio,s->radio_log,sizeof saved_radio);
 for(int assets=0;assets<2;assets++) {
   struct swat3_tex_cache *hud_tc=assets?&tc:NULL;ui.cmd_menu_open=0;
   snprintf(ui.radio_caption,sizeof ui.radio_caption,"Current spoken caption");
   swat3_ui_render(&ui,s,NULL,&c,hud_tc);memcpy(frame,c.fb,800*600*sizeof *frame);
   snprintf(s->radio_log[1],sizeof s->radio_log[1],"Stale radio %d must be hidden",assets);
   swat3_ui_render(&ui,s,NULL,&c,hud_tc);
   CHECK(!memcmp(frame,c.fb,800*600*sizeof *frame)); /* No second history under caption. */
   ui.radio_caption[0]=0;swat3_ui_render(&ui,s,NULL,&c,hud_tc);
   CHECK(memcmp(frame,c.fb,800*600*sizeof *frame)); /* History returns after caption. */
   memcpy(frame,c.fb,800*600*sizeof *frame);ui.cmd_menu_open=1;
   swat3_ui_render(&ui,s,NULL,&c,hud_tc);changed=0;
   for(int y=0;y<600;y++)for(int x=0;x<800;x++)if(frame[y*800+x]!=c.fb[y*800+x]) {
     CHECK(x>=10&&x<228&&y>=86&&y<208); /* Exactly one command list. */
     changed++;
   }
   CHECK(changed>0);
 }
 /* A valid variable-width atlas: 200 narrow glyphs fit on the first line.
  * The previous 100-character cap incorrectly drew a second caption row. */
 struct swat3_image *font=&tc.entries[0].img;free(font->px);
 font->w=446;font->h=3;font->px=calloc(446*3,sizeof *font->px);CHECK(font->px);
 for(unsigned i=0;i<223;i++)font->px[2*i]=0x373700ff;
 for(unsigned i=0;i<446;i++)font->px[446+i]=font->px[892+i]=0xf1e2d3ff;
 memset(s->radio_log,0,sizeof s->radio_log);
 ui.cmd_menu_open=0;ui.radio_caption[0]=0;swat3_ui_render(&ui,s,NULL,&c,&tc);
 memcpy(frame,c.fb,800*600*sizeof *frame);
 memset(ui.radio_caption,'I',200);ui.radio_caption[200]=0;
 before=digest(s);swat3_ui_render(&ui,s,NULL,&c,&tc);CHECK(digest(s)==before);
 CHECK(c.fb[480*800+8]==0xf1e2d3ff);
 CHECK(!memcmp(frame+498*800,c.fb+498*800,4*800*sizeof *frame));
 strcpy(ui.radio_caption,"I\nI");swat3_ui_render(&ui,s,NULL,&c,&tc);
 CHECK(c.fb[499*800+8]==0xf1e2d3ff);
 memcpy(s->radio_log,saved_radio,sizeof saved_radio);free(frame);
 s->player.flashlight_on=saved;
 swat3_canvas_free(&c);swat3_tex_cache_free(&tc);swat3_vfs_destroy(v);return 0;
}

static int test_shell_assets(void)
{
 struct swat3_sim *s=calloc(1,sizeof *s);struct swat3_vfs *v=swat3_vfs_create();CHECK(s&&v);
 CHECK(!swat3_sim_init(s,NULL)&&!swat3_sim_load_mission(s,"synthetic"));
 struct swat3_tex_cache tc;swat3_tex_cache_init(&tc,v);
 const char *paths[]={
   "SWATDATA/Shellart/PreAssault/PreBriefing/PreGear_button.bmp",
   "SWATDATA/Shellart/PreAssault/PreBriefing/PreAD_button.bmp","PreBrief_Metro_button.bmp",
   "SWATDATA/Shellart/Metro/AD.BMP","SWATDATA/Shellart/Metro/MAP.BMP",
   "SWATDATA/Shellart/Debrief/Debrief_Metro_button.bmp",
   "SWATDATA/Shellart/Debrief/Debrief_Restart_button.bmp"};
 for(unsigned i=0;i<7;i++) {
   struct swat3_tex_entry *e=fixture_texture(&tc,paths[i]);CHECK(e);
   e->img.w=72;e->img.h=12;e->img.px=malloc(72*12*sizeof *e->img.px);CHECK(e->img.px);
   for(unsigned y=0;y<12;y++)for(unsigned x=0;x<72;x++)
     e->img.px[y*72+x]=x<24?0xf01020ff:x<48?0x10f020ff:0x1020f0ff;
 }
 const enum swat3_ui_screen screens[]={SWAT3_UI_MISSION_SELECT,SWAT3_UI_ARMORY,SWAT3_UI_DEBRIEF};
 const int counts[]={5,5,2},selected[]={2,3,0},ids[]={2,2,0};
 const unsigned widths[]={320,800,1280};
 struct swat3_ui ui;
 for(unsigned r=0;r<3;r++) {
   struct swat3_canvas c;CHECK(!swat3_canvas_init(&c,widths[r],widths[r]*3/4));
   for(unsigned page=0;page<3;page++) {
     swat3_ui_init(&ui);ui.screen=screens[page];ui.selected_idx=selected[page];
     uint64_t before=digest(s);swat3_ui_render(&ui,s,NULL,&c,&tc);CHECK(digest(s)==before);
     CHECK(ui.nbtns==counts[page]&&ui.btns[selected[page]].id==ids[page]);
     const struct swat3_ui_btn *b=&ui.btns[selected[page]];
     CHECK(c.fb[(b->y+b->h/2)*c.w+b->x+b->w/2]==0x10f020ff);
     size_t cached=tc.count;swat3_ui_render(&ui,s,NULL,&c,&tc);CHECK(tc.count==cached);
   }
   swat3_ui_init(&ui);ui.screen=SWAT3_UI_DEBRIEF;s->player.health=0;s->tick=123;
   swat3_ui_render(&ui,s,NULL,&c,&tc);
   struct swat3_ui_btn restart=ui.btns[1];
   CHECK(swat3_ui_pointer_tap(&ui,s,NULL,(restart.x+restart.w*.5f)/c.w,
       (restart.y+restart.h*.5f)/c.h));
   CHECK(ui.screen==SWAT3_UI_IN_GAME&&s->tick==0&&s->player.health>0);
   swat3_canvas_free(&c);
 }
 swat3_tex_cache_free(&tc);swat3_vfs_destroy(v);swat3_sim_shutdown(s);free(s);return 0;
}

static int test_local_hud(void)
{
 struct swat3_sim *s=calloc(1,sizeof *s);CHECK(s);
 CHECK(!swat3_sim_init(s,NULL)&&!swat3_sim_load_mission(s,"synthetic"));
 swat3_weapon_id benelli=swat3_weapon_find(&s->weapons,"benelli"),
                  sidearm=s->weapons.sidearm;
 s->player.health=100;s->player.kit.active_wpn=s->weapons.primary;
 s->npcs[0].health=20;s->npcs[0].kit.active_wpn=benelli;
 s->npcs[0].kit.mag_ammo[0][benelli]=3;
 s->npcs[1].health=80;s->npcs[1].kit.active_wpn=sidearm;
 s->npcs[1].kit.mag_ammo[0][sidearm]=7;
 struct swat3_vfs *v=swat3_vfs_create();CHECK(v);
 struct swat3_tex_cache tc;swat3_tex_cache_init(&tc,v);
 const char *names[]={"ui_Hel_11pt_blue.bmp","ui_Mode_1.bmp","ui_EKG_100.BMP",
   "ui_EKG_20.BMP","ui_EKG_80.BMP","ui_Aimpoint_redical.bmp",
   "ui_Benn_redical.bmp","ui_1911_redical.bmp"};
 for(size_t i=0;i<8;i++) {
   char path[128];snprintf(path,sizeof path,"SWATDATA/UI/%s",names[i]);
   struct swat3_tex_entry *e=fixture_texture(&tc,path);CHECK(e);
   e->img.w=e->img.h=2;e->img.px=malloc(4*sizeof *e->img.px);CHECK(e->img.px);
   for(int k=0;k<4;k++)e->img.px[k]=0x101020ffu+(uint32_t)i*0x10100000u;
 }
 struct swat3_ui ui;swat3_ui_init(&ui);ui.screen=SWAT3_UI_IN_GAME;
 struct swat3_canvas c;CHECK(!swat3_canvas_init(&c,800,600));
 uint32_t ammo[250*20];
 for(int slot=0;slot<3;slot++) {
   ui.local_slot=slot;uint64_t before=digest(s);swat3_ui_render(&ui,s,NULL,&c,&tc);
   CHECK(digest(s)==before);
   unsigned health=slot==0?2:slot==1?3:4,ret=slot==0?5:slot==1?6:7;
   CHECK(c.fb[299*800+799]==tc.entries[health].img.px[0]);
   CHECK(c.fb[299*800+399]==tc.entries[ret].img.px[0]);
   for(int y=0;y<20;y++)memcpy(ammo+y*250,c.fb+(577+y)*800+550,250*sizeof *ammo);
   if(slot) {
     /* Lead inventory changes cannot change this officer's ammo pixels. */
     s->player.kit.mag_ammo[0][s->player.kit.active_wpn]++;
     swat3_ui_render(&ui,s,NULL,&c,&tc);
     for(int y=0;y<20;y++)CHECK(!memcmp(ammo+y*250,c.fb+(577+y)*800+550,250*sizeof *ammo));
   }
   uint16_t *mag=slot?&s->npcs[slot-1].kit.mag_ammo[0][s->npcs[slot-1].kit.active_wpn]:
     &s->player.kit.mag_ammo[0][s->player.kit.active_wpn];
   (*mag)++;swat3_ui_render(&ui,s,NULL,&c,&tc);int changed=0;
   for(int y=0;y<20;y++)for(int x=0;x<250;x++)changed+=ammo[y*250+x]!=c.fb[(577+y)*800+550+x];
   CHECK(changed>0);
 }
 /* The fallback HUD resolves the same slot, including health and reserve. */
 uint32_t fallback[276*32];
 for(int slot=1;slot<=2;slot++) {
   ui.local_slot=slot;swat3_ui_render(&ui,s,NULL,&c,NULL);
   for(int y=0;y<32;y++)memcpy(fallback+y*276,c.fb+(558+y)*800+514,276*sizeof *fallback);
   struct swat3_player saved=s->player;const struct swat3_npc *me=&s->npcs[slot-1];
   s->player.health=me->health;s->player.kit.active_wpn=me->kit.active_wpn;
   s->player.kit=me->kit;
   ui.local_slot=0;swat3_ui_render(&ui,s,NULL,&c,NULL);
   for(int y=0;y<32;y++)CHECK(!memcmp(fallback+y*276,c.fb+(558+y)*800+514,276*sizeof *fallback));
   s->player=saved;
 }
 /* Slot inventories survive state sync and consumption affects only the shooter. */
 struct swat3_sim_snapshot *snap=malloc(sizeof *snap);CHECK(snap);
 swat3_sim_export_snapshot(s,snap);s->npcs[0].kit.mag_ammo[0][benelli]=0;
 uint64_t empty_hash=digest(s);
 CHECK(!swat3_sim_import_snapshot(s,snap));
 CHECK(s->npcs[0].kit.mag_ammo[0][benelli]==4);
 CHECK(digest(s)!=empty_hash);
 struct swat3_input_state slots[3]={0};slots[1].actions=SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE);
 int lead=s->player.kit.mag_ammo[0][s->player.kit.active_wpn],other=s->npcs[1].kit.mag_ammo[0][sidearm];
 swat3_sim_step_coop(s,7,slots,3);
 CHECK(s->npcs[0].kit.mag_ammo[0][benelli]==3);
 CHECK(s->player.kit.mag_ammo[0][s->player.kit.active_wpn]==lead&&s->npcs[1].kit.mag_ammo[0][sidearm]==other);
 free(snap);swat3_canvas_free(&c);swat3_tex_cache_free(&tc);swat3_vfs_destroy(v);
 swat3_sim_shutdown(s);free(s);return 0;
}

static int test_ui_playback(struct swat3_sim *s)
{
 size_t officer=0,contact=0;
 while(officer<s->nnpcs&&s->npcs[officer].role!=SWAT3_ROLE_OFFICER)officer++;
 while(contact<s->nnpcs&&s->npcs[contact].role==SWAT3_ROLE_OFFICER)contact++;
 CHECK(officer<s->nnpcs&&contact<s->nnpcs);
 size_t other=officer+1;
 while(other<s->nnpcs&&s->npcs[other].role!=SWAT3_ROLE_OFFICER)other++;
 CHECK(other<s->nnpcs);struct swat3_npc saved_other=s->npcs[other];
 struct swat3_npc saved_officer=s->npcs[officer],saved_contact=s->npcs[contact];
 uint64_t original_tick=s->tick,original=digest(s);
 enum swat3_elem_cmd original_cmd=s->active_cmd;
 uint64_t original_generation=s->command_generation;
 struct swat3_vec3 original_target=s->cmd_target;
 char original_radio[sizeof s->radio_log];memcpy(original_radio,s->radio_log,sizeof original_radio);
 struct swat3_ui ui;swat3_ui_init(&ui);ui.screen=SWAT3_UI_IN_GAME;
 struct swat3_canvas c;CHECK(!swat3_canvas_init(&c,400,300));
 struct swat3_tex_cache tc;swat3_tex_cache_init(&tc,s->vfs);
 uint32_t *frame=malloc(400*300*sizeof *frame);CHECK(frame);
 uint64_t before=digest(s);swat3_ui_render(&ui,s,NULL,&c,&tc);CHECK(digest(s)==before);
 CHECK(ui.anim[officer].kind==SWAT3_CHAR_IDLE);
 s->npcs[officer].pos.x+=4;s->tick++;
 before=digest(s);swat3_ui_render(&ui,s,NULL,&c,&tc);CHECK(digest(s)==before);
 CHECK(ui.anim[officer].kind==SWAT3_CHAR_WALK);
 memcpy(frame,c.fb,400*300*sizeof *frame);
 swat3_ui_render(&ui,s,NULL,&c,&tc);CHECK(!memcmp(frame,c.fb,400*300*sizeof *frame));
 s->active_cmd=SWAT3_CMD_RESTRAIN_SECURE;s->tick++;
 s->npcs[contact].pos=s->npcs[officer].pos;s->npcs[contact].state=SWAT3_NPC_SURRENDERING;
 s->npcs[other].pos=s->npcs[officer].pos;s->npcs[other].pos.x+=1;
 before=digest(s);swat3_ui_render(&ui,s,NULL,&c,&tc);CHECK(digest(s)==before);
 CHECK(ui.anim[officer].kind==SWAT3_CHAR_CUFF&&ui.anim[officer].started==s->tick);
 /* The sim can complete restraint between renders. Detect that edge too. */
 s->active_cmd=SWAT3_CMD_FALL_IN;s->tick++;swat3_ui_render(&ui,s,NULL,&c,&tc);
 s->active_cmd=SWAT3_CMD_RESTRAIN_SECURE;s->npcs[contact].state=SWAT3_NPC_CUFFED;s->tick++;
 swat3_ui_render(&ui,s,NULL,&c,&tc);CHECK(ui.anim[officer].kind==SWAT3_CHAR_CUFF);
 for(size_t i=0;i<s->nnpcs;i++)if(i!=officer&&s->npcs[i].role==SWAT3_ROLE_OFFICER)
   CHECK(ui.anim[i].kind!=SWAT3_CHAR_CUFF);
 uint64_t start=ui.anim[officer].started;s->tick+=6;
 before=digest(s);swat3_ui_render(&ui,s,NULL,&c,&tc);CHECK(digest(s)==before);
 CHECK(ui.anim[officer].kind==SWAT3_CHAR_CUFF&&ui.anim[officer].started==start);
 s->npcs[contact].state=SWAT3_NPC_CUFFED;
 const struct swat3_gsa *cuff=&s->character_anims[0][SWAT3_CHAR_CUFF];
 CHECK(cuff->fps>0);
 s->tick=start+(uint64_t)ceil((double)cuff->nframes*SWAT3_TICK_RATE_HZ/cuff->fps);
 before=digest(s);swat3_ui_render(&ui,s,NULL,&c,&tc);CHECK(digest(s)==before);
 CHECK(ui.anim[officer].kind==SWAT3_CHAR_IDLE);
 s->tick+=300;swat3_ui_render(&ui,s,NULL,&c,&tc);CHECK(ui.anim[officer].kind==SWAT3_CHAR_IDLE);
 /* A still-surrendering target cannot retrigger the consumed order either. */
 s->npcs[contact].state=SWAT3_NPC_SURRENDERING;s->tick++;
 swat3_ui_render(&ui,s,NULL,&c,&tc);CHECK(ui.anim[officer].kind==SWAT3_CHAR_IDLE);
 s->active_cmd=SWAT3_CMD_FALL_IN;s->tick++;swat3_ui_render(&ui,s,NULL,&c,&tc);
 swat3_sim_issue_command(s,SWAT3_CMD_RESTRAIN_SECURE);s->tick++;swat3_ui_render(&ui,s,NULL,&c,&tc);
 CHECK(ui.anim[officer].kind==SWAT3_CHAR_CUFF&&ui.anim[officer].started==s->tick);
 /* Issue restrain again without selecting or rendering a different command. */
 s->tick+=(uint64_t)ceil((double)cuff->nframes*SWAT3_TICK_RATE_HZ/cuff->fps);
 swat3_ui_render(&ui,s,NULL,&c,&tc);CHECK(ui.anim[officer].kind==SWAT3_CHAR_IDLE);
 swat3_sim_issue_command(s,SWAT3_CMD_RESTRAIN_SECURE);s->tick++;
 before=digest(s);swat3_ui_render(&ui,s,NULL,&c,&tc);CHECK(digest(s)==before);
 CHECK(ui.anim[officer].kind==SWAT3_CHAR_CUFF&&ui.anim[officer].started==s->tick);
 swat3_ui_render(&ui,s,NULL,&c,&tc);CHECK(ui.anim[officer].started==s->tick);
 /* A new order also restarts an in-progress cuff clip of the same kind. */
 s->tick++;swat3_sim_issue_command(s,SWAT3_CMD_RESTRAIN_SECURE);
 swat3_ui_render(&ui,s,NULL,&c,&tc);
 CHECK(ui.anim[officer].kind==SWAT3_CHAR_CUFF&&ui.anim[officer].started==s->tick);
 s->npcs[officer]=saved_officer;s->npcs[contact]=saved_contact;s->npcs[other]=saved_other;
 s->tick=original_tick;s->active_cmd=original_cmd;s->command_generation=original_generation;
 s->cmd_target=original_target;memcpy(s->radio_log,original_radio,sizeof original_radio);CHECK(digest(s)==original);
 swat3_canvas_free(&c);swat3_tex_cache_free(&tc);free(frame);return 0;
}
int main(void) {
 CHECK(!test_synthetic());
 CHECK(!test_attachments());
 CHECK(!test_death_fallback());
 CHECK(!test_capture());
 CHECK(!test_local_hud());
 CHECK(!test_shell_assets());
 struct swat3_sim *synthetic=calloc(1,sizeof *synthetic);CHECK(synthetic);
 CHECK(!swat3_sim_init(synthetic,NULL)&&!swat3_sim_load_mission(synthetic,"synthetic"));
 synthetic->has_gsm_officer=1;
 synthetic->character_anims[0][SWAT3_CHAR_CUFF].fps=10;
 synthetic->character_anims[0][SWAT3_CHAR_CUFF].nframes=20;
 CHECK(!test_hud_composition(synthetic));
 CHECK(!test_ui_playback(synthetic));
 swat3_sim_shutdown(synthetic);free(synthetic);
 const char *gd=getenv("SWAT3_TEST_GAMEDATA"); if(!gd||!*gd)return 77;
 struct swat3_vfs *v=swat3_vfs_create();struct swat3_sim *s=calloc(1,sizeof *s);
 CHECK(v&&s&&!swat3_vfs_mount_gamedata(v,gd)&&!swat3_sim_init(s,v));
 CHECK(!swat3_sim_load_mission(s,"MissionA"));
 CHECK(s->has_gsm_officer&&s->has_gsm_suspect&&s->has_gsm_hostage);
 CHECK(!test_poses(s));
 CHECK(!test_ui_playback(s));
 CHECK(s->gsm_officer.bmax.y-s->gsm_officer.bmin.y>60);
 CHECK(s->gsm_officer.bmax.x-s->gsm_officer.bmin.x<35);
 struct swat3_canvas c;CHECK(!swat3_canvas_init(&c,400,300));
 uint32_t *baseline=malloc(400*300*sizeof *baseline);CHECK(baseline);
 struct swat3_tex_cache tc;swat3_tex_cache_init(&tc,v);
 unsigned officers=0;
 for(size_t n=0;n<s->nnpcs;n++) {
  const struct swat3_npc *npc=&s->npcs[n];
  const struct swat3_gsm *gm=npc->role==SWAT3_ROLE_OFFICER?&s->gsm_officer:npc->role==SWAT3_ROLE_HOSTAGE?&s->gsm_hostage:&s->gsm_suspect;
  unsigned seen=0;
  for(int angle=0;angle<8&&!seen;angle++) {
   float yaw=angle*0.785398163f;
   struct swat3_camera cam={0};cam.fov_y_deg=65;cam.yaw_rad=yaw;
   cam.pos=npc->pos;cam.pos.x-=cosf(yaw)*90;cam.pos.z-=sinf(yaw)*90;cam.pos.y+=32;
   swat3_canvas_draw_scn(&c,&cam,&s->scn,NULL,0, &tc);
   memcpy(baseline,c.fb,400*300*sizeof *baseline);
   swat3_canvas_draw_gsm_world(&c,&cam,gm,npc->pos,npc->yaw_rad,1,0xffffffff,&tc);
   for(size_t p=0;p<400*300;p++)seen+=c.fb[p]!=baseline[p];
   if(seen<100)seen=0;
   if(seen&&n==1) {
    CHECK(!capture(&c));
   }
  }
  printf("%s: %u visible pixels\n",npc->name,seen);CHECK(seen>=100);
  officers+=npc->role==SWAT3_ROLE_OFFICER;
 }
 CHECK(officers==4);
 swat3_tex_cache_free(&tc);swat3_canvas_free(&c);free(baseline);swat3_sim_shutdown(s);free(s);swat3_vfs_destroy(v);return 0;
}
