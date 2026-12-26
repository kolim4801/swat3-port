/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "render/gpu_world.h"

#if defined(__linux__)
#include <SDL2/SDL.h>
#define SDL_USE_BUILTIN_OPENGL_DEFINITIONS
#include <SDL2/SDL_opengles2.h>
#include <float.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdatomic.h>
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

#define GPU_WARN_ONCE(...) do { static atomic_flag warned = ATOMIC_FLAG_INIT; if (!atomic_flag_test_and_set(&warned)) { swat3_log(SWAT3_LOG_WARN, "gpu-world", __VA_ARGS__); } } while (0)

/* SDL provides the ES2 ABI declarations. Declare the additional ES3 entry
 * points locally so builds need only the SDL headers. */
typedef void (*draw_buffers_fn)(GLsizei, const GLenum *);
typedef void (*read_buffer_fn)(GLenum);
typedef void (*clear_buffer_fv_fn)(GLenum, GLint, const GLfloat *);
typedef void (*dispatch_compute_fn)(GLuint, GLuint, GLuint);
typedef void (*bind_buffer_base_fn)(GLenum, GLuint, GLuint);
typedef void (*memory_barrier_fn)(GLbitfield);
typedef void *(*map_buffer_range_fn)(GLenum, GLintptr, GLsizeiptr, GLbitfield);
typedef GLboolean (*unmap_buffer_fn)(GLenum);
typedef void (*gen_vertex_arrays_fn)(GLsizei, GLuint *);
typedef void (*delete_vertex_arrays_fn)(GLsizei, const GLuint *);
typedef void (*bind_vertex_array_fn)(GLuint);
typedef void (*invalidate_framebuffer_fn)(GLenum, GLsizei, const GLenum *);
enum {
  GPU_COLOR1 = 0x8ce1, GPU_RGBA8 = 0x8058, GPU_DEPTH24 = 0x81a6,
  GPU_MAJOR_VERSION = 0x821b, GPU_MINOR_VERSION = 0x821c, GPU_COMPUTE_SHADER = 0x91b9,
  GPU_STORAGE_BUFFER = 0x90d2, GPU_STREAM_READ = 0x88e1,
  GPU_BUFFER_UPDATE_BARRIER = 0x0200, GPU_MAP_READ_BIT = 0x0001,
  GPU_DRAW_FRAMEBUFFER = 0x8ca9, GPU_READ_FRAMEBUFFER = 0x8ca8,
  GPU_READ_FRAMEBUFFER_BINDING = 0x8caa,
  GPU_VERTEX_ARRAY_BINDING = 0x85b5,
  GPU_TEXTURE_COMPARE_MODE = 0x884c, GPU_DEPTH_BUFFER = 0x1801, GPU_SHADOW_SIZE = 128,
  GPU_MESH_VERT_LIMIT = 262144, GPU_MESH_BATCH_LIMIT = 16384,
  GPU_MESH_TEXTURES = 512
};

#define GL_FUNCTIONS(X) \
 X(PFNGLGETERRORPROC, GetError) X(PFNGLGETSTRINGPROC, GetString) \
 X(PFNGLGETINTEGERVPROC, GetIntegerv) X(PFNGLGETBOOLEANVPROC, GetBooleanv) X(PFNGLISENABLEDPROC, IsEnabled) \
 X(PFNGLGENFRAMEBUFFERSPROC, GenFramebuffers) X(PFNGLBINDFRAMEBUFFERPROC, BindFramebuffer) \
 X(PFNGLDELETEFRAMEBUFFERSPROC, DeleteFramebuffers) \
 X(PFNGLFRAMEBUFFERTEXTURE2DPROC, FramebufferTexture2D) X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, CheckFramebufferStatus) \
 X(PFNGLGENRENDERBUFFERSPROC, GenRenderbuffers) X(PFNGLBINDRENDERBUFFERPROC, BindRenderbuffer) \
 X(PFNGLDELETERENDERBUFFERSPROC, DeleteRenderbuffers) \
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
 X(PFNGLUNIFORM2FPROC, Uniform2f) X(PFNGLUNIFORM2IPROC, Uniform2i) \
 X(PFNGLUNIFORM1IPROC, Uniform1i) X(PFNGLUNIFORM1FPROC, Uniform1f) \
 X(PFNGLGENBUFFERSPROC, GenBuffers) X(PFNGLDELETEBUFFERSPROC, DeleteBuffers) X(PFNGLBINDBUFFERPROC, BindBuffer) \
 X(PFNGLBUFFERDATAPROC, BufferData) X(PFNGLBUFFERSUBDATAPROC, BufferSubData) X(PFNGLVERTEXATTRIBPOINTERPROC, VertexAttribPointer) \
 X(PFNGLENABLEVERTEXATTRIBARRAYPROC, EnableVertexAttribArray) \
 X(gen_vertex_arrays_fn, GenVertexArrays) X(delete_vertex_arrays_fn, DeleteVertexArrays) X(bind_vertex_array_fn, BindVertexArray) \
 X(PFNGLDEPTHMASKPROC, DepthMask) X(PFNGLDEPTHFUNCPROC, DepthFunc) X(PFNGLBLENDFUNCPROC, BlendFunc) X(PFNGLDRAWARRAYSPROC, DrawArrays) \
 X(PFNGLSCISSORPROC, Scissor) X(PFNGLVIEWPORTPROC, Viewport) X(PFNGLENABLEPROC, Enable) X(PFNGLDISABLEPROC, Disable) \
 X(PFNGLCOLORMASKPROC, ColorMask) X(clear_buffer_fv_fn, ClearBufferfv) \
 X(PFNGLCULLFACEPROC, CullFace) X(PFNGLFRONTFACEPROC, FrontFace) \
 X(PFNGLFLUSHPROC, Flush) X(PFNGLCLEARCOLORPROC, ClearColor) X(PFNGLCLEARPROC, Clear) X(PFNGLDRAWELEMENTSPROC, DrawElements) \
 X(draw_buffers_fn, DrawBuffers) X(read_buffer_fn, ReadBuffer) X(PFNGLREADPIXELSPROC, ReadPixels)

#define GPU_PACK_FUNCTIONS(X) \
 X(dispatch_compute_fn, DispatchCompute) X(bind_buffer_base_fn, BindBufferBase) \
 X(memory_barrier_fn, MemoryBarrier) X(map_buffer_range_fn, MapBufferRange) X(unmap_buffer_fn, UnmapBuffer)

struct gpu_gl {
  PFNGLGENERATEMIPMAPPROC GenerateMipmap;
  invalidate_framebuffer_fn InvalidateFramebuffer;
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

enum {
  GPU_ATLAS_LIMIT = 8192, GPU_INDEX_LIMIT = 3600000, GPU_MAX_RUNS = 300,
  GPU_MAX_PORTAL_CELLS = 128,
  GPU_WORLD_GRID = 4, GPU_WORLD_CHUNKS = GPU_WORLD_GRID * GPU_WORLD_GRID
};
_Static_assert(GPU_ATLAS_LIMIT < INT16_MAX, "signed atlas rectangles must fit");
_Static_assert(2 * (GPU_MAX_PORTAL_CELLS + GPU_WORLD_CHUNKS) <= GPU_MAX_RUNS,
               "all cell and world chunk runs must fit");

struct gpu_world_prog {
  GLuint shader;
  GLint eye, right, up, forward, scale, u_proj_offset, u_clip_plane, flashlight, size, diffuse, lightmap;
  GLint use_lightmaps, ndlights, dlight_pos, dlight_col;
  GLint u_lm_inv_size, u_skip_relief;
  GLint u_fog_color, u_fog_start_span;
  GLint u_brush_hinge, u_brush_offset, u_brush_mode, u_brush_axis, u_brush_pitch;
  GLint u_flash_shadow_ok, u_flash_shadow, u_flash_eye, u_flash_right, u_flash_up, u_flash_forward, u_flash_scale;
  GLint u_shadow_far;
  GLint u_dlight_shadow_count, u_dlight_shadow_idx, u_dlight_shadow_basis, u_dlight_shadow[2];
  int fog_active;
};

struct gpu_world_programs {
  struct gpu_world_prog opaque, opaque_clip, cutout;
};

struct gpu_run {
  uint32_t first_index;
  GLsizei count;
  int cell_id; /* -1 for unassigned faces and grid chunks. */
  uint8_t cutout;
  struct swat3_vec3 center;
  struct swat3_vec3 bmin, bmax;
  float radius;
  int has_bounds;
};

struct gpu_portal {
  uint16_t dst;
  uint8_t from_a, has_aperture;
  struct swat3_vec3 normal, bmin, bmax, aperture[4];
};

struct gpu_submodel {
  uint32_t first_opaque, first_cutout;
  GLsizei count_opaque, count_cutout;
  struct swat3_vec3 bounds_min, bounds_max;
  int has_bounds;
};

struct gpu_mesh_batch {
  const struct swat3_image *texture;
  size_t first, count;
  int blend, depth_write, viewmodel;
  struct swat3_vec3 bmin, bmax;
  int has_bounds;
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
  int shared_with_present, skip_readback;
  float clear_r, clear_g, clear_b;
  float lm_inv_w, lm_inv_h;
  unsigned width, height;
  GLuint framebuffer, results[2], depth, positions, vertices, indices, atlas[2];
  GLuint world_vao;
  GLuint direct_color[3], direct_fbo[3], direct_depth[3];
  GLuint mirror_fbo, mirror_color[4], mirror_depth;
  GLuint flash_fbo, flash_depth;
  int shadow_programs_checked, flash_shadow_checked, flash_shadow_ok;
  struct gpu_world_prog flash_prog, flash_mesh_prog;
  GLuint dlight_fbo[2], dlight_depth[2];
  int dlight_programs_checked, dlight_programs_ok, dlight_shadow_count, dlight_shadow_idx[2];
  int dlight_target_checked[2];
  float dlight_shadow_basis[2][3][4];
  struct {
    struct swat3_camera_basis reflected;
    struct swat3_vec3 verts[32];
    int nverts;
    float alpha;
  } mirrors[4];
  int nmirrors;
  int direct_slot;
  GLuint dyn_bg_tex, blit_prog, blit_vao;
  GLint blit_tex;
  struct gpu_world_programs world_progs, dlight_progs, world_direct_progs, dlight_direct_progs;
  struct gpu_world_prog mesh_prog, mesh_direct_prog;
  GLint mesh_has_tex, mesh_tex, mesh_viewmodel, mesh_blend, mesh_viewport;
  GLint mesh_direct_has_tex, mesh_direct_tex, mesh_direct_viewmodel, mesh_direct_blend, mesh_direct_viewport;
  GLuint mesh_vao[3], mesh_vbo[3], mirror_mesh_vao, mirror_mesh_vbo;
  const struct swat3_image *sky_faces[6];
  int has_sky_faces;
  size_t mesh_vbo_cap[3];
  int mesh_vbo_uploaded;
  struct swat3_gpu_mesh_vtx *mesh_vertices;
  struct gpu_mesh_batch *mesh_batches;
  size_t mesh_nverts, mesh_nbatches, mesh_vert_cap, mesh_batch_cap;
  uint64_t mesh_tri_count, mesh_texture_clock;
  unsigned mesh_tex_limit;
  struct gpu_mesh_texture mesh_textures[GPU_MESH_TEXTURES];
  struct gpu_run runs[GPU_MAX_RUNS];
  unsigned nruns;
  int use_portal_cells;
  unsigned nportal_cells;
  uint8_t frame_vis_cells[GPU_MAX_PORTAL_CELLS];
  int frame_vis_valid;
  const struct swat3_camera_basis *frame_vis_cam;
  uint32_t portal_off[GPU_MAX_PORTAL_CELLS + 1];
  struct gpu_portal *portals;
  uint8_t *rgba, *dyn_rgba, *inverse_depth, *sub_rgba, *sub_depth;
  size_t sub_capacity;
  GLuint sub_framebuffer, sub_results[2], sub_z;
  unsigned sub_width, sub_height;
  GLuint pack_shader, pack_buffer;
  int pack_checked;
  uint64_t revision, render_count;
  struct {
    uint64_t frames, submit, color, depth, packed_frames, packed_wait;
    int enabled;
  } profile;
  const struct swat3_scn *scene;
  GLsizei nindices;
  size_t index_size;
  struct gpu_submodel *submodels;
  size_t nsubmodels;
  struct swat3_submodel_xfm *sub_xfms, *last_sub_xfms;
  size_t nsub_xfms, sub_xfm_capacity, last_nsub_xfms;
  int sub_xfm_failed;
  int view_valid, has_flowing, flowing_cutouts, view_has_flowing;
  int last_view_cell;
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
  {
    void *address = SDL_LoadFunction(g->gl_lib, "glGenerateMipmap");
    memcpy(&g->gl.GenerateMipmap, &address, sizeof g->gl.GenerateMipmap);
    address = SDL_LoadFunction(g->gl_lib, "glInvalidateFramebuffer");
    memcpy(&g->gl.InvalidateFramebuffer, &address, sizeof g->gl.InvalidateFramebuffer);
  }
#undef EGL_LOAD
#undef SYMBOL
  return 0;
}

#define BRUSH_TRANSFORM \
  "uniform vec4 u_brush_hinge, u_brush_offset, u_brush_axis, u_brush_pitch;\n" \
  "uniform int u_brush_mode;\n" \
  "vec3 brush_position(vec3 wp){\n" \
  "if(u_brush_mode>1){\n" \
  "vec3 h=u_brush_hinge.xyz, p=wp-h;\n" \
  "if(u_brush_mode>=4){vec3 a=u_brush_pitch.xyz;\n" \
  "float pc=u_brush_axis.w, ps=u_brush_pitch.w;\n" \
  "vec3 q=p*pc+cross(a,p)*ps+a*(dot(a,p)*(1.0-pc));\n" \
  "wp.y=h.y+q.y; p=vec3(q.x,wp.y-h.y,q.z);}\n" \
  "float co=u_brush_offset.w, sn=u_brush_hinge.w;\n" \
  "if(u_brush_mode==3 || u_brush_mode==5){vec3 a=u_brush_axis.xyz;\n" \
  "wp=h+p*co+cross(a,p)*sn+a*(dot(a,p)*(1.0-co));\n" \
  "}else{wp.x=h.x+p.x*co-p.z*sn; wp.z=h.z+p.x*sn+p.z*co;}\n" \
  "}\n" \
  "if(u_brush_mode!=0) wp+=u_brush_offset.xyz; return wp;}\n"

#define FLASH_PROJECTION \
  "const highp float flash_near=2.0, flash_far=760.0;\n" \
  "highp float shadow_clip_z(highp float z, highp float far_z){\n" \
  "return ((far_z+flash_near)*z-2.0*far_z*flash_near)/(far_z-flash_near);}\n"

static const char vs_source[] =
  "#version 300 es\n"
  "layout(location=0) in vec3 position; layout(location=1) in vec2 uv;\n"
  "layout(location=2) in vec3 shade; layout(location=3) in vec4 tex_rect;\n"
  "layout(location=4) in vec4 lm_rect; layout(location=5) in vec4 lm_transform;\n"
  "uniform highp vec3 eye, forward; uniform vec3 right, up, size; uniform vec2 scale, u_proj_offset;\n"
  "out vec2 v_uv; out mediump vec3 v_shade; out vec3 v_world_pos; flat out vec4 v_tex, v_lm, v_lm_transform;\n"
  "flat out float v_flow_u; flat out int v_brush;\n"
  "invariant gl_Position;\n"
  BRUSH_TRANSFORM
  "void main(){vec3 wp=brush_position(position);\n"
  "vec3 at=wp-eye; float z=dot(at,forward);\n"
  "gl_Position=vec4(dot(at,right)*scale.x+z*u_proj_offset.x,dot(at,up)*scale.y+z*u_proj_offset.y,z-5.0,z);\n"
  "v_uv=uv; v_shade=shade; v_world_pos=wp; v_tex=tex_rect; v_brush=u_brush_mode!=0?1:0;\n"
  "v_flow_u=tex_rect.z<0.0?size.z:0.0; v_lm=lm_rect; v_lm_transform=lm_transform;}\n";

static const char flash_vs_source[] =
  "#version 300 es\n"
  "layout(location=0) in vec3 position;\n"
  "uniform highp vec3 eye, right, up, forward; uniform highp vec2 scale;\n"
  "uniform highp float u_shadow_far;\n"
  BRUSH_TRANSFORM
  FLASH_PROJECTION
  "void main(){vec3 at=brush_position(position)-eye; float z=dot(at,forward);\n"
  "gl_Position=vec4(vec2(dot(at,right),dot(at,up))*scale,shadow_clip_z(z,u_shadow_far),z);}\n";

static const char flash_fs_source[] = "#version 300 es\nvoid main(){}\n";
static const char flash_mesh_vs_source[] =
  "#version 300 es\n"
  "layout(location=0) in vec3 position;\n"
  "uniform highp vec3 u_flash_eye, u_flash_right, u_flash_up, u_flash_forward;\n"
  "uniform highp float u_flash_scale, u_shadow_far;\n"
  FLASH_PROJECTION
  "void main(){vec3 at=position-u_flash_eye; float z=dot(at,u_flash_forward);\n"
  "gl_Position=vec4(vec2(dot(at,u_flash_right),dot(at,u_flash_up))*u_flash_scale,shadow_clip_z(z,u_shadow_far),z);}\n";
#undef BRUSH_TRANSFORM

#define FOG_UNIFORMS "uniform vec4 u_fog_color; uniform highp vec2 u_fog_start_span;\n"
#define FOG_BLEND \
  "highp float v_depth=1.0/gl_FragCoord.w;\n" \
  "float fog=clamp((v_depth-u_fog_start_span.x)/u_fog_start_span.y,0.0,0.85);\n" \
  "color.rgb=mix(clamp(color.rgb,0.0,1.0),u_fog_color.rgb,fog);\n"

static const char world_fs_header[] =
  "precision mediump float; precision highp int; precision highp sampler2D;\n"
  FOG_UNIFORMS \
  "uniform sampler2D diffuse, lightmap; uniform highp vec3 size; uniform bool flashlight; uniform highp vec4 u_clip_plane;\n" \
  "uniform highp vec2 u_lm_inv_size; uniform bool u_skip_relief;\n"
  "uniform bool u_flash_shadow_ok; uniform sampler2D u_flash_shadow;\n" \
  "uniform highp vec3 u_flash_eye, u_flash_right, u_flash_up, u_flash_forward; uniform highp float u_flash_scale;\n" \
  FLASH_PROJECTION \
  "uniform int use_lightmaps, ndlights; uniform vec4 dlight_col[8];\n"
  "#ifdef DLIGHT_SHADOWS\n"
  "uniform highp vec4 dlight_pos[8], u_dlight_shadow_basis[6];\n"
  "uniform int u_dlight_shadow_count; uniform ivec2 u_dlight_shadow_idx;\n"
  "uniform sampler2D u_dlight_shadow0, u_dlight_shadow1;\n"
  "bool dlight_occluded(int slot, highp vec3 at){\n"
  "int b=3*slot; highp vec4 f=u_dlight_shadow_basis[b+2];\n"
  "highp float z=dot(at,f.xyz); if(z<flash_near || z>f.w) return false;\n"
  "highp vec2 uv=vec2(dot(at,u_dlight_shadow_basis[b].xyz),dot(at,u_dlight_shadow_basis[b+1].xyz))*(0.5/z)+0.5;\n"
  "if(any(lessThan(uv,vec2(0.0))) || any(greaterThan(uv,vec2(1.0)))) return false;\n"
  "highp float biased_z=max(flash_near,z-0.006*(f.w-flash_near));\n"
  "highp float depth=0.5*(shadow_clip_z(biased_z,f.w)/biased_z)+0.5;\n"
  "return depth>(slot==0?texture(u_dlight_shadow0,uv).r:texture(u_dlight_shadow1,uv).r);}\n"
  "#else\n"
  "uniform vec4 dlight_pos[8];\n"
  "#endif\n"
  "in highp vec2 v_uv; in highp vec3 v_world_pos; in vec3 v_shade; flat in highp vec4 v_tex, v_lm, v_lm_transform;\n" \
  "flat in highp float v_flow_u; flat in int v_brush;\n" \
  "layout(location=0) out vec4 color;\n#ifndef DIRECT_ONLY\nlayout(location=1) out vec4 inverse_depth;\n#endif\n";

#define FS_SOURCE(CLIP_LINE, CUTOUT_LINE) \
  "void main(){" CLIP_LINE "highp float width=abs(v_tex.z);\n" \
  "ivec2 t=ivec2(floor(fract(v_uv+vec2(v_flow_u,0.0))*vec2(width,v_tex.w)));\n" \
  "if(t.x>=int(width)) t.x=0; if(t.y>=int(v_tex.w)) t.y=0;\n" \
  "bool mirror=v_tex.x<0.0; highp vec2 tile=vec2(mirror?-v_tex.x-1.0:v_tex.x,v_tex.y);\n" \
  "vec4 albedo=texelFetch(diffuse,ivec2(tile)+t,0);\n" \
  CUTOUT_LINE \
  "vec3 illumination=v_shade;\n" \
  "if(use_lightmaps!=0 && v_lm.z>0.0){highp vec2 p=clamp(v_uv*v_lm_transform.xy-v_lm_transform.zw,vec2(0.5),v_lm.zw-0.5);\n" \
  "illumination=texture(lightmap,(v_lm.xy+p)*u_lm_inv_size).rgb;}\n" \
  "if(ndlights>0){for(int i=0;i<8;i++){if(i>=ndlights) break; float rad=dlight_pos[i].w;\n" \
  "if(rad>0.0){float d=length(v_world_pos-dlight_pos[i].xyz);\n" \
  "if(d<rad){\n" \
  "#ifdef DLIGHT_SHADOWS\n" \
  "int slot=i==u_dlight_shadow_idx.x?0:(i==u_dlight_shadow_idx.y?1:2);\n" \
  "if(slot<u_dlight_shadow_count && dlight_occluded(slot,v_world_pos-dlight_pos[i].xyz)) continue;\n" \
  "#endif\n" \
  "float att=1.0-d/rad; illumination+=dlight_col[i].rgb*(att*att);}}}}\n" \
  "if(flashlight){highp vec3 at=v_world_pos-u_flash_eye; highp float dist=length(at);\n" \
  "highp float z=dot(at,u_flash_forward), cos_a=z/max(dist,0.001);\n" \
  "float cone=smoothstep(0.84,0.965,cos_a); float dist_att=clamp(1.0-dist/flash_far,0.0,1.0);\n" \
  "if(u_flash_shadow_ok && cone>0.0 && z>=flash_near && dist<flash_far){\n" \
  "highp vec2 uv=vec2(dot(at,u_flash_right),dot(at,u_flash_up))*(0.5*u_flash_scale/z)+0.5;\n" \
  "if(all(greaterThanEqual(uv,vec2(0.0))) && all(lessThanEqual(uv,vec2(1.0)))){\n" \
  /* Apply the normalized bias before projection to keep its world-space size constant. */ \
  "highp float biased_z=max(flash_near,z-0.004*(flash_far-flash_near));\n" \
  "highp float depth=0.5*(shadow_clip_z(biased_z,flash_far)/biased_z)+0.5;\n" \
  "if(depth>texture(u_flash_shadow,uv).r) cone=0.0;}}\n" \
  "dist_att*=dist_att; float relief=0.0;\n" \
  "if(!u_skip_relief && !mirror && v_tex.z>=0.0 && width>1.0 && v_tex.w>1.0 && dist<420.0 && cone*dist_att>0.005){\n" \
  "float l0=dot(albedo.rgb,vec3(0.299,0.587,0.114));\n" \
  "ivec2 tx=ivec2(tile)+ivec2(min(t.x+1,int(width)-1),t.y);\n" \
  "ivec2 ty=ivec2(tile)+ivec2(t.x,min(t.y+1,int(v_tex.w)-1));\n" \
  "float lx=dot(texelFetch(diffuse,tx,0).rgb,vec3(0.299,0.587,0.114));\n" \
  "float ly=dot(texelFetch(diffuse,ty,0).rgb,vec3(0.299,0.587,0.114));\n" \
  "relief=clamp(((l0-lx)+(l0-ly))*0.65,-0.18,0.18);}\n" \
  "illumination+=(cone*dist_att)*(1.0+relief)*vec3(210.0,200.0,170.0)/255.0;}\n" \
  "color=vec4(albedo.rgb*illumination,((v_tex.z<0.0?127.0:255.0)-float(v_brush))/255.0);\n" \
  "if(u_fog_color.a>0.5){\n" FOG_BLEND "}\n" \
  "#ifndef DIRECT_ONLY\nuint d=floatBitsToUint(gl_FragCoord.w);\n" \
  "inverse_depth=vec4(uvec4(d,d>>8u,d>>16u,d>>24u)&255u)/255.0;\n#endif\n}\n"

#define CLIP_LINE "if(dot(u_clip_plane.xyz,u_clip_plane.xyz)>0.0 && dot(v_world_pos,u_clip_plane.xyz)<=u_clip_plane.w+0.25) discard;\n"
static const char opaque_fs_source[] = FS_SOURCE("", "");
static const char opaque_clip_fs_source[] = FS_SOURCE(CLIP_LINE, "");
static const char cutout_fs_source[] = FS_SOURCE(CLIP_LINE, "if(albedo.a<(mirror?15.5:254.5)/255.0) discard;\n");
#undef FS_SOURCE
#undef FLASH_PROJECTION
#undef CLIP_LINE

static const char mesh_vs_source[] =
  "#version 300 es\n"
  "layout(location=0) in vec3 position; layout(location=1) in vec2 uv;\n"
  "layout(location=2) in vec4 rgba;\n"
  "uniform vec3 eye, right, up, forward; uniform vec2 scale, u_proj_offset;\n"
  "uniform vec4 u_clip_plane; uniform bool u_viewmodel; out vec2 v_uv; out mediump vec4 v_rgba; out highp float v_clip;\n"
  "invariant gl_Position;\n"
  "void main(){vec3 at=position-eye;\n"
  "vec3 p=u_viewmodel?position:vec3(dot(at,right),dot(at,up),dot(at,forward));\n"
  "gl_Position=vec4(p.xy*scale+p.z*u_proj_offset,p.z-5.0,p.z); v_uv=uv; v_rgba=rgba; v_clip=dot(position,u_clip_plane.xyz)-u_clip_plane.w;}\n";

static const char mesh_fs_source[] =
  "#version 300 es\nprecision mediump float; precision highp int;\n"
  FOG_UNIFORMS
  "uniform bool u_viewmodel;\n"
  "uniform bool u_has_tex; uniform sampler2D u_tex; uniform int u_blend; uniform highp vec2 u_viewport;\n"
  "in highp vec2 v_uv; in vec4 v_rgba; in highp float v_clip;\n"
  "layout(location=0) out vec4 color;\n#ifndef DIRECT_ONLY\nlayout(location=1) out vec4 inverse_depth;\n#endif\n"
  "void main(){if(v_clip<0.0) discard; color=v_rgba*(u_has_tex?texture(u_tex,u_blend==4?gl_FragCoord.xy/u_viewport:v_uv):vec4(1.0));\n"
  "if(color.a<=0.0) discard;\n"
  "if(u_fog_color.a>0.5 && !u_viewmodel){\n" FOG_BLEND "}\n"
  "if(u_blend==2) color.rgb=mix(vec3(1.0),color.rgb,color.a);\n"
  "if(u_blend==3) color.rgb=mix(vec3(0.5),color.rgb,color.a);\n"
  "#ifndef DIRECT_ONLY\nuint d=floatBitsToUint(gl_FragCoord.w);\n"
  "inverse_depth=vec4(uvec4(d,d>>8u,d>>16u,d>>24u)&255u)/255.0;\n#endif\n}\n";

#undef FOG_BLEND
#undef FOG_UNIFORMS

static GLuint compile_shader_parts(struct gpu_gl *gl, GLenum kind, GLsizei count,
                                   const char *const *source)
{
  GLuint sh = gl->CreateShader(kind);
  GLint success;
  if (!sh)
    return 0;
  gl->ShaderSource(sh, count, source, NULL);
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

static GLuint compile_shader(struct gpu_gl *gl, GLenum kind, const char *source)
{
  return compile_shader_parts(gl, kind, 1, &source);
}

static int link_world_prog(struct gpu_gl *gl, struct gpu_world_prog *prog,
                           GLuint vs, const char *source, const char *world_defines)
{
  const char *parts[] = {"#version 300 es\n", world_defines, world_fs_header, source};
  GLuint fs = world_defines ? compile_shader_parts(gl, GL_FRAGMENT_SHADER, 4, parts) :
                             compile_shader(gl, GL_FRAGMENT_SHADER, source);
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
  UNIFORM(eye); UNIFORM(right); UNIFORM(up); UNIFORM(forward); UNIFORM(scale); UNIFORM(u_proj_offset); UNIFORM(u_clip_plane);
  UNIFORM(flashlight); UNIFORM(size); UNIFORM(diffuse); UNIFORM(lightmap);
  UNIFORM(use_lightmaps); UNIFORM(ndlights); UNIFORM(u_lm_inv_size); UNIFORM(u_skip_relief);
  UNIFORM(u_fog_color); UNIFORM(u_fog_start_span);
  UNIFORM(u_brush_hinge); UNIFORM(u_brush_offset); UNIFORM(u_brush_mode);
  UNIFORM(u_brush_axis); UNIFORM(u_brush_pitch);
  UNIFORM(u_flash_shadow_ok); UNIFORM(u_flash_shadow);
  UNIFORM(u_flash_eye); UNIFORM(u_flash_right); UNIFORM(u_flash_up);
  UNIFORM(u_flash_forward); UNIFORM(u_flash_scale);
  UNIFORM(u_shadow_far);
  if (world_defines && *world_defines) {
    UNIFORM(u_dlight_shadow_count); UNIFORM(u_dlight_shadow_idx);
    prog->u_dlight_shadow_basis = gl->GetUniformLocation(shader, "u_dlight_shadow_basis[0]");
    prog->u_dlight_shadow[0] = gl->GetUniformLocation(shader, "u_dlight_shadow0");
    prog->u_dlight_shadow[1] = gl->GetUniformLocation(shader, "u_dlight_shadow1");
  }
  prog->fog_active = 0;
  prog->dlight_pos = gl->GetUniformLocation(shader, "dlight_pos[0]");
  prog->dlight_col = gl->GetUniformLocation(shader, "dlight_col[0]");
#undef UNIFORM
  return 0;
}

static int build_world_programs(struct gpu_gl *gl, struct gpu_world_programs *progs,
                                const char *defines)
{
  GLuint vs = compile_shader(gl, GL_VERTEX_SHADER, vs_source);
  if (!vs)
    return -1;
  const int failed = link_world_prog(gl, &progs->opaque, vs, opaque_fs_source, defines) ||
                     link_world_prog(gl, &progs->cutout, vs, cutout_fs_source, defines) ||
                     link_world_prog(gl, &progs->opaque_clip, vs, opaque_clip_fs_source, defines);
  gl->DeleteShader(vs);
  if (failed && progs->opaque.shader) {
    gl->DeleteProgram(progs->opaque.shader);
    progs->opaque.shader = 0;
  }
  if (failed && progs->cutout.shader) {
    gl->DeleteProgram(progs->cutout.shader);
    progs->cutout.shader = 0;
  }
  if (failed && progs->opaque_clip.shader) {
    gl->DeleteProgram(progs->opaque_clip.shader);
    progs->opaque_clip.shader = 0;
  }
  return failed ? -1 : 0;
}

static void free_dlight_shadows(struct swat3_gpu_world *g)
{
  struct gpu_gl *gl = &g->gl;
  gl->DeleteFramebuffers(2, g->dlight_fbo);
  gl->DeleteTextures(2, g->dlight_depth);
  if (g->dlight_programs_ok) {
    gl->DeleteProgram(g->dlight_progs.opaque.shader);
    gl->DeleteProgram(g->dlight_progs.opaque_clip.shader);
    gl->DeleteProgram(g->dlight_progs.cutout.shader);
  }
  gl->DeleteProgram(g->dlight_direct_progs.opaque.shader);
  gl->DeleteProgram(g->dlight_direct_progs.opaque_clip.shader);
  gl->DeleteProgram(g->dlight_direct_progs.cutout.shader);
  g->dlight_direct_progs = (struct gpu_world_programs){0};
  g->dlight_progs = (struct gpu_world_programs){0};
  for (int i = 0; i < 2; i++) {
    g->dlight_fbo[i] = g->dlight_depth[i] = 0;
    g->dlight_target_checked[i] = 0;
  }
  g->dlight_programs_checked = g->dlight_programs_ok = g->dlight_shadow_count = 0;
  if (!g->flash_shadow_ok && g->shadow_programs_checked) {
    if (g->flash_prog.shader) gl->DeleteProgram(g->flash_prog.shader);
    if (g->flash_mesh_prog.shader) gl->DeleteProgram(g->flash_mesh_prog.shader);
    g->flash_prog.shader = g->flash_mesh_prog.shader = 0;
    g->shadow_programs_checked = 0;
  }
}

static void setup_mesh(struct swat3_gpu_world *g)
{
  struct gpu_gl *gl = &g->gl;
  GLuint vs = compile_shader(gl, GL_VERTEX_SHADER, mesh_vs_source);
  if (!vs)
    return;
  const int linked = link_world_prog(gl, &g->mesh_prog, vs, mesh_fs_source, NULL) == 0;
  if (linked) {
    const char *parts[] = {"#version 300 es\n#define DIRECT_ONLY\n", mesh_fs_source + strlen("#version 300 es\n")};
    size_t len = strlen(parts[0]) + strlen(parts[1]) + 1;
    char *source = malloc(len);
    if (source) {
      memcpy(source, parts[0], strlen(parts[0]));
      strcpy(source + strlen(parts[0]), parts[1]);
      (void)link_world_prog(gl, &g->mesh_direct_prog, vs, source, NULL);
      free(source);
    }
  }
  gl->DeleteShader(vs);
  if (!linked)
    return;
  const GLuint program = g->mesh_prog.shader;
  g->mesh_has_tex = gl->GetUniformLocation(program, "u_has_tex");
  g->mesh_tex = gl->GetUniformLocation(program, "u_tex");
  g->mesh_viewmodel = gl->GetUniformLocation(program, "u_viewmodel");
  g->mesh_blend = gl->GetUniformLocation(program, "u_blend");
  g->mesh_viewport = gl->GetUniformLocation(program, "u_viewport");
  if (g->mesh_direct_prog.shader) {
    GLuint direct = g->mesh_direct_prog.shader;
    g->mesh_direct_has_tex = gl->GetUniformLocation(direct, "u_has_tex");
    g->mesh_direct_tex = gl->GetUniformLocation(direct, "u_tex");
    g->mesh_direct_viewmodel = gl->GetUniformLocation(direct, "u_viewmodel");
    g->mesh_direct_blend = gl->GetUniformLocation(direct, "u_blend");
    g->mesh_direct_viewport = gl->GetUniformLocation(direct, "u_viewport");
  }
  GLint max_size = 0;
  gl->GetIntegerv(GL_MAX_TEXTURE_SIZE, &max_size);
  g->mesh_tex_limit = max_size > 0 ? (unsigned)max_size : 0;
  gl->GenVertexArrays(3, &g->mesh_vao[0]);
  gl->GenBuffers(3, &g->mesh_vbo[0]);
  gl->GenVertexArrays(1, &g->mirror_mesh_vao);
  gl->GenBuffers(1, &g->mirror_mesh_vbo);
  int i;
  for (i = 0; i < 4; i++) {
    const GLuint vao = i < 3 ? g->mesh_vao[i] : g->mirror_mesh_vao;
    const GLuint vbo = i < 3 ? g->mesh_vbo[i] : g->mirror_mesh_vbo;
    if (!vao || !vbo)
      break;
    gl->BindVertexArray(vao);
    gl->BindBuffer(GL_ARRAY_BUFFER, vbo);
#define MESH_ATTR(index, field, count) \
  gl->VertexAttribPointer(index, count, GL_FLOAT, GL_FALSE, sizeof(struct swat3_gpu_mesh_vtx), \
                          (const void *)offsetof(struct swat3_gpu_mesh_vtx, field)); \
  gl->EnableVertexAttribArray(index)
    MESH_ATTR(0, x, 3);
    MESH_ATTR(1, u, 2);
    MESH_ATTR(2, r, 4);
#undef MESH_ATTR
  }
  gl->BindVertexArray(0);
  if (gl->GetError() != GL_NO_ERROR || i != 4) {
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

static int setup_dynamic_blit(struct swat3_gpu_world *g)
{
  static const char vs_source[] =
    "#version 300 es\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "  vec2 pos = vec2((gl_VertexID == 1) ? 3.0 : -1.0,"
    "                  (gl_VertexID == 2) ? 3.0 : -1.0);\n"
    "  v_uv = pos * 0.5 + 0.5;\n"
    "  gl_Position = vec4(pos, 0.0, 1.0);\n"
    "}\n";
  static const char fs_source[] =
    "#version 300 es\n"
    "precision highp float;\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_tex;\n"
    "layout(location=0) out vec4 color;\n"
    "void main() { color = texture(u_tex, v_uv); }\n";
  struct gpu_gl *gl = &g->gl;
  GLuint vs = compile_shader(gl, GL_VERTEX_SHADER, vs_source);
  if (!vs)
    return -1;
  struct gpu_world_prog prog = {0};
  const int linked = link_world_prog(gl, &prog, vs, fs_source, NULL) == 0;
  gl->DeleteShader(vs);
  if (!linked)
    return -1;
  g->blit_prog = prog.shader;
  g->blit_tex = gl->GetUniformLocation(g->blit_prog, "u_tex");
  gl->GenVertexArrays(1, &g->blit_vao);
  gl->GenTextures(1, &g->dyn_bg_tex);
  if (!g->blit_vao || !g->dyn_bg_tex || g->blit_tex < 0)
    return -1;
  texture_storage(gl, g->dyn_bg_tex, g->width, g->height, GL_RGBA, GL_NEAREST, NULL);
  return gl->GetError() == GL_NO_ERROR ? 0 : -1;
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
  if (gl->CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    return -1;
  if (g->shared_with_present) {
    gl->GenTextures(3, g->direct_color);
    gl->GenFramebuffers(3, g->direct_fbo);
    gl->GenRenderbuffers(3, g->direct_depth);
    for (size_t i = 0; i < 3; i++) {
      gl->BindFramebuffer(GL_FRAMEBUFFER, g->direct_fbo[i]);
      texture_storage(gl, g->direct_color[i], g->width, g->height, GL_RGBA, GL_NEAREST, NULL);
      gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g->direct_color[i], 0);
      gl->BindRenderbuffer(GL_RENDERBUFFER, g->direct_depth[i]);
      gl->RenderbufferStorage(GL_RENDERBUFFER, GPU_DEPTH24, g->width, g->height);
      gl->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g->direct_depth[i]);
      gl->DrawBuffers(1, outputs);
      if (!g->direct_color[i] || !g->direct_fbo[i] || !g->direct_depth[i] ||
          gl->CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        return -1;
    }
    gl->BindFramebuffer(GL_FRAMEBUFFER, g->framebuffer);
  }
  gl->Disable(GL_DITHER);
  gl->Enable(GL_DEPTH_TEST);
  gl->PixelStorei(GL_UNPACK_ALIGNMENT, 1);
  gl->Viewport(0, 0, g->width, g->height);
  gl->GenBuffers(1, &g->positions);
  gl->GenBuffers(1, &g->vertices);
  gl->GenBuffers(1, &g->indices);
  gl->GenVertexArrays(1, &g->world_vao);
  return g->world_vao != 0 &&
         gl->CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE &&
         gl->GetError() == GL_NO_ERROR ? 0 : -1;
}

static int try_shared_context(struct swat3_gpu_world *g, struct egl_binding saved,
                              const int *format, const int *context_attributes,
                              const int *surface_attributes)
{
  egl_handle config = NULL;
  int count = 0;
  const int surfaceless_format[] = {EGL_SURFACE_TYPE_VALUE, 0,
                                    EGL_RENDERABLE_TYPE_VALUE, EGL_ES3_BIT, EGL_NONE_VALUE};
  const int pbuffer = g->egl.ChooseConfig(saved.display, format, &config, 1, &count) && count;
  if (!pbuffer &&
      (!g->egl.ChooseConfig(saved.display, surfaceless_format, &config, 1, &count) || !count))
    return 0;

  egl_handle context = g->egl.CreateContext(saved.display, config, saved.context, context_attributes);
  if (!context)
    return 0;
  egl_handle surface = pbuffer ? g->egl.CreatePbufferSurface(saved.display, config, surface_attributes) : NULL;
  if (surface && !g->egl.MakeCurrent(saved.display, surface, surface, context)) {
    g->egl.DestroySurface(saved.display, surface);
    surface = NULL;
  }
  if (!surface && !g->egl.MakeCurrent(saved.display, NULL, NULL, context)) {
    g->egl.DestroyContext(saved.display, context);
    return 0;
  }
  g->display = saved.display;
  g->context = context;
  g->surface = surface;
  g->owns_display = 0;
  g->shared_with_present = 1;
  return 1;
}

static int initialize_context(struct swat3_gpu_world *g)
{
  if (load_api(g))
    return -1;
  const struct egl_binding saved = binding(&g->egl);
  if (g->egl.QueryAPI() != EGL_OPENGL_ES_API_VALUE)
    return -1;
  const int format[] = {EGL_SURFACE_TYPE_VALUE, EGL_PBUFFER, EGL_RENDERABLE_TYPE_VALUE, EGL_ES3_BIT,
                        EGL_RED, 8, EGL_GREEN, 8, EGL_BLUE, 8, EGL_NONE_VALUE};
  const int context_attributes[] = {EGL_CLIENT_VERSION_VALUE, 3, EGL_NONE_VALUE};
  const int surface_attributes[] = {EGL_WIDTH_VALUE, 1, EGL_HEIGHT_VALUE, 1, EGL_NONE_VALUE};
  if (!(saved.display && saved.context &&
        try_shared_context(g, saved, format, context_attributes, surface_attributes))) {
    g->display = g->egl.GetPlatformDisplay(EGL_SURFACELESS, NULL, NULL);
    if (!g->display)
      return -1;
    const int needs_initialization = !g->egl.QueryString(g->display, EGL_VERSION_VALUE);
    if (needs_initialization && !g->egl.Initialize(g->display, NULL, NULL))
      return -1;
    g->owns_display = needs_initialization;
    egl_handle config = NULL;
    int count = 0;
    if (!g->egl.ChooseConfig(g->display, format, &config, 1, &count) || !count)
      return -1;
    g->context = g->egl.CreateContext(g->display, config, NULL, context_attributes);
    g->surface = g->egl.CreatePbufferSurface(g->display, config, surface_attributes);
    if (!g->context || !g->surface ||
        !g->egl.MakeCurrent(g->display, g->surface, g->surface, g->context))
      return -1;
  }
  const int ready = !build_world_programs(&g->gl, &g->world_progs, "") &&
                    !setup_targets(g) && !setup_dynamic_blit(g);
  if (ready) {
    (void)build_world_programs(&g->gl, &g->world_direct_progs, "#define DIRECT_ONLY\n");
    setup_mesh(g);
    swat3_log(SWAT3_LOG_INFO, "gpu-world", g->shared_with_present
              ? "ES3 shared direct-present context ready on %s" : "ES3 world targets ready on %s",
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
  if (g->context && (g->shared_with_present || g->world_vao || g->blit_prog || g->dyn_bg_tex ||
                     g->shadow_programs_checked)) {
    const struct egl_binding previous = binding(&g->egl);
    if (g->egl.MakeCurrent(g->display, g->surface, g->surface, g->context)) {
      if (g->blit_prog) g->gl.DeleteProgram(g->blit_prog);
      if (g->dyn_bg_tex) g->gl.DeleteTextures(1, &g->dyn_bg_tex);
      if (g->dlight_programs_checked) free_dlight_shadows(g);
      if (g->flash_prog.shader) g->gl.DeleteProgram(g->flash_prog.shader);
      if (g->flash_mesh_prog.shader) g->gl.DeleteProgram(g->flash_mesh_prog.shader);
      g->gl.DeleteFramebuffers(1, &g->flash_fbo);
      g->gl.DeleteTextures(1, &g->flash_depth);
      if (g->world_vao) g->gl.DeleteVertexArrays(1, &g->world_vao);
      g->gl.DeleteVertexArrays(3, &g->mesh_vao[0]);
      g->gl.DeleteVertexArrays(1, &g->mirror_mesh_vao);
      g->gl.DeleteBuffers(3, &g->mesh_vbo[0]);
      g->gl.DeleteBuffers(1, &g->mirror_mesh_vbo);
      if (g->shared_with_present) {
        struct gpu_gl *gl = &g->gl;
        const GLuint programs[] = {g->world_progs.opaque.shader, g->world_progs.opaque_clip.shader,
                                   g->world_progs.cutout.shader, g->world_direct_progs.opaque.shader, g->world_direct_progs.opaque_clip.shader, g->world_direct_progs.cutout.shader, g->mesh_prog.shader, g->mesh_direct_prog.shader, g->pack_shader};
        const GLuint buffers[] = {g->positions, g->vertices, g->indices, g->pack_buffer};
        const GLuint renderbuffers[] = {g->depth, g->sub_z};
        for (size_t i = 0; i < sizeof programs / sizeof programs[0]; i++)
          if (programs[i]) gl->DeleteProgram(programs[i]);
        gl->DeleteBuffers(sizeof buffers / sizeof buffers[0], buffers);
        gl->DeleteRenderbuffers(sizeof renderbuffers / sizeof renderbuffers[0], renderbuffers);
        gl->DeleteRenderbuffers(3, g->direct_depth);
        gl->DeleteTextures(2, g->results);
        gl->DeleteTextures(3, g->direct_color);
        gl->DeleteFramebuffers(3, g->direct_fbo);
        gl->DeleteFramebuffers(1, &g->mirror_fbo);
        gl->DeleteTextures(4, g->mirror_color);
        gl->DeleteRenderbuffers(1, &g->mirror_depth);
        gl->DeleteTextures(2, g->sub_results);
        gl->DeleteTextures(2, g->atlas);
        for (size_t i = 0; i < GPU_MESH_TEXTURES; i++)
          if (g->mesh_textures[i].id) gl->DeleteTextures(1, &g->mesh_textures[i].id);
      }
      restore_binding(g, previous);
    }
  }
  /* Context destruction releases the remaining GL objects. SDL retains
   * ownership of the presentation display and context. */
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
  free(g->dyn_rgba);
  free(g->inverse_depth);
  free(g->sub_rgba);
  free(g->sub_depth);
  free(g->mesh_vertices);
  free(g->mesh_batches);
  free(g->portals);
  free(g->submodels);
  free(g->sub_xfms);
  free(g->last_sub_xfms);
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
  unsigned chunk;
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
                        size_t count, int lightmap, unsigned limit, unsigned *out_w, unsigned *out_h)
{
  unsigned width = 1, height = 1;
  if (count) {
    qsort(tiles, count, sizeof *tiles, compare_tiles);
    for (width = 256; width <= limit; width *= 2) {
      height = pack_atlas(tiles, count, width, limit);
      if (height)
        break;
    }
    if (!height) {
      GPU_WARN_ONCE("atlas packing failed: lightmap=%d count=%zu limit=%u", lightmap, count, limit);
      return -1;
    }
  }
  const unsigned channels = lightmap ? 3 : 4;
  uint8_t *pixels = calloc((size_t)width * height, channels);
  if (!pixels) {
    GPU_WARN_ONCE("atlas allocation failed: lightmap=%d count=%zu limit=%u", lightmap, count, limit);
    return -1;
  }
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
  if (out_w) *out_w = width;
  if (out_h) *out_h = height;
  qsort(tiles, count, sizeof *tiles, compare_tile_indices);
  if (gl->GetError() != GL_NO_ERROR) {
    GPU_WARN_ONCE("atlas upload failed: lightmap=%d count=%zu limit=%u", lightmap, count, limit);
    return -1;
  }
  return 0;
}

static void tile_rect(int16_t out[4], const struct atlas_tile *tile)
{
  out[0] = (int16_t)tile->x;
  out[1] = (int16_t)tile->y;
  out[2] = (int16_t)tile->w;
  out[3] = (int16_t)tile->h;
}

static void make_vertex(struct gpu_vertex *v, const struct swat3_scn_submodel *s,
                        const struct swat3_scn_poly *p, uint32_t corner, float shade,
                        const struct atlas_tile *diffuse, const struct atlas_tile *lightmap,
                        int brush)
{
  v->uv = s->uvs[corner];
  uint32_t rgb = s->corner_rgba ? s->corner_rgba[corner] : 0xdcdcdcffu;
  for (unsigned k = 0; k < 3; k++) {
    float tint = ((rgb >> (24 - k * 8)) & 255u) * shade * 1.25f;
    const float minimum = brush ? (k == 2 ? 24.f : 22.f) : 42.f;
    v->shade[k] = fminf(255.f, fmaxf(minimum, tint)) / 255.f;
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

static unsigned world_grid_cell(double centroid, float min, float max)
{
  if (max <= min)
    return 0;
  const double cell = (centroid - min) * GPU_WORLD_GRID / ((double)max - min);
  return (unsigned)fmin(GPU_WORLD_GRID - 1, fmax(0, cell));
}

static void extend_bounds(struct swat3_vec3 *min, struct swat3_vec3 *max,
                          struct swat3_vec3 pos)
{
  min->x = fminf(min->x, pos.x);
  min->y = fminf(min->y, pos.y);
  min->z = fminf(min->z, pos.z);
  max->x = fmaxf(max->x, pos.x);
  max->y = fmaxf(max->y, pos.y);
  max->z = fmaxf(max->z, pos.z);
}

static void reset_portal_cells(struct swat3_gpu_world *g)
{
  free(g->portals);
  g->portals = NULL;
  g->use_portal_cells = 0;
  g->nportal_cells = 0;
  memset(g->portal_off, 0, sizeof g->portal_off);
}

static int build_portal_cells(struct swat3_gpu_world *g, const struct swat3_scn *s,
                              unsigned ncells)
{
  uint32_t nedges = 0;
  for (size_t i = 0; i < s->ncompiled_portals; i++) {
    const struct swat3_scn_portal *p = &s->compiled_portals[i];
    if (p->cell_a >= ncells || p->cell_b >= ncells || p->cell_a == p->cell_b)
      continue;
    if (nedges > UINT32_MAX - 2)
      return -1;
    g->portal_off[p->cell_a + 1]++;
    g->portal_off[p->cell_b + 1]++;
    nedges += 2;
  }
  if (nedges) {
    g->portals = calloc(nedges, sizeof *g->portals);
    if (!g->portals)
      return -1;
    for (unsigned c = 1; c <= ncells; c++)
      g->portal_off[c] += g->portal_off[c - 1];
    uint32_t next[GPU_MAX_PORTAL_CELLS];
    memcpy(next, g->portal_off, ncells * sizeof *next);
    for (size_t i = 0; i < s->ncompiled_portals; i++) {
      const struct swat3_scn_portal *p = &s->compiled_portals[i];
      if (p->cell_a >= ncells || p->cell_b >= ncells || p->cell_a == p->cell_b)
        continue;
      struct gpu_portal edge = {
        .dst = p->cell_b, .from_a = 1, .has_aperture = p->has_aperture,
        .normal = p->normal, .bmin = p->bmin, .bmax = p->bmax
      };
      memcpy(edge.aperture, p->aperture, sizeof edge.aperture);
      g->portals[next[p->cell_a]++] = edge;
      edge.dst = p->cell_a;
      edge.from_a = 0;
      g->portals[next[p->cell_b]++] = edge;
    }
  }
  g->use_portal_cells = 1;
  g->nportal_cells = ncells;
  return 0;
}

static int upload_scene(struct swat3_gpu_world *g, const struct swat3_scn *s,
                        struct swat3_tex_cache *textures, size_t nsubmodels)
{
  reset_portal_cells(g);
  static const uint32_t white = 0xffffffffu;
  const struct swat3_scn_submodel world = {
    .npolys = s->npolys, .polys = s->polys, .nplanes = s->nplanes, .planes = s->planes,
    .nverts = s->nverts, .verts = s->verts, .ncorners = s->ncorners,
    .indices = s->indices, .uvs = s->uvs, .corner_rgba = s->corner_rgba
  };
  g->has_flowing = 0;
  g->nruns = 0;
  g->flowing_cutouts = 0;
  if ((nsubmodels && !s->submodels) || nsubmodels > GPU_INDEX_LIMIT / 3)
    return -1;
  size_t nfaces = 0;
  for (size_t m = 0; m <= nsubmodels; m++) {
    const struct swat3_scn_submodel *model = m ? &s->submodels[m - 1] : &world;
    if (!model->npolys)
      continue;
    if (model->npolys > GPU_INDEX_LIMIT / 3 - nfaces || !model->polys ||
        !model->verts || !model->uvs || !model->indices || (model->nplanes && !model->planes))
      return -1;
    nfaces += model->npolys;
  }
  if (!nfaces)
    return -1;

  struct gpu_gl *gl = &g->gl;
  struct atlas_tile *diffuse = calloc(SWAT3_TEX_CACHE_MAX + 1, sizeof *diffuse);
  struct atlas_tile *lightmaps = calloc(nfaces, sizeof *lightmaps);
  struct gpu_face *faces = calloc(nfaces, sizeof *faces);
  struct gpu_submodel *submodels = nsubmodels ? calloc(nsubmodels, sizeof *submodels) : NULL;
  struct gpu_submodel_vertices {
    uint32_t vcount_opaque, vcount_cutout;
    uint32_t next_opaque, next_cutout;
  } *sub_v = nsubmodels ? calloc(nsubmodels, sizeof *sub_v) : NULL;
  struct swat3_submodel_xfm *last_xfms = nsubmodels ? malloc(nsubmodels * sizeof *last_xfms) : NULL;
  uint8_t tile_cutout[SWAT3_TEX_CACHE_MAX + 1] = {0};
  size_t ndiffuse = 1, nlightmaps = 0, nvertices = 0, nindices = 0;
  struct swat3_vec3 *positions = NULL;
  struct gpu_vertex *vertices = NULL;
  void *indices = NULL;
  GLsizei world_nindices = 0;
  float wx0 = INFINITY, wx1 = -INFINITY;
  float wz0 = INFINITY, wz1 = -INFINITY;
  const unsigned ncells = s->ncompiled_cells > 0 && s->ncompiled_cells <= GPU_MAX_PORTAL_CELLS &&
                          s->ncompiled_portals > 0 && s->compiled_portals ? s->ncompiled_cells : 0;
  const unsigned chunks_per_pass = ncells + GPU_WORLD_CHUNKS;
  struct gpu_chunk {
    struct swat3_vec3 min, max;
    GLsizei count;
    uint32_t next_index;
    uint32_t vcount;
    uint32_t next_vertex;
  } grid_chunks[2 * GPU_WORLD_CHUNKS] = {0};
  struct gpu_chunk *chunks = ncells ? calloc(2u * chunks_per_pass, sizeof *chunks) : grid_chunks;
  int result = -1;
  if (!diffuse || !lightmaps || !faces || !chunks || (nsubmodels && (!submodels || !sub_v || !last_xfms))) {
    GPU_WARN_ONCE("world allocation failed or arrays missing");
    goto cleanup;
  }
  diffuse[0] = (struct atlas_tile){.w = 1, .h = 1, .pixels = &white};

  struct gpu_face *face = faces;
  for (size_t m = 0; m <= nsubmodels; m++) {
    const struct swat3_scn_submodel *model = m ? &s->submodels[m - 1] : &world;
    struct gpu_submodel *range = m ? &submodels[m - 1] : NULL;
    const uint32_t first_index = (uint32_t)nindices;
    for (uint32_t i = 0; i < model->npolys; i++, face++) {
      const struct swat3_scn_poly *p = &model->polys[i];
      if (p->num_verts < 3u || (range && p->num_verts > 24u))
        continue;
      if (!swat3_bsp_face_drawable(p))
        continue;
      const struct swat3_tex_entry *entry = swat3_tex_cache_world_entry(textures, p->tex_name);
      if (!swat3_bsp_face_writes_depth(p, entry))
        continue;
      const struct swat3_image *tex = entry ? &entry->img : NULL;
      face->writes_depth = 1;
      if (p->first_corner > model->ncorners || p->num_verts > model->ncorners - p->first_corner) {
        GPU_WARN_ONCE("invalid corners: m=%zu i=%u first=%u count=%u", m, i, p->first_corner, p->num_verts);
        goto cleanup;
      }
      /* Keep malformed geometry on the CPU path, which rejects non-finite
       * camera vertices and guards its texture lookups. */
      for (uint32_t j = 0; j < p->num_verts; j++) {
        const uint32_t corner = p->first_corner + j;
        const uint32_t index = model->indices[corner];
        if (index >= model->nverts) {
          GPU_WARN_ONCE("invalid vertex index: m=%zu i=%u index=%u nverts=%u", m, i, index, model->nverts);
          goto cleanup;
        }
        const struct swat3_vec3 pos = model->verts[index];
        const struct swat3_vec2 uv = model->uvs[corner];
        if (!isfinite(pos.x) || !isfinite(pos.y) || !isfinite(pos.z) ||
            !isfinite(uv.u) || !isfinite(uv.v)) {
          GPU_WARN_ONCE("non-finite vertex: m=%zu i=%u pos=(%g,%g,%g) uv=(%g,%g)",
                        m, i, pos.x, pos.y, pos.z, uv.u, uv.v);
          goto cleanup;
        }
        if (range) {
          if (!range->has_bounds) {
            range->bounds_min = range->bounds_max = pos;
            range->has_bounds = 1;
          } else {
            extend_bounds(&range->bounds_min, &range->bounds_max, pos);
          }
        } else if (p->cell_id >= ncells) {
          wx0 = fminf(wx0, pos.x);
          wx1 = fmaxf(wx1, pos.x);
          wz0 = fminf(wz0, pos.z);
          wz1 = fmaxf(wz1, pos.z);
        }
      }
      if (p->plane_idx < model->nplanes) {
        const struct swat3_plane *plane = &model->planes[p->plane_idx];
        if (!isfinite(plane->nx) || !isfinite(plane->ny)) {
          GPU_WARN_ONCE("non-finite plane: m=%zu i=%u nx=%g ny=%g", m, i, plane->nx, plane->ny);
          goto cleanup;
        }
      }
      if (nvertices > UINT32_MAX - p->num_verts) {
        GPU_WARN_ONCE("world vertex limit exceeded: count=%zu face_vertices=%u",
                      nvertices, p->num_verts);
        goto cleanup;
      }
      nvertices += p->num_verts;
      const GLsizei count = (GLsizei)((p->num_verts - 2u) * 3u);
      nindices += count;
      if (nindices > GPU_INDEX_LIMIT) {
        GPU_WARN_ONCE("world index limit exceeded: count=%zu limit=%u", nindices, GPU_INDEX_LIMIT);
        goto cleanup;
      }

      if (tex && tex->px && tex->w && tex->h) {
        size_t index = 1;
        while (index < ndiffuse && diffuse[index].pixels != tex->px)
          index++;
        if (index == ndiffuse) {
          if (ndiffuse > SWAT3_TEX_CACHE_MAX) {
            GPU_WARN_ONCE("diffuse limit exceeded: ndiffuse=%zu limit=%u", ndiffuse,
                          (unsigned)SWAT3_TEX_CACHE_MAX);
            goto cleanup;
          }
          diffuse[index] = (struct atlas_tile){
            .w = tex->w, .h = tex->h, .index = index, .pixels = tex->px
          };
          tile_cutout[index] = has_nonopaque_texels(tex);
          ndiffuse++;
        }
        face->diffuse = index;
      }
      face->cutout = (p->flags & SWAT3_SCN_SURFACE_REFLECTIVE) || tile_cutout[face->diffuse];
      if (p->flowing && diffuse[face->diffuse].w > 1) {
        g->has_flowing = 1;
        g->flowing_cutouts |= face->cutout;
      }
      if (range) {
        if (face->cutout) {
          range->count_cutout += count;
          sub_v[m - 1].vcount_cutout += p->num_verts;
        } else {
          range->count_opaque += count;
          sub_v[m - 1].vcount_opaque += p->num_verts;
        }
      }
      if (p->lightmap_rgb && p->lmap_w && p->lmap_h) {
        if (!isfinite(p->u_off) || !isfinite(p->v_off)) {
          GPU_WARN_ONCE("non-finite lightmap offset: m=%zu i=%u u_off=%g v_off=%g",
                        m, i, p->u_off, p->v_off);
          goto cleanup;
        }
        lightmaps[nlightmaps] = (struct atlas_tile){
          .w = p->lmap_w, .h = p->lmap_h, .index = nlightmaps, .pixels = p->lightmap_rgb
        };
        face->lightmap = ++nlightmaps;
      }
    }
    if (range) {
      range->first_opaque = first_index;
      range->first_cutout = first_index + (uint32_t)range->count_opaque;
    } else {
      world_nindices = (GLsizei)nindices;
    }
  }

  if (!nindices || (ncells && build_portal_cells(g, s, ncells) != 0)) {
    GPU_WARN_ONCE("world indices or portal cells invalid: nindices=%zu ncells=%u", nindices, ncells);
    goto cleanup;
  }

  for (size_t i = 0; i < world.npolys; i++) {
    if (!faces[i].writes_depth)
      continue;
    const struct swat3_scn_poly *p = &world.polys[i];
    const uint32_t *corners = world.indices + p->first_corner;
    struct swat3_vec3 min = world.verts[corners[0]], max = min;
    double cx = 0, cz = 0;
    const int unassigned = p->cell_id >= ncells;
    for (uint32_t j = 0; j < p->num_verts; j++) {
      const struct swat3_vec3 pos = world.verts[corners[j]];
      if (unassigned) {
        cx += pos.x;
        cz += pos.z;
      }
      extend_bounds(&min, &max, pos);
    }
    unsigned chunk;
    if (unassigned) {
      const unsigned gx = world_grid_cell(cx / p->num_verts, wx0, wx1);
      const unsigned gz = world_grid_cell(cz / p->num_verts, wz0, wz1);
      chunk = ncells + gz * GPU_WORLD_GRID + gx;
    } else {
      chunk = p->cell_id;
    }
    const unsigned slot = chunk + (unsigned)faces[i].cutout * chunks_per_pass;
    faces[i].chunk = slot;
    if (chunks[slot].count) {
      extend_bounds(&chunks[slot].min, &chunks[slot].max, min);
      extend_bounds(&chunks[slot].min, &chunks[slot].max, max);
    } else {
      chunks[slot].min = min;
      chunks[slot].max = max;
    }
    chunks[slot].count += (GLsizei)((p->num_verts - 2u) * 3u);
    chunks[slot].vcount += p->num_verts;
  }

  /* Match vertex range order to index range order to keep each draw's index span tight. */
  uint32_t first_index = 0;
  uint32_t next_v = 0;
  for (unsigned slot = 0; slot < 2u * chunks_per_pass; slot++) {
    chunks[slot].next_vertex = next_v;
    next_v += chunks[slot].vcount;
    if (!chunks[slot].count)
      continue;
    if (g->nruns >= GPU_MAX_RUNS) {
      GPU_WARN_ONCE("world run limit exceeded: count=%u limit=%u", g->nruns, GPU_MAX_RUNS);
      goto cleanup;
    }
    const unsigned cell_slot = slot % chunks_per_pass;
    const struct swat3_vec3 min = chunks[slot].min, max = chunks[slot].max;
    const double dx = (double)max.x - min.x;
    const double dy = (double)max.y - min.y;
    const double dz = (double)max.z - min.z;
    const double radius = 0.5 * sqrt(dx * dx + dy * dy + dz * dz);
    chunks[slot].next_index = first_index;
    g->runs[g->nruns++] = (struct gpu_run){
      .first_index = first_index,
      .count = chunks[slot].count,
      .cell_id = cell_slot < ncells ? (int)cell_slot : -1,
      .cutout = slot >= chunks_per_pass,
      .center = {min.x + 0.5 * dx, min.y + 0.5 * dy, min.z + 0.5 * dz},
      .bmin = min,
      .bmax = max,
      .radius = radius <= FLT_MAX ? (float)radius : INFINITY,
      .has_bounds = 1
    };
    first_index += (uint32_t)chunks[slot].count;
  }
  for (size_t m = 0; m < nsubmodels; m++) {
    sub_v[m].next_opaque = next_v;
    next_v += sub_v[m].vcount_opaque;
    sub_v[m].next_cutout = next_v;
    next_v += sub_v[m].vcount_cutout;
  }
  if (next_v != nvertices) {
    GPU_WARN_ONCE("world vertex ranges disagree: packed=%u expected=%zu", next_v, nvertices);
    goto cleanup;
  }

  positions = malloc(nvertices * sizeof *positions);
  vertices = malloc(nvertices * sizeof *vertices);
  /* GLES reserves UINT16_MAX for fixed-index primitive restart. */
  const int short_indices = nvertices <= UINT16_MAX;
  const size_t index_size = short_indices ? sizeof(uint16_t) : sizeof(uint32_t);
  indices = malloc(nindices * index_size);
  if (!positions || !vertices || !indices)
    goto cleanup;
  GLint max_texture = 0;
  gl->GetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture);
  if (max_texture < 256)
    goto cleanup;
  unsigned atlas_limit = max_texture > GPU_ATLAS_LIMIT ? GPU_ATLAS_LIMIT : (unsigned)max_texture;
  gl->DeleteTextures(2, g->atlas);
  gl->GenTextures(2, g->atlas);
  unsigned lm_w = 0, lm_h = 0;
  if (upload_atlas(gl, g->atlas[0], diffuse, ndiffuse, 0, atlas_limit, NULL, NULL) ||
      upload_atlas(gl, g->atlas[1], lightmaps, nlightmaps, 1, atlas_limit, &lm_w, &lm_h))
    goto cleanup;
  g->lm_inv_w = lm_w ? 1.f / lm_w : 1.f;
  g->lm_inv_h = lm_h ? 1.f / lm_h : 1.f;

  face = faces;
  for (size_t m = 0; m <= nsubmodels; m++) {
    const struct swat3_scn_submodel *model = m ? &s->submodels[m - 1] : &world;
    const struct gpu_submodel *range = m ? &submodels[m - 1] : NULL;
    uint32_t opaque = range ? range->first_opaque : 0;
    uint32_t cutout = range ? range->first_cutout : 0;
    for (uint32_t i = 0; i < model->npolys; i++) {
      const struct gpu_face *current = &face[i];
      if (!current->writes_depth)
        continue;
      const struct swat3_scn_poly *p = &model->polys[i];
      float shade = 1.05f;
      if (p->plane_idx < model->nplanes) {
        const struct swat3_plane *plane = &model->planes[p->plane_idx];
        shade = 0.82f + 0.25f * fabsf(plane->ny) + 0.12f * fabsf(plane->nx);
      }
      const struct atlas_tile *tex = &diffuse[current->diffuse];
      const struct atlas_tile *lm = current->lightmap ? &lightmaps[current->lightmap - 1] : NULL;
      const uint32_t first = p->first_corner;
      uint32_t *next_vertex = range ? (current->cutout ? &sub_v[m - 1].next_cutout : &sub_v[m - 1].next_opaque)
                                    : &chunks[current->chunk].next_vertex;
      const uint32_t vbase = *next_vertex;
      *next_vertex += p->num_verts;
      /* Keep face order within each run and share the polygon's corner vertices. */
      for (uint32_t j = 0; j < p->num_verts; j++) {
        positions[vbase + j] = model->verts[model->indices[first + j]];
        make_vertex(&vertices[vbase + j], model, p, first + j, shade, tex, lm, range != NULL);
      }
      uint32_t *next_index = range ? (current->cutout ? &cutout : &opaque)
                                   : &chunks[current->chunk].next_index;
      uint32_t offset = *next_index;
      for (uint32_t j = 1; j + 1 < p->num_verts; j++) {
        uint32_t i1 = vbase + j, i2 = vbase + j + 1;
        if (!range && !current->cutout && p->plane_idx < model->nplanes) {
          const struct swat3_vec3 a = positions[vbase], b = positions[i1], c = positions[i2];
          const struct swat3_plane *pl = &model->planes[p->plane_idx];
          const double x1 = (double)b.x - a.x, y1 = (double)b.y - a.y, z1 = (double)b.z - a.z;
          const double x2 = (double)c.x - a.x, y2 = (double)c.y - a.y, z2 = (double)c.z - a.z;
          if ((y1*z2-z1*y2)*pl->nx + (z1*x2-x1*z2)*pl->ny + (x1*y2-y1*x2)*pl->nz < 0.0) {
            const uint32_t swap = i1; i1 = i2; i2 = swap;
          }
        }
        if (short_indices) {
          uint16_t *triangle = (uint16_t *)indices + offset;
          triangle[0] = (uint16_t)vbase;
          triangle[1] = (uint16_t)i1;
          triangle[2] = (uint16_t)i2;
        } else {
          uint32_t *triangle = (uint32_t *)indices + offset;
          triangle[0] = vbase;
          triangle[1] = i1;
          triangle[2] = i2;
        }
        offset += 3;
      }
      *next_index = offset;
    }
    face += model->npolys;
  }
  /* Store positions together for the GPU clipping and binning passes. */
  gl->BindVertexArray(g->world_vao);
  gl->BindBuffer(GL_ARRAY_BUFFER, g->positions);
  gl->BufferData(GL_ARRAY_BUFFER, nvertices * sizeof *positions, positions, GL_STATIC_DRAW);
  gl->VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof *positions, NULL);
  gl->EnableVertexAttribArray(0);
  gl->BindBuffer(GL_ARRAY_BUFFER, g->vertices);
  gl->BufferData(GL_ARRAY_BUFFER, nvertices * sizeof *vertices, vertices, GL_STATIC_DRAW);
  gl->BindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->indices);
  gl->BufferData(GL_ELEMENT_ARRAY_BUFFER, nindices * index_size, indices, GL_STATIC_DRAW);
#define ATTRIBUTE(index, field, count, type) \
  gl->VertexAttribPointer(index, count, type, GL_FALSE, sizeof *vertices, \
                          (const void *)offsetof(struct gpu_vertex, field)); \
  gl->EnableVertexAttribArray(index)
  ATTRIBUTE(1, uv, 2, GL_FLOAT);
  ATTRIBUTE(2, shade, 3, GL_FLOAT);
  ATTRIBUTE(3, diffuse, 4, GL_SHORT);
  ATTRIBUTE(4, lightmap, 4, GL_SHORT);
  ATTRIBUTE(5, lightmap_transform, 4, GL_FLOAT);
  gl->BindVertexArray(0);
#undef ATTRIBUTE
  if (gl->GetError() == GL_NO_ERROR) {
    g->nindices = world_nindices;
    g->index_size = index_size;
    g->submodels = submodels;
    g->nsubmodels = nsubmodels;
    g->last_sub_xfms = last_xfms;
    submodels = NULL;
    last_xfms = NULL;
    result = 0;
  }
cleanup:
    if (ncells)
      free(chunks);
    if (result != 0)
      reset_portal_cells(g);
    free(last_xfms);
    free(sub_v);
    free(submodels);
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

void swat3_gpu_world_set_submodels(struct swat3_gpu_world *g,
                                  const struct swat3_submodel_xfm *sub_xfms, size_t nsub_xfms)
{
  if (!g || g->unavailable)
    return;
  if (!sub_xfms)
    nsub_xfms = 0;
  g->sub_xfm_failed = 0;
  if (nsub_xfms > g->sub_xfm_capacity) {
    struct swat3_submodel_xfm *copy = nsub_xfms <= SIZE_MAX / sizeof *copy
      ? realloc(g->sub_xfms, nsub_xfms * sizeof *copy) : NULL;
    if (!copy) {
      g->sub_xfm_failed = 1;
      return;
    }
    g->sub_xfms = copy;
    g->sub_xfm_capacity = nsub_xfms;
  }
  if (nsub_xfms)
    memcpy(g->sub_xfms, sub_xfms, nsub_xfms * sizeof *sub_xfms);
  g->nsub_xfms = nsub_xfms;
}

int swat3_gpu_world_has_submodels(const struct swat3_gpu_world *g)
{
  return g && !g->unavailable && !g->sub_xfm_failed && g->nsubmodels != 0;
}

static size_t active_sub_xfms(const struct swat3_gpu_world *g)
{
  return g->nsub_xfms < g->nsubmodels ? g->nsub_xfms : g->nsubmodels;
}

static int sphere_in_frustum(double cx, double cy, double cz, double radius,
                             const struct swat3_camera_basis *cam,
                             double sx, double sy, double ox, double oy,
                             double near_z, double far_z)
{
  const double z = cx * cam->fwd.x + cy * cam->fwd.y + cz * cam->fwd.z;
  const double x = cx * cam->right.x + cy * cam->right.y + cz * cam->right.z;
  const double y = cx * cam->up.x + cy * cam->up.y + cz * cam->up.z;
  /* Invalid or degenerate inputs must conservatively remain visible. */
  if (!isfinite(z) || !isfinite(x) || !isfinite(y) || !isfinite(radius) ||
      !isfinite(sx) || !isfinite(sy) || !isfinite(ox) || !isfinite(oy)) return 1;
  /* Cover float rounding in the vertex shader and transformation uniforms. */
  radius += 1e-4 * (1.0 + fabs(cx) + fabs(cy) + fabs(cz) + radius);
  const double f = hypot(hypot(cam->fwd.x, cam->fwd.y), cam->fwd.z);
  if (z + radius * f < near_z || z - radius * f > far_z) return 0;
  const struct swat3_vec3 axes[] = {cam->right, cam->up};
  const double scales[] = {sx, sy}, offsets[] = {ox, oy}, coords[] = {x, y};
  for (int i = 0; i < 2; i++) for (int sign = -1; sign <= 1; sign += 2) {
    const double a = sign * scales[i];
    const double b = 1.0 + sign * offsets[i];
    const double nx = b * cam->fwd.x + a * axes[i].x;
    const double ny = b * cam->fwd.y + a * axes[i].y;
    const double nz = b * cam->fwd.z + a * axes[i].z;
    if (b * z + a * coords[i] + radius * hypot(hypot(nx, ny), nz) < -1e-4) return 0;
  }
  return 1;
}

struct world_frustum {
  double normals[5][3];
  double error_scale;
};

static struct world_frustum world_frustum_init(const struct swat3_camera_basis *cam,
                                                double sx, double sy, double ox, double oy)
{
  const double fwd[] = {cam->fwd.x, cam->fwd.y, cam->fwd.z};
  const double right[] = {cam->right.x, cam->right.y, cam->right.z};
  const double up[] = {cam->up.x, cam->up.y, cam->up.z};
  struct world_frustum frustum = {.error_scale = 1.0};
  for (int i = 0; i < 3; i++) {
    frustum.normals[0][i] = fwd[i];
    frustum.normals[1][i] = (1.0 + ox) * fwd[i] + sx * right[i];
    frustum.normals[2][i] = (1.0 - ox) * fwd[i] - sx * right[i];
    frustum.normals[3][i] = (1.0 + oy) * fwd[i] + sy * up[i];
    frustum.normals[4][i] = (1.0 - oy) * fwd[i] - sy * up[i];
    frustum.error_scale += (1.0 + fabs(ox) + fabs(oy)) * fabs(fwd[i]) +
                           (1.0 + fabs(sx)) * fabs(right[i]) +
                           (1.0 + fabs(sy)) * fabs(up[i]);
  }
  return frustum;
}

static int world_run_in_frustum(const struct gpu_run *run, struct swat3_vec3 eye,
                                 const struct world_frustum *frustum)
{
  const double lo[] = {(double)run->bmin.x - eye.x, (double)run->bmin.y - eye.y,
                       (double)run->bmin.z - eye.z};
  const double hi[] = {(double)run->bmax.x - eye.x, (double)run->bmax.y - eye.y,
                       (double)run->bmax.z - eye.z};
  double magnitude = 1.0;
  for (int i = 0; i < 3; i++)
    magnitude += fabs(lo[i]) + fabs(hi[i]);
  /* Bound the shader's float intermediates before cancellation in the planes. */
  const double bound = magnitude * frustum->error_scale;
  if (!(bound < 0.25 * FLT_MAX))
    return 1;
  const double slop = 1e-4 * bound;
  for (int p = 0; p < 5; p++) {
    const double *n = frustum->normals[p];
    double support = 0.0;
    for (int i = 0; i < 3; i++)
      support += n[i] * (n[i] < 0.0 ? lo[i] : hi[i]);
    if (support < (p == 0 ? 2.5 : 0.0) - slop)
      return 0;
  }
  return 1;
}

static int submodel_in_frustum(const struct gpu_submodel *sm,
                               const struct swat3_submodel_xfm *xf,
                               const struct swat3_camera_basis *cam, double near_z, double far_z)
{
  if (!sm->has_bounds || (xf && xf->hidden)) return 0;
  const struct brush_rotation rot = swat3_brush_rotation(xf);
  double cx = ((double)sm->bounds_min.x + sm->bounds_max.x) * .5;
  double cy = ((double)sm->bounds_min.y + sm->bounds_max.y) * .5;
  double cz = ((double)sm->bounds_min.z + sm->bounds_max.z) * .5;
  const double dx = ((double)sm->bounds_max.x - sm->bounds_min.x) * .5;
  const double dy = ((double)sm->bounds_max.y - sm->bounds_min.y) * .5;
  const double dz = ((double)sm->bounds_max.z - sm->bounds_min.z) * .5;
  double radius = sqrt(dx * dx + dy * dy + dz * dz);
  /* A sphere around the hinge encloses every orientation, including pitch. */
  if (rot.active) {
    const double x = cx - rot.hinge.x, y = cy - rot.hinge.y, z = cz - rot.hinge.z;
    radius += sqrt(x * x + y * y + z * z);
    cx = rot.hinge.x; cy = rot.hinge.y; cz = rot.hinge.z;
  }
  cx += rot.offset.x - cam->pos.x;
  cy += rot.offset.y - cam->pos.y;
  cz += rot.offset.z - cam->pos.z;
  return sphere_in_frustum(cx, cy, cz, radius, cam,
                           (double)cam->focal_x / cam->half_w,
                           (double)cam->focal_y / cam->half_h, 0, 0, near_z, far_z);
}

static int same_submodels(const struct swat3_gpu_world *g, const struct swat3_camera_basis *camera)
{
  const size_t count = active_sub_xfms(g);
  if (count != g->last_nsub_xfms)
    return 0;
  for (size_t i = 0; i < count; i++) {
    const struct swat3_submodel_xfm *a = &g->sub_xfms[i], *b = &g->last_sub_xfms[i];
    /* A brush outside the view may still cast a dynamic-light shadow into it. */
    if (!(camera->dlight_shadows && camera->ndlights) &&
        !submodel_in_frustum(&g->submodels[i], a, camera, 2.5, INFINITY) &&
        !submodel_in_frustum(&g->submodels[i], b, camera, 2.5, INFINITY))
      continue;
    if (a->hidden != b->hidden || a->yaw_deg != b->yaw_deg || a->pitch_deg != b->pitch_deg ||
        a->has_pitch != b->has_pitch || !same_position(a->axis, b->axis) ||
        !same_position(a->hinge, b->hinge) || !same_position(a->offset, b->offset))
      return 0;
  }
  return 1;
}

  static int same_camera(const struct swat3_camera_basis *a, const struct swat3_camera_basis *b)
  {
    if (!same_position(a->pos, b->pos) || !same_position(a->right, b->right) ||
        !same_position(a->up, b->up) || !same_position(a->fwd, b->fwd) ||
        a->focal_x != b->focal_x || a->focal_y != b->focal_y ||
        a->half_w != b->half_w || a->half_h != b->half_h ||
        a->flashlight_on != b->flashlight_on ||
        a->no_flash_shadow != b->no_flash_shadow || a->dlight_shadows != b->dlight_shadows ||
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
    /* Allow up to 1440p (30 MiB
     * packed SSBO) and retain the RGBA byte order of the direct readback. */
    if (pixels < 240u * 180u || pixels > 2560u * 1440u || SDL_BYTEORDER != SDL_LIL_ENDIAN)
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
                                  const struct swat3_camera_basis *camera, unsigned vw, unsigned vh)
  {
    gl->UseProgram(prog->shader);
    gl->Uniform3f(prog->eye, camera->pos.x, camera->pos.y, camera->pos.z);
    gl->Uniform3f(prog->right, camera->right.x, camera->right.y, camera->right.z);
    gl->Uniform3f(prog->up, camera->up.x, camera->up.y, camera->up.z);
    gl->Uniform3f(prog->forward, camera->fwd.x, camera->fwd.y, camera->fwd.z);
    gl->Uniform2f(prog->scale, 2.f * camera->focal_x / (float)vw,
                  2.f * camera->focal_y / (float)vh);
    gl->Uniform2f(prog->u_proj_offset, 2.f * camera->half_w / (float)vw - 1.f,
                  1.f - 2.f * camera->half_h / (float)vh);
    const int fog_active = camera->fog_enabled && camera->fog_end > camera->fog_start;
    if (fog_active || prog->fog_active) {
      const GLfloat color[4] = {camera->fog_r, camera->fog_g, camera->fog_b, (GLfloat)fog_active};
      gl->Uniform4fv(prog->u_fog_color, 1, color);
      if (fog_active) {
        const GLfloat span = camera->fog_end - camera->fog_start;
        gl->Uniform2f(prog->u_fog_start_span, camera->fog_start, fmaxf(1.f, span));
      }
      prog->fog_active = fog_active;
    }
  }

  static void reset_mesh_queue(struct swat3_gpu_world *g)
  {
    g->mesh_nverts = 0;
    g->mesh_nbatches = 0;
    g->mesh_vbo_uploaded = 0;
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
    const char *reason = NULL;
    if (!g || g->unavailable || !g->mesh_prog.shader || !verts || nverts < 3 || nverts % 3 ||
        nverts > GPU_MESH_VERT_LIMIT - g->mesh_nverts) {
      reason = "invalid input, unavailable renderer, or vertex limit";
      goto queue_fail;
    }

    const size_t needed = g->mesh_nverts + nverts;
    if (needed > g->mesh_vert_cap) {
      size_t cap = g->mesh_vert_cap ? g->mesh_vert_cap : 256;
      while (cap < needed)
        cap *= 2;
      struct swat3_gpu_mesh_vtx *storage = realloc(g->mesh_vertices, cap * sizeof *storage);
      if (!storage) { reason = "vertex allocation"; goto queue_fail; }
      g->mesh_vertices = storage;
      g->mesh_vert_cap = cap;
    }
    struct swat3_vec3 bmin = {0}, bmax = {0};
    int has_bounds = 0;
    if (!is_viewmodel && blend_mode == SWAT3_GPU_BLEND_OPAQUE) {
      bmin = (struct swat3_vec3){verts[0].x, verts[0].y, verts[0].z};
      bmax = bmin;
      has_bounds = isfinite(bmin.x) && isfinite(bmin.y) && isfinite(bmin.z);
      for (size_t i = 1; i < nverts && has_bounds; i++) {
        const struct swat3_vec3 v = {verts[i].x, verts[i].y, verts[i].z};
        if (!isfinite(v.x) || !isfinite(v.y) || !isfinite(v.z)) {
          has_bounds = 0;
          break;
        }
        bmin.x = fminf(bmin.x, v.x); bmax.x = fmaxf(bmax.x, v.x);
        bmin.y = fminf(bmin.y, v.y); bmax.y = fmaxf(bmax.y, v.y);
        bmin.z = fminf(bmin.z, v.z); bmax.z = fmaxf(bmax.z, v.z);
      }
    }
    struct gpu_mesh_batch *prev = g->mesh_nbatches ? &g->mesh_batches[g->mesh_nbatches - 1] : NULL;
    const int merge = prev && tex == prev->texture && blend_mode == prev->blend &&
      depth_write == prev->depth_write && is_viewmodel == prev->viewmodel &&
      prev->first + prev->count == g->mesh_nverts;
    if (!merge && g->mesh_nbatches == GPU_MESH_BATCH_LIMIT) { reason = "batch limit"; goto queue_fail; }
    if (!merge && g->mesh_nbatches == g->mesh_batch_cap) {
      const size_t cap = g->mesh_batch_cap ? 2 * g->mesh_batch_cap : 16;
      struct gpu_mesh_batch *storage = realloc(g->mesh_batches, cap * sizeof *storage);
      if (!storage) { reason = "batch allocation"; goto queue_fail; }
      g->mesh_batches = storage;
      g->mesh_batch_cap = cap;
    }
    memcpy(g->mesh_vertices + g->mesh_nverts, verts, nverts * sizeof *verts);
    g->mesh_vbo_uploaded = 0;
    if (merge) {
      prev->count += nverts;
      prev->has_bounds = prev->has_bounds && has_bounds;
      if (prev->has_bounds) {
        prev->bmin.x = fminf(prev->bmin.x, bmin.x); prev->bmax.x = fmaxf(prev->bmax.x, bmax.x);
        prev->bmin.y = fminf(prev->bmin.y, bmin.y); prev->bmax.y = fmaxf(prev->bmax.y, bmax.y);
        prev->bmin.z = fminf(prev->bmin.z, bmin.z); prev->bmax.z = fmaxf(prev->bmax.z, bmax.z);
      }
    } else {
      g->mesh_batches[g->mesh_nbatches++] = (struct gpu_mesh_batch){
        .texture = tex, .first = g->mesh_nverts, .count = nverts, .blend = blend_mode,
        .depth_write = depth_write, .viewmodel = is_viewmodel,
        .bmin = bmin, .bmax = bmax, .has_bounds = has_bounds
      };
    }
    g->mesh_nverts = needed;
    return 0;
  queue_fail:
    GPU_WARN_ONCE("queue tris failed: nverts=%zu mesh_nverts=%zu mesh_nbatches=%zu unavailable=%d shader=%u reason=%s",
                  nverts, g ? g->mesh_nverts : 0, g ? g->mesh_nbatches : 0,
                  g ? g->unavailable : 0, g ? g->mesh_prog.shader : 0, reason);
    return -1;
  }

  static void rgba_bytes(uint8_t *dst, const uint32_t *src, size_t count)
  {
    size_t i = 0;
  #if defined(SWAT3_GPU_NEON)
    for (; i + 4 <= count; i += 4)
      vst1q_u8(dst + 4 * i, vrev32q_u8(vreinterpretq_u8_u32(vld1q_u32(src + i))));
  #endif
    for (; i < count; i++) {
      const uint32_t pixel = src[i];
      dst[4 * i] = (uint8_t)(pixel >> 24);
      dst[4 * i + 1] = (uint8_t)(pixel >> 16);
      dst[4 * i + 2] = (uint8_t)(pixel >> 8);
      dst[4 * i + 3] = (uint8_t)pixel;
    }
  }

  static int bind_mesh_texture(struct swat3_gpu_world *g, const struct swat3_image *image, GLint has_tex)
  {
    struct gpu_gl *gl = &g->gl;
    if (!image || !image->px || !image->w || !image->h) {
      gl->Uniform1i(has_tex, 0);
      return 0;
    }
    gl->Uniform1i(has_tex, 1);
    if (image->w > g->mesh_tex_limit || image->h > g->mesh_tex_limit ||
        image->w > SIZE_MAX / 4 / image->h) {
      GPU_WARN_ONCE("mesh texture invalid: w=%u h=%u limit=%u gl_error=0x%x id=%u",
                    image->w, image->h, g->mesh_tex_limit, gl->GetError(), 0u);
      return -1;
    }

    /* Image storage may change or be recycled between flushes. */
    const size_t count = (size_t)image->w * image->h;
    uint64_t hash = UINT64_C(14695981039346656037);
    const size_t step = count > 8 ? count / 8 : 1;
    for (size_t i = 0; i < count; i += step)
      hash = (hash ^ image->px[i]) * UINT64_C(1099511628211);
    hash = (hash ^ image->px[count - 1]) * UINT64_C(1099511628211);
    hash = (hash ^ (uintptr_t)image->px) * UINT64_C(1099511628211);

    const uintptr_t key = (uintptr_t)image;
    const size_t slot = ((key >> 4) ^ (key >> 12)) & (GPU_MESH_TEXTURES - 1);
    struct gpu_mesh_texture *entry = &g->mesh_textures[slot];
    for (size_t i = 0; i < 16; i++) {
      struct gpu_mesh_texture *candidate = &g->mesh_textures[(slot + i) & (GPU_MESH_TEXTURES - 1)];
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
    if (!pixels) {
      GPU_WARN_ONCE("mesh texture allocation failed: w=%u h=%u limit=%u gl_error=0x%x id=%u",
                    image->w, image->h, g->mesh_tex_limit, gl->GetError(), entry->id);
      return -1;
    }
    rgba_bytes(pixels, image->px, count);
    if (!entry->id)
      gl->GenTextures(1, &entry->id);
    entry->used = 0;
    if (entry->id) {
      texture_storage(gl, entry->id, image->w, image->h, GL_RGBA, GL_LINEAR, pixels);
      if (gl->GenerateMipmap && image->w >= 4 && image->h >= 4) {
        gl->GenerateMipmap(GL_TEXTURE_2D);
        gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
      }
    }
    free(pixels);
    const GLenum err = gl->GetError();
    if (err != GL_NO_ERROR || !entry->id) {
      GPU_WARN_ONCE("mesh texture upload failed: w=%u h=%u limit=%u gl_error=0x%x id=%u",
                    image->w, image->h, g->mesh_tex_limit, err, entry->id);
      return -1;
    }
    *entry = (struct gpu_mesh_texture){
      key, image->w, image->h, hash, ++g->mesh_texture_clock, entry->id
    };
    return 0;
  }

  static int draw_mesh_batch(struct swat3_gpu_world *g, const struct gpu_mesh_batch *batch,
                             GLint has_tex, GLint blend, const struct swat3_image **last_tex, int *last_blend,
                             int *last_depth_write)
  {
    struct gpu_gl *gl = &g->gl;
    if (*last_tex != batch->texture) {
      if (bind_mesh_texture(g, batch->texture, has_tex) != 0)
        return -1;
      *last_tex = batch->texture;
    }
    if (*last_depth_write != batch->depth_write) {
      gl->DepthMask(batch->depth_write ? GL_TRUE : GL_FALSE);
      *last_depth_write = batch->depth_write;
    }
    if (*last_blend != batch->blend) {
      gl->Uniform1i(blend, batch->blend);
      if (batch->blend == SWAT3_GPU_BLEND_OPAQUE) {
        gl->Disable(GL_BLEND);
      } else {
        if (*last_blend == SWAT3_GPU_BLEND_OPAQUE)
          gl->Enable(GL_BLEND);
        switch (batch->blend) {
        case SWAT3_GPU_BLEND_ADDITIVE: gl->BlendFunc(GL_SRC_ALPHA, GL_ONE); break;
        case SWAT3_GPU_BLEND_MULTIPLY: gl->BlendFunc(GL_DST_COLOR, GL_ZERO); break;
        case SWAT3_GPU_BLEND_MODULATE2X: gl->BlendFunc(GL_DST_COLOR, GL_SRC_COLOR); break;
        default: gl->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); break;
        }
      }
      *last_blend = batch->blend;
    }
    gl->DrawArrays(GL_TRIANGLES, (GLint)batch->first, (GLsizei)batch->count);
    return 0;
  }

  static void sort_opaque_batches(const struct gpu_mesh_batch *batches, size_t nbatches,
                                  int viewmodel, uint16_t *order, size_t *out_count)
  {
    size_t count = 0;
    for (size_t i = 0; i < nbatches; i++) {
      if ((batches[i].viewmodel != 0) != (viewmodel != 0) ||
          batches[i].blend != SWAT3_GPU_BLEND_OPAQUE)
        continue;
      size_t j = count++;
      while (j > 0 && (uintptr_t)batches[order[j - 1]].texture > (uintptr_t)batches[i].texture) {
        order[j] = order[j - 1];
        j--;
      }
      order[j] = (uint16_t)i;
    }
    *out_count = count;
  }

  static void upload_mesh_vbo(struct swat3_gpu_world *g, int slot)
  {
    struct gpu_gl *gl = &g->gl;
    const size_t bytes = g->mesh_nverts * sizeof *g->mesh_vertices;
    gl->BindBuffer(GL_ARRAY_BUFFER, g->mesh_vbo[slot]);
    gl->BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)bytes, g->mesh_vertices, GL_STREAM_DRAW);
    g->mesh_vbo_cap[slot] = bytes;
    g->mesh_vbo_uploaded = 1;
  }

  static int draw_queued_dynamic_meshes(struct swat3_gpu_world *g,
                                        const struct swat3_camera_basis *camera, int color_only, int mslot)
  {
    const size_t count = g->mesh_nbatches;
    const int direct_mesh = color_only && g->mesh_direct_prog.shader;
    struct gpu_world_prog *mesh = direct_mesh ? &g->mesh_direct_prog : &g->mesh_prog;
    GLint has_tex = direct_mesh ? g->mesh_direct_has_tex : g->mesh_has_tex;
    GLint blend = direct_mesh ? g->mesh_direct_blend : g->mesh_blend;
    GLint tex = direct_mesh ? g->mesh_direct_tex : g->mesh_tex;
    GLint viewmodel = direct_mesh ? g->mesh_direct_viewmodel : g->mesh_viewmodel;

    struct gpu_gl *gl = &g->gl;
    const GLenum outputs[] = {GL_COLOR_ATTACHMENT0, GPU_COLOR1};
    gl->Viewport(0, 0, (GLsizei)g->width, (GLsizei)g->height);
    gl->ActiveTexture(GL_TEXTURE0);
    set_camera_uniforms(gl, mesh, camera, g->width, g->height);
    gl->Uniform1i(tex, 0);
    gl->BindVertexArray(g->mesh_vao[mslot]);
    if (!g->mesh_vbo_uploaded)
      upload_mesh_vbo(g, mslot);
    reset_mesh_queue(g);

    int ok = 1, viewmodel_started = 0;
    for (int pass = 0; pass < 3 && ok; pass++) {
      int any = 0;
      for (size_t i = 0; i < count; i++) {
        const struct gpu_mesh_batch *batch = &g->mesh_batches[i];
        const int batch_pass = batch->viewmodel ? 2 : (batch->blend != SWAT3_GPU_BLEND_OPAQUE);
        if (batch_pass == pass) {
          any = 1;
          break;
        }
      }
      if (!any)
        continue;
      const struct swat3_image *last_tex = (const struct swat3_image *)(uintptr_t)1;
      int last_blend = SWAT3_GPU_BLEND_OPAQUE, last_depth_write = -1;
      gl->Uniform1i(viewmodel, pass == 2);
      gl->DrawBuffers(color_only || pass == 1 ? 1 : 2, outputs);
      uint16_t order[GPU_MESH_BATCH_LIMIT];
      size_t sorted_count = 0;
      if (pass == 0) sort_opaque_batches(g->mesh_batches, count, 0, order, &sorted_count);
      const size_t draw_count = pass == 0 ? sorted_count : count;
      for (size_t i = 0; i < draw_count && ok; i++) {
        const struct gpu_mesh_batch *batch = &g->mesh_batches[pass == 0 ? order[i] : i];
        const int batch_pass = batch->viewmodel ? 2 : (batch->blend != SWAT3_GPU_BLEND_OPAQUE);
        if (batch_pass != pass)
          continue;
        if (pass == 2 && !viewmodel_started) {
          gl->DepthMask(GL_TRUE);
          gl->Clear(GL_DEPTH_BUFFER_BIT);
          viewmodel_started = 1;
        }
        ok = draw_mesh_batch(g, batch, has_tex, blend, &last_tex, &last_blend, &last_depth_write) == 0;
        if (!ok) {
          GPU_WARN_ONCE("dynamic mesh failed: pass=%d first=%zu count=%zu blend=%d texture=%p gl_error=0x%x",
                        pass, batch->first, batch->count, batch->blend, (void *)batch->texture, gl->GetError());
        }
      }
    }
    gl->Disable(GL_BLEND);
    gl->DepthMask(GL_TRUE);
    gl->BindVertexArray(0);
    if (!color_only)
      gl->DrawBuffers(2, outputs);
    gl->ActiveTexture(GL_TEXTURE0);
    gl->BindTexture(GL_TEXTURE_2D, 0);
    return ok ? 0 : -1;
  }

  struct dynamic_pixels_ctx { struct swat3_gpu_world *g; struct swat3_canvas *canvas; int download; };

  static void dynamic_pixels_rows(unsigned y0, unsigned y1, void *arg)
  {
    struct dynamic_pixels_ctx *ctx = arg;
    const size_t width = ctx->g->width;
    for (unsigned y = y0; y < y1; y++) {
      uint8_t *rgba = ctx->g->dyn_rgba + 4 * (size_t)(ctx->g->height - 1 - y) * width;
      uint32_t *pixels = ctx->canvas->fb + (size_t)y * width;
      if (!ctx->download) {
        rgba_bytes(rgba, pixels, width);
      } else {
        size_t x = 0;
      #if defined(SWAT3_GPU_NEON)
        for (; x + 4 <= width; x += 4)
          vst1q_u32(pixels + x, vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(rgba + 4 * x))));
      #endif
        for (; x < width; x++) {
          const uint8_t *p = rgba + 4 * x;
          pixels[x] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
        }
      }
    }
  }

  int swat3_gpu_world_flush_dynamic(struct swat3_gpu_world *g, struct swat3_canvas *canvas,
                                    const struct swat3_camera_basis *camera)
  {
    if (!g || !g->mesh_nbatches)
      return 0;
    const size_t nverts = g->mesh_nverts;
    if (g->unavailable || !canvas || !canvas->fb || !camera ||
        canvas->w != g->width || canvas->h != g->height)
      goto discard_queue;
    if (!g->dyn_rgba) {
      g->dyn_rgba = malloc((size_t)g->width * g->height * 4);
      if (!g->dyn_rgba)
        goto discard_queue;
    }

    const struct egl_binding previous = binding(&g->egl);
    if (!g->egl.MakeCurrent(g->display, g->surface, g->surface, g->context))
      goto discard_queue;

    struct gpu_gl *gl = &g->gl;
    swat3_lsan_external_begin();
    /* Seed the blend destination with the composited canvas in GL row order. */
    struct dynamic_pixels_ctx pixels = {g, canvas, 0};
    swat3_raster_parallel_rows(0, g->height, dynamic_pixels_rows, &pixels);
    gl->ActiveTexture(GL_TEXTURE0);
    gl->BindTexture(GL_TEXTURE_2D, g->dyn_bg_tex);
    gl->TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)g->width, (GLsizei)g->height,
                      GL_RGBA, GL_UNSIGNED_BYTE, g->dyn_rgba);
    gl->BindFramebuffer(GL_FRAMEBUFFER, g->framebuffer);
    gl->Viewport(0, 0, (GLsizei)g->width, (GLsizei)g->height);
    const GLenum outputs[] = {GL_COLOR_ATTACHMENT0, GPU_COLOR1};
    gl->DrawBuffers(1, outputs);
    gl->DepthMask(GL_TRUE);
    if (!g->view_valid || !same_camera(&g->last_view, camera))
      gl->Clear(GL_DEPTH_BUFFER_BIT);
    gl->Disable(GL_DEPTH_TEST);
    gl->Disable(GL_BLEND);
    gl->DepthMask(GL_FALSE);
    gl->UseProgram(g->blit_prog);
    gl->Uniform1i(g->blit_tex, 0);
    /* The fullscreen triangle uses gl_VertexID and an attribute-free VAO. */
    gl->BindVertexArray(g->blit_vao);
    gl->BindBuffer(GL_ARRAY_BUFFER, 0);
    gl->DrawArrays(GL_TRIANGLES, 0, 3);
    gl->BindVertexArray(0);
    gl->Enable(GL_DEPTH_TEST);
    gl->DepthMask(GL_TRUE);
    gl->BindTexture(GL_TEXTURE_2D, 0);
    g->view_valid = 0;
    int ok = draw_queued_dynamic_meshes(g, camera, 0, 0) == 0;
    if (ok) {
      if (g->pack_shader && g->pack_buffer) {
        const size_t bytes = (size_t)g->width * g->height * 4;
        submit_packed_readback(g);
        const void *mapped = gl->MapBufferRange(GPU_STORAGE_BUFFER, 0, bytes, GPU_MAP_READ_BIT);
        if (mapped) {
          memcpy(g->dyn_rgba, mapped, bytes);
          ok = gl->UnmapBuffer(GPU_STORAGE_BUFFER);
        } else {
          ok = 0;
        }
        gl->BindFramebuffer(GL_FRAMEBUFFER, g->framebuffer);
        gl->ActiveTexture(GL_TEXTURE0);
        gl->BindTexture(GL_TEXTURE_2D, 0);
        gl->ActiveTexture(GL_TEXTURE1);
        gl->BindTexture(GL_TEXTURE_2D, 0);
        gl->ActiveTexture(GL_TEXTURE0);
        if (!ok) {
          while (gl->GetError() != GL_NO_ERROR) {}
          gl->BindFramebuffer(GL_FRAMEBUFFER, g->framebuffer);
          gl->ReadBuffer(GL_COLOR_ATTACHMENT0);
          gl->ReadPixels(0, 0, g->width, g->height, GL_RGBA, GL_UNSIGNED_BYTE, g->dyn_rgba);
          ok = (gl->GetError() == GL_NO_ERROR);
        }
      } else {
        gl->ReadBuffer(GL_COLOR_ATTACHMENT0);
        gl->ReadPixels(0, 0, g->width, g->height, GL_RGBA, GL_UNSIGNED_BYTE, g->dyn_rgba);
      }
    }
    ok = (gl->GetError() == GL_NO_ERROR) && ok;
    swat3_lsan_external_end();
    if (!restore_binding(g, previous)) {
      g->unavailable = 1;
      return -1;
    }
    if (!ok)
      return -1;

    pixels.download = 1;
    swat3_raster_parallel_rows(0, g->height, dynamic_pixels_rows, &pixels);
    g->mesh_tri_count += nverts / 3;
    return 0;

  discard_queue:
    reset_mesh_queue(g);
    return -1;
  }

  uint64_t swat3_gpu_world_dynamic_tri_count(const struct swat3_gpu_world *g)
  {
    return g ? g->mesh_tri_count + g->mesh_nverts / 3 : 0;
  }

  static const float flash_scale = 1.3032254f; /* cot(37.5 degrees) */
  static const float flash_far = 760.f;

  struct shadow_plane_lengths {
    double forward, side[2][2];
  };

  static struct shadow_plane_lengths shadow_plane_lengths(const struct swat3_camera_basis *cam,
                                                          float scale)
  {
    struct shadow_plane_lengths lengths;
    lengths.forward = hypot(hypot(cam->fwd.x, cam->fwd.y), cam->fwd.z);
    const struct swat3_vec3 axes[] = {cam->right, cam->up};
    for (int i = 0; i < 2; i++) for (int sign = -1; sign <= 1; sign += 2) {
      const double a = sign * (double)scale;
      const double nx = cam->fwd.x + a * axes[i].x;
      const double ny = cam->fwd.y + a * axes[i].y;
      const double nz = cam->fwd.z + a * axes[i].z;
      lengths.side[i][sign > 0] = hypot(hypot(nx, ny), nz);
    }
    return lengths;
  }

  /* Return a mask of clip planes strictly outside a conservative sphere. */
  static unsigned flash_outside(struct swat3_vec3 center, double radius,
                                struct swat3_vec3 eye, const struct swat3_camera_basis *cam,
                                float scale, float far_z,
                                const struct shadow_plane_lengths *lengths)
  {
    const double cx = (double)center.x - eye.x, cy = (double)center.y - eye.y;
    const double cz = (double)center.z - eye.z;
    const double z = cx * cam->fwd.x + cy * cam->fwd.y + cz * cam->fwd.z;
    const double x = cx * cam->right.x + cy * cam->right.y + cz * cam->right.z;
    const double y = cx * cam->up.x + cy * cam->up.y + cz * cam->up.z;
    if (!isfinite(z) || !isfinite(x) || !isfinite(y) || !isfinite(radius)) return 0;
    radius += 1e-4 * (1.0 + fabs(center.x) + fabs(center.y) + fabs(center.z) +
                      fabs(eye.x) + fabs(eye.y) + fabs(eye.z) + radius);
    const double f = lengths->forward;
    unsigned mask = (z + radius * f < 2.0 - 1e-4 ? 1u : 0u) |
                    (z - radius * f > far_z + 1e-4 ? 2u : 0u);
    const double coords[] = {x, y};
    for (int i = 0; i < 2; i++) for (int sign = -1; sign <= 1; sign += 2) {
      const double a = sign * (double)scale;
      if (z + a * coords[i] + radius * lengths->side[i][sign > 0] < -1e-4)
        mask |= 1u << (2 + 2 * i + (sign > 0));
    }
    return mask;
  }

  static struct swat3_vec3 flashlight_eye(const struct swat3_camera_basis *camera)
  {
    return (struct swat3_vec3){
      camera->pos.x + 4.5f * camera->right.x - 3.5f * camera->up.x,
      camera->pos.y + 4.5f * camera->right.y - 3.5f * camera->up.y,
      camera->pos.z + 4.5f * camera->right.z - 3.5f * camera->up.z
    };
  }

  static void set_world_uniforms(struct swat3_gpu_world *g, struct gpu_world_prog *prog,
                                 const struct swat3_camera_basis *camera,
                                 const struct swat3_camera_basis *flash_camera,
                                 float flow_phase, unsigned vw, unsigned vh, int skip_relief)
  {
    struct gpu_gl *gl = &g->gl;
    set_camera_uniforms(gl, prog, camera, vw, vh);
    gl->Uniform3f(prog->size, (float)vw, (float)vh, flow_phase);
    gl->Uniform1i(prog->flashlight, flash_camera->flashlight_on);
    const int flash_shadow_ok = flash_camera->flashlight_on && !flash_camera->no_flash_shadow &&
                                g->flash_shadow_ok;
    gl->Uniform1i(prog->u_flash_shadow_ok, flash_shadow_ok);
    if (flash_camera->flashlight_on) {
      const struct swat3_vec3 eye = flashlight_eye(flash_camera);
      gl->Uniform3f(prog->u_flash_eye, eye.x, eye.y, eye.z);
      gl->Uniform3f(prog->u_flash_forward, flash_camera->fwd.x, flash_camera->fwd.y, flash_camera->fwd.z);
      if (flash_shadow_ok) {
        gl->Uniform1i(prog->u_flash_shadow, 2);
        gl->Uniform3f(prog->u_flash_right, flash_camera->right.x, flash_camera->right.y, flash_camera->right.z);
        gl->Uniform3f(prog->u_flash_up, flash_camera->up.x, flash_camera->up.y, flash_camera->up.z);
        gl->Uniform1f(prog->u_flash_scale, flash_scale);
      }
    }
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
    if (g->dlight_shadow_count) {
      gl->Uniform1i(prog->u_dlight_shadow_count, g->dlight_shadow_count);
      gl->Uniform2i(prog->u_dlight_shadow_idx, g->dlight_shadow_idx[0], g->dlight_shadow_idx[1]);
      gl->Uniform4fv(prog->u_dlight_shadow_basis, 3 * g->dlight_shadow_count,
                     &g->dlight_shadow_basis[0][0][0]);
      gl->Uniform1i(prog->u_dlight_shadow[0], 3);
      gl->Uniform1i(prog->u_dlight_shadow[1], 4);
    }
    gl->Uniform1i(prog->diffuse, 0);
    gl->Uniform1i(prog->lightmap, 1);
    gl->Uniform2f(prog->u_lm_inv_size, g->lm_inv_w, g->lm_inv_h);
    gl->Uniform1i(prog->u_skip_relief, skip_relief);
  }

  static void set_brush_uniforms(struct gpu_gl *gl, const struct gpu_world_prog *prog,
                                 const struct swat3_submodel_xfm *xfm, int brush)
  {
    const struct brush_rotation r = swat3_brush_rotation(xfm);
    const float hinge[4] = {r.hinge.x, r.hinge.y, r.hinge.z, r.sine};
    const float offset[4] = {r.offset.x, r.offset.y, r.offset.z, r.cosine};
    const float axis[4] = {r.axis.x, r.axis.y, r.axis.z, r.pitch_cosine};
    const float pitch[4] = {r.pitch_axis.x, r.pitch_axis.y, r.pitch_axis.z, r.pitch_sine};
    gl->Uniform4fv(prog->u_brush_hinge, 1, hinge);
    gl->Uniform4fv(prog->u_brush_offset, 1, offset);
    gl->Uniform4fv(prog->u_brush_axis, 1, axis);
    gl->Uniform4fv(prog->u_brush_pitch, 1, pitch);
    gl->Uniform1i(prog->u_brush_mode, !brush ? 0 :
                  !r.active ? 1 : (r.has_pitch ? 4 : 2) + r.has_axis);
  }

  static void setup_shadow_programs(struct swat3_gpu_world *g)
  {
    struct gpu_gl *gl = &g->gl;
    g->shadow_programs_checked = 1;
    const GLuint vs = compile_shader(gl, GL_VERTEX_SHADER, flash_vs_source);
    if (!vs)
      return;
    const int linked = link_world_prog(gl, &g->flash_prog, vs, flash_fs_source, NULL) == 0;
    gl->DeleteShader(vs);
    if (!linked)
      return;
    const GLuint mesh_vs = compile_shader(gl, GL_VERTEX_SHADER, flash_mesh_vs_source);
    const int mesh_linked = mesh_vs &&
      link_world_prog(gl, &g->flash_mesh_prog, mesh_vs, flash_fs_source, NULL) == 0;
    if (mesh_vs) gl->DeleteShader(mesh_vs);
    if (!mesh_linked) {
      gl->DeleteProgram(g->flash_prog.shader);
      g->flash_prog.shader = 0;
    }
  }

  static int setup_shadow_target(struct gpu_gl *gl, GLuint *fbo, GLuint *depth, GLenum unit)
  {
    GLint draw_fbo, read_fbo, active_texture, previous_texture;
    gl->GetIntegerv(GL_FRAMEBUFFER_BINDING, &draw_fbo);
    gl->GetIntegerv(GPU_READ_FRAMEBUFFER_BINDING, &read_fbo);
    gl->GetIntegerv(GL_ACTIVE_TEXTURE, &active_texture);
    gl->ActiveTexture(unit);
    gl->GetIntegerv(GL_TEXTURE_BINDING_2D, &previous_texture);
    gl->GenTextures(1, depth);
    gl->BindTexture(GL_TEXTURE_2D, *depth);
    gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl->TexParameteri(GL_TEXTURE_2D, GPU_TEXTURE_COMPARE_MODE, GL_NONE);
    gl->TexImage2D(GL_TEXTURE_2D, 0, GPU_DEPTH24, GPU_SHADOW_SIZE, GPU_SHADOW_SIZE,
                   0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
    gl->GenFramebuffers(1, fbo);
    gl->BindFramebuffer(GL_FRAMEBUFFER, *fbo);
    gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, *depth, 0);
    const GLenum no_color = GL_NONE;
    gl->DrawBuffers(1, &no_color);
    gl->ReadBuffer(GL_NONE);
    const GLenum status = gl->CheckFramebufferStatus(GL_FRAMEBUFFER);
    const int ok = gl->GetError() == GL_NO_ERROR && *fbo && *depth &&
                   status == GL_FRAMEBUFFER_COMPLETE;
    gl->BindFramebuffer(GPU_DRAW_FRAMEBUFFER, (GLuint)draw_fbo);
    gl->BindFramebuffer(GPU_READ_FRAMEBUFFER, (GLuint)read_fbo);
    /* The existing flashlight path keeps its texture on reserved unit 2. */
    if (unit != GL_TEXTURE2 || !ok)
      gl->BindTexture(GL_TEXTURE_2D, (GLuint)previous_texture);
    gl->ActiveTexture((GLenum)active_texture);
    if (!ok) {
      while (gl->GetError() != GL_NO_ERROR) {}
      gl->DeleteFramebuffers(1, fbo);
      gl->DeleteTextures(1, depth);
      *fbo = *depth = 0;
    }
    return ok;
  }

  struct portal_rect {
    float x0, y0, x1, y1;
    uint8_t valid;
  };

  static struct portal_rect project_portal(const struct gpu_portal *p,
                                           const struct swat3_camera_basis *cam,
                                           float sx, float sy, float ox, float oy,
                                           float near_z, float far_z)
  {
    struct swat3_vec3 points[8], poly[8];
    const unsigned npoints = p->has_aperture ? 4u : 8u;
    int any_front = 0, any_behind = 0, any_near = 0;
    for (unsigned i = 0; i < npoints; i++) {
      const struct swat3_vec3 pos = p->has_aperture ? p->aperture[i] : (struct swat3_vec3){
        i & 1u ? p->bmax.x : p->bmin.x,
        i & 2u ? p->bmax.y : p->bmin.y,
        i & 4u ? p->bmax.z : p->bmin.z
      };
      const float x = pos.x - cam->pos.x, y = pos.y - cam->pos.y, z = pos.z - cam->pos.z;
      points[i] = (struct swat3_vec3){
        x * cam->right.x + y * cam->right.y + z * cam->right.z,
        x * cam->up.x + y * cam->up.y + z * cam->up.z,
        x * cam->fwd.x + y * cam->fwd.y + z * cam->fwd.z
      };
      any_front |= points[i].z >= near_z;
      any_behind |= points[i].z < near_z;
      any_near |= points[i].z <= far_z;
    }
    if (!any_front || !any_near)
      return (struct portal_rect){0};
    if (!p->has_aperture && any_behind)
      return (struct portal_rect){-1.f, -1.f, 1.f, 1.f, 1};

    unsigned nverts = npoints;
    if (p->has_aperture) {
      nverts = 0;
      struct swat3_vec3 a = points[npoints - 1];
      for (unsigned i = 0; i < npoints; i++) {
        const struct swat3_vec3 b = points[i];
        if ((a.z >= near_z) != (b.z >= near_z)) {
          const float t = (near_z - a.z) / (b.z - a.z);
          poly[nverts++] = (struct swat3_vec3){a.x + t * (b.x - a.x),
                                               a.y + t * (b.y - a.y), near_z};
        }
        if (b.z >= near_z)
          poly[nverts++] = b;
        a = b;
      }
    } else {
      memcpy(poly, points, sizeof poly);
    }

    float min_z = INFINITY;
    struct portal_rect rect = {INFINITY, INFINITY, -INFINITY, -INFINITY, 1};
    for (unsigned i = 0; i < nverts; i++) {
      const struct swat3_vec3 v = poly[i];
      const float nx = (v.x / v.z) * sx + ox, ny = (v.y / v.z) * sy + oy;
      min_z = fminf(min_z, v.z);
      rect.x0 = fminf(rect.x0, nx);
      rect.y0 = fminf(rect.y0, ny);
      rect.x1 = fmaxf(rect.x1, nx);
      rect.y1 = fmaxf(rect.y1, ny);
    }
    if (min_z > far_z)
      return (struct portal_rect){0};
    rect.x0 = fmaxf(rect.x0, -1.f);
    rect.y0 = fmaxf(rect.y0, -1.f);
    rect.x1 = fminf(rect.x1, 1.f);
    rect.y1 = fminf(rect.y1, 1.f);
    return rect;
  }

  static void compute_visible_cells(const struct swat3_gpu_world *g,
                                    const struct swat3_camera_basis *cam, int start_cell,
                                    float sx, float sy, float ox, float oy, float near_z, float far_z,
                                    uint8_t vis[GPU_MAX_PORTAL_CELLS])
  {
    static int no_portal_cull = -1;
    if (no_portal_cull < 0)
      no_portal_cull = getenv("SWAT3_NO_PORTAL_CULL") != NULL;
    if (!g->use_portal_cells || no_portal_cull || start_cell < 0 ||
        (unsigned)start_cell >= g->nportal_cells || !g->portals) {
      memset(vis, 1, GPU_MAX_PORTAL_CELLS);
      return;
    }
    memset(vis, 0, GPU_MAX_PORTAL_CELLS);
    struct portal_rect crect[GPU_MAX_PORTAL_CELLS] = {0};
    uint8_t inq[GPU_MAX_PORTAL_CELLS] = {0};
    uint16_t q[512];
    unsigned qh = 0, qt = 0, pops = 0;
    const struct portal_rect fullscreen = {-1.f, -1.f, 1.f, 1.f, 1};
    const float slop = 12.f;
    crect[start_cell] = fullscreen;
    vis[start_cell] = inq[start_cell] = 1;
    q[qt++] = (uint16_t)start_cell;
    for (uint32_t i = g->portal_off[start_cell]; i < g->portal_off[start_cell + 1]; i++) {
      const struct gpu_portal *p = &g->portals[i];
      if (cam->pos.x < p->bmin.x - slop || cam->pos.x > p->bmax.x + slop ||
          cam->pos.y < p->bmin.y - slop || cam->pos.y > p->bmax.y + slop ||
          cam->pos.z < p->bmin.z - slop || cam->pos.z > p->bmax.z + slop)
        continue;
      crect[p->dst] = fullscreen;
      vis[p->dst] = 1;
      if (!inq[p->dst] && qt - qh < 512u) {
        q[qt++ % 512u] = p->dst;
        inq[p->dst] = 1;
      }
    }

    while (qh != qt && pops < 2048u) {
      const unsigned c = q[qh++ % 512u];
      const struct portal_rect r = crect[c];
      inq[c] = 0;
      pops++;
      for (uint32_t i = g->portal_off[c]; i < g->portal_off[c + 1]; i++) {
        const struct gpu_portal *p = &g->portals[i];
        if (p->has_aperture) {
          /* The compiled normal points into cell A. */
          const float side = (cam->pos.x - p->aperture[0].x) * p->normal.x +
                             (cam->pos.y - p->aperture[0].y) * p->normal.y +
                             (cam->pos.z - p->aperture[0].z) * p->normal.z;
          if ((p->from_a && side < -slop) || (!p->from_a && side > slop))
            continue;
        }
        const struct portal_rect pr = project_portal(p, cam, sx, sy, ox, oy, near_z, far_z);
        if (!pr.valid)
          continue;
        struct portal_rect next = {
          fmaxf(r.x0, pr.x0), fmaxf(r.y0, pr.y0), fminf(r.x1, pr.x1), fminf(r.y1, pr.y1), 1
        };
        if (!(next.x0 < next.x1 && next.y0 < next.y1))
          continue;

        vis[p->dst] = 1;
        struct portal_rect *prev = &crect[p->dst];
        if (prev->valid) {
          const float eps = 1e-4f;
          if (prev->x0 - next.x0 <= eps && prev->y0 - next.y0 <= eps &&
              next.x1 - prev->x1 <= eps && next.y1 - prev->y1 <= eps)
            continue;
          next.x0 = fminf(next.x0, prev->x0);
          next.y0 = fminf(next.y0, prev->y0);
          next.x1 = fmaxf(next.x1, prev->x1);
          next.y1 = fmaxf(next.y1, prev->y1);
        }
        *prev = next;
        if (!inq[p->dst] && qt - qh < 512u) {
          q[qt++ % 512u] = p->dst;
          inq[p->dst] = 1;
        }
      }
    }
  }

  int swat3_gpu_world_cell_visible(const struct swat3_gpu_world *g, uint32_t cell_id)
  {
    return !g || !g->frame_vis_valid || cell_id >= g->nportal_cells || g->frame_vis_cells[cell_id] != 0;
  }

  static void prepare_frame_visible_cells(struct swat3_gpu_world *g,
                                           const struct swat3_camera_basis *camera, int cam_cell)
  {
    if (g->nindices <= 0 || !g->use_portal_cells || cam_cell < 0 ||
        (unsigned)cam_cell >= g->nportal_cells)
      return;
    const float sx = 2.f * camera->focal_x / (float)g->width;
    const float sy = 2.f * camera->focal_y / (float)g->height;
    const float ox = 2.f * camera->half_w / (float)g->width - 1.f;
    const float oy = 1.f - 2.f * camera->half_h / (float)g->height;
    compute_visible_cells(g, camera, cam_cell, sx, sy, ox, oy, 2.5f, INFINITY, g->frame_vis_cells);
    g->frame_vis_valid = 1;
    g->frame_vis_cam = camera;
  }

  static void draw_world_indices(const struct swat3_gpu_world *g, GLsizei count, uint32_t first)
  {
    const GLenum type = g->index_size == sizeof(uint16_t) ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;
    g->gl.DrawElements(GL_TRIANGLES, count, type,
                       first ? (const void *)((uintptr_t)first * g->index_size) : NULL);
  }

  static void draw_shadow_map(struct swat3_gpu_world *g, const struct swat3_camera_basis *camera,
                              int start_cell,
                              struct swat3_vec3 eye, GLuint fbo, float scale, float far_z,
                              int cull_brushes, int include_meshes, int mslot,
                              GLuint restore_fbo, unsigned restore_w, unsigned restore_h)
  {
    struct gpu_gl *gl = &g->gl;
    const struct gpu_world_prog *prog = &g->flash_prog;
    gl->BindVertexArray(g->world_vao);
    gl->Disable(GL_SCISSOR_TEST);
    gl->Enable(GL_CULL_FACE);
    gl->CullFace(GL_BACK);
    gl->FrontFace(GL_CCW);
    gl->BindFramebuffer(GPU_DRAW_FRAMEBUFFER, fbo);
    gl->Viewport(0, 0, GPU_SHADOW_SIZE, GPU_SHADOW_SIZE);
    gl->ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    gl->DepthMask(GL_TRUE);
    const GLfloat clear_depth = 1.f;
    gl->ClearBufferfv(GPU_DEPTH_BUFFER, 0, &clear_depth);

    gl->UseProgram(prog->shader);
    gl->Uniform3f(prog->eye, eye.x, eye.y, eye.z);
    gl->Uniform3f(prog->right, camera->right.x, camera->right.y, camera->right.z);
    gl->Uniform3f(prog->up, camera->up.x, camera->up.y, camera->up.z);
    gl->Uniform3f(prog->forward, camera->fwd.x, camera->fwd.y, camera->fwd.z);
    gl->Uniform2f(prog->scale, scale, scale);
    gl->Uniform1f(prog->u_shadow_far, far_z);
    gl->Uniform1i(prog->u_brush_mode, 0);
    uint8_t vis[GPU_MAX_PORTAL_CELLS];
    compute_visible_cells(g, camera, start_cell, scale, scale, 0.f, 0.f, 2.f, far_z, vis);
    const struct shadow_plane_lengths lengths = shadow_plane_lengths(camera, scale);
    GLsizei count = 0;
    uint32_t first = 0;
    for (unsigned i = 0; i < g->nruns && !g->runs[i].cutout; i++) {
      const struct gpu_run *run = &g->runs[i];
      const int visible = (!run->has_bounds ||
        !flash_outside(run->center, run->radius, eye, camera, scale, far_z, &lengths)) &&
        (run->cell_id < 0 || vis[run->cell_id]);
      if (count && (!visible || (uint64_t)first + (unsigned)count != run->first_index)) {
        draw_world_indices(g, count, first);
        count = 0;
      }
      if (visible) {
        if (!count) first = run->first_index;
        count += run->count;
      }
    }
    if (count)
      draw_world_indices(g, count, first);
    gl->Disable(GL_CULL_FACE);
    int identity_brush_set = 0;
    for (size_t i = 0; i < g->nsubmodels; i++) {
      const struct swat3_submodel_xfm *xfm = i < g->nsub_xfms ? &g->sub_xfms[i] : NULL;
      const struct gpu_submodel *model = &g->submodels[i];
      if (!model->count_opaque || (xfm && xfm->hidden))
        continue;
      if (cull_brushes && model->has_bounds && !submodel_in_frustum(model, xfm, camera, 2.0, far_z))
        continue;
      const struct brush_rotation rot = swat3_brush_rotation(xfm);
      const int identity = !rot.active && !rot.has_offset;
      if (!identity || !identity_brush_set)
        set_brush_uniforms(gl, prog, xfm, 1);
      identity_brush_set = identity;
      draw_world_indices(g, model->count_opaque, model->first_opaque);
    }
    if (include_meshes && g->mesh_vao[mslot] && g->mesh_nbatches && g->mesh_nverts) {
      const struct gpu_world_prog *mesh_prog = &g->flash_mesh_prog;
      gl->UseProgram(mesh_prog->shader);
      gl->Uniform3f(mesh_prog->u_flash_eye, eye.x, eye.y, eye.z);
      gl->Uniform3f(mesh_prog->u_flash_right, camera->right.x, camera->right.y, camera->right.z);
      gl->Uniform3f(mesh_prog->u_flash_up, camera->up.x, camera->up.y, camera->up.z);
      gl->Uniform3f(mesh_prog->u_flash_forward, camera->fwd.x, camera->fwd.y, camera->fwd.z);
      gl->Uniform1f(mesh_prog->u_flash_scale, scale);
      gl->Uniform1f(mesh_prog->u_shadow_far, far_z);
      gl->BindVertexArray(g->mesh_vao[mslot]);
      if (!g->mesh_vbo_uploaded)
        upload_mesh_vbo(g, mslot);
      size_t run_first = 0, run_count = 0;
      for (size_t i = 0; i < g->mesh_nbatches; i++) {
        const struct gpu_mesh_batch *batch = &g->mesh_batches[i];
        int visible = !batch->viewmodel && batch->blend == SWAT3_GPU_BLEND_OPAQUE;
        if (visible && batch->has_bounds) {
          const struct swat3_vec3 center = {
            (float)(((double)batch->bmin.x + batch->bmax.x) * .5),
            (float)(((double)batch->bmin.y + batch->bmax.y) * .5),
            (float)(((double)batch->bmin.z + batch->bmax.z) * .5)
          };
          const double radius = hypot(hypot((double)batch->bmax.x - center.x,
                                            (double)batch->bmax.y - center.y),
                                      (double)batch->bmax.z - center.z) +
            FLT_EPSILON * (fabs((double)center.x) + fabs((double)center.y) + fabs((double)center.z));
          visible = !flash_outside(center, radius, eye, camera, scale, far_z, &lengths);
        }
        if (run_count && (!visible || run_first + run_count != batch->first)) {
          gl->DrawArrays(GL_TRIANGLES, (GLint)run_first, (GLsizei)run_count);
          run_count = 0;
        }
        if (visible) {
          if (!run_count) run_first = batch->first;
          run_count += batch->count;
        }
      }
      if (run_count)
        gl->DrawArrays(GL_TRIANGLES, (GLint)run_first, (GLsizei)run_count);
    }
    gl->BindVertexArray(0);
    gl->BindBuffer(GL_ARRAY_BUFFER, 0);
    gl->UseProgram(0);
    gl->DepthMask(GL_TRUE);
    gl->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gl->Viewport(0, 0, (GLsizei)restore_w, (GLsizei)restore_h);
    gl->BindFramebuffer(GPU_DRAW_FRAMEBUFFER, restore_fbo);
    gl->Disable(GL_CULL_FACE);
    gl->Disable(GL_SCISSOR_TEST);
  }

  static void draw_flash_shadow(struct swat3_gpu_world *g, const struct swat3_camera_basis *camera,
                                int start_cell,
                                GLuint restore_fbo, unsigned restore_w, unsigned restore_h, int mslot)
  {
    if (!camera->flashlight_on || camera->no_flash_shadow)
      return;
    if (!g->flash_shadow_checked) {
      g->flash_shadow_checked = 1;
      if (!g->shadow_programs_checked)
        setup_shadow_programs(g);
      if (g->flash_prog.shader)
        g->flash_shadow_ok = setup_shadow_target(&g->gl, &g->flash_fbo, &g->flash_depth, GL_TEXTURE2);
    }
    if (g->flash_shadow_ok) {
      const struct swat3_camera_basis flash_cam = {
        .pos = flashlight_eye(camera), .fwd = camera->fwd, .right = camera->right, .up = camera->up,
        .focal_x = flash_scale * (GPU_SHADOW_SIZE * 0.5f),
        .focal_y = flash_scale * (GPU_SHADOW_SIZE * 0.5f),
        .half_w = GPU_SHADOW_SIZE * 0.5f, .half_h = GPU_SHADOW_SIZE * 0.5f
      };
      draw_shadow_map(g, &flash_cam, start_cell, flash_cam.pos, g->flash_fbo, flash_scale, flash_far, 1,
                      1, mslot, restore_fbo, restore_w, restore_h);
    }
  }

  static struct swat3_vec3 shadow_cross(struct swat3_vec3 a, struct swat3_vec3 b)
  {
    return (struct swat3_vec3){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
                             a.x * b.y - a.y * b.x};
  }

  static void draw_dlight_shadows(struct swat3_gpu_world *g, const struct swat3_camera_basis *camera,
                                  GLuint restore_fbo, unsigned restore_w, unsigned restore_h, int mslot)
  {
    g->dlight_shadow_count = 0;
    if (!camera->dlight_shadows) {
      if (g->dlight_programs_checked) free_dlight_shadows(g);
      return;
    }
    const unsigned limit = camera->dlight_shadows > 2 ? 2 : camera->dlight_shadows;
    for (unsigned i = 0; i < camera->ndlights && i < SWAT3_MAX_DLIGHTS; i++) {
      const struct swat3_dlight *light = &camera->dlights[i];
      if (!isfinite(light->radius) || light->radius <= 2.f ||
          !isfinite(light->pos.x) || !isfinite(light->pos.y) || !isfinite(light->pos.z))
        continue;
      if (!g->dlight_programs_checked) {
        g->dlight_programs_checked = 1;
        if (!g->shadow_programs_checked)
          setup_shadow_programs(g);
        g->dlight_programs_ok = g->flash_prog.shader &&
          build_world_programs(&g->gl, &g->dlight_progs, "#define DLIGHT_SHADOWS\n") == 0;
        if (g->dlight_programs_ok)
          (void)build_world_programs(&g->gl, &g->dlight_direct_progs, "#define DLIGHT_SHADOWS\n#define DIRECT_ONLY\n");
      }
      if (!g->dlight_programs_ok)
        return;
      const int slot = g->dlight_shadow_count;
      if (!g->dlight_target_checked[slot]) {
        g->dlight_target_checked[slot] = 1;
        setup_shadow_target(&g->gl, &g->dlight_fbo[slot], &g->dlight_depth[slot], GL_TEXTURE3 + slot);
      }
      if (!g->dlight_fbo[slot])
        return;

      /* Aim the single 90-degree projection toward the visible scene. */
      const struct swat3_vec3 delta = {light->pos.x - camera->pos.x,
                                      light->pos.y - camera->pos.y,
                                      light->pos.z - camera->pos.z};
      const float focus = delta.x * camera->fwd.x + delta.y * camera->fwd.y +
                          delta.z * camera->fwd.z + .5f * light->radius;
      const struct swat3_vec3 aim = {focus * camera->fwd.x - delta.x,
                                    focus * camera->fwd.y - delta.y,
                                    focus * camera->fwd.z - delta.z};
      const float len = hypotf(hypotf(aim.x, aim.y), aim.z);
      const struct swat3_vec3 fwd = len > 0.f && isfinite(len) ?
        (struct swat3_vec3){aim.x / len, aim.y / len, aim.z / len} : camera->fwd;
      const struct swat3_vec3 ref = fabsf(fwd.z) < .9f ?
        (struct swat3_vec3){0.f, 0.f, 1.f} : (struct swat3_vec3){0.f, 1.f, 0.f};
      const struct swat3_vec3 side = shadow_cross(fwd, ref);
      const float side_len = hypotf(hypotf(side.x, side.y), side.z);
      if (!(side_len > 0.f) || !isfinite(side_len))
        continue;
      const struct swat3_vec3 right = {side.x / side_len, side.y / side_len, side.z / side_len};
      const struct swat3_vec3 up = shadow_cross(right, fwd);
      const struct swat3_camera_basis shadow = {.pos = light->pos, .fwd = fwd, .right = right, .up = up,
        .focal_x = GPU_SHADOW_SIZE / 2, .focal_y = GPU_SHADOW_SIZE / 2,
        .half_w = GPU_SHADOW_SIZE / 2, .half_h = GPU_SHADOW_SIZE / 2};
      const float basis[3][4] = {{right.x, right.y, right.z, 0.f}, {up.x, up.y, up.z, 0.f},
                                 {fwd.x, fwd.y, fwd.z, light->radius}};
      memcpy(g->dlight_shadow_basis[slot], basis, sizeof basis);
      g->dlight_shadow_idx[slot] = (int)i;
      draw_shadow_map(g, &shadow, -1, shadow.pos, g->dlight_fbo[slot], 1.f, light->radius, 1,
                      1, mslot, restore_fbo, restore_w, restore_h);
      if (++g->dlight_shadow_count == (int)limit)
        return;
    }
  }

  static struct gpu_world_programs *world_programs(struct swat3_gpu_world *g, int direct_only)
  {
    struct gpu_world_programs *base = g->dlight_shadow_count ? &g->dlight_progs : &g->world_progs;
    struct gpu_world_programs *direct = g->dlight_shadow_count ? &g->dlight_direct_progs : &g->world_direct_progs;
    return direct_only && direct->opaque.shader ? direct : base;
  }

  static void set_world_clip_plane(struct swat3_gpu_world *g, const float clip[4])
  {
    struct gpu_world_programs *sets[] = {&g->world_progs, &g->dlight_progs, &g->world_direct_progs, &g->dlight_direct_progs};
    for (size_t i = 0; i < sizeof sets / sizeof sets[0]; i++) {
      struct gpu_world_prog *progs[] = {&sets[i]->opaque_clip, &sets[i]->cutout};
      for (size_t j = 0; j < sizeof progs / sizeof progs[0]; j++) {
        if (progs[j]->shader) {
          g->gl.UseProgram(progs[j]->shader);
          g->gl.Uniform4fv(progs[j]->u_clip_plane, 1, clip);
        }
      }
    }
  }

  static void draw_world_geometry(struct swat3_gpu_world *g, const struct swat3_camera_basis *camera,
                                  const struct swat3_camera_basis *flash_camera, int start_cell,
                                  float flow_phase, unsigned vw, unsigned vh, int cull, int clip_opaque, int cull_backfaces, int skip_relief, int direct_only)
  {
    struct gpu_gl *gl = &g->gl;
    gl->BindVertexArray(g->world_vao);
    struct gpu_world_programs *progs = world_programs(g, direct_only);
    struct gpu_world_prog *opaque = clip_opaque ? &progs->opaque_clip : &progs->opaque;
    GLint active_texture = 0, shadow_textures[2];
    if (g->dlight_shadow_count) {
      gl->GetIntegerv(GL_ACTIVE_TEXTURE, &active_texture);
      for (int i = 0; i < g->dlight_shadow_count; i++) {
        gl->ActiveTexture(GL_TEXTURE3 + i);
        gl->GetIntegerv(GL_TEXTURE_BINDING_2D, &shadow_textures[i]);
        gl->BindTexture(GL_TEXTURE_2D, g->dlight_depth[i]);
      }
      gl->ActiveTexture((GLenum)active_texture);
    }
    if (g->nruns > 0 && g->nruns <= GPU_MAX_RUNS) {
      const float sx = 2.f * camera->focal_x / (float)vw;
      const float sy = 2.f * camera->focal_y / (float)vh;
      const float ox = 2.f * camera->half_w / (float)vw - 1.f;
      const float oy = 1.f - 2.f * camera->half_h / (float)vh;
      uint8_t local_vis[GPU_MAX_PORTAL_CELLS];
      const uint8_t *vis = local_vis;
      if (cull && start_cell >= 0 && g->frame_vis_valid && camera == g->frame_vis_cam)
        vis = g->frame_vis_cells;
      else
        compute_visible_cells(g, camera, cull ? start_cell : -1, sx, sy, ox, oy, 2.5f, INFINITY, local_vis);
      const struct world_frustum frustum = cull ? world_frustum_init(camera, sx, sy, ox, oy)
                                                : (struct world_frustum){0};
      struct gpu_world_prog *active_prog = NULL;
      unsigned opaque_runs[GPU_MAX_RUNS], nopaque = 0;
      float depths[GPU_MAX_RUNS];
      unsigned cutout_runs[GPU_MAX_RUNS], ncutout = 0;
      for (unsigned r = 0; r < g->nruns; r++) {
        const struct gpu_run *run = &g->runs[r];
        if (run->cell_id >= 0 && !vis[run->cell_id])
          continue;
        if (cull && run->has_bounds && !world_run_in_frustum(run, camera->pos, &frustum))
          continue;
        if (run->cutout) {
          cutout_runs[ncutout++] = r;
        } else {
          const float depth = (run->center.x - camera->pos.x) * camera->fwd.x +
                              (run->center.y - camera->pos.y) * camera->fwd.y +
                              (run->center.z - camera->pos.z) * camera->fwd.z;
          unsigned i = nopaque++;
          while (i > 0 && depths[i - 1] > depth) {
            depths[i] = depths[i - 1];
            opaque_runs[i] = opaque_runs[i - 1];
            i--;
          }
          depths[i] = depth;
          opaque_runs[i] = r;
        }
      }
      /* right x up = -forward; a normal facing the eye projects CCW. */
      if (cull_backfaces) gl->Enable(GL_CULL_FACE);
      else gl->Disable(GL_CULL_FACE);
      gl->CullFace(GL_BACK);
      gl->FrontFace(GL_CCW);
      for (unsigned i = 0; i < nopaque + ncutout; i++) {
        if (i == nopaque)
          gl->Disable(GL_CULL_FACE);
        const struct gpu_run *run = &g->runs[i < nopaque ? opaque_runs[i] : cutout_runs[i - nopaque]];
        struct gpu_world_prog *prog = run->cutout ? &progs->cutout : opaque;
        if (prog != active_prog) {
          set_world_uniforms(g, prog, camera, flash_camera, flow_phase, vw, vh, skip_relief);
          set_brush_uniforms(gl, prog, NULL, 0);
          active_prog = prog;
        }
        draw_world_indices(g, run->count, run->first_index);
      }
      gl->Disable(GL_CULL_FACE);
    } else {
      gl->Disable(GL_CULL_FACE);
      set_world_uniforms(g, &progs->cutout, camera, flash_camera, flow_phase, vw, vh, skip_relief);
      set_brush_uniforms(gl, &progs->cutout, NULL, 0);
      draw_world_indices(g, g->nindices, 0);
    }
    for (int pass = 0; pass < 2; pass++) {
      struct gpu_world_prog *prog = pass ? &progs->cutout : opaque;
      int active = 0, identity_brush_set = 0;
      for (size_t i = 0; i < g->nsubmodels; i++) {
        const struct swat3_submodel_xfm *xfm = i < g->nsub_xfms ? &g->sub_xfms[i] : NULL;
        if (xfm && xfm->hidden)
          continue;
        const struct gpu_submodel *model = &g->submodels[i];
        const GLsizei count = pass ? model->count_cutout : model->count_opaque;
        if (!count)
          continue;
        if (cull && !submodel_in_frustum(model, xfm, camera, 2.5, INFINITY))
          continue;
        const uint32_t first = pass ? model->first_cutout : model->first_opaque;
        if (!active) {
          set_world_uniforms(g, prog, camera, flash_camera, flow_phase, vw, vh, skip_relief);
          active = 1;
        }
        const struct brush_rotation rot = swat3_brush_rotation(xfm);
        const int identity = !rot.active && !rot.has_offset;
        if (!identity || !identity_brush_set)
          set_brush_uniforms(gl, prog, xfm, 1);
        identity_brush_set = identity;
        draw_world_indices(g, count, first);
      }
      if (active)
        set_brush_uniforms(gl, prog, NULL, 0);
    }
    if (g->dlight_shadow_count) {
      for (int i = 0; i < g->dlight_shadow_count; i++) {
        gl->ActiveTexture(GL_TEXTURE3 + i);
        gl->BindTexture(GL_TEXTURE_2D, (GLuint)shadow_textures[i]);
      }
      gl->ActiveTexture((GLenum)active_texture);
    }
    gl->BindVertexArray(0);
  }

  static int ensure_mirror_targets(struct swat3_gpu_world *g)
  {
    struct gpu_gl *gl = &g->gl;
    if (!g->mirror_fbo) {
      gl->GenFramebuffers(1, &g->mirror_fbo);
      gl->GenTextures(4, g->mirror_color);
      gl->GenRenderbuffers(1, &g->mirror_depth);
      for (int i = 0; i < 4; i++) texture_storage(gl, g->mirror_color[i], 128, 128, GL_RGBA, GL_LINEAR, NULL);
      gl->BindFramebuffer(GL_FRAMEBUFFER, g->mirror_fbo);
      gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g->mirror_color[0], 0);
      gl->BindRenderbuffer(GL_RENDERBUFFER, g->mirror_depth);
      gl->RenderbufferStorage(GL_RENDERBUFFER, GPU_DEPTH24, 128, 128);
      gl->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g->mirror_depth);
      if (!g->mirror_fbo || !g->mirror_depth || !g->mirror_color[0] || !g->mirror_color[1] ||
          !g->mirror_color[2] || !g->mirror_color[3] ||
          gl->CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        gl->DeleteFramebuffers(1, &g->mirror_fbo); g->mirror_fbo = 0;
        gl->DeleteTextures(4, g->mirror_color); memset(g->mirror_color, 0, sizeof g->mirror_color);
        gl->DeleteRenderbuffers(1, &g->mirror_depth); g->mirror_depth = 0;
        return -1;
      }
    }
    return 0;
  }

  static void invalidate_depth(struct gpu_gl *gl)
  {
    /* Depth invalidation can fault on Panfrost with Mali-G31. */
    (void)gl;
  }

void swat3_gpu_world_prewarm(struct swat3_gpu_world *g, uint64_t revision,
                             const struct swat3_scn *scene, struct swat3_tex_cache *textures)
{
  if (!g || g->unavailable || !scene) return;
  const struct egl_binding old = binding(&g->egl);
  if (!g->egl.MakeCurrent(g->display, g->surface, g->surface, g->context)) return;
  if (g->scene != scene || g->revision != revision) {
    g->view_valid = 0;
    free(g->submodels); free(g->last_sub_xfms);
    g->submodels = NULL; g->last_sub_xfms = NULL;
    g->nsubmodels = 0; g->last_nsub_xfms = 0; g->nindices = 0;
    reset_portal_cells(g);
    if (upload_scene(g, scene, textures, scene->nsubmodels) == 0) {
      g->scene = scene; g->revision = revision;
    }
  }
  if (g->shared_with_present) (void)ensure_mirror_targets(g);
  if (g->scene == scene && g->revision == revision && !g->flash_shadow_checked) {
    g->flash_shadow_checked = 1;
    if (!g->shadow_programs_checked) setup_shadow_programs(g);
    if (g->flash_prog.shader)
      g->flash_shadow_ok = setup_shadow_target(&g->gl, &g->flash_fbo, &g->flash_depth, GL_TEXTURE2);
  }
  if (!restore_binding(g, old)) g->unavailable = 1;
}

void swat3_gpu_world_prewarm_textures(struct swat3_gpu_world *g,
                                      const struct swat3_image *const *images, size_t count)
{
  if (!g || g->unavailable || !g->mesh_prog.shader || !images) return;
  const struct egl_binding old = binding(&g->egl);
  if (!g->egl.MakeCurrent(g->display, g->surface, g->surface, g->context)) return;
  g->gl.UseProgram(g->mesh_prog.shader);
  for (size_t i = 0; i < count; i++)
    if (images[i]) (void)bind_mesh_texture(g, images[i], g->mesh_has_tex);
  if (!restore_binding(g, old)) g->unavailable = 1;
}

  void swat3_gpu_world_clear_mirrors(struct swat3_gpu_world *g)
  {
    if (g) g->nmirrors = 0;
  }

  int swat3_gpu_world_queue_mirror(struct swat3_gpu_world *g,
                                  const struct swat3_camera_basis *reflected,
                                  const struct swat3_vec3 *verts, int nverts, float alpha)
  {
    if (!g || !reflected || !verts || nverts < 3 || nverts > 32 || g->nmirrors == 4)
      return -1;
    int i = g->nmirrors++;
    g->mirrors[i].reflected = *reflected;
    memcpy(g->mirrors[i].verts, verts, (size_t)nverts * sizeof *verts);
    g->mirrors[i].nverts = nverts;
    g->mirrors[i].alpha = alpha;
    return 0;
  }

  static void render_mirrors_to_textures(struct swat3_gpu_world *g, const struct swat3_camera_basis *camera,
                                         float flow_phase, int mslot)
  {
    struct gpu_gl *gl = &g->gl;
    const GLenum outputs[] = {GL_COLOR_ATTACHMENT0};
    const float no_clip[4] = {0, 0, 0, -1};
    const int direct_mesh = g->mesh_direct_prog.shader != 0;
    struct gpu_world_prog *mesh = direct_mesh ? &g->mesh_direct_prog : &g->mesh_prog;
    GLint has_tex = direct_mesh ? g->mesh_direct_has_tex : g->mesh_has_tex;
    GLint tex = direct_mesh ? g->mesh_direct_tex : g->mesh_tex;
    GLint viewmodel = direct_mesh ? g->mesh_direct_viewmodel : g->mesh_viewmodel;
    GLint blend = direct_mesh ? g->mesh_direct_blend : g->mesh_blend;
    if (ensure_mirror_targets(g) != 0) { g->nmirrors = 0; return; }
    gl->BindFramebuffer(GL_FRAMEBUFFER, g->mirror_fbo);
    gl->Viewport(0, 0, 128, 128);
    gl->DrawBuffers(1, outputs);
    gl->ClearColor(.10f, .15f, .21f, 1.f);
    for (int i = 0; i < g->nmirrors; i++) {
      gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g->mirror_color[i], 0);
      gl->DepthMask(GL_TRUE);
      gl->Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
      gl->ActiveTexture(GL_TEXTURE0); gl->BindTexture(GL_TEXTURE_2D, g->atlas[0]);
      gl->ActiveTexture(GL_TEXTURE1); gl->BindTexture(GL_TEXTURE_2D, g->atlas[1]);
      const struct swat3_camera_basis *reflected = &g->mirrors[i].reflected;
      const float clip[4] = {reflected->has_clip_plane ? reflected->clip_normal.x : 0.f,
                             reflected->has_clip_plane ? reflected->clip_normal.y : 0.f,
                             reflected->has_clip_plane ? reflected->clip_normal.z : 0.f,
                             reflected->has_clip_plane ? reflected->clip_dist : 0.f};
      set_world_clip_plane(g, clip);
      draw_world_geometry(g, reflected, camera, -1, flow_phase, 128, 128, 1, 1, 0, 1, 1);
      if (g->mesh_nbatches > 0 && g->mesh_nverts > 0) {
        gl->BindVertexArray(g->mesh_vao[mslot]);
        if (!g->mesh_vbo_uploaded)
          upload_mesh_vbo(g, mslot);
        set_camera_uniforms(gl, mesh, &g->mirrors[i].reflected, 128, 128);
        gl->Uniform4fv(mesh->u_clip_plane, 1, reflected->has_clip_plane ? clip : no_clip);
        gl->Uniform1i(tex, 0);
        gl->Uniform1i(viewmodel, 0);
        gl->ActiveTexture(GL_TEXTURE0);
        for (int pass = 0; pass < 2; pass++) {
          const struct swat3_image *last_tex = (const struct swat3_image *)(uintptr_t)1;
          int last_blend = SWAT3_GPU_BLEND_OPAQUE, last_depth_write = -1;
          uint16_t order[GPU_MESH_BATCH_LIMIT];
          size_t sorted_count = 0;
          if (pass == 0) sort_opaque_batches(g->mesh_batches, g->mesh_nbatches, 0, order, &sorted_count);
          const size_t draw_count = pass == 0 ? sorted_count : g->mesh_nbatches;
          for (size_t j = 0; j < draw_count; j++) {
            const struct gpu_mesh_batch *batch = &g->mesh_batches[pass == 0 ? order[j] : j];
            if (!batch->viewmodel && (batch->blend != SWAT3_GPU_BLEND_OPAQUE) == pass)
              (void)draw_mesh_batch(g, batch, has_tex, blend, &last_tex, &last_blend, &last_depth_write);
          }
        }
        gl->Disable(GL_BLEND);
        gl->DepthMask(GL_TRUE);
        gl->BindVertexArray(0);
      }
      invalidate_depth(gl);
    }
    const float zero[4] = {0, 0, 0, 0};
    set_world_clip_plane(g, zero);
    if (g->mesh_prog.shader) { gl->UseProgram(g->mesh_prog.shader); gl->Uniform4fv(g->mesh_prog.u_clip_plane, 1, no_clip); }
    if (g->mesh_direct_prog.shader) { gl->UseProgram(g->mesh_direct_prog.shader); gl->Uniform4fv(g->mesh_direct_prog.u_clip_plane, 1, no_clip); }
  }

  static void composite_mirror_quads(struct swat3_gpu_world *g, const struct swat3_camera_basis *camera)
  {
    struct gpu_gl *gl = &g->gl;
    const float no_clip[4] = {0, 0, 0, -1};
    const int direct_mesh = g->mesh_direct_prog.shader != 0;
    struct gpu_world_prog *mesh = direct_mesh ? &g->mesh_direct_prog : &g->mesh_prog;
    GLint has_tex = direct_mesh ? g->mesh_direct_has_tex : g->mesh_has_tex;
    GLint tex = direct_mesh ? g->mesh_direct_tex : g->mesh_tex;
    GLint viewmodel = direct_mesh ? g->mesh_direct_viewmodel : g->mesh_viewmodel;
    GLint blend = direct_mesh ? g->mesh_direct_blend : g->mesh_blend;
    GLint viewport = direct_mesh ? g->mesh_direct_viewport : g->mesh_viewport;
    for (int i = 0; i < g->nmirrors; i++) {
      struct swat3_gpu_mesh_vtx vertices[90];
      int count = 0;
      for (int k = 1; k + 1 < g->mirrors[i].nverts; k++) {
        const int corners[] = {0, k, k + 1};
        for (int j = 0; j < 3; j++) {
          struct swat3_vec3 v = g->mirrors[i].verts[corners[j]];
          float x = v.x-camera->pos.x, y = v.y-camera->pos.y, z = v.z-camera->pos.z;
          float cx = x*camera->right.x+y*camera->right.y+z*camera->right.z;
          float cy = x*camera->up.x+y*camera->up.y+z*camera->up.z;
          float cz = fmaxf(.5f, x*camera->fwd.x+y*camera->fwd.y+z*camera->fwd.z);
          vertices[count++] = (struct swat3_gpu_mesh_vtx){v.x,v.y,v.z,
            (camera->half_w+cx*camera->focal_x/cz)/g->width,
            1.f-(camera->half_h-cy*camera->focal_y/cz)/g->height,
            1.f,1.f,1.f,g->mirrors[i].alpha};
        }
      }
      set_camera_uniforms(gl, mesh, camera, g->width, g->height);
      gl->Uniform4fv(mesh->u_clip_plane, 1, no_clip);
      gl->Uniform2f(viewport, (float)g->width, (float)g->height);
      gl->Uniform1i(tex, 0); gl->Uniform1i(has_tex, 1);
      gl->Uniform1i(viewmodel, 0); gl->Uniform1i(blend, 4);
      gl->ActiveTexture(GL_TEXTURE0); gl->BindTexture(GL_TEXTURE_2D, g->mirror_color[i]);
      gl->BindVertexArray(g->mirror_mesh_vao);
      gl->BindBuffer(GL_ARRAY_BUFFER, g->mirror_mesh_vbo);
      gl->BufferData(GL_ARRAY_BUFFER, (size_t)count * sizeof vertices[0], vertices, GL_STREAM_DRAW);
      gl->Enable(GL_DEPTH_TEST); gl->DepthFunc(GL_LEQUAL); gl->Enable(GL_BLEND);
      gl->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); gl->DepthMask(GL_FALSE);
      gl->DrawArrays(GL_TRIANGLES, 0, count);
      gl->DepthMask(GL_TRUE); gl->DepthFunc(GL_LESS); gl->Disable(GL_BLEND); gl->BindVertexArray(0);
    }
    g->nmirrors = 0;
  }

  static void draw_direct_skybox(struct swat3_gpu_world *g, const struct swat3_camera_basis *camera)
  {
    const int direct_mesh = g->mesh_direct_prog.shader != 0;
    struct gpu_world_prog *mesh = direct_mesh ? &g->mesh_direct_prog : &g->mesh_prog;
    if (!g->has_sky_faces || !mesh->shader || !g->mirror_mesh_vao || !g->mirror_mesh_vbo)
      return;

    const GLint has_tex = direct_mesh ? g->mesh_direct_has_tex : g->mesh_has_tex;
    const GLint tex = direct_mesh ? g->mesh_direct_tex : g->mesh_tex;
    const GLint viewmodel = direct_mesh ? g->mesh_direct_viewmodel : g->mesh_viewmodel;
    const GLint blend = direct_mesh ? g->mesh_direct_blend : g->mesh_blend;
    static const int corners[6][4][3] = {
      {{ 1,  1, -1}, { 1,  1,  1}, { 1, -1,  1}, { 1, -1, -1}}, /* front */
      {{-1,  1,  1}, {-1,  1, -1}, {-1, -1, -1}, {-1, -1,  1}}, /* back */
      {{-1,  1, -1}, { 1,  1, -1}, { 1, -1, -1}, {-1, -1, -1}}, /* right */
      {{ 1,  1,  1}, {-1,  1,  1}, {-1, -1,  1}, { 1, -1,  1}}, /* left */
      {{ 1,  1,  1}, { 1,  1, -1}, {-1,  1, -1}, {-1,  1,  1}}, /* up */
      {{-1, -1,  1}, {-1, -1, -1}, { 1, -1, -1}, { 1, -1,  1}}  /* down */
    };
    static const float uv[4][2] = {{0.f, 0.f}, {1.f, 0.f}, {1.f, 1.f}, {0.f, 1.f}};
    static const int indices[6] = {0, 1, 2, 0, 2, 3};
    const float R = 256.f;
    struct swat3_gpu_mesh_vtx verts[36];
    for (int s = 0; s < 6; s++) {
      for (int i = 0; i < 6; i++) {
        const int corner = indices[i];
        const int *p = corners[s][corner];
        verts[s * 6 + i] = (struct swat3_gpu_mesh_vtx){
          camera->pos.x + R * p[0], camera->pos.y + R * p[1], camera->pos.z + R * p[2],
          uv[corner][0], uv[corner][1], 1.f, 1.f, 1.f, 1.f
        };
      }
    }

    struct gpu_gl *gl = &g->gl;
    gl->BindVertexArray(g->mirror_mesh_vao);
    gl->BindBuffer(GL_ARRAY_BUFFER, g->mirror_mesh_vbo);
    gl->BufferData(GL_ARRAY_BUFFER, sizeof verts, verts, GL_STREAM_DRAW);
    set_camera_uniforms(gl, mesh, camera, g->width, g->height);
    const float no_fog[4] = {0, 0, 0, 0};
    gl->Uniform4fv(mesh->u_fog_color, 1, no_fog);
    mesh->fog_active = 0;
    const float no_clip[4] = {0, 0, 0, -1};
    gl->Uniform4fv(mesh->u_clip_plane, 1, no_clip);
    gl->Uniform1i(tex, 0);
    gl->Uniform1i(viewmodel, 0);
    gl->Uniform1i(blend, 0);

    gl->Disable(GL_DEPTH_TEST);
    gl->DepthMask(GL_FALSE);
    gl->Disable(GL_CULL_FACE);
    gl->Disable(GL_BLEND);
    gl->ActiveTexture(GL_TEXTURE0);
    static const int corner_vertices[4] = {0, 1, 2, 5};
    for (int s = 0; s < 6; s++) {
      int behind = 0;
      for (int i = 0; i < 4; i++) {
        const struct swat3_gpu_mesh_vtx *v = &verts[s * 6 + corner_vertices[i]];
        const float depth = (v->x - camera->pos.x) * camera->fwd.x +
                            (v->y - camera->pos.y) * camera->fwd.y +
                            (v->z - camera->pos.z) * camera->fwd.z;
        behind += depth <= 0.f;
      }
      if (behind == 4)
        continue;
      if (g->sky_faces[s] && g->sky_faces[s]->px && bind_mesh_texture(g, g->sky_faces[s], has_tex) == 0)
        gl->DrawArrays(GL_TRIANGLES, s * 6, 6);
    }
    gl->Enable(GL_DEPTH_TEST);
    gl->DepthMask(GL_TRUE);
    gl->BindVertexArray(0);
  }

  static int render_world(struct swat3_gpu_world *g, uint64_t revision,
                          const struct swat3_camera_basis *camera, const struct swat3_scn *scene,
                          struct swat3_tex_cache *textures, int cam_cell, float flow_phase,
                          void (*cpu_pass)(void *), void *cpu_data)
  {
    g->frame_vis_valid = 0;
    g->view_valid = 0;
    const int direct = g->skip_readback && g->shared_with_present &&
                       g->direct_fbo[0] && g->direct_fbo[1] && g->direct_fbo[2];
    int cpu_ran = 0, result = -1;
    if (direct && g->scene == scene && g->revision == revision && g->nindices > 0 && cpu_pass) {
      prepare_frame_visible_cells(g, camera, cam_cell);
      cpu_pass(cpu_data);
      cpu_ran = 1;
    }
    const struct egl_binding previous = binding(&g->egl);
    if (!g->egl.MakeCurrent(g->display, g->surface, g->surface, g->context))
      goto finish;

    if (g->scene != scene || g->revision != revision) {
      g->scene = scene;
      g->revision = revision;
      const uint64_t start = SDL_GetPerformanceCounter();
      free(g->submodels);
      free(g->last_sub_xfms);
      g->submodels = NULL;
      g->last_sub_xfms = NULL;
      g->nsubmodels = 0;
      g->last_nsub_xfms = 0;
      g->nindices = 0;
      reset_portal_cells(g);
      if (upload_scene(g, scene, textures, scene->nsubmodels) != 0)
        g->nindices = 0;
      if (g->nindices) {
        const double ms = 1000. * (SDL_GetPerformanceCounter() - start) / SDL_GetPerformanceFrequency();
        swat3_log(SWAT3_LOG_INFO, "gpu-world", "uploaded %d indexed world triangles in %.1f ms", g->nindices / 3, ms);
      } else {
        swat3_log(SWAT3_LOG_WARN, "gpu-world", "scene unavailable in ES3, using CPU");
      }
    }
    if (!cpu_ran)
      prepare_frame_visible_cells(g, camera, cam_cell);
    if (direct && g->nindices) {
      struct gpu_gl *gl = &g->gl;
      const GLenum outputs[] = {GL_COLOR_ATTACHMENT0};
      swat3_lsan_external_begin();
      if (!cpu_ran && cpu_pass) {
        swat3_lsan_external_end();
        cpu_pass(cpu_data);
        swat3_lsan_external_begin();
      }
      const int has_dynamic = g->mesh_nbatches > 0;
      const size_t dynamic_nverts = g->mesh_nverts;
      g->direct_slot = (g->direct_slot + 1) % 3;
      const int mslot = g->direct_slot;
      if (g->mesh_nverts)
        upload_mesh_vbo(g, mslot);
      draw_flash_shadow(g, camera, cam_cell, g->direct_fbo[mslot], g->width, g->height, mslot);
      draw_dlight_shadows(g, camera, g->direct_fbo[mslot], g->width, g->height, mslot);
      if (g->nmirrors) render_mirrors_to_textures(g, camera, flow_phase, mslot);
      gl->BindFramebuffer(GL_FRAMEBUFFER, g->direct_fbo[g->direct_slot]);
      gl->Viewport(0, 0, g->width, g->height);
      gl->DrawBuffers(1, outputs);
      gl->ClearColor(g->clear_r, g->clear_g, g->clear_b, 1.f);
      gl->DepthMask(GL_TRUE);
      gl->Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
      draw_direct_skybox(g, camera);
      gl->ActiveTexture(GL_TEXTURE0); gl->BindTexture(GL_TEXTURE_2D, g->atlas[0]);
      gl->ActiveTexture(GL_TEXTURE1); gl->BindTexture(GL_TEXTURE_2D, g->atlas[1]);
      draw_world_geometry(g, camera, camera, cam_cell, flow_phase, g->width, g->height, 1, 0, 1, 0, 1);
      if (g->nmirrors) composite_mirror_quads(g, camera);
      const int mesh_ok = !has_dynamic || draw_queued_dynamic_meshes(g, camera, 1, mslot) == 0;
      invalidate_depth(gl);
      const GLenum gl_err = gl->GetError();
      gl->Flush();
      swat3_lsan_external_end();
      if (!restore_binding(g, previous)) { g->unavailable = 1; goto finish; }
      if (!mesh_ok || gl_err != GL_NO_ERROR) {
        GPU_WARN_ONCE("direct render failed: mesh_ok=%d dynamic_nverts=%zu gl_error=0x%x", mesh_ok, dynamic_nverts, gl_err);
        g->nindices = 0;
        goto finish;
      }
      g->mesh_tri_count += dynamic_nverts / 3;
      g->render_count++;
      result = 0;
      goto finish;
    }
    const int profiling = g->profile.enabled;
    uint64_t submit = 0, queued = 0, read = 0, color = 0, depth = 0, done = 0;
    int drawn = 0, packed = 0, has_dynamic = 0;
    size_t dynamic_nverts = 0;
    if (g->nindices) {
      struct gpu_gl *gl = &g->gl;
      const int direct = g->skip_readback && g->shared_with_present &&
                         g->direct_fbo[0] && g->direct_fbo[1] && g->direct_fbo[2];
      const GLenum outputs[] = {GL_COLOR_ATTACHMENT0, GPU_COLOR1};
      swat3_lsan_external_begin();
      if (!direct && !g->pack_checked)
        prepare_packed_readback(g);
      gl->ActiveTexture(GL_TEXTURE0);
      gl->BindTexture(GL_TEXTURE_2D, g->atlas[0]);
      gl->ActiveTexture(GL_TEXTURE1);
      gl->BindTexture(GL_TEXTURE_2D, g->atlas[1]);
      if (direct)
        gl->ClearColor(g->clear_r, g->clear_g, g->clear_b, 1.0f);
      else
        gl->ClearColor(0, 0, 0, 0);
      if (direct) {
        g->direct_slot = (g->direct_slot + 1) % 3;
        g->mesh_vbo_uploaded = 0;
      }
      const int mslot = direct ? g->direct_slot : 0;
      gl->BindFramebuffer(GL_FRAMEBUFFER, direct ? g->direct_fbo[g->direct_slot] : g->framebuffer);
      if (direct)
        gl->DrawBuffers(1, outputs);
      gl->Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
      if (profiling && !direct) submit = SDL_GetPerformanceCounter();
      draw_flash_shadow(g, camera, cam_cell, direct ? g->direct_fbo[mslot] : g->framebuffer,
                        g->width, g->height, mslot);
      draw_dlight_shadows(g, camera, direct ? g->direct_fbo[mslot] : g->framebuffer, g->width, g->height, mslot);
      draw_world_geometry(g, camera, camera, cam_cell, flow_phase, g->width, g->height, 1, 0, 1, 0, 0);
      const int use_pack = g->pack_shader != 0;
      int draw_ok = !use_pack || gl->GetError() == GL_NO_ERROR;
      if (cpu_pass) {
        if (profiling) queued = SDL_GetPerformanceCounter();
        swat3_lsan_external_end();
        gl->Flush();
        cpu_pass(cpu_data);
        swat3_lsan_external_begin();
        if (draw_ok && g->mesh_nbatches) {
          has_dynamic = 1;
          dynamic_nverts = g->mesh_nverts;
          draw_ok = draw_queued_dynamic_meshes(g, camera, 0, mslot) == 0 && gl->GetError() == GL_NO_ERROR;
        }
      }
      if (use_pack && draw_ok)
        submit_packed_readback(g);
      if (profiling && !cpu_pass) queued = SDL_GetPerformanceCounter();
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
      goto finish;
    }
    if (!drawn)
      goto finish;
    g->mesh_tri_count += dynamic_nverts / 3;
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
    g->last_view_cell = cam_cell;
    g->last_nsub_xfms = active_sub_xfms(g);
    if (g->last_nsub_xfms)
      memcpy(g->last_sub_xfms, g->sub_xfms, g->last_nsub_xfms * sizeof *g->sub_xfms);
    g->last_flow_phase = flow_phase;
    g->view_valid = !has_dynamic;
    result = 0;

  finish:
    g->has_sky_faces = 0;
    g->frame_vis_valid = 0;
    g->frame_vis_cam = NULL;
    return result;
  }

  int swat3_gpu_world_render_subview(struct swat3_gpu_world *g, uint64_t revision,
                                    struct swat3_canvas *sub, const struct swat3_camera_basis *camera,
                                    const struct swat3_scn *scene, struct swat3_tex_cache *textures)
  {
    (void)textures;
    if (!g || g->unavailable || g->sub_xfm_failed || !camera || !scene || !sub ||
        !sub->fb || !sub->zb || !sub->w || !sub->h || sub->w > g->width ||
        sub->h > g->height || g->scene != scene || g->revision != revision || !g->nindices)
      return -1;
    const size_t pixels = (size_t)sub->w * sub->h;
    if (pixels > SIZE_MAX / 4) return -1;
    const size_t bytes = pixels * 4;
    if (bytes > g->sub_capacity) {
      uint8_t *color = malloc(bytes), *depth = malloc(bytes);
      if (!color || !depth) { free(color); free(depth); return -1; }
      free(g->sub_rgba); free(g->sub_depth);
      g->sub_rgba = color; g->sub_depth = depth; g->sub_capacity = bytes;
    }
    const struct egl_binding previous = binding(&g->egl);
    if (!g->egl.MakeCurrent(g->display, g->surface, g->surface, g->context)) return -1;
    struct gpu_gl *gl = &g->gl;
    swat3_lsan_external_begin();
    if (!g->sub_framebuffer) {
      gl->GenFramebuffers(1, &g->sub_framebuffer);
      gl->GenTextures(2, g->sub_results);
      gl->GenRenderbuffers(1, &g->sub_z);
    }
    gl->BindFramebuffer(GL_FRAMEBUFFER, g->sub_framebuffer);
    const GLenum outputs[] = {GL_COLOR_ATTACHMENT0, GPU_COLOR1};
    if (g->sub_width != sub->w || g->sub_height != sub->h) {
      for (size_t i = 0; i < 2; i++) {
        texture_storage(gl, g->sub_results[i], sub->w, sub->h, GL_RGBA, GL_NEAREST, NULL);
        gl->FramebufferTexture2D(GL_FRAMEBUFFER, outputs[i], GL_TEXTURE_2D, g->sub_results[i], 0);
      }
      gl->BindRenderbuffer(GL_RENDERBUFFER, g->sub_z);
      gl->RenderbufferStorage(GL_RENDERBUFFER, GPU_DEPTH24, sub->w, sub->h);
      gl->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g->sub_z);
      g->sub_width = sub->w; g->sub_height = sub->h;
    }
    gl->DrawBuffers(2, outputs);
    int ok = g->sub_framebuffer && g->sub_results[0] && g->sub_results[1] && g->sub_z &&
             gl->CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE &&
             gl->GetError() == GL_NO_ERROR;
    if (ok) {
      gl->Viewport(0, 0, sub->w, sub->h);
      gl->Enable(GL_SCISSOR_TEST);
      gl->Scissor(0, 0, sub->w, sub->h);
      gl->DepthMask(GL_TRUE);
      gl->ClearColor(0, 0, 0, 0);
      gl->Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
      gl->ActiveTexture(GL_TEXTURE0); gl->BindTexture(GL_TEXTURE_2D, g->atlas[0]);
      gl->ActiveTexture(GL_TEXTURE1); gl->BindTexture(GL_TEXTURE_2D, g->atlas[1]);
      const float clip[4] = {camera->has_clip_plane ? camera->clip_normal.x : 0.f,
                             camera->has_clip_plane ? camera->clip_normal.y : 0.f,
                             camera->has_clip_plane ? camera->clip_normal.z : 0.f,
                             camera->has_clip_plane ? camera->clip_dist : 0.f};
      const float flow = swat3_world_flow_phase_f(scene, sub->scene_tick, sub->scene_flow_frac);
      /* The main-view frustum test assumes a centered projection. */
      draw_flash_shadow(g, camera, -1, g->sub_framebuffer, sub->w, sub->h, 0);
      draw_dlight_shadows(g, camera, g->sub_framebuffer, sub->w, sub->h, 0);
      set_world_clip_plane(g, clip);
      draw_world_geometry(g, camera, camera, -1, flow, sub->w, sub->h, 0, camera->has_clip_plane, 1, 0, 0);
      gl->ReadBuffer(GL_COLOR_ATTACHMENT0);
      gl->ReadPixels(0, 0, sub->w, sub->h, GL_RGBA, GL_UNSIGNED_BYTE, g->sub_rgba);
      gl->ReadBuffer(GPU_COLOR1);
      gl->ReadPixels(0, 0, sub->w, sub->h, GL_RGBA, GL_UNSIGNED_BYTE, g->sub_depth);
      ok = gl->GetError() == GL_NO_ERROR;
    }
    const float zero[4] = {0, 0, 0, 0};
    set_world_clip_plane(g, zero);
    gl->Disable(GL_SCISSOR_TEST);
    gl->Viewport(0, 0, g->width, g->height);
    gl->BindFramebuffer(GL_FRAMEBUFFER, g->framebuffer);
    swat3_lsan_external_end();
    if (!restore_binding(g, previous)) { g->unavailable = 1; return -1; }
    if (!ok) return -1;
    for (unsigned y = 0; y < sub->h; y++) for (unsigned x = 0; x < sub->w; x++) {
      const size_t dst = (size_t)y * sub->w + x;
      const size_t src = ((size_t)(sub->h - 1 - y) * sub->w + x) * 4;
      const uint8_t *c = &g->sub_rgba[src], *d = &g->sub_depth[src];
      if (!c[3]) continue;
      const uint32_t bits = d[0] | (uint32_t)d[1] << 8 | (uint32_t)d[2] << 16 | (uint32_t)d[3] << 24;
      memcpy(&sub->zb[dst], &bits, sizeof bits);
      sub->fb[dst] = (uint32_t)c[0] << 24 | (uint32_t)c[1] << 16 | (uint32_t)c[2] << 8 | 255u;
    }
    return 0;
  }

  /* Flowing world and brush surfaces use alpha 127 and 126 respectively.
   * Static brushes use 254, static world surfaces 255, and empty pixels 0. Composite
   * every covered pixel back as opaque so the marker stays internal. */
  static int frame_contains_flow(const struct swat3_gpu_world *g)
  {
    const size_t pixels = (size_t)g->width * g->height;
    size_t i = 0;
  #if defined(SWAT3_GPU_NEON)
    const uint8x16_t flow_world = vdupq_n_u8(127), flow_brush = vdupq_n_u8(126);
    for (; i + 16 <= pixels; i += 16) {
      const uint8x16_t alpha = vld4q_u8(g->rgba + 4 * i).val[3];
      if (vmaxvq_u8(vorrq_u8(vceqq_u8(alpha, flow_world), vceqq_u8(alpha, flow_brush))))
        return 1;
    }
  #endif
    for (; i < pixels; i++) {
      const uint8_t alpha = g->rgba[4 * i + 3];
      if (alpha == 126 || alpha == 127)
        return 1;
    }
    return 0;
  }

  struct world_blit_ctx { struct swat3_gpu_world *g; struct swat3_canvas *canvas; int compare_depth; };
  static void blit_world_rows(unsigned y0, unsigned y1, void *arg)
  {
    struct world_blit_ctx *ctx = arg;
    struct swat3_gpu_world *g = ctx->g;
    struct swat3_canvas *canvas = ctx->canvas;
    int compare_depth = ctx->compare_depth;
    for (unsigned y = y0; y < y1; y++) {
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
  }

  int swat3_gpu_world_draw_interleaved(struct swat3_gpu_world *g, uint64_t revision,
                                      struct swat3_canvas *canvas, const struct swat3_camera_basis *camera,
                                      const struct swat3_scn *scene, struct swat3_tex_cache *textures,
                                       void (*cpu_pass)(void *), void *cpu_data)
  {
    if (!g || g->unavailable || !scene || !camera || !canvas ||
        canvas->w != g->width || canvas->h != g->height || g->sub_xfm_failed) {
      if (g && g->sub_xfm_failed)
        GPU_WARN_ONCE("interleaved draw failed: submodel transform failed");
      return -1;
    }
    const int direct = g->skip_readback && g->shared_with_present;
    if (!direct && (!canvas->fb || !canvas->zb)) {
      GPU_WARN_ONCE("interleaved draw failed: missing framebuffer or depth buffer");
      return -1;
    }
    const int same_scene = g->scene == scene && g->revision == revision;
    if (same_scene && !g->nindices)
      return -1;
    const float flow_phase = same_scene && !g->has_flowing
                             ? 0.f : swat3_world_flow_phase_f(scene, canvas->scene_tick, canvas->scene_flow_frac);
    const int cam_cell = canvas->skybox_cell > 0 ? (int)canvas->skybox_cell - 1 : -1;
    if (direct)
      return render_world(g, revision, camera, scene, textures, cam_cell, flow_phase, cpu_pass, cpu_data);
    const int same_view = same_scene && g->view_valid && same_camera(&g->last_view, camera) &&
                          (!g->use_portal_cells || g->last_view_cell == cam_cell) &&
                          same_submodels(g, camera);
    const int compare_depth = cpu_pass != NULL;
    if (!same_view || (g->view_has_flowing && g->last_flow_phase != flow_phase)) {
      if (render_world(g, revision, camera, scene, textures, cam_cell, flow_phase, cpu_pass, cpu_data) != 0)
        return -1;
      /* Opaque animation cannot uncover a hidden surface. A cutout can, so
       * views of scenes with animated cutouts always follow phase changes. */
      if (!same_view && g->view_valid)
        g->view_has_flowing = g->has_flowing && (g->flowing_cutouts || frame_contains_flow(g));
    }

    /* The GPU world originally drew first, so it wins equal-depth ties. */
    struct world_blit_ctx ctx = {g, canvas, compare_depth};
    swat3_raster_parallel_rows(0, g->height, blit_world_rows, &ctx);
    return 0;
  }

  uint64_t swat3_gpu_world_render_count(const struct swat3_gpu_world *g)
  {
    return g ? g->render_count : 0;
  }

  int swat3_gpu_world_can_present_direct(const struct swat3_gpu_world *world)
  {
    return world && !world->unavailable && world->shared_with_present;
  }

  int swat3_gpu_world_is_direct_active(const struct swat3_gpu_world *world)
  {
    return world && world->skip_readback && world->shared_with_present;
  }

  unsigned swat3_gpu_world_color_texture(const struct swat3_gpu_world *world)
  {
    if (!swat3_gpu_world_can_present_direct(world)) return 0;
    return world->skip_readback && world->direct_color[world->direct_slot]
      ? world->direct_color[world->direct_slot] : world->results[0];
  }

  void swat3_gpu_world_set_skip_readback(struct swat3_gpu_world *world, int skip)
  {
    if (world)
      world->skip_readback = skip != 0;
  }

  void swat3_gpu_world_set_clear_color(struct swat3_gpu_world *world, float r, float g, float b)
  {
    if (world) {
      world->clear_r = r;
      world->clear_g = g;
      world->clear_b = b;
    }
  }

  void swat3_gpu_world_set_sky_faces(struct swat3_gpu_world *world,
                                    const struct swat3_image *const faces[6])
  {
    if (!world)
      return;
    for (size_t s = 0; s < 6; s++)
      world->sky_faces[s] = faces ? faces[s] : NULL;
    world->has_sky_faces = faces != NULL;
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

  void swat3_gpu_world_clear_mirrors(struct swat3_gpu_world *world) { (void)world; }
  int swat3_gpu_world_queue_mirror(struct swat3_gpu_world *world,
                                  const struct swat3_camera_basis *reflected,
                                  const struct swat3_vec3 *verts, int nverts, float alpha)
  {
    (void)world; (void)reflected; (void)verts; (void)nverts; (void)alpha;
    return -1;
  }
void swat3_gpu_world_prewarm(struct swat3_gpu_world *g, uint64_t revision,
                             const struct swat3_scn *scene, struct swat3_tex_cache *textures)
{ (void)g; (void)revision; (void)scene; (void)textures; }
void swat3_gpu_world_prewarm_textures(struct swat3_gpu_world *g,
                                      const struct swat3_image *const *images, size_t count)
{ (void)g; (void)images; (void)count; }
void swat3_gpu_world_set_submodels(struct swat3_gpu_world *world,
                                   const struct swat3_submodel_xfm *sub_xfms, size_t nsub_xfms)
{
  (void)world; (void)sub_xfms; (void)nsub_xfms;
}

int swat3_gpu_world_has_submodels(const struct swat3_gpu_world *world)
{
  (void)world;
  return 0;
}

int swat3_gpu_world_cell_visible(const struct swat3_gpu_world *world, uint32_t cell_id)
{
  (void)world;
  (void)cell_id;
  return 1;
}

int swat3_gpu_world_render_subview(struct swat3_gpu_world *world, uint64_t revision,
                                  struct swat3_canvas *sub, const struct swat3_camera_basis *camera,
                                  const struct swat3_scn *scene, struct swat3_tex_cache *textures)
{
  (void)world; (void)revision; (void)sub; (void)camera; (void)scene; (void)textures;
  return -1;
}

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

  int swat3_gpu_world_can_present_direct(const struct swat3_gpu_world *world)
  {
    (void)world;
    return 0;
  }

  int swat3_gpu_world_is_direct_active(const struct swat3_gpu_world *world)
  {
    (void)world;
    return 0;
  }

  unsigned swat3_gpu_world_color_texture(const struct swat3_gpu_world *world)
  {
    (void)world;
    return 0;
  }

  void swat3_gpu_world_set_skip_readback(struct swat3_gpu_world *world, int skip)
  {
    (void)world;
    (void)skip;
  }

  void swat3_gpu_world_set_clear_color(struct swat3_gpu_world *world, float r, float g, float b)
  {
    (void)world; (void)r; (void)g; (void)b;
  }

  void swat3_gpu_world_set_sky_faces(struct swat3_gpu_world *world,
                                    const struct swat3_image *const faces[6])
  {
    (void)world;
    (void)faces;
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
