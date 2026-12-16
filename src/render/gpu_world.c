/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "render/gpu_world.h"

#if defined(__linux__)
#include <SDL2/SDL.h>
#define SDL_USE_BUILTIN_OPENGL_DEFINITIONS
#include <SDL2/SDL_opengles2.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(__aarch64__) && defined(__AARCH64EL__) && defined(__ARM_NEON)
#include <arm_neon.h>
#define SWAT3_GPU_NEON 1
#elif defined(__SSSE3__)
#include <tmmintrin.h>
#endif

#include "core/log.h"
#include "core/lsan.h"

/* SDL provides the ES2 ABI declarations. Declare the additional ES3 entry
 * points locally so builds need only the SDL headers. */
typedef void (*draw_buffers_fn)(GLsizei, const GLenum *);
typedef void (*read_buffer_fn)(GLenum);
typedef void (*dispatch_compute_fn)(GLuint, GLuint, GLuint);
typedef void (*bind_buffer_base_fn)(GLenum, GLuint, GLuint);
typedef void (*memory_barrier_fn)(GLbitfield);
typedef void *(*map_buffer_range_fn)(GLenum, GLintptr, GLsizeiptr, GLbitfield);
typedef GLboolean (*unmap_buffer_fn)(GLenum);
typedef void (*gen_vertex_arrays_fn)(GLsizei, GLuint *);
typedef void (*bind_vertex_array_fn)(GLuint);
enum {
  GPU_COLOR1 = 0x8ce1, GPU_RGBA8 = 0x8058, GPU_DEPTH24 = 0x81a6,
  GPU_MAJOR_VERSION = 0x821b, GPU_MINOR_VERSION = 0x821c, GPU_COMPUTE_SHADER = 0x91b9,
  GPU_STORAGE_BUFFER = 0x90d2, GPU_STREAM_READ = 0x88e1,
  GPU_BUFFER_UPDATE_BARRIER = 0x0200, GPU_MAP_READ_BIT = 0x0001,
  GPU_MESH_VERT_LIMIT = 65536, GPU_MESH_BATCH_LIMIT = 1024,
  GPU_MESH_TEXTURES = 64
};

#define GL_FUNCTIONS(X) \
 X(PFNGLGETERRORPROC, GetError) X(PFNGLGETSTRINGPROC, GetString) \
 X(PFNGLGETINTEGERVPROC, GetIntegerv) \
 X(PFNGLGENFRAMEBUFFERSPROC, GenFramebuffers) X(PFNGLBINDFRAMEBUFFERPROC, BindFramebuffer) \
 X(PFNGLFRAMEBUFFERTEXTURE2DPROC, FramebufferTexture2D) X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, CheckFramebufferStatus) \
 X(PFNGLGENRENDERBUFFERSPROC, GenRenderbuffers) X(PFNGLBINDRENDERBUFFERPROC, BindRenderbuffer) \
 X(PFNGLRENDERBUFFERSTORAGEPROC, RenderbufferStorage) X(PFNGLFRAMEBUFFERRENDERBUFFERPROC, FramebufferRenderbuffer) \
 X(PFNGLGENTEXTURESPROC, GenTextures) X(PFNGLBINDTEXTUREPROC, BindTexture) \
 X(PFNGLTEXIMAGE2DPROC, TexImage2D) X(PFNGLTEXSUBIMAGE2DPROC, TexSubImage2D) \
 X(PFNGLTEXPARAMETERIPROC, TexParameteri) X(PFNGLDELETETEXTURESPROC, DeleteTextures) \
 X(PFNGLPIXELSTOREIPROC, PixelStorei) X(PFNGLACTIVETEXTUREPROC, ActiveTexture) \
 X(PFNGLCREATESHADERPROC, CreateShader) X(PFNGLSHADERSOURCEPROC, ShaderSource) \
 X(PFNGLCOMPILESHADERPROC, CompileShader) X(PFNGLGETSHADERIVPROC, GetShaderiv) \
 X(PFNGLGETSHADERINFOLOGPROC, GetShaderInfoLog) X(PFNGLDELETESHADERPROC, DeleteShader) \
 X(PFNGLCREATEPROGRAMPROC, CreateProgram) X(PFNGLDELETEPROGRAMPROC, DeleteProgram) X(PFNGLATTACHSHADERPROC, AttachShader) \
 X(PFNGLLINKPROGRAMPROC, LinkProgram) X(PFNGLGETPROGRAMIVPROC, GetProgramiv) \
 X(PFNGLGETPROGRAMINFOLOGPROC, GetProgramInfoLog) X(PFNGLUSEPROGRAMPROC, UseProgram) \
 X(PFNGLGETUNIFORMLOCATIONPROC, GetUniformLocation) X(PFNGLUNIFORM3FPROC, Uniform3f) \
 X(PFNGLUNIFORM4FVPROC, Uniform4fv) \
 X(PFNGLUNIFORM2FPROC, Uniform2f) X(PFNGLUNIFORM1IPROC, Uniform1i) \
 X(PFNGLGENBUFFERSPROC, GenBuffers) X(PFNGLDELETEBUFFERSPROC, DeleteBuffers) X(PFNGLBINDBUFFERPROC, BindBuffer) \
 X(PFNGLBUFFERDATAPROC, BufferData) X(PFNGLVERTEXATTRIBPOINTERPROC, VertexAttribPointer) \
 X(PFNGLENABLEVERTEXATTRIBARRAYPROC, EnableVertexAttribArray) \
 X(gen_vertex_arrays_fn, GenVertexArrays) X(bind_vertex_array_fn, BindVertexArray) \
 X(PFNGLDEPTHMASKPROC, DepthMask) X(PFNGLBLENDFUNCPROC, BlendFunc) X(PFNGLDRAWARRAYSPROC, DrawArrays) \
 X(PFNGLVIEWPORTPROC, Viewport) X(PFNGLENABLEPROC, Enable) X(PFNGLDISABLEPROC, Disable) \
 X(PFNGLFLUSHPROC, Flush) X(PFNGLCLEARCOLORPROC, ClearColor) X(PFNGLCLEARPROC, Clear) X(PFNGLDRAWELEMENTSPROC, DrawElements) \
 X(draw_buffers_fn, DrawBuffers) X(read_buffer_fn, ReadBuffer) X(PFNGLREADPIXELSPROC, ReadPixels)

#define GPU_PACK_FUNCTIONS(X) \
 X(dispatch_compute_fn, DispatchCompute) X(bind_buffer_base_fn, BindBufferBase) \
 X(memory_barrier_fn, MemoryBarrier) X(map_buffer_range_fn, MapBufferRange) X(unmap_buffer_fn, UnmapBuffer)

struct gpu_gl {
#define GL_MEMBER(type, name) type name;
  GL_FUNCTIONS(GL_MEMBER)
  GPU_PACK_FUNCTIONS(GL_MEMBER)
#undef GL_MEMBER
};

typedef void *egl_handle;
enum {
  EGL_NONE_VALUE = 0x3038, EGL_SURFACE_TYPE_VALUE = 0x3033, EGL_PBUFFER = 1,
  EGL_RENDERABLE_TYPE_VALUE = 0x3040, EGL_ES3_BIT = 0x40, EGL_RED = 0x3024,
  EGL_GREEN = 0x3023, EGL_BLUE = 0x3022, EGL_WIDTH_VALUE = 0x3057,
  EGL_HEIGHT_VALUE = 0x3056, EGL_SURFACELESS = 0x31dd, EGL_DRAW_VALUE = 0x3059,
  EGL_READ_VALUE = 0x305a, EGL_OPENGL_ES_API_VALUE = 0x30a0,
  EGL_CLIENT_VERSION_VALUE = 0x3098, EGL_VERSION_VALUE = 0x3054
};

struct gpu_egl {
  egl_handle (*GetPlatformDisplay)(unsigned, void *, const intptr_t *);
  unsigned (*Initialize)(egl_handle, int *, int *);
  const char *(*QueryString)(egl_handle, int);
  unsigned (*Terminate)(egl_handle);
  unsigned (*ChooseConfig)(egl_handle, const int *, egl_handle *, int, int *);
  unsigned (*QueryAPI)(void);
  egl_handle (*CreateContext)(egl_handle, egl_handle, egl_handle, const int *);
  egl_handle (*CreatePbufferSurface)(egl_handle, egl_handle, const int *);
  unsigned (*MakeCurrent)(egl_handle, egl_handle, egl_handle, egl_handle);
  egl_handle (*GetCurrentDisplay)(void);
  egl_handle (*GetCurrentContext)(void);
  egl_handle (*GetCurrentSurface)(int);
  unsigned (*DestroyContext)(egl_handle, egl_handle);
  unsigned (*DestroySurface)(egl_handle, egl_handle);
  unsigned (*ReleaseThread)(void);
};

struct egl_binding {
  egl_handle display, draw, read, context;
};

enum { GPU_ATLAS_LIMIT = 8192, GPU_INDEX_LIMIT = 3600000, GPU_MAX_RUNS = 16 };
_Static_assert(GPU_ATLAS_LIMIT < INT16_MAX, "signed atlas rectangles must fit");

struct gpu_world_prog {
  GLuint shader;
  GLint eye, right, up, forward, scale, flashlight, size, diffuse, lightmap;
  GLint use_lightmaps, ndlights, dlight_pos, dlight_col;
  GLint u_fog_color, u_fog_range;
  int fog_active;
};

struct gpu_run { uint32_t first_index; GLsizei count; uint8_t cutout; };

struct gpu_mesh_batch {
  const struct swat3_image *texture;
  size_t first, count;
  int blend, depth_write, viewmodel;
};

struct gpu_mesh_texture {
  uintptr_t image;
  unsigned width, height;
  uint64_t hash, used;
  GLuint id;
};

struct swat3_gpu_world {
  void *egl_lib, *gl_lib;
  struct gpu_egl egl;
  struct gpu_gl gl;
  egl_handle display, surface, context;
  int owns_display, unavailable;
  unsigned width, height;
  GLuint framebuffer, results[2], depth, positions, vertices, indices, atlas[2];
  struct gpu_world_prog opaque_prog, cutout_prog;
  struct gpu_world_prog mesh_prog;
  GLint mesh_has_tex, mesh_tex, mesh_viewmodel, mesh_blend;
  GLuint mesh_vao, mesh_vbo;
  struct swat3_gpu_mesh_vtx *mesh_vertices;
  struct gpu_mesh_batch *mesh_batches;
  size_t mesh_nverts, mesh_nbatches, mesh_vert_cap, mesh_batch_cap;
  uint64_t mesh_tri_count, mesh_texture_clock;
  unsigned mesh_tex_limit;
  struct gpu_mesh_texture mesh_textures[GPU_MESH_TEXTURES];
  struct gpu_run runs[GPU_MAX_RUNS];
  unsigned nruns;
  uint8_t *rgba, *inverse_depth;
  GLuint pack_shader, pack_buffer;
  int pack_checked;
  uint64_t revision, render_count;
  struct {
    uint64_t frames, submit, color, depth, packed_frames, packed_wait;
    int enabled;
  } profile;
  const struct swat3_scn *scene;
  GLsizei nindices;
  int view_valid, has_flowing, flowing_cutouts, view_has_flowing;
  float last_flow_phase;
  struct swat3_camera_basis last_view;
};

static struct egl_binding binding(const struct gpu_egl *e)
{
  return (struct egl_binding){
    e->GetCurrentDisplay(), e->GetCurrentSurface(EGL_DRAW_VALUE),
    e->GetCurrentSurface(EGL_READ_VALUE), e->GetCurrentContext()
  };
}

static int restore_binding(const struct swat3_gpu_world *g, struct egl_binding old)
{
  if (!old.context)
    return g->egl.MakeCurrent(g->display, NULL, NULL, NULL);
  if (g->egl.MakeCurrent(old.display, old.draw, old.read, old.context))
    return 1;

  /* SDL caches its binding and cannot see a failed raw EGL switch.
   * Clear the cached binding before asking SDL to bind it again. */
  g->egl.MakeCurrent(g->display, NULL, NULL, NULL);
  SDL_Window *window = SDL_GL_GetCurrentWindow();
  SDL_GLContext context = SDL_GL_GetCurrentContext();
  if (window && context && SDL_GL_MakeCurrent(NULL, NULL) == 0 &&
      SDL_GL_MakeCurrent(window, context) == 0 && g->egl.GetCurrentContext() == old.context)
    return 1;
  swat3_log(SWAT3_LOG_WARN, "gpu-world", "could not restore presentation EGL context");
  return 0;
}

static int load_api(struct swat3_gpu_world *g)
{
  g->egl_lib = SDL_LoadObject("libEGL.so.1");
  g->gl_lib = SDL_LoadObject("libGLESv2.so.2");
  if (!g->egl_lib || !g->gl_lib)
    return -1;
#define SYMBOL(lib, table, name, prefix) do { \
  void *address = SDL_LoadFunction(g->lib, prefix #name); \
  if (!address) return -1; \
  memcpy(&g->table.name, &address, sizeof g->table.name); \
} while (0)
#define EGL_LOAD(name) SYMBOL(egl_lib, egl, name, "egl")
  EGL_LOAD(GetPlatformDisplay);
  EGL_LOAD(Initialize);
  EGL_LOAD(QueryString);
  EGL_LOAD(Terminate);
  EGL_LOAD(ChooseConfig);
  EGL_LOAD(QueryAPI);
  EGL_LOAD(CreateContext);
  EGL_LOAD(CreatePbufferSurface);
  EGL_LOAD(MakeCurrent);
  EGL_LOAD(GetCurrentDisplay);
  EGL_LOAD(GetCurrentContext);
  EGL_LOAD(GetCurrentSurface);
  EGL_LOAD(DestroyContext);
  EGL_LOAD(DestroySurface);
  EGL_LOAD(ReleaseThread);
#define GL_LOAD(type, name) SYMBOL(gl_lib, gl, name, "gl");
  GL_FUNCTIONS(GL_LOAD)
#undef GL_LOAD
#undef EGL_LOAD
#undef SYMBOL
  return 0;
}

static const char vs_source[] =
  "#version 300 es\n"
  "layout(location=0) in vec3 position; layout(location=1) in vec2 uv;\n"
  "layout(location=2) in vec3 shade; layout(location=3) in vec4 tex_rect;\n"
  "layout(location=4) in vec4 lm_rect; layout(location=5) in vec4 lm_transform;\n"
  "uniform vec3 eye, right, up, forward, size; uniform vec2 scale;\n"
  "out vec2 v_uv; out vec3 v_shade, v_world_pos; flat out vec4 v_tex, v_lm, v_lm_transform;\n"
  "flat out float v_flow_u;\n"
  "invariant gl_Position;\n"
  "void main(){vec3 at=position-eye; float z=dot(at,forward);\n"
  "gl_Position=vec4(dot(at,right)*scale.x,dot(at,up)*scale.y,z-5.0,z);\n"
  "v_uv=uv; v_shade=shade; v_world_pos=position; v_tex=tex_rect;\n"
  "v_flow_u=tex_rect.z<0.0?size.z:0.0; v_lm=lm_rect; v_lm_transform=lm_transform;}\n";

#define FOG_UNIFORMS "uniform vec4 u_fog_color; uniform vec2 u_fog_range;\n"
#define FOG_BLEND \
  "float v_depth=1.0/gl_FragCoord.w;\n" \
  "float fog=clamp((v_depth-u_fog_range.x)/max(1.0,u_fog_range.y-u_fog_range.x),0.0,0.85);\n" \
  "color.rgb=mix(clamp(color.rgb,0.0,1.0),u_fog_color.rgb,fog);\n"

#define FS_SOURCE(CUTOUT_LINE) \
  "#version 300 es\nprecision highp float; precision highp int; precision highp sampler2D;\n" \
  FOG_UNIFORMS \
  "uniform sampler2D diffuse, lightmap; uniform vec3 size; uniform bool flashlight;\n" \
  "uniform int use_lightmaps, ndlights; uniform vec4 dlight_pos[8], dlight_col[8];\n" \
  "in vec2 v_uv; in vec3 v_shade, v_world_pos; flat in vec4 v_tex, v_lm, v_lm_transform;\n" \
  "flat in float v_flow_u;\n" \
  "layout(location=0) out vec4 color; layout(location=1) out vec4 inverse_depth;\n" \
  "void main(){float width=abs(v_tex.z);\n" \
  "ivec2 t=ivec2(floor(fract(v_uv+vec2(v_flow_u,0.0))*vec2(width,v_tex.w)));\n" \
  "if(t.x>=int(width)) t.x=0; if(t.y>=int(v_tex.w)) t.y=0;\n" \
  "bool mirror=v_tex.x<0.0; vec2 tile=vec2(mirror?-v_tex.x-1.0:v_tex.x,v_tex.y);\n" \
  "vec4 albedo=texelFetch(diffuse,ivec2(tile)+t,0);\n" \
  CUTOUT_LINE \
  "vec3 illumination=v_shade;\n" \
  "if(use_lightmaps!=0 && v_lm.z>0.0){vec2 p=clamp(v_uv*v_lm_transform.xy-v_lm_transform.zw,vec2(0.5),v_lm.zw-0.5);\n" \
  "illumination=texture(lightmap,(v_lm.xy+p)/vec2(textureSize(lightmap,0))).rgb;}\n" \
  "if(ndlights>0){for(int i=0;i<8;i++){if(i>=ndlights) break; float rad=dlight_pos[i].w;\n" \
  "if(rad>0.0){float d=length(v_world_pos-dlight_pos[i].xyz);\n" \
  "if(d<rad){float att=1.0-d/rad; illumination+=dlight_col[i].rgb*(att*att);}}}}\n" \
  "if(flashlight){vec2 delta=gl_FragCoord.xy-size.xy*0.5; float radius=size.y*0.22;\n" \
  "float spot=max(0.0,1.0-dot(delta,delta)/(radius*radius))*max(0.0,1.0-1.0/(650.0*gl_FragCoord.w));\n" \
  "illumination+=spot*vec3(190.0,182.0,155.0)/255.0;}\n" \
  "color=vec4(albedo.rgb*illumination,v_tex.z<0.0?0.5:1.0);\n" \
  "if(u_fog_color.a>0.5){\n" FOG_BLEND "}\n" \
  "uint d=floatBitsToUint(gl_FragCoord.w);\n" \
  "inverse_depth=vec4(uvec4(d,d>>8u,d>>16u,d>>24u)&255u)/255.0;}\n"

static const char opaque_fs_source[] = FS_SOURCE("");
static const char cutout_fs_source[] = FS_SOURCE("if(albedo.a<(mirror?15.5:254.5)/255.0) discard;\n");
#undef FS_SOURCE

static const char mesh_vs_source[] =
  "#version 300 es\n"
  "layout(location=0) in vec3 position; layout(location=1) in vec2 uv;\n"
  "layout(location=2) in vec4 rgba;\n"
  "uniform vec3 eye, right, up, forward; uniform vec2 scale;\n"
  "uniform bool u_viewmodel; out vec2 v_uv; out vec4 v_rgba;\n"
  "invariant gl_Position;\n"
  "void main(){vec3 at=position-eye;\n"
  "vec3 p=u_viewmodel?position:vec3(dot(at,right),dot(at,up),dot(at,forward));\n"
  "gl_Position=vec4(p.xy*scale,p.z-5.0,p.z); v_uv=uv; v_rgba=rgba;}\n";

static const char mesh_fs_source[] =
  "#version 300 es\nprecision highp float; precision highp int;\n"
  FOG_UNIFORMS
  "uniform bool u_viewmodel;\n"
  "uniform bool u_has_tex; uniform sampler2D u_tex; uniform int u_blend;\n"
  "in vec2 v_uv; in vec4 v_rgba;\n"
  "layout(location=0) out vec4 color; layout(location=1) out vec4 inverse_depth;\n"
  "void main(){color=v_rgba*(u_has_tex?texture(u_tex,v_uv):vec4(1.0));\n"
  "if(color.a<=0.0) discard;\n"
  "if(u_fog_color.a>0.5 && !u_viewmodel){\n" FOG_BLEND "}\n"
  "if(u_blend==2) color.rgb=mix(vec3(1.0),color.rgb,color.a);\n"
  "if(u_blend==3) color.rgb=mix(vec3(0.5),color.rgb,color.a);\n"
  "uint d=floatBitsToUint(gl_FragCoord.w);\n"
  "inverse_depth=vec4(uvec4(d,d>>8u,d>>16u,d>>24u)&255u)/255.0;}\n";

#undef FOG_BLEND
#undef FOG_UNIFORMS

static GLuint compile_shader(struct gpu_gl *gl, GLenum kind, const char *source)
{
  GLuint sh = gl->CreateShader(kind);
  GLint success;
  if (!sh)
    return 0;
  gl->ShaderSource(sh, 1, &source, NULL);
  gl->CompileShader(sh);
  gl->GetShaderiv(sh, GL_COMPILE_STATUS, &success);
  if (!success) {
    char message[1024] = "";
    gl->GetShaderInfoLog(sh, sizeof message, NULL, message);
    swat3_log(SWAT3_LOG_WARN, "gpu-world", "%s", message);
    gl->DeleteShader(sh);
    return 0;
  }
  return sh;
}

static int link_world_prog(struct gpu_gl *gl, struct gpu_world_prog *prog,
                           GLuint vs, const char *source)
{
  GLuint fs = compile_shader(gl, GL_FRAGMENT_SHADER, source);
  if (!fs)
    return -1;
  GLuint shader = gl->CreateProgram();
  GLint success = 0;
  if (shader) {
    gl->AttachShader(shader, vs);
    gl->AttachShader(shader, fs);
    gl->LinkProgram(shader);
    gl->GetProgramiv(shader, GL_LINK_STATUS, &success);
    if (!success) {
      char message[1024] = "";
      gl->GetProgramInfoLog(shader, sizeof message, NULL, message);
      swat3_log(SWAT3_LOG_WARN, "gpu-world", "%s", message);
      gl->DeleteProgram(shader);
    }
  }
  gl->DeleteShader(fs);
  if (!success) return -1;
  prog->shader = shader;
#define UNIFORM(name) prog->name = gl->GetUniformLocation(shader, #name)
  UNIFORM(eye); UNIFORM(right); UNIFORM(up); UNIFORM(forward); UNIFORM(scale);
  UNIFORM(flashlight); UNIFORM(size); UNIFORM(diffuse); UNIFORM(lightmap);
  UNIFORM(use_lightmaps); UNIFORM(ndlights);
  UNIFORM(u_fog_color); UNIFORM(u_fog_range);
  prog->fog_active = 0;
  prog->dlight_pos = gl->GetUniformLocation(shader, "dlight_pos[0]");
  prog->dlight_col = gl->GetUniformLocation(shader, "dlight_col[0]");
#undef UNIFORM
  return 0;
}

static int build_program(struct swat3_gpu_world *g)
{
  struct gpu_gl *gl = &g->gl;
  GLuint vs = compile_shader(gl, GL_VERTEX_SHADER, vs_source);
  if (!vs)
    return -1;
  const int failed = link_world_prog(gl, &g->opaque_prog, vs, opaque_fs_source) ||
                     link_world_prog(gl, &g->cutout_prog, vs, cutout_fs_source);
  gl->DeleteShader(vs);
  if (failed && g->opaque_prog.shader) {
    gl->DeleteProgram(g->opaque_prog.shader);
    g->opaque_prog.shader = 0;
  }
  if (failed && g->cutout_prog.shader) {
    gl->DeleteProgram(g->cutout_prog.shader);
    g->cutout_prog.shader = 0;
  }
  return failed ? -1 : 0;
}

static void setup_mesh(struct swat3_gpu_world *g)
{
  struct gpu_gl *gl = &g->gl;
  GLuint vs = compile_shader(gl, GL_VERTEX_SHADER, mesh_vs_source);
  if (!vs)
    return;
  const int linked = link_world_prog(gl, &g->mesh_prog, vs, mesh_fs_source) == 0;
  gl->DeleteShader(vs);
  if (!linked)
    return;
  const GLuint program = g->mesh_prog.shader;
  g->mesh_has_tex = gl->GetUniformLocation(program, "u_has_tex");
  g->mesh_tex = gl->GetUniformLocation(program, "u_tex");
  g->mesh_viewmodel = gl->GetUniformLocation(program, "u_viewmodel");
  g->mesh_blend = gl->GetUniformLocation(program, "u_blend");
  GLint max_size = 0;
  gl->GetIntegerv(GL_MAX_TEXTURE_SIZE, &max_size);
  g->mesh_tex_limit = max_size > 0 ? (unsigned)max_size : 0;
  gl->GenVertexArrays(1, &g->mesh_vao);
  gl->GenBuffers(1, &g->mesh_vbo);
  if (!g->mesh_vao || !g->mesh_vbo || gl->GetError() != GL_NO_ERROR) {
    gl->DeleteProgram(program);
    g->mesh_prog.shader = 0;
    return;
  }
  gl->BindVertexArray(g->mesh_vao);
  gl->BindBuffer(GL_ARRAY_BUFFER, g->mesh_vbo);
#define MESH_ATTR(index, field, count) \
  gl->VertexAttribPointer(index, count, GL_FLOAT, GL_FALSE, sizeof(struct swat3_gpu_mesh_vtx), \
                          (const void *)offsetof(struct swat3_gpu_mesh_vtx, field)); \
  gl->EnableVertexAttribArray(index)
  MESH_ATTR(0, x, 3);
  MESH_ATTR(1, u, 2);
  MESH_ATTR(2, r, 4);
#undef MESH_ATTR
  gl->BindVertexArray(0);
  if (gl->GetError() != GL_NO_ERROR) {
    gl->DeleteProgram(program);
    g->mesh_prog.shader = 0;
  }
}

static void texture_storage(struct gpu_gl *gl, GLuint image,
                             unsigned width, unsigned height, GLenum source_fmt, int filter,
                             const void *pixels)
{
  gl->BindTexture(GL_TEXTURE_2D, image);
  gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
  gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
  gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  gl->TexImage2D(GL_TEXTURE_2D, 0, source_fmt == GL_RGBA ? GPU_RGBA8 : GL_RGB,
                 width, height, 0, source_fmt, GL_UNSIGNED_BYTE, pixels);
}

static int setup_targets(struct swat3_gpu_world *g)
{
  struct gpu_gl *gl = &g->gl;
  gl->GenFramebuffers(1, &g->framebuffer);
  gl->BindFramebuffer(GL_FRAMEBUFFER, g->framebuffer);
  gl->GenTextures(2, g->results);
  const GLenum outputs[] = {GL_COLOR_ATTACHMENT0, GPU_COLOR1};
  for (size_t i = 0; i < 2; i++) {
    texture_storage(gl, g->results[i], g->width, g->height, GL_RGBA, GL_NEAREST, NULL);
    gl->FramebufferTexture2D(GL_FRAMEBUFFER, outputs[i], GL_TEXTURE_2D, g->results[i], 0);
  }
  gl->GenRenderbuffers(1, &g->depth);
  gl->BindRenderbuffer(GL_RENDERBUFFER, g->depth);
  gl->RenderbufferStorage(GL_RENDERBUFFER, GPU_DEPTH24, g->width, g->height);
  gl->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g->depth);
  gl->DrawBuffers(2, outputs);
  gl->Disable(GL_DITHER);
  gl->Enable(GL_DEPTH_TEST);
  gl->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
  gl->Viewport(0, 0, g->width, g->height);
  gl->GenBuffers(1, &g->positions);
  gl->GenBuffers(1, &g->vertices);
  gl->GenBuffers(1, &g->indices);
  return gl->CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE &&
         gl->GetError() == GL_NO_ERROR ? 0 : -1;
}

static int initialize_context(struct swat3_gpu_world *g)
{
  if (load_api(g))
    return -1;
  g->display = g->egl.GetPlatformDisplay(EGL_SURFACELESS, NULL, NULL);
  if (!g->display)
    return -1;
  const int needs_initialization = !g->egl.QueryString(g->display, EGL_VERSION_VALUE);
  if (needs_initialization && !g->egl.Initialize(g->display, NULL, NULL))
    return -1;
  g->owns_display = needs_initialization;
  struct egl_binding saved = binding(&g->egl);
  if (g->egl.QueryAPI() != EGL_OPENGL_ES_API_VALUE)
    return -1;
  egl_handle config = NULL;
  int count = 0;
  const int format[] = {EGL_SURFACE_TYPE_VALUE, EGL_PBUFFER, EGL_RENDERABLE_TYPE_VALUE, EGL_ES3_BIT,
                        EGL_RED, 8, EGL_GREEN, 8, EGL_BLUE, 8, EGL_NONE_VALUE};
  const int context_attributes[] = {EGL_CLIENT_VERSION_VALUE, 3, EGL_NONE_VALUE};
  const int surface_attributes[] = {EGL_WIDTH_VALUE, 1, EGL_HEIGHT_VALUE, 1, EGL_NONE_VALUE};
  if (!g->egl.ChooseConfig(g->display, format, &config, 1, &count) || !count)
    return -1;
  g->context = g->egl.CreateContext(g->display, config, NULL, context_attributes);
  g->surface = g->egl.CreatePbufferSurface(g->display, config, surface_attributes);
  if (!g->context || !g->surface ||
      !g->egl.MakeCurrent(g->display, g->surface, g->surface, g->context))
    return -1;
  const int ready = !build_program(g) && !setup_targets(g);
  if (ready) {
    setup_mesh(g);
    swat3_log(SWAT3_LOG_INFO, "gpu-world", "ES3 world targets ready on %s",
              (const char *)g->gl.GetString(GL_RENDERER));
  }
  return restore_binding(g, saved) && ready ? 0 : -1;
}

struct swat3_gpu_world *swat3_gpu_world_create(unsigned width, unsigned height)
{
  if (!width || !height || width > 4096 || height > 4096)
    return NULL;
  struct swat3_gpu_world *g = calloc(1, sizeof *g);
  if (!g)
    return NULL;
  g->width = width;
  g->height = height;
  const size_t bytes = (size_t)width * height * 4;
  g->rgba = malloc(bytes);
  g->inverse_depth = malloc(bytes);
  if (g->rgba && g->inverse_depth) {
    /* Mesa retains some EGL/driver allocations even after context teardown. */
    swat3_lsan_external_begin();
    const int ready = initialize_context(g) == 0;
    swat3_lsan_external_end();
    if (ready)
      return g;
  }
  swat3_gpu_world_destroy(g);
  return NULL;
}

void swat3_gpu_world_destroy(struct swat3_gpu_world *g)
{
  if (!g) return;
  /* GL objects, including mesh cache textures, belong to the nonshared,
   * unbound context, so DestroyContext
   * releases them without binding or altering caller EGL state. Do not terminate
   * a display that SDL or another renderer may also have initialized. */
  if (g->context) g->egl.DestroyContext(g->display, g->context);
  if (g->surface) g->egl.DestroySurface(g->display, g->surface);
  if (g->owns_display) {
    g->egl.Terminate(g->display);
    if (!g->egl.GetCurrentContext())
      g->egl.ReleaseThread();
  }
  if (g->gl_lib) SDL_UnloadObject(g->gl_lib);
  if (g->egl_lib) SDL_UnloadObject(g->egl_lib);
  free(g->rgba);
  free(g->inverse_depth);
  free(g->mesh_vertices);
  free(g->mesh_batches);
  free(g);
}

struct atlas_tile {
  unsigned x, y, w, h;
  size_t index;
  const void *pixels;
};

struct gpu_vertex {
  struct swat3_vec2 uv;
  float shade[3], lightmap_transform[4];
  int16_t diffuse[4], lightmap[4];
};

struct gpu_face {
  size_t diffuse;
  size_t lightmap; /* zero denotes a face without a lightmap */
  int writes_depth, cutout;
};

static int compare_tiles(const void *left, const void *right)
{
  const struct atlas_tile *a = left, *b = right;
  if (a->h != b->h) return a->h > b->h ? -1 : 1;
  if (a->w != b->w) return a->w > b->w ? -1 : 1;
  return (a->index > b->index) - (a->index < b->index);
}

static int compare_tile_indices(const void *left, const void *right)
{
  const struct atlas_tile *a = left, *b = right;
  return (a->index > b->index) - (a->index < b->index);
}

static unsigned pack_atlas(struct atlas_tile *tiles, size_t count,
                           unsigned width, unsigned limit)
{
  unsigned x = 0, y = 0, row_h = 0;
  for (size_t i = 0; i < count; i++) {
    struct atlas_tile *tile = &tiles[i];
    if (tile->w > width)
      return 0;
    if (tile->w > width - x) {
      x = 0;
      y += row_h;
      row_h = 0;
    }
    if (tile->h > limit - y)
      return 0;
    tile->x = x;
    tile->y = y;
    if (!row_h)
      row_h = tile->h;
    x += tile->w;
  }
  return y + row_h;
}

static int upload_atlas(struct gpu_gl *gl, GLuint texture, struct atlas_tile *tiles,
                        size_t count, int lightmap, unsigned limit)
{
  unsigned width = 1, height = 1;
  if (count) {
    qsort(tiles, count, sizeof *tiles, compare_tiles);
    for (width = 256; width <= limit; width *= 2) {
      height = pack_atlas(tiles, count, width, limit);
      if (height)
        break;
    }
    if (!height)
      return -1;
  }
  const unsigned channels = lightmap ? 3 : 4;
  uint8_t *pixels = calloc((size_t)width * height, channels);
  if (!pixels)
    return -1;
  for (size_t i = 0; i < count; i++) {
    const struct atlas_tile *tile = &tiles[i];
    for (unsigned y = 0; y < tile->h; y++) {
      const size_t row = (size_t)y * tile->w;
      uint8_t *dst = pixels + ((size_t)(tile->y + y) * width + tile->x) * channels;
      if (lightmap) {
        const uint8_t *src = tile->pixels;
        memcpy(dst, src + row * channels, (size_t)tile->w * channels);
      } else {
        const uint32_t *src = tile->pixels;
        for (unsigned x = 0; x < tile->w; x++)
          ((uint32_t *)dst)[x] = SDL_SwapBE32(src[row + x]);
      }
    }
  }
  texture_storage(gl, texture, width, height, lightmap ? GL_RGB : GL_RGBA,
                  lightmap ? GL_LINEAR : GL_NEAREST, pixels);
  free(pixels);
  qsort(tiles, count, sizeof *tiles, compare_tile_indices);
  return gl->GetError() == GL_NO_ERROR ? 0 : -1;
}

static void tile_rect(int16_t out[4], const struct atlas_tile *tile)
{
  out[0] = (int16_t)tile->x;
  out[1] = (int16_t)tile->y;
  out[2] = (int16_t)tile->w;
  out[3] = (int16_t)tile->h;
}

static void make_vertex(struct gpu_vertex *v, const struct swat3_scn *s,
                        const struct swat3_scn_poly *p, uint32_t corner, float shade,
                        const struct atlas_tile *diffuse, const struct atlas_tile *lightmap)
{
  v->uv = s->uvs[corner];
  uint32_t rgb = s->corner_rgba ? s->corner_rgba[corner] : 0xdcdcdcffu;
  for (unsigned k = 0; k < 3; k++) {
    float tint = ((rgb >> (24 - k * 8)) & 255u) * shade * 1.25f;
    v->shade[k] = fminf(255.f, fmaxf(42.f, tint)) / 255.f;
  }
  tile_rect(v->diffuse, diffuse);
  /* A negative X encodes the mirror fallback's legacy cutout mode. */
  if (p->flags & SWAT3_SCN_SURFACE_REFLECTIVE)
    v->diffuse[0] = -1 - v->diffuse[0];
  /* A negative diffuse width tags flowing faces without an extra attribute.
   * Atlas dimensions fit in signed 16-bit integers. */
  if (p->flowing && diffuse->w > 1)
    v->diffuse[2] = -v->diffuse[2];
  if (lightmap) {
    tile_rect(v->lightmap, lightmap);
    v->lightmap_transform[0] = p->tex_w / 16.f;
    v->lightmap_transform[1] = p->tex_h / 16.f;
    v->lightmap_transform[2] = p->u_off / 16.f;
    v->lightmap_transform[3] = p->v_off / 16.f;
  } else {
    memset(v->lightmap, 0, sizeof v->lightmap);
    memset(v->lightmap_transform, 0, sizeof v->lightmap_transform);
  }
}

static int has_nonopaque_texels(const struct swat3_image *texture)
{
  const size_t pixels = (size_t)texture->w * texture->h;
  for (size_t i = 0; i < pixels; i++)
    if ((texture->px[i] & 255u) < 255u)
      return 1;
  return 0;
}

static GLsizei prepare_scene(struct swat3_gpu_world *g, const struct swat3_scn *s,
                             struct swat3_tex_cache *textures)
{
  static const uint32_t white = 0xffffffffu;
  g->has_flowing = 0;
  g->nruns = 0;
  g->flowing_cutouts = 0;
  if (!s->npolys || s->npolys > GPU_INDEX_LIMIT / 3 ||
      !s->polys || !s->verts || !s->uvs || !s->indices || (s->nplanes && !s->planes))
    return 0;

  struct gpu_gl *gl = &g->gl;
  struct atlas_tile *diffuse = calloc(SWAT3_TEX_CACHE_MAX + 1, sizeof *diffuse);
  struct atlas_tile *lightmaps = calloc(s->npolys, sizeof *lightmaps);
  struct gpu_face *faces = calloc(s->npolys, sizeof *faces);
  uint8_t tile_cutout[SWAT3_TEX_CACHE_MAX + 1] = {0};
  size_t ndiffuse = 1, nlightmaps = 0, nvertices = 0, nindices = 0;
  struct swat3_vec3 *positions = NULL;
  struct gpu_vertex *vertices = NULL;
  uint32_t *indices = NULL;
  GLsizei result = 0;
  if (!diffuse || !lightmaps || !faces)
    goto cleanup;
  diffuse[0] = (struct atlas_tile){.w = 1, .h = 1, .pixels = &white};

  for (uint32_t i = 0; i < s->npolys; i++) {
    const struct swat3_scn_poly *p = &s->polys[i];
    if (p->num_verts < 3u)
      continue;
    if (!swat3_bsp_face_drawable(p))
      continue;
    const struct swat3_tex_entry *entry = swat3_tex_cache_world_entry(textures, p->tex_name);
    if (!swat3_bsp_face_writes_depth(p, entry))
      continue;
    const struct swat3_image *tex = entry ? &entry->img : NULL;
    faces[i].writes_depth = 1;
    if (p->first_corner > s->ncorners || p->num_verts > s->ncorners - p->first_corner)
      goto cleanup;
    /* Keep malformed geometry on the CPU path, which rejects non-finite
     * camera vertices and guards its texture lookups. */
    for (uint32_t j = 0; j < p->num_verts; j++) {
      const uint32_t corner = p->first_corner + j;
      const uint32_t index = s->indices[corner];
      if (index >= s->nverts)
        goto cleanup;
      const struct swat3_vec3 pos = s->verts[index];
      const struct swat3_vec2 uv = s->uvs[corner];
      if (!isfinite(pos.x) || !isfinite(pos.y) || !isfinite(pos.z) ||
          !isfinite(uv.u) || !isfinite(uv.v))
        goto cleanup;
    }
    if (p->plane_idx < s->nplanes) {
      const struct swat3_plane *plane = &s->planes[p->plane_idx];
      if (!isfinite(plane->nx) || !isfinite(plane->ny))
        goto cleanup;
    }
    nvertices += p->num_verts;
    nindices += (p->num_verts - 2u) * 3u;
    if (nindices > GPU_INDEX_LIMIT)
      goto cleanup;

    if (tex && tex->px && tex->w && tex->h) {
      size_t index = 1;
      while (index < ndiffuse && diffuse[index].pixels != tex->px)
        index++;
      if (index == ndiffuse) {
        if (ndiffuse > SWAT3_TEX_CACHE_MAX)
          goto cleanup;
        diffuse[index] = (struct atlas_tile){
          .w = tex->w, .h = tex->h, .index = index, .pixels = tex->px
        };
        tile_cutout[index] = has_nonopaque_texels(tex);
        ndiffuse++;
      }
      faces[i].diffuse = index;
      if (p->flowing && tex->w > 1) {
        g->has_flowing = 1;
        g->flowing_cutouts |= tile_cutout[index];
      }
    }
    faces[i].cutout = (p->flags & SWAT3_SCN_SURFACE_REFLECTIVE) ||
                     (faces[i].diffuse && tile_cutout[faces[i].diffuse]);
    if (p->lightmap_rgb && p->lmap_w && p->lmap_h) {
      if (!isfinite(p->u_off) || !isfinite(p->v_off))
        goto cleanup;
      lightmaps[nlightmaps] = (struct atlas_tile){
        .w = p->lmap_w, .h = p->lmap_h, .index = nlightmaps, .pixels = p->lightmap_rgb
      };
      faces[i].lightmap = ++nlightmaps;
    }
  }

  if (!nindices)
    goto cleanup;
  positions = malloc(nvertices * sizeof *positions);
  vertices = malloc(nvertices * sizeof *vertices);
  indices = malloc(nindices * sizeof *indices);
  if (!positions || !vertices || !indices)
    goto cleanup;
  GLint max_texture = 0;
  gl->GetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture);
  if (max_texture < 256)
    goto cleanup;
  unsigned atlas_limit = max_texture > GPU_ATLAS_LIMIT ? GPU_ATLAS_LIMIT : (unsigned)max_texture;
  gl->DeleteTextures(2, g->atlas);
  gl->GenTextures(2, g->atlas);
  if (upload_atlas(gl, g->atlas[0], diffuse, ndiffuse, 0, atlas_limit) ||
      upload_atlas(gl, g->atlas[1], lightmaps, nlightmaps, 1, atlas_limit))
    goto cleanup;

  uint32_t next_vertex = 0;
  uint32_t *triangle = indices;
  for (uint32_t i = 0; i < s->npolys; i++) {
    if (!faces[i].writes_depth)
      continue;
    const struct swat3_scn_poly *p = &s->polys[i];
    if (p->num_verts < 3u)
      continue;
    float shade = 1.05f;
    if (p->plane_idx < s->nplanes) {
      const struct swat3_plane *plane = &s->planes[p->plane_idx];
      shade = 0.82f + 0.25f * fabsf(plane->ny) + 0.12f * fabsf(plane->nx);
    }
    const struct atlas_tile *tex = &diffuse[faces[i].diffuse];
    const struct atlas_tile *lm = faces[i].lightmap ? &lightmaps[faces[i].lightmap - 1] : NULL;
    const uint32_t first = p->first_corner;
    /* Keep face and fan order while sharing the polygon's corner vertices. */
    for (uint32_t j = 0; j < p->num_verts; j++) {
      positions[next_vertex + j] = s->verts[s->indices[first + j]];
      make_vertex(&vertices[next_vertex + j], s, p, first + j, shade, tex, lm);
    }
    for (uint32_t j = 1; j + 1 < p->num_verts; j++) {
      *triangle++ = next_vertex;
      *triangle++ = next_vertex + j;
      *triangle++ = next_vertex + j + 1;
    }
    next_vertex += p->num_verts;
    const GLsizei tri_count = (GLsizei)((p->num_verts - 2u) * 3u);
    const uint8_t is_cutout = faces[i].cutout ? 1u : 0u;
    if (g->nruns > 0 && g->nruns <= GPU_MAX_RUNS &&
        g->runs[g->nruns - 1].cutout == is_cutout) {
      g->runs[g->nruns - 1].count += tri_count;
    } else if (g->nruns < GPU_MAX_RUNS) {
      g->runs[g->nruns++] = (struct gpu_run){
        .first_index = (uint32_t)(triangle - indices) - (uint32_t)tri_count,
        .count = tri_count,
        .cutout = is_cutout
      };
    } else {
      g->nruns = GPU_MAX_RUNS + 1u;
    }
  }
  /* Store positions together for the GPU clipping and binning passes. */
  gl->BindBuffer(GL_ARRAY_BUFFER, g->positions);
  gl->BufferData(GL_ARRAY_BUFFER, nvertices * sizeof *positions, positions, GL_STATIC_DRAW);
  gl->VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof *positions, NULL);
  gl->EnableVertexAttribArray(0);
  gl->BindBuffer(GL_ARRAY_BUFFER, g->vertices);
  gl->BufferData(GL_ARRAY_BUFFER, nvertices * sizeof *vertices, vertices, GL_STATIC_DRAW);
  gl->BindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->indices);
  gl->BufferData(GL_ELEMENT_ARRAY_BUFFER, nindices * sizeof *indices, indices, GL_STATIC_DRAW);
#define ATTRIBUTE(index, field, count, type) \
  gl->VertexAttribPointer(index, count, type, GL_FALSE, sizeof *vertices, \
                          (const void *)offsetof(struct gpu_vertex, field)); \
  gl->EnableVertexAttribArray(index)
  ATTRIBUTE(1, uv, 2, GL_FLOAT);
  ATTRIBUTE(2, shade, 3, GL_FLOAT);
  ATTRIBUTE(3, diffuse, 4, GL_SHORT);
  ATTRIBUTE(4, lightmap, 4, GL_SHORT);
  ATTRIBUTE(5, lightmap_transform, 4, GL_FLOAT);
#undef ATTRIBUTE
  if (gl->GetError() == GL_NO_ERROR)
    result = (GLsizei)nindices;
cleanup:
  free(indices);
  free(vertices);
  free(positions);
  free(faces);
  free(lightmaps);
  free(diffuse);
  return result;
}

static int same_position(struct swat3_vec3 a, struct swat3_vec3 b)
{
  return a.x == b.x && a.y == b.y && a.z == b.z;
}

static int same_camera(const struct swat3_camera_basis *a, const struct swat3_camera_basis *b)
{
  if (!same_position(a->pos, b->pos) || !same_position(a->right, b->right) ||
      !same_position(a->up, b->up) || !same_position(a->fwd, b->fwd) ||
      a->focal_x != b->focal_x || a->focal_y != b->focal_y ||
      a->half_w != b->half_w || a->half_h != b->half_h ||
      a->flashlight_on != b->flashlight_on ||
      a->disable_lightmaps != b->disable_lightmaps ||
      a->fog_enabled != b->fog_enabled ||
      (a->fog_enabled && (a->fog_start != b->fog_start || a->fog_end != b->fog_end ||
                          a->fog_r != b->fog_r || a->fog_g != b->fog_g || a->fog_b != b->fog_b)) ||
      a->ndlights != b->ndlights)
    return 0;
  for (unsigned i = 0; i < a->ndlights && i < SWAT3_MAX_DLIGHTS; i++) {
    const struct swat3_dlight *da = &a->dlights[i], *db = &b->dlights[i];
    if (da->pos.x != db->pos.x || da->pos.y != db->pos.y || da->pos.z != db->pos.z ||
        da->radius != db->radius || da->r != db->r || da->g != db->g || da->b != db->b)
      return 0;
  }
  return 1;
}

static void prepare_packed_readback(struct swat3_gpu_world *g)
{
  g->pack_checked = 1;
  const size_t pixels = (size_t)g->width * g->height;
  /* Small frames already overlap efficiently. Allow up to 1440p (30 MiB
   * packed SSBO) and retain the RGBA byte order of the direct readback. */
  if (pixels < 640u * 360u || pixels > 2560u * 1440u || SDL_BYTEORDER != SDL_LIL_ENDIAN)
    return;

  struct gpu_gl *gl = &g->gl;
  GLint major = 0, minor = 0;
  gl->GetIntegerv(GPU_MAJOR_VERSION, &major);
  gl->GetIntegerv(GPU_MINOR_VERSION, &minor);
  if (major < 3 || (major == 3 && minor == 0))
    return;
#define LOAD_PACK(type, name) do { \
    void *address = SDL_LoadFunction(g->gl_lib, "gl" #name); \
    if (!address) return; \
    memcpy(&gl->name, &address, sizeof gl->name); \
  } while (0);
  GPU_PACK_FUNCTIONS(LOAD_PACK)
#undef LOAD_PACK

  static const char source[] =
    "#version 310 es\n"
    "precision highp float; precision highp int; precision highp sampler2D;\n"
    "layout(local_size_x=8, local_size_y=8) in;\n"
    "uniform sampler2D color_result, depth_result;\n"
    "layout(std430,binding=0) writeonly buffer Packed { uint words[]; };\n"
    "void main(){ivec2 p=ivec2(gl_GlobalInvocationID.xy);\n"
    "ivec2 size=textureSize(color_result,0); if(any(greaterThanEqual(p,size))) return;\n"
    "int offset=p.y*size.x+p.x;\n"
    "words[offset]=packUnorm4x8(texelFetch(color_result,p,0));\n"
    "words[offset+size.x*size.y]=packUnorm4x8(texelFetch(depth_result,p,0));}\n";
  const GLuint shader = compile_shader(gl, GPU_COMPUTE_SHADER, source);
  if (!shader) {
    (void)gl->GetError();
    return;
  }
  const GLuint program = gl->CreateProgram();
  GLint linked = 0;
  if (program) {
    gl->AttachShader(program, shader);
    gl->LinkProgram(program);
    gl->GetProgramiv(program, GL_LINK_STATUS, &linked);
  }
  gl->DeleteShader(shader);
  GLuint buffer = 0;
  if (linked) {
    gl->UseProgram(program);
    gl->Uniform1i(gl->GetUniformLocation(program, "color_result"), 0);
    gl->Uniform1i(gl->GetUniformLocation(program, "depth_result"), 1);
    gl->GenBuffers(1, &buffer);
    if (buffer) {
      gl->BindBuffer(GPU_STORAGE_BUFFER, buffer);
      gl->BufferData(GPU_STORAGE_BUFFER, pixels * 8, NULL, GPU_STREAM_READ);
    }
  }
  if (gl->GetError() == GL_NO_ERROR && buffer) {
    g->pack_shader = program;
    g->pack_buffer = buffer;
    return;
  }
  if (buffer)
    gl->DeleteBuffers(1, &buffer);
  if (program)
    gl->DeleteProgram(program);
}

static void submit_packed_readback(struct swat3_gpu_world *g)
{
  struct gpu_gl *gl = &g->gl;
  gl->BindFramebuffer(GL_FRAMEBUFFER, 0);
  gl->UseProgram(g->pack_shader);
  gl->ActiveTexture(GL_TEXTURE0);
  gl->BindTexture(GL_TEXTURE_2D, g->results[0]);
  gl->ActiveTexture(GL_TEXTURE1);
  gl->BindTexture(GL_TEXTURE_2D, g->results[1]);
  gl->BindBufferBase(GPU_STORAGE_BUFFER, 0, g->pack_buffer);
  gl->DispatchCompute((g->width + 7) / 8, (g->height + 7) / 8, 1);
  /* The CPU map must observe the shader's writes to the storage buffer. */
  gl->MemoryBarrier(GPU_BUFFER_UPDATE_BARRIER);
}

static int read_packed_world(struct swat3_gpu_world *g)
{
  struct gpu_gl *gl = &g->gl;
  const size_t bytes = (size_t)g->width * g->height * 4;
  const uint8_t *mapped = gl->MapBufferRange(GPU_STORAGE_BUFFER, 0, 2 * bytes, GPU_MAP_READ_BIT);
  int copied = 0;
  if (mapped) {
    memcpy(g->rgba, mapped, bytes);
    memcpy(g->inverse_depth, mapped + bytes, bytes);
    copied = gl->UnmapBuffer(GPU_STORAGE_BUFFER);
  }
  gl->BindFramebuffer(GL_FRAMEBUFFER, g->framebuffer);
  if (gl->GetError() == GL_NO_ERROR && copied)
    return 1;

  /* Read both attachments conventionally before publishing this frame. */
  gl->DeleteBuffers(1, &g->pack_buffer);
  gl->DeleteProgram(g->pack_shader);
  g->pack_shader = g->pack_buffer = 0;
  swat3_log(SWAT3_LOG_WARN, "gpu-world", "packed readback failed, using direct reads");
  return 0;
}

static void set_camera_uniforms(struct gpu_gl *gl, struct gpu_world_prog *prog,
                                const struct swat3_camera_basis *camera)
{
  gl->UseProgram(prog->shader);
  gl->Uniform3f(prog->eye, camera->pos.x, camera->pos.y, camera->pos.z);
  gl->Uniform3f(prog->right, camera->right.x, camera->right.y, camera->right.z);
  gl->Uniform3f(prog->up, camera->up.x, camera->up.y, camera->up.z);
  gl->Uniform3f(prog->forward, camera->fwd.x, camera->fwd.y, camera->fwd.z);
  gl->Uniform2f(prog->scale, camera->focal_x / camera->half_w,
                camera->focal_y / camera->half_h);
  const int fog_active = camera->fog_enabled && camera->fog_end > camera->fog_start;
  if (fog_active || prog->fog_active) {
    const GLfloat color[4] = {camera->fog_r, camera->fog_g, camera->fog_b, (GLfloat)fog_active};
    gl->Uniform4fv(prog->u_fog_color, 1, color);
    if (fog_active)
      gl->Uniform2f(prog->u_fog_range, camera->fog_start, camera->fog_end);
    prog->fog_active = fog_active;
  }
}

static void reset_mesh_queue(struct swat3_gpu_world *g)
{
  g->mesh_nverts = 0;
  g->mesh_nbatches = 0;
}

void swat3_gpu_world_begin_dynamic(struct swat3_gpu_world *g)
{
  if (g) {
    reset_mesh_queue(g);
    g->mesh_tri_count = 0;
  }
}

int swat3_gpu_world_queue_tris(struct swat3_gpu_world *g,
                              const struct swat3_gpu_mesh_vtx *verts, size_t nverts,
                              const struct swat3_image *tex, int blend_mode,
                              int depth_write, int is_viewmodel)
{
  if (!g || g->unavailable || !g->mesh_prog.shader || !verts || nverts < 3 || nverts % 3 ||
      nverts > GPU_MESH_VERT_LIMIT - g->mesh_nverts || g->mesh_nbatches == GPU_MESH_BATCH_LIMIT)
    return -1;

  const size_t needed = g->mesh_nverts + nverts;
  if (needed > g->mesh_vert_cap) {
    size_t cap = g->mesh_vert_cap ? g->mesh_vert_cap : 256;
    while (cap < needed)
      cap *= 2;
    struct swat3_gpu_mesh_vtx *storage = realloc(g->mesh_vertices, cap * sizeof *storage);
    if (!storage)
      return -1;
    g->mesh_vertices = storage;
    g->mesh_vert_cap = cap;
  }
  if (g->mesh_nbatches == g->mesh_batch_cap) {
    const size_t cap = g->mesh_batch_cap ? 2 * g->mesh_batch_cap : 16;
    struct gpu_mesh_batch *storage = realloc(g->mesh_batches, cap * sizeof *storage);
    if (!storage)
      return -1;
    g->mesh_batches = storage;
    g->mesh_batch_cap = cap;
  }
  memcpy(g->mesh_vertices + g->mesh_nverts, verts, nverts * sizeof *verts);
  g->mesh_batches[g->mesh_nbatches++] = (struct gpu_mesh_batch){
    tex, g->mesh_nverts, nverts, blend_mode, depth_write, is_viewmodel
  };
  g->mesh_nverts = needed;
  return 0;
}

static void rgba_bytes(uint8_t *dst, const uint32_t *src, size_t count)
{
  for (size_t i = 0; i < count; i++) {
    const uint32_t pixel = src[i];
    dst[4 * i] = (uint8_t)(pixel >> 24);
    dst[4 * i + 1] = (uint8_t)(pixel >> 16);
    dst[4 * i + 2] = (uint8_t)(pixel >> 8);
    dst[4 * i + 3] = (uint8_t)pixel;
  }
}

static int bind_mesh_texture(struct swat3_gpu_world *g, const struct swat3_image *image)
{
  struct gpu_gl *gl = &g->gl;
  gl->Uniform1i(g->mesh_has_tex, image != NULL);
  if (!image)
    return 0;
  if (!image->px || !image->w || !image->h ||
      image->w > g->mesh_tex_limit || image->h > g->mesh_tex_limit ||
      image->w > SIZE_MAX / 4 / image->h)
    return -1;

  /* Image storage may change or be recycled between flushes. */
  const size_t count = (size_t)image->w * image->h;
  uint64_t hash = UINT64_C(14695981039346656037);
  for (size_t i = 0; i < count; i++)
    hash = (hash ^ image->px[i]) * UINT64_C(1099511628211);

  const uintptr_t key = (uintptr_t)image;
  struct gpu_mesh_texture *entry = &g->mesh_textures[0];
  for (size_t i = 0; i < GPU_MESH_TEXTURES; i++) {
    struct gpu_mesh_texture *candidate = &g->mesh_textures[i];
    if (candidate->used && candidate->image == key &&
        candidate->width == image->w && candidate->height == image->h) {
      if (candidate->hash == hash) {
        candidate->used = ++g->mesh_texture_clock;
        gl->BindTexture(GL_TEXTURE_2D, candidate->id);
        return 0;
      }
      entry = candidate;
      break;
    }
    if (candidate->used < entry->used)
      entry = candidate;
  }

  uint8_t *pixels = malloc(count * 4);
  if (!pixels)
    return -1;
  rgba_bytes(pixels, image->px, count);
  if (!entry->id)
    gl->GenTextures(1, &entry->id);
  entry->used = 0;
  if (entry->id)
    texture_storage(gl, entry->id, image->w, image->h, GL_RGBA, GL_LINEAR, pixels);
  free(pixels);
  if (gl->GetError() != GL_NO_ERROR || !entry->id)
    return -1;
  *entry = (struct gpu_mesh_texture){
    key, image->w, image->h, hash, ++g->mesh_texture_clock, entry->id
  };
  return 0;
}

static int draw_mesh_batch(struct swat3_gpu_world *g, const struct gpu_mesh_batch *batch)
{
  struct gpu_gl *gl = &g->gl;
  if (bind_mesh_texture(g, batch->texture) != 0)
    return -1;
  gl->DepthMask(batch->depth_write ? GL_TRUE : GL_FALSE);
  gl->Uniform1i(g->mesh_blend, batch->blend);
  if (batch->blend == SWAT3_GPU_BLEND_OPAQUE) {
    gl->Disable(GL_BLEND);
  } else {
    gl->Enable(GL_BLEND);
    switch (batch->blend) {
    case SWAT3_GPU_BLEND_ADDITIVE: gl->BlendFunc(GL_SRC_ALPHA, GL_ONE); break;
    case SWAT3_GPU_BLEND_MULTIPLY: gl->BlendFunc(GL_DST_COLOR, GL_ZERO); break;
    case SWAT3_GPU_BLEND_MODULATE2X: gl->BlendFunc(GL_DST_COLOR, GL_SRC_COLOR); break;
    default: gl->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); break;
    }
  }
  gl->DrawArrays(GL_TRIANGLES, (GLint)batch->first, (GLsizei)batch->count);
  return 0;
}

int swat3_gpu_world_flush_dynamic(struct swat3_gpu_world *g, struct swat3_canvas *canvas,
                                  const struct swat3_camera_basis *camera)
{
  if (!g || !g->mesh_nbatches)
    return 0;
  const size_t count = g->mesh_nbatches;
  const size_t nverts = g->mesh_nverts;
  reset_mesh_queue(g);
  if (g->unavailable || !canvas || !canvas->fb || !camera ||
      canvas->w != g->width || canvas->h != g->height)
    return -1;

  const struct egl_binding previous = binding(&g->egl);
  if (!g->egl.MakeCurrent(g->display, g->surface, g->surface, g->context))
    return -1;

  struct gpu_gl *gl = &g->gl;
  swat3_lsan_external_begin();
  gl->BindFramebuffer(GL_FRAMEBUFFER, g->framebuffer);
  const GLenum outputs[] = {GL_COLOR_ATTACHMENT0, GPU_COLOR1};
  gl->DrawBuffers(1, outputs);
  gl->DepthMask(GL_TRUE);
  if (!g->view_valid || !same_camera(&g->last_view, camera))
    gl->Clear(GL_DEPTH_BUFFER_BIT);
  /* Seed the blend destination with the composited canvas in GL row order. */
  g->view_valid = 0;
  const size_t stride = g->width;
  for (unsigned y = 0; y < g->height; y++)
    rgba_bytes(g->rgba + 4 * y * stride, canvas->fb + (g->height - 1 - y) * stride, stride);
  gl->ActiveTexture(GL_TEXTURE0);
  gl->BindTexture(GL_TEXTURE_2D, g->results[0]);
  gl->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, g->width, g->height,
                    GL_RGBA, GL_UNSIGNED_BYTE, g->rgba);
  gl->BindTexture(GL_TEXTURE_2D, 0);
  set_camera_uniforms(gl, &g->mesh_prog, camera);
  gl->Uniform1i(g->mesh_tex, 0);
  gl->BindVertexArray(g->mesh_vao);
  gl->BindBuffer(GL_ARRAY_BUFFER, g->mesh_vbo);
  gl->BufferData(GL_ARRAY_BUFFER, nverts * sizeof *g->mesh_vertices, g->mesh_vertices, GL_STREAM_DRAW);

  int ok = 1;
  for (int pass = 0; pass < 3 && ok; pass++) {
    gl->Uniform1i(g->mesh_viewmodel, pass == 2);
    if (pass == 2) {
      gl->DepthMask(GL_TRUE);
      gl->Clear(GL_DEPTH_BUFFER_BIT);
    }
    for (size_t i = 0; i < count && ok; i++) {
      const struct gpu_mesh_batch *batch = &g->mesh_batches[i];
      const int batch_pass = batch->viewmodel ? 2 : (batch->blend != SWAT3_GPU_BLEND_OPAQUE);
      if (batch_pass == pass)
        ok = draw_mesh_batch(g, batch) == 0;
    }
  }
  gl->Disable(GL_BLEND);
  gl->DepthMask(GL_TRUE);
  gl->BindVertexArray(0);
  gl->DrawBuffers(2, outputs);
  if (ok) {
    gl->ReadBuffer(GL_COLOR_ATTACHMENT0);
    gl->ReadPixels(0, 0, g->width, g->height, GL_RGBA, GL_UNSIGNED_BYTE, g->rgba);
  }
  ok = (gl->GetError() == GL_NO_ERROR) && ok;
  swat3_lsan_external_end();
  if (!restore_binding(g, previous)) {
    g->unavailable = 1;
    return -1;
  }
  if (!ok)
    return -1;

  for (unsigned y = 0; y < g->height; y++) {
    const uint8_t *src = g->rgba + 4 * (g->height - 1 - y) * stride;
    uint32_t *dst = canvas->fb + y * stride;
    for (unsigned x = 0; x < g->width; x++, src += 4)
      dst[x] = (uint32_t)src[0] << 24 | (uint32_t)src[1] << 16 | (uint32_t)src[2] << 8 | src[3];
  }
  g->mesh_tri_count += nverts / 3;
  return 0;
}

uint64_t swat3_gpu_world_dynamic_tri_count(const struct swat3_gpu_world *g)
{
  return g ? g->mesh_tri_count : 0;
}

static void set_world_uniforms(struct gpu_gl *gl, struct gpu_world_prog *prog,
                               const struct swat3_gpu_world *g,
                               const struct swat3_camera_basis *camera, float flow_phase)
{
  set_camera_uniforms(gl, prog, camera);
  gl->Uniform3f(prog->size, (float)g->width, (float)g->height, flow_phase);
  gl->Uniform1i(prog->flashlight, camera->flashlight_on);
  gl->Uniform1i(prog->use_lightmaps, camera->disable_lightmaps ? 0 : 1);
  const unsigned ndl = camera->ndlights <= SWAT3_MAX_DLIGHTS ? camera->ndlights : SWAT3_MAX_DLIGHTS;
  gl->Uniform1i(prog->ndlights, (GLint)ndl);
  if (ndl > 0) {
    float dl_pos[SWAT3_MAX_DLIGHTS * 4] = {0};
    float dl_col[SWAT3_MAX_DLIGHTS * 4] = {0};
    for (unsigned i = 0; i < ndl; i++) {
      dl_pos[i * 4 + 0] = camera->dlights[i].pos.x;
      dl_pos[i * 4 + 1] = camera->dlights[i].pos.y;
      dl_pos[i * 4 + 2] = camera->dlights[i].pos.z;
      dl_pos[i * 4 + 3] = camera->dlights[i].radius;
      dl_col[i * 4 + 0] = camera->dlights[i].r;
      dl_col[i * 4 + 1] = camera->dlights[i].g;
      dl_col[i * 4 + 2] = camera->dlights[i].b;
      dl_col[i * 4 + 3] = 1.0f;
    }
    gl->Uniform4fv(prog->dlight_pos, (GLsizei)ndl, dl_pos);
    gl->Uniform4fv(prog->dlight_col, (GLsizei)ndl, dl_col);
  }
  gl->Uniform1i(prog->diffuse, 0);
  gl->Uniform1i(prog->lightmap, 1);
}

static int render_world(struct swat3_gpu_world *g, uint64_t revision,
                        const struct swat3_camera_basis *camera, const struct swat3_scn *scene,
                        struct swat3_tex_cache *textures, float flow_phase,
                        void (*cpu_pass)(void *), void *cpu_data)
{
  g->view_valid = 0;
  const struct egl_binding previous = binding(&g->egl);
  if (!g->egl.MakeCurrent(g->display, g->surface, g->surface, g->context))
    return -1;

  if (g->scene != scene || g->revision != revision) {
    g->scene = scene;
    g->revision = revision;
    const uint64_t start = SDL_GetPerformanceCounter();
    g->nindices = prepare_scene(g, scene, textures);
    if (g->nindices) {
      const double ms = 1000. * (SDL_GetPerformanceCounter() - start) / SDL_GetPerformanceFrequency();
      swat3_log(SWAT3_LOG_INFO, "gpu-world", "uploaded %d indexed world triangles in %.1f ms", g->nindices / 3, ms);
    } else {
      swat3_log(SWAT3_LOG_WARN, "gpu-world", "scene unavailable in ES3, using CPU");
    }
  }
  const int profiling = g->profile.enabled;
  uint64_t submit = 0, queued = 0, read = 0, color = 0, depth = 0, done = 0;
  int drawn = 0, packed = 0;
  if (g->nindices) {
    struct gpu_gl *gl = &g->gl;
    swat3_lsan_external_begin();
    if (!g->pack_checked)
      prepare_packed_readback(g);
    gl->ActiveTexture(GL_TEXTURE0);
    gl->BindTexture(GL_TEXTURE_2D, g->atlas[0]);
    gl->ActiveTexture(GL_TEXTURE1);
    gl->BindTexture(GL_TEXTURE_2D, g->atlas[1]);
    gl->ClearColor(0, 0, 0, 0);
    gl->Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (profiling) submit = SDL_GetPerformanceCounter();
    if (g->nruns > 0 && g->nruns <= GPU_MAX_RUNS) {
      int has_opaque = 0, has_cutout = 0;
      for (unsigned r = 0; r < g->nruns; r++) {
        if (g->runs[r].cutout) has_cutout = 1;
        else has_opaque = 1;
      }
      GLuint active_prog = 0;
      if (has_opaque) {
        set_world_uniforms(gl, &g->opaque_prog, g, camera, flow_phase);
        active_prog = g->opaque_prog.shader;
      }
      if (has_cutout) {
        set_world_uniforms(gl, &g->cutout_prog, g, camera, flow_phase);
        active_prog = g->cutout_prog.shader;
      }
      for (unsigned r = 0; r < g->nruns; r++) {
        const GLuint want = g->runs[r].cutout ? g->cutout_prog.shader : g->opaque_prog.shader;
        if (want != active_prog) {
          gl->UseProgram(want);
          active_prog = want;
        }
        gl->DrawElements(GL_TRIANGLES, g->runs[r].count, GL_UNSIGNED_INT,
                         (const void *)((uintptr_t)g->runs[r].first_index * sizeof(uint32_t)));
      }
    } else {
      set_world_uniforms(gl, &g->cutout_prog, g, camera, flow_phase);
      gl->DrawElements(GL_TRIANGLES, g->nindices, GL_UNSIGNED_INT, NULL);
    }
    const int use_pack = g->pack_shader != 0;
    const int draw_ok = !use_pack || gl->GetError() == GL_NO_ERROR;
    if (use_pack && draw_ok)
      submit_packed_readback(g);
    if (cpu_pass)
      gl->Flush();
    if (profiling) queued = SDL_GetPerformanceCounter();
    if (cpu_pass) {
      swat3_lsan_external_end();
      cpu_pass(cpu_data);
      swat3_lsan_external_begin();
    }
    if (draw_ok) {
      if (profiling) read = cpu_pass ? SDL_GetPerformanceCounter() : queued;
      packed = use_pack && read_packed_world(g);
      if (!packed) {
        if (profiling) color = use_pack ? SDL_GetPerformanceCounter() : read;
        gl->ReadBuffer(GL_COLOR_ATTACHMENT0);
        gl->ReadPixels(0, 0, g->width, g->height, GL_RGBA, GL_UNSIGNED_BYTE, g->rgba);
        if (profiling) depth = SDL_GetPerformanceCounter();
        gl->ReadBuffer(GPU_COLOR1);
        gl->ReadPixels(0, 0, g->width, g->height, GL_RGBA, GL_UNSIGNED_BYTE, g->inverse_depth);
      }
      if (profiling) done = SDL_GetPerformanceCounter();
      drawn = gl->GetError() == GL_NO_ERROR;
    }
    swat3_lsan_external_end();
    if (!drawn) {
      g->nindices = 0;
      swat3_log(SWAT3_LOG_WARN, "gpu-world", "ES3 draw failed, using CPU");
    }
  }
  if (!restore_binding(g, previous)) {
    g->unavailable = 1;
    return -1;
  }
  if (!drawn)
    return -1;
  g->render_count++;
  if (profiling) {
    g->profile.frames++;
    g->profile.submit += queued - submit;
    if (packed) {
      g->profile.packed_frames++;
      g->profile.packed_wait += done - read;
    } else {
      g->profile.color += depth - color;
      g->profile.depth += done - depth;
    }
  }
  g->last_view = *camera;
  g->last_flow_phase = flow_phase;
  g->view_valid = 1;
  return 0;
}

/* The depth-tested target uses alpha zero for empty pixels, full alpha for
 * static surfaces and intermediate alpha for flowing surfaces. Composite
 * every covered pixel back as opaque so the marker stays internal. */
static int frame_contains_flow(const struct swat3_gpu_world *g)
{
  const size_t pixels = (size_t)g->width * g->height;
  size_t i = 0;
#if defined(SWAT3_GPU_NEON)
  const uint8x16_t empty = vdupq_n_u8(0), opaque = vdupq_n_u8(255);
  for (; i + 16 <= pixels; i += 16) {
    const uint8x16_t alpha = vld4q_u8(g->rgba + 4 * i).val[3];
    if (!vminvq_u8(vorrq_u8(vceqq_u8(alpha, empty), vceqq_u8(alpha, opaque))))
      return 1;
  }
#endif
  for (; i < pixels; i++) {
    const uint8_t alpha = g->rgba[4 * i + 3];
    if (alpha && alpha != 255)
      return 1;
  }
  return 0;
}

int swat3_gpu_world_draw_interleaved(struct swat3_gpu_world *g, uint64_t revision,
                                    struct swat3_canvas *canvas, const struct swat3_camera_basis *camera,
                                    const struct swat3_scn *scene, struct swat3_tex_cache *textures,
                                     void (*cpu_pass)(void *), void *cpu_data)
{
  if (!g || g->unavailable || !scene || !camera || !canvas || !canvas->fb || !canvas->zb ||
      canvas->w != g->width || canvas->h != g->height)
    return -1;
  const int same_scene = g->scene == scene && g->revision == revision;
  if (same_scene && !g->nindices)
    return -1;
  const int same_view = same_scene && g->view_valid && same_camera(&g->last_view, camera);
  const float flow_phase = same_scene && !g->has_flowing
                           ? 0.f : swat3_world_flow_phase_f(scene, canvas->scene_tick, canvas->scene_flow_frac);
  int compare_depth = 0;
  if (!same_view || (g->view_has_flowing && g->last_flow_phase != flow_phase)) {
    if (render_world(g, revision, camera, scene, textures, flow_phase, cpu_pass, cpu_data) != 0)
      return -1;
    /* The GPU world originally drew first, so it wins equal-depth ties. */
    compare_depth = cpu_pass != NULL;
    /* Opaque animation cannot uncover a hidden surface. A cutout can, so
     * views of scenes with animated cutouts always follow phase changes. */
    if (!same_view)
      g->view_has_flowing = g->has_flowing && (g->flowing_cutouts || frame_contains_flow(g));
  }

  for (unsigned y = 0; y < g->height; y++) {
    size_t dst = (size_t)y * g->width;
    size_t src = (size_t)(g->height - 1 - y) * g->width * 4;
    unsigned x = 0;
#if defined(SWAT3_GPU_NEON)
    /* RGBA bytes become canvas words. Float depth bits need no byte swap
     * on little-endian ARM, and uncovered pixels retain the backdrop. */
    for (; x + 4 <= g->width; x += 4, dst += 4, src += 16) {
      const uint32x4_t color = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(&g->rgba[src])));
      const uint32x4_t alpha = vdupq_n_u32(255);
      uint32x4_t mask = vtstq_u32(color, alpha);
      const float32x4_t depth = vreinterpretq_f32_u8(vld1q_u8(&g->inverse_depth[src]));
      if (compare_depth)
        mask = vandq_u32(mask, vcgeq_f32(depth, vld1q_f32(&canvas->zb[dst])));
      vst1q_u32(&canvas->fb[dst], vbslq_u32(mask, vorrq_u32(color, alpha), vld1q_u32(&canvas->fb[dst])));
      vst1q_f32(&canvas->zb[dst], vbslq_f32(mask, depth, vld1q_f32(&canvas->zb[dst])));
    }
#elif defined(__SSSE3__)
    const __m128i bswap_mask = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4,
                                              11, 10, 9, 8, 15, 14, 13, 12);
    const __m128i alpha_mask = _mm_set1_epi32(255);
    const __m128i zero = _mm_setzero_si128();
    const __m128i all_ones = _mm_set1_epi32(-1);
    for (; x + 4 <= g->width; x += 4, dst += 4, src += 16) {
      const __m128i raw = _mm_loadu_si128((const __m128i *)&g->rgba[src]);
      const __m128i color = _mm_shuffle_epi8(raw, bswap_mask);
      __m128i mask = _mm_andnot_si128(_mm_cmpeq_epi32(_mm_and_si128(color, alpha_mask), zero), all_ones);
      const __m128 depth = _mm_loadu_ps((const float *)&g->inverse_depth[src]);
      const __m128 old_depth = _mm_loadu_ps(&canvas->zb[dst]);
      if (compare_depth)
        mask = _mm_and_si128(mask, _mm_castps_si128(_mm_cmpge_ps(depth, old_depth)));
      const __m128i old_color = _mm_loadu_si128((const __m128i *)&canvas->fb[dst]);
      const __m128i new_color = _mm_or_si128(color, alpha_mask);
      _mm_storeu_si128((__m128i *)&canvas->fb[dst],
                       _mm_or_si128(_mm_and_si128(mask, new_color), _mm_andnot_si128(mask, old_color)));
      _mm_storeu_ps(&canvas->zb[dst], _mm_castsi128_ps(_mm_or_si128(
          _mm_and_si128(mask, _mm_castps_si128(depth)), _mm_andnot_si128(mask, _mm_castps_si128(old_depth)))));
    }
#endif
    for (; x < g->width; x++, dst++, src += 4) {
#if SDL_BYTEORDER == SDL_LIL_ENDIAN
      uint32_t rgba_le;
      memcpy(&rgba_le, &g->rgba[src], sizeof rgba_le);
      if ((rgba_le & 0xff000000u) == 0u)
        continue;
      float inverse_depth;
      memcpy(&inverse_depth, &g->inverse_depth[src], sizeof inverse_depth);
      if (compare_depth && inverse_depth < canvas->zb[dst])
        continue;
      canvas->zb[dst] = inverse_depth;
      canvas->fb[dst] = __builtin_bswap32(rgba_le) | 255u;
#else
      const uint8_t *color = &g->rgba[src];
      if (!color[3])
        continue;
      const uint8_t *depth = &g->inverse_depth[src];
      const uint32_t raw_depth = depth[0] | (uint32_t)depth[1] << 8 |
                                 (uint32_t)depth[2] << 16 | (uint32_t)depth[3] << 24;
      float inverse_depth;
      memcpy(&inverse_depth, &raw_depth, sizeof raw_depth);
      if (compare_depth && inverse_depth < canvas->zb[dst])
        continue;
      canvas->zb[dst] = inverse_depth;
      canvas->fb[dst] = (uint32_t)color[0] << 24 | (uint32_t)color[1] << 16 |
                        (uint32_t)color[2] << 8 | 255u;
#endif
    }
  }
  return 0;
}

uint64_t swat3_gpu_world_render_count(const struct swat3_gpu_world *g)
{
  return g ? g->render_count : 0;
}

void swat3_gpu_world_enable_profiling(struct swat3_gpu_world *world)
{
  if (world)
    world->profile.enabled = 1;
}

struct swat3_gpu_world_timings swat3_gpu_world_get_timings(const struct swat3_gpu_world *world)
{
  if (!world || !world->profile.frames)
    return (struct swat3_gpu_world_timings){0};
  const double ms = 1000.0 / SDL_GetPerformanceFrequency();
  const uint64_t packed_frames = world->profile.packed_frames;
  const uint64_t direct_frames = world->profile.frames - packed_frames;
  return (struct swat3_gpu_world_timings){
    .frames = world->profile.frames,
    .packed_frames = packed_frames,
    .submit_ms = world->profile.submit * ms / world->profile.frames,
    .color_wait_ms = direct_frames ? world->profile.color * ms / direct_frames : 0,
    .depth_read_ms = direct_frames ? world->profile.depth * ms / direct_frames : 0,
    .packed_wait_ms = packed_frames ? world->profile.packed_wait * ms / packed_frames : 0,
  };
}

#else
void swat3_gpu_world_begin_dynamic(struct swat3_gpu_world *world)
{
  (void)world;
}

int swat3_gpu_world_queue_tris(struct swat3_gpu_world *world,
                              const struct swat3_gpu_mesh_vtx *verts, size_t nverts,
                              const struct swat3_image *tex, int blend_mode,
                              int depth_write, int is_viewmodel)
{
  (void)world;
  (void)verts;
  (void)nverts;
  (void)tex;
  (void)blend_mode;
  (void)depth_write;
  (void)is_viewmodel;
  return -1;
}

int swat3_gpu_world_flush_dynamic(struct swat3_gpu_world *world, struct swat3_canvas *canvas,
                                  const struct swat3_camera_basis *camera)
{
  (void)world;
  (void)canvas;
  (void)camera;
  return 0;
}

uint64_t swat3_gpu_world_dynamic_tri_count(const struct swat3_gpu_world *world)
{
  (void)world;
  return 0;
}

struct swat3_gpu_world *swat3_gpu_world_create(unsigned width, unsigned height)
{
  (void)width;
  (void)height;
  return NULL;
}

void swat3_gpu_world_destroy(struct swat3_gpu_world *world)
{
  (void)world;
}

int swat3_gpu_world_draw_interleaved(struct swat3_gpu_world *world, uint64_t revision,
                                    struct swat3_canvas *canvas, const struct swat3_camera_basis *camera,
                                    const struct swat3_scn *scene, struct swat3_tex_cache *textures,
                                     void (*cpu_pass)(void *), void *cpu_data)
{
  (void)cpu_pass;
  (void)cpu_data;
  (void)world;
  (void)revision;
  (void)canvas;
  (void)camera;
  (void)scene;
  (void)textures;
  return -1;
}

uint64_t swat3_gpu_world_render_count(const struct swat3_gpu_world *world)
{
  (void)world;
  return 0;
}

void swat3_gpu_world_enable_profiling(struct swat3_gpu_world *world)
{
  (void)world;
}

struct swat3_gpu_world_timings swat3_gpu_world_get_timings(const struct swat3_gpu_world *world)
{
  (void)world;
  return (struct swat3_gpu_world_timings){0};
}
#endif

int swat3_gpu_world_draw(struct swat3_gpu_world *world, uint64_t revision,
                         struct swat3_canvas *canvas, const struct swat3_camera_basis *camera,
                         const struct swat3_scn *scene, struct swat3_tex_cache *textures)
{
  return swat3_gpu_world_draw_interleaved(world, revision, canvas, camera, scene, textures, NULL, NULL);
}
