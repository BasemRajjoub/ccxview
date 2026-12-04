/* render_vcube.c -- the view cube's GL pass, see render_vcube.h */
#include "render_vcube.h"
#include "render_ao.h"
#include "sokol_gfx.h"
#include <string.h>

enum { MAX_VTX = 6000 };          /* a cube is ~500: the faces, their words, outlines */

static const char* kVS =
    GLSL_HDR
    "uniform vec4 u_fb;\n"
    "in vec2 a_pos;\n"
    "in vec2 a_uv;\n"
    "in vec4 a_col;\n"
    "out vec2 v_uv;\n"
    "out vec4 v_col;\n"
    "void main() {\n"
    "  v_uv = a_uv; v_col = a_col;\n"
    "  gl_Position = vec4(a_pos.x / u_fb.x * 2.0 - 1.0, 1.0 - a_pos.y / u_fb.y * 2.0, 0.0, 1.0);\n"
    "}\n";

static const char* kFS =
    GLSL_HDR
    "uniform sampler2D u_atlas;\n"
    "in vec2 v_uv;\n"
    "in vec4 v_col;\n"
    "out vec4 frag;\n"
    "void main() { frag = vec4(v_col.rgb, v_col.a * texture(u_atlas, v_uv).r); }\n";

static struct {
    sg_shader shd; sg_pipeline pip; sg_buffer buf; sg_sampler smp;
    sg_image img; sg_view view;
    bool made;
    cv_vcube_vtx v[MAX_VTX];
    int n;
} V;

static void make(void) {
    V.made = true;
    V.shd = sg_make_shader(&(sg_shader_desc){
        .vertex_func.source = kVS, .fragment_func.source = kFS,
        .attrs = { [0] = { .glsl_name = "a_pos" }, [1] = { .glsl_name = "a_uv" }, [2] = { .glsl_name = "a_col" } },
        .uniform_blocks[0] = { .stage = SG_SHADERSTAGE_VERTEX, .size = 16,
            .glsl_uniforms = { [0] = { .type = SG_UNIFORMTYPE_FLOAT4, .glsl_name = "u_fb" } } },
        .views[0].texture = { .stage = SG_SHADERSTAGE_FRAGMENT, .image_type = SG_IMAGETYPE_2D, .sample_type = SG_IMAGESAMPLETYPE_FLOAT },
        .samplers[0] = { .stage = SG_SHADERSTAGE_FRAGMENT, .sampler_type = SG_SAMPLERTYPE_FILTERING },
        .texture_sampler_pairs[0] = { .stage = SG_SHADERSTAGE_FRAGMENT, .view_slot = 0, .sampler_slot = 0, .glsl_name = "u_atlas" },
        .label = "ccxview-vcube",
    });
    V.pip = sg_make_pipeline(&(sg_pipeline_desc){
        .shader = V.shd, .primitive_type = SG_PRIMITIVETYPE_TRIANGLES,
        .layout = {
            .buffers[0].stride = sizeof(cv_vcube_vtx),
            .attrs = { [0] = { .format = SG_VERTEXFORMAT_FLOAT2, .offset = 0 }, [1] = { .format = SG_VERTEXFORMAT_FLOAT2, .offset = 8 },
                       [2] = { .format = SG_VERTEXFORMAT_UBYTE4N, .offset = 16 } },
        },
        .depth = { .compare = SG_COMPAREFUNC_ALWAYS, .write_enabled = false },
        .colors[0].blend = { .enabled = true, .src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA, .dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                             .src_factor_alpha = SG_BLENDFACTOR_ONE, .dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA },
    });
    V.buf = sg_make_buffer(&(sg_buffer_desc){ .size = sizeof V.v, .usage = { .vertex_buffer = true, .dynamic_update = true } });
    V.smp = sg_make_sampler(&(sg_sampler_desc){ .min_filter = SG_FILTER_LINEAR, .mag_filter = SG_FILTER_LINEAR,
                                                .wrap_u = SG_WRAP_CLAMP_TO_EDGE, .wrap_v = SG_WRAP_CLAMP_TO_EDGE });
}

void cv_vcube_atlas(const unsigned char* a8, int w, int h) {
    if (V.view.id) { sg_destroy_view(V.view); V.view.id = 0; }
    if (V.img.id) { sg_destroy_image(V.img); V.img.id = 0; }
    if (!a8 || w <= 0 || h <= 0) return;
    V.img = sg_make_image(&(sg_image_desc){ .width = w, .height = h, .pixel_format = SG_PIXELFORMAT_R8,
                                            .data.mip_levels[0] = { a8, (size_t)w * (size_t)h } });
    V.view = sg_make_view(&(sg_view_desc){ .texture.image = V.img });
}

void cv_vcube_add(const cv_vcube_vtx* v, int n) {
    if (n <= 0 || V.n + n > MAX_VTX) return;
    memcpy(V.v + V.n, v, (size_t)n * sizeof *v);
    V.n += n;
}

void cv_vcube_draw(int fb_w, int fb_h) {
    int n = V.n;
    V.n = 0;
    if (n <= 0 || !V.view.id) return;
    if (!V.made) make();
    sg_update_buffer(V.buf, &(sg_range){ V.v, (size_t)n * sizeof(cv_vcube_vtx) });
    float u[4] = { (float)fb_w, (float)fb_h, 0, 0 };
    sg_apply_viewport(0, 0, fb_w, fb_h, true);
    sg_apply_scissor_rect(0, 0, fb_w, fb_h, true);
    sg_apply_pipeline(V.pip);
    sg_apply_bindings(&(sg_bindings){ .vertex_buffers[0] = V.buf, .views[0] = V.view, .samplers[0] = V.smp });
    sg_apply_uniforms(0, &SG_RANGE(u));
    sg_draw(0, n, 1);
}

void cv_vcube_free(void) {
    cv_vcube_atlas(NULL, 0, 0);
    if (!V.made) return;
    sg_destroy_buffer(V.buf); sg_destroy_sampler(V.smp); sg_destroy_pipeline(V.pip); sg_destroy_shader(V.shd);
    V.made = false;
}
