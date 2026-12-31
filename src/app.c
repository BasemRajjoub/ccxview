/* app.c -- sokol_app entry: frame loop, input, title bar, command line. The
   state lives in app_field.c / app_cam.c / app_load.c. */
#include "app_int.h"
#include "cap.h"
#include "cgx.h"
#include "cli_help.h"
#include "quality.h"
#include "failure.h"
#include "gpu.h"
#include "render_bg.h"
#include "render_vcube.h"
#include "web.h"
#include "log.h"
#include "export.h"
#include "export_vtu.h"
#include "serve.h"
#include "app_remote.h"
#include "video.h"
#include "gif.h"
#include "webpenc.h"
#include "ui.h"
#include "app_cmds.h"
#include "filedlg.h"
#include "sokol_app.h"
#include "sokol_gfx.h"
#include "sokol_glue.h"
#include "sokol_log.h"
#include "interp.h"
#include "prof.h"
#include "nk.h"
#include "sokol_nuklear.h"
#include <ctype.h>
#include <math.h>

/* the release version, from the VERSION file: the build passes it bare
   (-DCV_VERSION_NUM=1.2.3, no quotes to survive every shell) */
#define CV_STR_(x) #x
#define CV_STR(x) CV_STR_(x)
#ifdef CV_VERSION_NUM
#define CV_VERSION CV_STR(CV_VERSION_NUM)
#else
#define CV_VERSION "dev"
#endif

const char* app_version(void) { return CV_VERSION; }

/* --crash-test: a deliberate null write two calls deep, to check the crash report
   and that scripts/symbolize.sh names these two functions */
static int* volatile crash_test_ptr;          /* NULL, unknown to the optimiser */
static CV_NOINLINE void crash_test_b(void) { cv_log_set_context("--crash-test"); *crash_test_ptr = 1; }
static CV_NOINLINE void crash_test_a(void) { cv_logf("--crash-test: writing to NULL"); crash_test_b(); cv_logf("survived"); }

cv_app G;
static struct nk_context* g_nk;
static void app_log(const char* tag, uint32_t level, uint32_t item, const char* msg, uint32_t line,
                    const char* file, void* user);
cv_opts O = { .stl_alpha = -1, .faces = -1, .tensor = -1, .traj = -1, .csys = -1, .look = -1, .outline = -1, .win_w = 1400, .win_h = 900, .zoom = 1.f, .shot_frames = 30, .avg_pct = -1, .elem_avg = -1, .shell_side = -1 };
static struct nk_context* g_nk;

/* ---- sokol callbacks --------------------------------------------------------------- */

static char g_last_title[1400];
void export_now(void);
static void video_frame(void);
static void video_finish(void);
static void seq_prepare(void);
static void seq_end(void);
static void event(const sapp_event* ev);

bool cv_save_png(const char* path, int w, int h);
bool cv_save_png_region(const char* path, int x, int y, int w, int h, int fb_h, const float* bg);
unsigned char* cv_read_png_region(int x, int y, int w, int h, int fb_h, const float* bg);
bool cv_write_png_rgba(const char* path, const unsigned char* px, int w, int h);
unsigned char* cv_read_pixels_region(int x, int y, int w, int h, int fb_h);
void cv_snk_before_shutdown(void);

/* ---- profiler scenarios (prof.h) ----------------------------------------------------
   With --prof-scenario / CCXVIEW_PROF_SCENARIO the profiler drives the program itself:
   Animate, Play (smooth or discrete) and a mouse drag/zoom in the view, so a run is
   repeatable without a hand on the mouse. Only active when the profiler is on. */
static struct { int applied, warm; float mx, my; unsigned long cycle; } ps;

static void prof_scenario_step(void) {
    int m = cv_prof_scenario_mask();
    if (ps.applied || !G.loaded || app_busy()) return;
    if (++ps.warm < 3) return;                  /* let the first frames settle */
    ps.applied = 1;
    if (m & CV_PF_SC_ANIM) G.anim_on = true;
    if (m & CV_PF_SC_PLAYD) { G.smooth_steps = false; G.fps = 8; }
    if (m & (CV_PF_SC_PLAY | CV_PF_SC_PLAYD)) { G.playing = true; G.last_tick = 0; }
    fprintf(stderr, "@PSCENARIO field=%s comp=%d step=%d/%d nodes=%u elems=%u tris=%zu anim=%d play=%d smooth=%d fps=%g sec=%.2f n=%d\n",
            G.field_name, G.comp, G.step + 1, G.frd.n_steps, G.frd.n_nodes, G.frd.n_elems, G.skin.n_tri,
            G.anim_on, G.playing, G.smooth_steps, G.fps, G.interp_sec, G.interp_n);
    cv_prof_start();
}

/* one frame's worth of mouse drag (with a wheel zoom now and then), as real sapp events */
static void prof_nav_events(void) {
    if (!(cv_prof_scenario_mask() & CV_PF_SC_NAV) || !ps.applied || !G.loaded || app_busy() || G.vp_w <= 0 || G.vp_h <= 0) return;
    sapp_event ev; memset(&ev, 0, sizeof ev);
    float cx = G.vp_x + 0.5f * G.vp_w, cy = G.vp_y + 0.5f * G.vp_h;
    float r = 0.22f * CV_MIN(G.vp_w, G.vp_h);
    unsigned ph = (unsigned)(ps.cycle % 300);
    if (ph == 0) {
        ps.mx = cx + r; ps.my = cy;
        ev.type = SAPP_EVENTTYPE_MOUSE_DOWN; ev.mouse_button = SAPP_MOUSEBUTTON_LEFT;
        ev.mouse_x = ps.mx; ev.mouse_y = ps.my; event(&ev);
    } else if (ph < 297) {
        float ang = (float)ps.cycle * 0.035f;
        float nx = cx + r * cosf(ang), ny = cy + r * sinf(ang) * 0.7f;
        ev.type = SAPP_EVENTTYPE_MOUSE_MOVE; ev.mouse_x = nx; ev.mouse_y = ny;
        ev.mouse_dx = nx - ps.mx; ev.mouse_dy = ny - ps.my;
        ps.mx = nx; ps.my = ny; event(&ev);
        if ((ph % 60) == 20) {
            sapp_event we; memset(&we, 0, sizeof we);
            we.type = SAPP_EVENTTYPE_MOUSE_SCROLL; we.mouse_x = cx; we.mouse_y = cy;
            we.scroll_y = (ph % 120) ? 0.5f : -0.5f;
            event(&we);
        }
    } else if (ph == 297) {
        ev.type = SAPP_EVENTTYPE_MOUSE_UP; ev.mouse_button = SAPP_MOUSEBUTTON_LEFT;
        ev.mouse_x = ps.mx; ev.mouse_y = ps.my; event(&ev);
    }
    ps.cycle++;
}

static void init(void) {
    cv_prof_init();
    cv_set_window_icon(sapp_win32_get_hwnd());      /* (nothing elsewhere) */
    sg_setup(&(sg_desc){ .environment = sglue_environment(), .logger.func = app_log });
    snk_setup(&(snk_desc_t){
        .dpi_scale = 1.0f,               /* we work in framebuffer pixels; ui.c scales */
        .no_default_font = true,
        .sample_count = sapp_sample_count(),
        .logger.func = app_log,
    });
    cv_render_init();
    cv_gpu_init();
    if (cv_prof_on) fprintf(stderr, "@PGPU %s soft=%d\n", cv_gpu_name(), (int)cv_gpu_is_software());
    cv_mutex_init(&G.job.lock);

    G.show_faces = G.show_edges = true;
    G.show_outline = true;
    G.outline_angle = CV_CREASE_DEG;
    G.mid_faces = true;
    G.edges_auto = true;
    G.orbit_cursor = G.zoom_cursor = true;
    G.orbit_box = true;
    G.show_pivot = true;
    G.faces_mode = FM_FIELD;
    G.nodes_field = true;
    G.anim_period = 2.f;
    G.anim_factor = 1.f;
    G.fly_speed = 0.25f;
    G.rep_pics = 0x1E; G.rep_pdf = true;  /* report: the isometric and three axis views, as a PDF */
    G.fly_clip_depth = 0.005f;
    G.pick_kinds = CV_PK_DEFAULT; G.sel_visible = true;   /* no balls on the extremes: the values are in the Inspect tab */
    G.sel_open[CV_SELG_PICK] = G.sel_open[CV_SELG_NAMES] = G.sel_open[CV_SELG_USE] = true;   /* the kept ones folded */
    G.label_px = 13.f; G.minmax_n = 1; G.oor_mode[0] = G.oor_mode[1] = 1;
    G.oor_rgb[0][0] = 0.9f; G.oor_rgb[0][1] = 0.1f; G.oor_rgb[0][2] = 0.1f; G.oor_rgb[1][0] = 0.1f; G.oor_rgb[1][1] = 0.2f; G.oor_rgb[1][2] = 0.9f; G.label_spacing = 10.f; G.label_front = true;
    G.label_rgb[0] = 1.f; G.label_rgb[1] = 0.93f; G.label_rgb[2] = 0.6f;
    G.label_box_rgba[0] = G.label_box_rgba[1] = G.label_box_rgba[2] = 0.f; G.label_box_rgba[3] = 0.65f;
    G.path_lin = true;                   /* the Path window opens on the linearization */
    G.view_anim = true; G.view_anim_sec = 0.3f;
    G.edit_blink = true;
    G.idle_redraw = true;   /* G.max_fps 0: as the display goes */
    G.ndof_on = true; G.ndof_speed = 1.f; G.ndof_dead = 3.f;
    G.ui_glass = true; G.ui_glass_alpha = 0.7f; G.ui_float = true; G.tidy_ui = true; G.ui_palette = true;
    G.gizmo_style = CV_GIZMO_CUBE; G.gizmo_size = 1.f; G.gizmo_opacity = 1.f; G.gizmo_cube_axes = true;
    G.ui_rail = G.ui_field_picker = G.ui_modern = true;
    G.ui_glass_boxes = 0.6f; G.ui_glass_buttons = 1.f; G.ui_glass_headers = 0.5f;
    G.sidecar = true;                    /* each model's post-processing kept beside it */
    app_scl_clear();                     /* the first kept line's name */
    G.lin_asme = true;
    G.rebar_fcd = 20.f; G.rebar_fyd = 435.f; G.rebar_cover = 40.f;   /* C30/37 and B500 (EC2), mm */
    G.path_to = UINT32_MAX;
    G.show_gp = false;                   /* off by default, like nodes */
    G.gp_colored = true;
    G.gp_size = 6.f;
    G.gp_on_top = false;                 /* a point inside a shown solid stays hidden */
    G.nodal_recovery = false; G.avg_pct = 75.f; G.avg_across_materials = true;
    G.en_on = true; G.en_avg = CV_EN_AVG_NONE; G.en_side = CV_EN_BOTH;
    G.show_hl = true;
    G.show_bc = G.show_loads = G.show_disc = G.show_links = true;
    G.vec_colored = true;
    G.vec_pct = 5.f;
    G.tensor_colored = true;
    G.tensor_scale = 1.f;
    G.traj_spacing = 2.f;
    G.bc_scale = G.load_scale = 1.f;
    G.sym_auto = true; G.sym_thick = 1.f; G.sym_field = true;
    G.bg[0] = 0.33f; G.bg[1] = 0.32f; G.bg[2] = 0.31f;   /* neutral warm grey */
    G.hl_size = 8.f;
    G.scene_on = G.insp_on = true; G.scene_w = 310.f; G.insp_w = 340.f;
    G.tips = true;
    G.probe_tag = true; G.probe_tag_pin_icon = true; G.probe_show_avg_nodes = true; G.probe_tag_val_color = true; G.probe_hover_preview = true; G.pin_sel = -1; G.tag_groups = CV_TAG_DEFAULT;
    G.probe_face = G.probe_edge[0] = G.hover_face = G.hover_edge[0] = UINT32_MAX;
    G.model_alpha = 1.f;
    G.cel_show = G.cel_master = G.cel_front = G.contact_key = true;
    G.cel_draw = CV_CDRAW_LAYER; G.cel_by = CV_CBY_GAP; G.cel_closed = G.cel_open = true;
    G.cel_alpha = 1.f; G.cel_ccx_alpha = 0.45f; G.cel_edges = true;
    G.cel_pick = -1;
    G.geo_size = 6.f;
    G.point_size = 3;
    G.cmap = CV_CMAP_FAST;
    G.bands = 12;
    G.mesh_q = CV_MQ_CCX;
    G.mesh_warn_pct = 1.f;
    G.mesh_deformed = true;
    G.fail_crit = CV_FC_AUTO;
    G.center_zero = true;
    G.deform = true;
    G.deform_auto = true;
    G.t0_frame = true;                  /* static runs start at the unloaded state (Settings, Display) */
    G.deform_scale = 1;
    G.render_view = true;
    G.shading = true;                    /* lit faces, by default in the Studio look (app_look.c) */
    G.look = 1; G.look_ao = G.look_ao_moving = G.look_smooth = G.look_floor = G.look_shadow = true;
    G.bg_mode = 3;
    G.render_samples = 64;
    G.look_ao_radius = 0.04f; G.look_ao_strength = 0.8f; G.look_exposure = 1.f;
    G.fps = 8;
    G.play_dir = 1;
    G.sample_list = true;
    G.smooth_steps = G.interp_ticks = G.interp_modes = true; G.interp_snap = false; G.interp_n = 8; G.interp_sec = 0.5f;
    G.cam.fovy = 30.f * 3.14159265f / 180.f;
    G.cam.dist = 3;
    G.legend_decimals = 3;
    for (int k = 0; k < CV_TB_N; k++) G.title_line[k] = true;
    snprintf(G.title_free[0][0], sizeof G.title_free[0][0], "Project");
    snprintf(G.title_free[1][0], sizeof G.title_free[1][0], "Company");
    snprintf(G.title_free[2][0], sizeof G.title_free[2][0], "Checked");
    snprintf(G.title_date_fmt, sizeof G.title_date_fmt, "%%Y-%%m-%%d");
    for (int q = 0; q < CV_Q_N; q++) G.unit_in[q] = G.unit_show[q] = -1;   /* the system's, as input */
    G.clip_pos = 0.5f;
    G.clip_cap = true;
    G.rep_n[0] = G.rep_n[1] = G.rep_n[2] = 3;
    G.rep_follow = true;
    G.cyc_n = G.cyc_show = 12; G.cyc_axis = 2;
    G.tree[CV_TREE_LAYERS] = G.tree[CV_TREE_GROUPS] = G.tree[CV_TREE_FIELDS] = G.tree[CV_TREE_VIEW] = 1;
    G.tree[CV_TREE_CAMERA] = G.tree[CV_TREE_COLOURS] = G.tree[CV_TREE_CONTACT] = 1;
    G.exp_video = true; G.exp_webp_q = CV_WEBP_Q_ANIM; G.exp_cycles = 1; G.exp_fps = 30; G.exp_lock_range = true;
    G.pic_floor = G.pic_shadow = G.pic_ao = true; G.pic_backdrop = 3;   /* the picture: as on screen */
    G.pic_legend = G.pic_axes = G.pic_title = G.pic_tags = G.pic_markers = true;
    G.watch = O.watch;
    if (!O.ui_test) settings_load();     /* the user's last choices override the defaults above */
    if (O.max_fps_set) G.max_fps = CV_MAX(O.max_fps, 0);
    for (int i = 0; i < O.nopts; i++)
        if (!settings_apply(O.opts[i])) fprintf(stderr, "ccxview: --opt %s: unknown key\n", O.opts[i]);
    app_colormap(G.cmap);
    app_view(CV_VIEW_ISO);
    ui_init();
    cv_exe_dir(G.exe_dir, sizeof G.exe_dir);
    if (cv_has_env("CCXVIEW_NO_NATIVE_DIALOG")) G.native_dlg_missing = true;
    if (O.gp) G.show_gp = true;
    if (O.vectors) G.show_vec = true;
    if (O.tensor >= 0) { G.show_tensor = true; G.tensor_style = O.tensor; }
    if (O.traj >= 0) { G.show_traj = true; G.traj_which = O.traj; }
    if (O.bg_set) memcpy(G.bg, O.bg, sizeof G.bg);
    if (O.ui_test) { ui_test_start(O.ui_test, event); G.native_dlg_missing = true; }   /* never the system's dialog on the desktop of whoever runs it */
    if (O.gp_size > 0) G.gp_size = O.gp_size;
    if (O.elem_avg >= 0) G.en_avg = O.elem_avg;
    if (O.shell_side >= 0) G.en_side = O.shell_side;
    if (O.avg_pct >= 0) { G.nodal_recovery = true; G.avg_pct = fminf(O.avg_pct, 100.f); }
    if (O.gp_under) G.gp_on_top = false;
    if (O.xray) G.gp_on_top = true;
    if (O.no_faces) G.show_faces = G.show_edges = false;   /* points only */
    if (O.no_edges) G.show_edges = false;
    if (O.no_panels) G.hide_panels = true;
    if (O.outline == 0) G.show_outline = false;
    else if (O.outline > 0) { G.show_outline = true; G.outline_angle = O.outline; }
    if (!O.argv_path && O.nstl > 0) {    /* --stl with no model: the first is the model, the rest its imported geometry */
        O.argv_path = O.stl[0];
        memmove(O.stl, O.stl + 1, (size_t)--O.nstl * sizeof O.stl[0]);
    }
    if (O.samples_window) G.show_samples = true;
    if (O.argv_path) app_open(O.argv_path);
    if (O.browse) { G.native_dlg_missing = true; app_open_dialog(O.browse == 2 ? CV_DLG_STL : CV_DLG_MODEL); }
}

static void fmt_bytes(char* out, size_t n, uint64_t b) {
    if (b >= (1ull << 30)) snprintf(out, n, "%.2f GB", b / 1073741824.0);
    else if (b >= (1ull << 20)) snprintf(out, n, "%.1f MB", b / 1048576.0);
    else snprintf(out, n, "%.0f KB", b / 1024.0);
}

/* Numbers in the title keep their width: figure spaces (U+2007, as wide as a
   digit) in front, so "CPU 9.4%" and "CPU 10.2%" take the same room and the
   title does not jitter. */
#define CV_FIGSP "\xE2\x80\x87"
static void pad_num(char* out, size_t n, int width, const char* num) {
    size_t k = 0;
    out[0] = 0;
    for (int i = (int)strlen(num); i < width && k + 4 < n; i++) k += (size_t)snprintf(out + k, n - k, CV_FIGSP);
    snprintf(out + k, n - k, "%s", num);
}

static void fmt_ram(char* out, size_t n, uint64_t b) {     /* "  39.3 MB", "1.25 GB": five places */
    char num[16];
    if (b >= 1000ull << 20) { snprintf(num, sizeof num, "%.2f", b / 1073741824.0); pad_num(out, n - 3, 5, num); strcat(out, " GB"); }
    else { snprintf(num, sizeof num, "%.1f", b / 1048576.0); pad_num(out, n - 3, 5, num); strcat(out, " MB"); }
}

/* cut at most max bytes, never inside a UTF-8 sequence */
static void cut_utf8(char* s, size_t max) {
    if (strlen(s) <= max) return;
    while (max > 0 && ((unsigned char)s[max] & 0xC0) == 0x80) max--;
    s[max] = 0;
}

/* Title bar: file (size) | FPS | CPU | GPU | RAM, twice a second. */
#define CV_TITLE_MAX 120
static void update_title(void) {
    double now = cv_now();
    if (G.title_t == 0) { G.title_t = now; cv_cpu_percent(); return; }
    if (now - G.title_t < 0.5) return;
    float fps = (float)(G.title_frames / (now - G.title_t));
    G.title_t = now;
    G.title_frames = 0;
    char num[32], fsz[32], title[1400], stats[400], stats_short[300], fpss[40], cpus[40], ram[48], gpu[160], gpu_short[64];
    snprintf(num, sizeof num, "%.0f", fps);
    pad_num(fpss, sizeof fpss, 3, num);
    snprintf(num, sizeof num, "%.1f", cv_cpu_percent());
    pad_num(cpus, sizeof cpus, 5, num);
    fmt_ram(ram, sizeof ram, cv_rss_bytes());
    /* GPU: on Windows this process's share, as Task Manager shows it; on Linux
       the whole GPU's load ("total"); elsewhere no figure, only what renders */
    {
        bool whole = false;
        float pct = cv_gpu_percent(&whole);
        int k = snprintf(gpu, sizeof gpu, "GPU");
        if (pct >= 0) {
            char p[24];
            snprintf(num, sizeof num, "%.0f", pct);
            pad_num(p, sizeof p, 3, num);
            k += snprintf(gpu + k, sizeof gpu - (size_t)k, "%s %s%%", whole ? " total" : "", p);
        }
        snprintf(gpu_short, sizeof gpu_short, "%s", gpu);
        if (cv_gpu_name()[0]) snprintf(gpu + k, sizeof gpu - (size_t)k, " %s%s", cv_gpu_name(), cv_gpu_is_software() ? " (software)" : "");
    }
    snprintf(stats, sizeof stats, "%s FPS  |  CPU %s%%  |  %s  |  RAM %s", fpss, cpus, gpu, ram);
    snprintf(stats_short, sizeof stats_short, "%s FPS  |  CPU %s%%  |  %s  |  RAM %s", fpss, cpus, gpu_short, ram);
    if (CV_OS_WEB) {                    /* the browser gives no process CPU or RAM: not shown rather than as 0 */
        snprintf(stats, sizeof stats, "%s FPS  |  %s", fpss, gpu);
        snprintf(stats_short, sizeof stats_short, "%s FPS  |  %s", fpss, gpu_short);
    }
    /* sokol keeps at most 127 bytes of title, and on Windows shows nothing at
       all when that is full: drop the GPU name, then cut the file name */
    for (int pass = 0; pass < 2; pass++) {
        const char* st = pass ? stats_short : stats;
        if (G.loaded) {
            if (G.sample_spec[0]) snprintf(fsz, sizeof fsz, "generated");
            else fmt_bytes(fsz, sizeof fsz, G.file_bytes);
            snprintf(title, sizeof title, "ccxview " CV_VERSION " - %s (%s)  |  %s", cv_basename(G.path), fsz, st);
        } else {
            snprintf(title, sizeof title, "ccxview " CV_VERSION "  |  %s", st);
        }
        if (strlen(title) <= CV_TITLE_MAX) break;
    }
    if (strlen(title) > CV_TITLE_MAX) {                     /* a very long file name: keep its start */
        char tail[400];
        const char* bar = strstr(title, ")  |  ");
        snprintf(tail, sizeof tail, "%s", bar ? bar : "");
        size_t keep = strlen(tail) + 3 < CV_TITLE_MAX ? CV_TITLE_MAX - strlen(tail) - 3 : 0;
        if (bar && keep > 10) {
            cut_utf8(title, keep);
            strcat(title, "...");
            strcat(title, tail);
        }
        cut_utf8(title, CV_TITLE_MAX);
    }
    sapp_set_window_title(title);
    CV_WINDOW_TITLE(title);
    snprintf(g_last_title, sizeof g_last_title, "%s", title);
}

/* ---- free flight ---------------------------------------------------------------- */

static bool g_keys[SAPP_MAX_KEYCODES];

void app_set_flight(bool on) {
    G.flight = on;
    if (on) G.cam.ortho = false;              /* a flying eye needs perspective */
    memset(g_keys, 0, sizeof g_keys);
}

/* WASD in the view plane, E/Space up, Q down (the up axis), Shift x4. The step
   is the wall-clock time since the last tick: sapp_frame_duration() is an average
   over many frames, and moving by the average while the frame rate wobbles (as it
   does under a stream of mouse-look events) makes the motion stutter. */
static void tick_flight(void) {
    static double last;
    double now = cv_now();
    float dt = last > 0 ? (float)(now - last) : 0.f;
    last = now;
    if (!G.flight || !G.loaded) return;
    if (dt > 0.1f) dt = 0.1f;
    v3 eye, fwd, right, up;
    cam_basis(&G.cam, &eye, &fwd, &right, &up);
    v3 v = v3_make(0, 0, 0);
    if (g_keys[SAPP_KEYCODE_W]) v = v3_add(v, fwd);
    if (g_keys[SAPP_KEYCODE_S]) v = v3_sub(v, fwd);
    if (g_keys[SAPP_KEYCODE_D]) v = v3_add(v, right);
    if (g_keys[SAPP_KEYCODE_A]) v = v3_sub(v, right);
    if (g_keys[SAPP_KEYCODE_E] || g_keys[SAPP_KEYCODE_SPACE]) v = v3_add(v, cam_up_axis());
    if (g_keys[SAPP_KEYCODE_Q]) v = v3_sub(v, cam_up_axis());
    if (v3_dot(v, v) == 0) return;
    float sp = G.fly_speed * G.diag * dt;
    if (g_keys[SAPP_KEYCODE_LEFT_SHIFT] || g_keys[SAPP_KEYCODE_RIGHT_SHIFT]) sp *= 4;
    G.cam.target = v3_add(G.cam.target, v3_scale(v3_norm(v), sp));   /* the eye moves with it */
}

/* The caps of the clip plane. Walking only slides the eye's plane (a cut of the
   prepared projection); turning the head changes its normal, and a new normal
   projects every node again. Where that costs more than a frame, the caps wait
   while the head turns and come back when it rests; the cut itself never waits. */
static void eye_caps(bool eye_clip, const cv_draw* d) {
    static float last_n[3], built_n[3];
    static double turned, cost;
    double now = cv_now();
    if (memcmp(d->clip_n, last_n, sizeof last_n)) { memcpy(last_n, d->clip_n, sizeof last_n); turned = now; }
    bool on = d->clip && !(eye_clip && cost > 0.012 && now - turned < 0.15);
    bool rebuild = on && memcmp(d->clip_n, built_n, sizeof built_n);
    double t0 = cv_now();
    app_clip_caps(on, d->clip_n, d->clip_d, d->def_scale, d->def_scale2);
    if (rebuild) { cost = cv_now() - t0; memcpy(built_n, d->clip_n, sizeof built_n); }   /* what a new normal costs */
    if (!on) memset(built_n, 0, sizeof built_n);        /* off frees the projection: the next one is a rebuild */
}

/* a still picture is being taken (Render image's samples, a PNG's frames, the Report's
   views): the animation pauses on the frame it was at, and goes on from there after */
static bool still_capture(void) {
    return app_render_active() || app_picture_busy() || app_report_busy();
}

/* Displacement animation: the deformation swings within the current step. */
static void tick_anim(void) {
    static double paused, off;           /* when the pause began; the time spent paused */
    if (still_capture()) { if (paused == 0) paused = cv_now(); return; }
    if (paused != 0) { off += cv_now() - paused; paused = 0; }
    G.anim_factor2 = 0.f;
    /* playing increments (Play, or a steps export) shows each one's true shape: a swing of
       each static increment on top would scale the motion, so a turning part would grow and
       shrink instead of turn. Mode shapes and steady-state steps keep their swing. */
    bool by_step = (G.playing && G.loaded && G.frd.n_steps > 1) || (G.seq_left > 0 && G.seq_steps);
    bool swings = G.loaded && G.step < G.frd.n_steps && (G.frd.steps[G.step].modal || G.harmonic);
    if (G.step_t > 0 && !swings) { G.anim_factor = 1.f; G.anim_factor2 = G.step_t; return; }   /* DISP(k) + t (DISP(k+1) - DISP(k)) */
    bool morph = G.step_t > 0 && swings && !G.harmonic;   /* between two mode shapes (interp_modes): the blend swings as one */
    if (!G.anim_on || (by_step && !swings)) { G.anim_factor = 1.f; G.anim_factor2 = morph ? G.step_t : 0.f; return; }
    double ph = fmod(cv_now() - off, (double)CV_MAX(G.anim_period, 0.1f)) / CV_MAX(G.anim_period, 0.1f);
    if (G.seq_left > 0 && !G.seq_steps)     /* exporting the deformation: exact cycles */
        ph = (double)(((G.seq_total - G.seq_left) % G.seq_total + G.seq_total) % G.seq_total) / G.seq_total;
    const double two_pi = 6.283185307179586;
    if (G.harmonic) {                    /* a steady-state response turns through its phase */
        G.anim_factor = (float)cos(two_pi * ph);
        G.anim_factor2 = (float)sin(two_pi * ph);
        return;
    }
    G.anim_factor = G.anim_mode == 0 ? (float)(0.5 - 0.5 * cos(two_pi * ph))
                                     : (float)sin(two_pi * ph);
    if (morph) G.anim_factor2 = G.anim_factor * G.step_t;
}

/* watching: reopen when the file on disk changed and stopped growing (ccx
   writes a step at a time; a half-written step reads as truncated, so wait
   for a quiet second) */
static void poll_watch(void) {
    if (!G.watch || !G.loaded || G.sample_spec[0] || app_busy()) return;
    double now = cv_now();
    if (now - G.watch_t < 1.0) return;
    G.watch_t = now;
    uint64_t mt = cv_file_mtime(G.path), sz = cv_file_size(G.path);
    static uint64_t seen_mt, seen_sz;
    if (mt == G.watch_mtime && sz == G.watch_size) return;
    if (mt == seen_mt && sz == seen_sz) { app_reload(); return; }   /* unchanged for a second: settled */
    seen_mt = mt; seen_sz = sz;
}

/* Glass panels: the scene over the whole window, seen through the panels. G.vp_* stay the free
   area (camera, picking, labels' room); not on a frame a picture is taken of, so exports keep it. */
static bool glass_frame(void) {
    return G.ui_glass && G.loaded && !G.hide_panels && G.vp_w > 1 && G.vp_h > 1 && !app_picture_busy() &&
           G.seq_left == 0 && !O.export_anim && !G.video && !app_render_active() && !app_report_busy();
}

/* clip x, y moved so the free area's NDC lands where that area lies in the window: exact for any projection */
static void glass_map(float* m) {
    float W = (float)sapp_width(), H = (float)sapp_height();
    float ax = G.vp_w / W, bx = (2.f * G.vp_x + G.vp_w) / W - 1.f;
    float ay = G.vp_h / H, by = 1.f - (2.f * G.vp_y + G.vp_h) / H;      /* vp_y from the top, GL's y up */
    for (int c = 0; c < 4; c++) {
        m[c * 4] = ax * m[c * 4] + bx * m[c * 4 + 3];
        m[c * 4 + 1] = ay * m[c * 4 + 1] + by * m[c * 4 + 3];
    }
}

static void frame(void) {
    double pf0 = cv_pnow();
    if (cv_prof_on) prof_nav_events();
    bool was_busy = app_busy(), was_dlg = G.dlg_running;
    poll_job();
    app_remote_poll();
    poll_dialog();
    if ((was_busy && !app_busy()) || (was_dlg && !G.dlg_running)) app_wake();     /* a load or dialog finished */
    poll_watch();
    seq_prepare();
    app_pvd_tick();
    update_title();
    deck_sym_poll();
    tick_flight();
    app_view_anim_tick();
    {   /* a 3D mouse, when there is one (macOS, Linux, Windows backends; elsewhere cv_ndof_open says no) */
        static bool have;
        static double last, next_try;
        if (G.ndof_on && !have && cv_now() >= next_try) { have = cv_ndof_open(); G.ndof_found = have; next_try = cv_now() + 5.0; }   /* a driver started later is found within 5 s */
        if (G.ndof_on && have) {
            cv_ndof_state ns;
            double now = cv_now();
            if (cv_ndof_poll(&ns)) {
                static unsigned old;
                unsigned down = ns.buttons & ~old;   /* button 1 fits the model, button 2 resets the view */
                old = ns.buttons;
                if (down & 1u) app_fit();
                if (down & 2u) app_view(CV_VIEW_ISO);
                app_ndof_apply(&ns, (float)CV_MIN(CV_MAX(now - last, 0.0), 0.1));
            }
            last = now;
        }
    }
    static int probe_wait = 3;                       /* --probe-at: once the view has the Inspector beside it */
    if (O.probe_set && G.loaded && !app_busy() && G.vp_w > 0 && !probe_wait--) {
        O.probe_set = false;
        app_probe_pixel(G.vp_x + O.probe_at[0] * G.vp_w, G.vp_y + O.probe_at[1] * G.vp_h);
    }
    if (O.menu_set && !O.box_set && G.loaded && !app_busy() && G.vp_w > 0) {   /* --menu: after --box */
        O.menu_set = false;
        app_menu_open(G.vp_x + O.menu[0] * G.vp_w, G.vp_y + O.menu[1] * G.vp_h);
    }
    if (O.box_set && G.loaded && !app_busy() && G.vp_w > 0) {     /* --box: once the view has its size */
        O.box_set = false;
        G.nav_box[0] = G.vp_x + O.box[0] * G.vp_w; G.nav_box[1] = G.vp_y + O.box[1] * G.vp_h;
        G.nav_box[2] = G.vp_x + O.box[2] * G.vp_w; G.nav_box[3] = G.vp_y + O.box[3] * G.vp_h;
        if (app_box_select(G.nav_box[0], G.nav_box[1], G.nav_box[2], G.nav_box[3]))
            fprintf(stderr, "box: %u elements (%s), max %g min %g over %u\n", G.sel_n, G.sel_crossing ? "crossing" : "window",
                    G.boxq.vmax, G.boxq.vmin, G.boxq.n);
    }

    if (O.nselect && !O.box_set && G.loaded && !app_busy() && G.vp_w > 0) {   /* --select: after --box, in order */
        for (int k = 0; k < O.nselect; k++)
            if (!app_sel_spec(O.select[k]) || G.sel_note[0])
                fprintf(stderr, "select %s: %s\n", O.select[k], G.sel_note[0] ? G.sel_note : "nothing selected");
        fprintf(stderr, "select: %u elements, %u nodes", G.sel_n, G.seln_n);
        if (G.boxq.on) fprintf(stderr, ", max %g min %g over %u", G.boxq.vmax, G.boxq.vmin, G.boxq.n);
        fprintf(stderr, "\n");
        O.nselect = 0;
    }
    if (O.integ && !O.box_set && !O.nselect && G.loaded && !app_busy()) {    /* --integrate: after --box and --select, for a selection */
        if (!app_integ_open_spec(O.integ)) cv_msg_add(&G.msgs, 0, false, G.note);
        O.integ = NULL;
    }

    if (cv_prof_on) prof_scenario_step();
    {   double tp = cv_pnow();
        if (G.playing && G.loaded && G.frd.n_steps > 1 && !still_capture() && app_interp_on()) {
            app_interp_play(cv_now());            /* smooth steps: by time, through the sub-steps */
        } else if (G.playing && G.loaded && G.frd.n_steps > 1 && !still_capture()) {   /* a still holds its increment */
            /* An increment can cost more than a frame (decoding, a big mesh): changing it on every
               frame would leave none for the camera, the buttons and typing. So the next change
               waits at least as long again as the last one took: half the time or more stays free. */
            static double cost;
            double now = cv_now(), gap = 1.0 / CV_MAX(G.fps, 0.1f);
            if (gap < 2.0 * cost) gap = 2.0 * cost;
            if (now - G.last_tick >= gap) {
                G.last_tick = now;
                int done;
                double ts = cv_pnow();
                app_set_pos(cv_play_next(app_step_pos(), app_step_count(), G.play_mode, &G.play_dir, &done));
                cv_padd(CV_PF_SETPOS, cv_pnow() - ts);
                if (done) G.playing = false;
                cost = CV_MIN(cv_now() - now, 1.0);
            }
        }
        cv_padd(CV_PF_PLAY, cv_pnow() - tp);
    }

    app_traj_tick();
    app_sidecar_tick();
    app_cdisp_tick();
    { double t = cv_pnow(); bool skip = app_idle_skip(); cv_padd(CV_PF_IDLE, cv_pnow() - t);
      if (skip) { if (cv_prof_on) cv_prof_skip(); sg_commit(); return; } }
    G.title_frames++;                    /* the title's FPS counts drawn frames */
    { double t = cv_pnow();
      ui_test_frame(g_nk);                 /* --ui-test: the script's next step, as events */
      g_nk = snk_new_frame();
      app_edit_frame_begin();
      ui_frame(g_nk, sapp_width(), sapp_height());
      app_edit_frame_end(ui_text_focus(g_nk));
      cv_padd(CV_PF_UI, cv_pnow() - t); }
    { double t = cv_pnow(); tick_anim(); cv_padd(CV_PF_ANIM, cv_pnow() - t); }   /* after Play/UI moved the step: weights belong to this frame's step_t */
    double t_setup = cv_pnow();
    app_interp_shape_sync();             /* a scale changed by the controls above, while between steps */

    cv_draw d = {0};
    bool rend = false;                   /* a Render image sample: the scene goes offscreen (app_render.c) */
    bool glass = glass_frame();
    if (G.loaded) {
        cam_matrices(d.mvp, d.mv, d.proj);
        if (glass) { glass_map(d.mvp); glass_map(d.proj); }
        d.diag = G.diag;
        d.def_scale = G.deform ? G.deform_scale * G.anim_factor : 0.f;
        d.def_scale2 = G.deform ? G.deform_scale * G.anim_factor2 : 0.f;
        d.rmin = G.rmin; d.rmax = G.rmax;
        if (!(d.rmax > d.rmin)) {                /* constant field: its value mid-band, not on a band edge */
            float t = G.bands > 0 ? (float)(G.bands / 2 + 0.5) / (float)G.bands : 0.5f;
            d.rmin -= t; d.rmax += 1.f - t;
        }
        d.bands = G.bands;
        for (int k = 0; k < 2; k++) {            /* values outside a locked range */
            int m = G.range_lock ? G.oor_mode[k] : 0;
            float g = k ? CV_OOR_BELOW : CV_OOR_ABOVE;
            const float* c = m == 2 ? G.oor_rgb[k] : NULL;
            d.oor[k][0] = c ? c[0] : g; d.oor[k][1] = c ? c[1] : g; d.oor[k][2] = c ? c[2] : g;
            d.oor[k][3] = m == 3 ? 3.f : m ? 1.f : 0.f;
        }
        /* a .dat field lives on the Gauss points only: the faces stay plain */
        bool nrec = app_nrec_active();
        int fm = (!G.has_field || (G.field_src == 1 && !nrec)) ? CV_COLOR_SOLID
               : (G.elem_mode || nrec || app_en_active()) ? CV_COLOR_ELEM : CV_COLOR_NODAL;
        d.faces = G.show_faces;
        d.faces_color = G.faces_mode == FM_FIELD ? fm
                      : G.faces_mode == FM_PLAIN ? CV_COLOR_SOLID : CV_COLOR_GROUP;
        /* Edges thinner than ~3 px paint more line than face and the surface reads
           as solid black, so the layer steps aside until you zoom in. Wireframe
           (faces off) always keeps them: there the edges ARE the model. It hides
           below 3 px and returns above 4, so a zoom near the limit does not flicker
           them on and off; the panel says so, and "hide when dense" turns it off. */
        float px_per_unit = (float)G.vp_h / (2.f * G.cam.dist * tanf(G.cam.fovy * 0.5f));
        float edge_px = G.mean_edge * px_per_unit;
        if (G.edges_dense ? edge_px > 4.f : edge_px < 3.f) G.edges_dense = !G.edges_dense;
        bool dense = G.edges_auto && G.show_faces && G.edges_dense;      /* nodes and Gauss points step aside too */
        d.edges = G.show_edges && !dense;   d.edges_color = G.edges_field && G.has_field ? CV_COLOR_NODAL : CV_COLOR_SOLID;
        d.outline = G.show_outline;          /* the outline is what is left to read when the edges step aside */
        d.points = G.show_nodes && !dense;  d.points_color = G.nodes_field && G.has_field ? CV_COLOR_NODAL : CV_COLOR_SOLID;
        d.point_size = G.point_size * ui_scale();
        d.shade = app_eff_shade();
        d.gauss_points = G.show_gp && !dense;
        d.highlights = G.show_hl;
        d.contact = G.cel_show; d.contact_front = G.cel_front;
        d.clay_lo = app_cdisp_info()->llo; d.clay_hi = app_cdisp_info()->lhi;
        d.clay_alpha = G.cel_alpha; d.csol_alpha = G.cel_ccx_alpha;
        d.geo_points = G.show_geo_pts; d.geo_curves = G.show_geo_crv; d.geo_surfaces = G.show_geo_srf;
        d.geo_size = G.geo_size * ui_scale();
        d.supports = G.show_bc; d.loads = G.show_loads; d.discrete = G.show_disc; d.links = G.show_links;
        d.symbols_color = deck_sym_colored() ? CV_COLOR_NODAL : CV_COLOR_SOLID;
        d.vectors = G.show_vec; d.vectors_color = G.vec_colored && G.has_field ? CV_COLOR_NODAL : CV_COLOR_SOLID;
        d.tensors = G.show_tensor; d.tensors_color = G.tensor_colored && G.has_field ? CV_COLOR_NODAL : CV_COLOR_SOLID;
        d.sign_lim = app_tensor_cross_lim();
        d.glyph_signed = cv_glyph_signed(G.tensor_style);
        d.traj = G.show_traj;
        d.ghost = G.show_ghost && G.deform && G.disp;
        d.markers = G.show_markers; d.marker_size = 12.f * ui_scale(); d.pick_nodes = G.probe_show_avg_nodes;
        d.path = G.path_n > 0;
        bool eye_clip = G.flight && G.fly_clip == CV_EYE_CUT, eye_hide = G.flight && G.fly_clip == CV_EYE_HIDE;
        if (eye_hide) {
            v3 eye, fwd, right, up;
            cam_basis(&G.cam, &eye, &fwd, &right, &up);
            const float e[3] = { eye.x, eye.y, eye.z }, f[3] = { fwd.x, fwd.y, fwd.z };
            float n[3], dd;
            cv_cap_eye_plane(e, f, G.fly_clip_depth * G.diag, n, &dd);
            app_eye_hide(true, n, dd, d.def_scale, d.def_scale2);
        } else app_eye_hide(false, NULL, 0, 0, 0);
        d.clip = app_clip_plane(d.clip_n, &d.clip_d);   /* the one plane the view and a click both use */
        eye_caps(eye_clip, &d);
        app_clip_marker();
        d.hl_size = G.hl_size * ui_scale();
        d.labels = (G.label_kinds != 0 || app_measure_count() > 0) && !app_picture_labels_off();   /* the measurements are labels too */
        d.labels_on_top = G.label_front || G.label_probe_only ||   /* names, Gauss points and the probe's: inside the model */
                          (G.label_kinds & (1 << CV_LABEL_SETS | 1 << CV_LABEL_LINKS | 1 << CV_LABEL_MATERIALS | 1 << CV_LABEL_GPVALUE | 1 << CV_LABEL_GPID));
        memcpy(d.label_rgb, G.label_rgb, sizeof d.label_rgb); memcpy(d.label_box_rgba, G.label_box_rgba, sizeof d.label_box_rgba);
        d.gauss_on_top = G.gp_on_top;
        d.gauss_points_color = G.gp_colored && G.has_field ? CV_COLOR_NODAL : CV_COLOR_SOLID;
        d.gauss_size = G.gp_size * ui_scale();
        d.gauss_rgb[0] = 0.85f; d.gauss_rgb[1] = 0.25f; d.gauss_rgb[2] = 0.25f;
        float fc[3] = { 0.74f, 0.76f, 0.80f }, ec[3] = { 0.07f, 0.07f, 0.08f }, pc[3] = { 0.10f, 0.10f, 0.14f };
        memcpy(d.face_rgb, fc, sizeof fc); memcpy(d.edge_rgb, ec, sizeof ec); memcpy(d.point_rgb, pc, sizeof pc);
        d.vp_x = G.vp_x; d.vp_y = G.vp_y; d.vp_w = G.vp_w; d.vp_h = G.vp_h;
        if (glass) { d.vp_x = d.vp_y = 0; d.vp_w = sapp_width(); d.vp_h = sapp_height(); }
        d.fb_h = sapp_height();
        app_look_frame(&d);
        app_stl_draw(&d);
        rend = app_render_begin(&d);
    }
    app_marks_sync();
    app_pick_sync();
    app_measure_sync();
    cv_padd(CV_PF_SETUP, cv_pnow() - t_setup);
    if (G.loaded) {
        { double t = cv_pnow();
          if (cv_render_shadow_begin(&d)) {      /* the key light's shadow map: an orthographic pass from the light */
            cv_render_shadow_faces(&d);
            cv_draw ds = d;
            for (int m = 1; m < app_copies(); m++) {
                float M[16];
                app_copy_matrix(m, M);
                m4_mul(ds.mv, d.mv, M);
                cv_render_shadow_faces(&ds);
            }
            cv_render_shadow_end();
          }
          cv_padd(CV_PF_SHADOW, cv_pnow() - t); }
        { double t = cv_pnow(); app_label_frame(&d); cv_padd(CV_PF_LABELS, cv_pnow() - t); }
        { double t = cv_pnow();
          if (d.labels || d.ao) {                 /* the faces' depth, its own pass before the frame's */
            cv_render_depth_begin(&d);
            cv_render_depth_faces(&d);
            cv_draw dc = d;
            for (int m = 1; m < app_copies(); m++) {   /* the copies hide labels and shade one another too */
                float M[16];
                app_copy_matrix(m, M);
                m4_mul(dc.mvp, d.mvp, M);
                cv_render_depth_faces(&dc);
            }
            cv_render_depth_end(&d);
          }
          cv_padd(CV_PF_DEPTH, cv_pnow() - t); }
    }
    bool alpha_png = app_picture_alpha();   /* a transparent picture: no backdrop */
    float bgm[3];
    cv_bg_colors(alpha_png ? CV_BG_PLAIN : app_eff_bg_mode(), G.bg, NULL, NULL, bgm);
    if (G.loaded) { double t = cv_pnow(); cv_render_floor_prepare(&d); cv_padd(CV_PF_FLOOR, cv_pnow() - t); }    /* the floor's contact shadow: its own passes, before this one */
    sg_pass sp = {
        .action = {
            .colors[0] = { .load_action = SG_LOADACTION_CLEAR, .clear_value = { bgm[0], bgm[1], bgm[2], alpha_png ? 0.f : 1.f } },
        },
        .swapchain = sglue_swapchain(),
    };
    sg_pass scene = rend ? app_render_scene_pass(bgm) : sp;   /* Render image: the scene offscreen */
    double t_draw = cv_pnow();
    sg_begin_pass(&scene);
    if (!alpha_png) {
        if (glass) cv_bg_draw(app_eff_bg_mode(), G.bg, 0, 0, sapp_width(), sapp_height(), sapp_height());
        else cv_bg_draw(app_eff_bg_mode(), G.bg, G.vp_x, G.vp_y, G.vp_w, G.vp_h, sapp_height());
    }
    if (G.loaded) {
        cv_render_floor_draw(&d);
        cv_draw d0 = d;                        /* the model's own frame: imported geometry */
        cv_render_meshes(&d0, false);          /* opaque: before the labels, which leave the depth as it is */
        cv_render_draw(&d);
        int nc = app_copies();
        d.labels = false;                      /* labels belong to the file's nodes: not on the copies */
        if (nc > 1) {                          /* the mirror and replicate copies */
            float mvp0[16], mv0[16], M[16];
            memcpy(mvp0, d.mvp, sizeof mvp0); memcpy(mv0, d.mv, sizeof mv0);
            for (int m = 1; m < nc; m++) {
                app_copy_matrix(m, M);
                m4_mul(d.mvp, mvp0, M);
                m4_mul(d.mv, mv0, M);
                cv_render_draw(&d);
            }
        }
        if (cv_render_see_on()) {              /* the model's see-through faces: over every instance's opaque ones */
            cv_draw ds = d;
            cv_render_see_draw(&d0);
            for (int m = 1; m < nc; m++) {
                float M[16];
                app_copy_matrix(m, M);
                m4_mul(ds.mvp, d0.mvp, M);
                m4_mul(ds.mv, d0.mv, M);
                ds.mirrored = M[0] * (M[5] * M[10] - M[6] * M[9]) - M[1] * (M[4] * M[10] - M[6] * M[8])
                            + M[2] * (M[4] * M[9] - M[5] * M[8]) < 0;
                cv_render_see_draw(&ds);
            }
        }
        cv_render_meshes(&d0, true);           /* see-through: over everything drawn */
        sg_apply_viewport(0, 0, sapp_width(), sapp_height(), true);
        sg_apply_scissor_rect(0, 0, sapp_width(), sapp_height(), true);
    }
    if (rend) { sg_end_pass(); app_render_present(&sp); }
    cv_padd(CV_PF_DRAW, cv_pnow() - t_draw);
    cv_vcube_draw(sapp_width(), sapp_height());   /* the gizmo's cube: under the UI that draws next */
    { double t = cv_pnow(); snk_render(sapp_width(), sapp_height()); cv_padd(CV_PF_SNK, cv_pnow() - t); }
    { double t = cv_pnow(); sg_end_pass(); cv_padd(CV_PF_DRAW, cv_pnow() - t); }
    app_picture_tick();                  /* the Export picture: its settings a few frames, then read back */
    if (O.export_anim && G.loaded && !app_busy()) { O.export_anim = false; app_export_animation(); }
    app_report_tick();                   /* the Report builder's pictures: one view a few frames */
    if (G.seq_left > 0 && !app_busy() && G.seq_warm > 0) G.seq_warm--;
    else if (G.seq_left > 0 && !app_busy()) {
        if (G.video) video_frame(); else export_now();
        if (--G.seq_left == 0) { seq_end(); if (G.video) video_finish(); }
    }
    /* --shot: wait for the load to finish, then a few frames for the UI to settle */
    if (O.shot_path && !app_busy() && !G.video && G.seq_left == 0 && !O.render_n && ++O.frame_no >= O.shot_frames) {
        if (g_last_title[0]) fprintf(stderr, "title: %s\n", g_last_title);
        for (size_t i = 0; i < G.frd.msgs.n; i++) fprintf(stderr, "msg: %s\n", G.frd.msgs.a[i].text);
        for (size_t i = 0; i < G.msgs.n; i++) fprintf(stderr, "msg: %s\n", G.msgs.a[i].text);
        fprintf(stderr, "field: src %d '%s' comp %d has %d step %d\n", G.field_src, G.field_name, G.comp, G.has_field, G.step);
        fprintf(stderr, "view: bbox (%g %g %g)-(%g %g %g) diag %g  deform %d x%g (auto %g)  tris %zu  dist %g\n",
                G.bmin.x, G.bmin.y, G.bmin.z, G.bmax.x, G.bmax.y, G.bmax.z, G.diag, G.deform, G.deform_scale,
                G.auto_scale, G.skin.n_tri, G.cam.dist);
        fprintf(stderr, "cam: target (%g %g %g) vbox (%g %g %g)-(%g %g %g) disp %s pts %zu\n", G.cam.target.x, G.cam.target.y,
                G.cam.target.z, G.vmin.x, G.vmin.y, G.vmin.z, G.vmax.x, G.vmax.y, G.vmax.z, G.disp ? "yes" : "no", G.skin.n_pt);
        if (O.describe) app_describe();
        if (O.shot_path[0] && !cv_save_png(O.shot_path, sapp_width(), sapp_height()))
            fprintf(stderr, "cannot write %s\n", O.shot_path);
        sapp_request_quit();
    }
    app_render_tick();
    if (ui_test_on()) {                  /* --ui-test: a picture of each failure, then quit */
        const char* shot = ui_test_shot();
        if (shot && !cv_save_png(shot, sapp_width(), sapp_height())) fprintf(stderr, "cannot write %s\n", shot);
        if (ui_test_result() >= 0) sapp_request_quit();
    }
    { double t = cv_pnow(); sg_commit(); cv_padd(CV_PF_COMMIT, cv_pnow() - t); }
    cv_padd(CV_PF_TOTAL, cv_pnow() - pf0);
    if (cv_prof_on && cv_prof_frame((double)G.step_t, G.step, (double)app_interp_pos())) sapp_request_quit();
}

/* one animation cycle as <model>_stepN_animNN.png: Animate is forced on for
   the run and restored afterwards */
/* MP4: the frames the sequence export would save as PNGs go to the encoder */
static char g_video_path[1100];
static int g_video_kind;                     /* what G.video is: 0 cv_video*, 1 cv_gif*, 2 cv_webp_anim* */

static void video_frame(void) {
    unsigned char* px = cv_read_pixels_region(G.vp_x + 2, G.vp_y + 2, G.vp_w - 4, G.vp_h - 4, sapp_height());
    bool ok = px && (g_video_kind == 2 ? cv_webp_anim_frame(G.video, px, G.vp_w - 4, G.vp_h - 4, true)
                   : g_video_kind == 1 ? cv_gif_frame(G.video, px, G.vp_w - 4, G.vp_h - 4, true)
                                       : cv_video_frame(G.video, px, G.vp_w - 4, G.vp_h - 4, true));
    if (!ok) {
        cv_msg_add(&G.msgs, 0, false, "video: a frame could not be encoded");
        G.seq_left = 1;                        /* stop after this one */
    }
    free(px);
}

static void video_finish(void) {
    bool ok = g_video_kind == 2 ? cv_webp_anim_close(G.video) : g_video_kind == 1 ? cv_gif_close(G.video) : cv_video_close(G.video);
    G.video = NULL;
    snprintf(G.note, sizeof G.note, ok ? "saved %s" : "could not write %s", g_video_path);
    G.note_t = cv_now();
    cv_msg_add(&G.msgs, 0, false, G.note);
    if (ok) CV_EXPORTED(g_video_path);
}

/* arm a frame export: `per` frames form one unit (a deformation cycle, or all
   steps), repeated `cycles` times; the frame after this one is the first recorded */
static void seq_begin(int per, int cycles, bool steps) {
    G.seq_anim = G.anim_on;
    G.seq_steps = steps;
    G.seq_step0 = app_step_pos();
    G.seq_lock0 = G.range_lock;
    if (G.exp_lock_range) G.range_lock = true;    /* the legend stays put through the clip */
    if (!steps) G.anim_on = true;
    G.seq_total = per;
    G.seq_left = per * cycles;
    G.seq_cycles = cycles;
    G.seq_warm = 1;
}

static void seq_end(void) {
    G.anim_on = G.seq_anim;
    G.range_lock = G.seq_lock0;
    if (G.seq_steps) app_set_pos(G.seq_step0);
    G.seq_steps = false;
    if (!G.range_lock) app_refresh_range();
}

/* steps mode: before a frame is drawn, put the increment it shows in place */
static void seq_prepare(void) {
    if (G.seq_left <= 0 || !G.seq_steps || app_busy()) return;
    int all = G.seq_total * G.seq_cycles, done = all - G.seq_left;
    if (app_interp_on()) {                    /* a frame per sub-step: position = frame / interp_n */
        int i = G.seq_warm > 0 ? 0 : done % CV_MAX(G.seq_total, 1);
        app_interp_set((double)i / G.interp_n);
        return;
    }
    int want = G.seq_warm > 0 ? 0 : (done / CV_MAX(G.seq_hold, 1)) % CV_MAX(app_step_count(), 1);
    if (want != app_step_pos()) app_set_pos(want);
}

static bool video_begin(const char* suffix) {
    g_video_kind = G.exp_webp ? 2 : G.exp_gif ? 1 : 0;
    const char* ext = g_video_kind == 2 ? "webp" : g_video_kind == 1 ? "gif" : "mp4";
    char base[1024];
    snprintf(base, sizeof base, "%s", G.path);
    char* dot = strrchr(base, '.');
    char* sep = cv_last_sep(base);
    if (dot && (!sep || dot > sep)) *dot = 0;
    int k = 0;
    do {
        if (k == 0) snprintf(g_video_path, sizeof g_video_path, "%s_%s.%s", base, suffix, ext);
        else snprintf(g_video_path, sizeof g_video_path, "%s_%s_%d.%s", base, suffix, k, ext);
        k++;
    } while (cv_file_size(g_video_path) > 0 && k < 1000);
    G.video = g_video_kind == 2 ? (void*)cv_webp_anim_open(g_video_path, G.vp_w - 4, G.vp_h - 4, CV_MAX(G.exp_fps, 1), G.exp_webp_q)
            : g_video_kind == 1 ? (void*)cv_gif_open(g_video_path, G.vp_w - 4, G.vp_h - 4, CV_MAX(G.exp_fps, 1))
                                : (void*)cv_video_open(g_video_path, G.vp_w - 4, G.vp_h - 4, CV_MAX(G.exp_fps, 1), 4);
    if (!G.video) cv_msg_add(&G.msgs, 0, false, g_video_kind == 2 ? "webp: cannot write the file" : g_video_kind == 1 ? "gif: cannot write the file" : "video: cannot start the encoder (view too small?)");
    return G.video != NULL;
}

/* "step3", or "t0" at t = 0 so that file does not overwrite increment 1's */
static const char* step_tag(char* b, size_t n) {
    if (G.at_t0) snprintf(b, n, "t0"); else snprintf(b, n, "step%d", G.step + 1);
    return b;
}

/* the Export section's animation export: what to loop through, and whether
   the frames become PNGs, an MP4 or a GIF */
void app_export_animation(void) {
    if (!G.loaded || G.video || G.seq_left > 0) return;
    int fps = CV_MAX(G.exp_fps, 1);
    if (G.exp_kind == 1) {                        /* every step once, held as long as play shows it */
        if (G.frd.n_steps < 1) return;
        int hold = G.exp_video ? CV_MAX(1, (int)((float)fps / CV_MAX(G.fps, 0.5f) + 0.5f)) : 1;
        const bool smooth = app_interp_on();      /* interp_n frames per increment, the last position once */
        if (smooth) hold = G.interp_n;
        if (G.exp_video && !video_begin("steps")) return;
        G.seq_hold = hold;
        seq_begin(smooth ? (app_step_count() - 1) * hold + 1 : app_step_count() * hold, 1, true);
    } else {                                      /* deformation swing of this step */
        char suffix[32];
        step_tag(suffix, sizeof suffix);
        if (G.exp_video && !video_begin(suffix)) return;
        int per_cycle = CV_MAX(2, (int)(fps * CV_MAX(G.anim_period, 0.5f)));
        G.seq_hold = 1;
        seq_begin(per_cycle, CV_MAX(G.exp_cycles, 1), false);
    }
}

int app_export_progress(int* done, int* total) {
    const char* file;
    if (app_pvd_progress(done, total, &file)) return 2;      /* the ParaView export: increments, not frames */
    int all = G.video ? G.seq_total * G.seq_cycles : G.seq_total;
    if (G.seq_left <= 0 || all <= 0) return 0;
    *done = all - G.seq_left;
    *total = all;
    return 1;
}

void app_export_cancel(void) {
    if (app_pvd_running()) { app_pvd_cancel(); return; }
    if (G.seq_left <= 0) return;
    G.seq_left = 0;
    seq_end();
    if (G.video) {
        video_finish();                        /* keeps the frames written so far */
        char kept[1100];
        snprintf(kept, sizeof kept, "%s", G.note);
        snprintf(G.note, sizeof G.note, "export stopped; %s", kept);
    } else {
        snprintf(G.note, sizeof G.note, "export stopped");
    }
    G.note_t = cv_now();
}


bool app_export_data(bool vtk) {
    if (!G.loaded) return false;
    char base[1024], path[1100], tag[24];
    snprintf(base, sizeof base, "%s", G.path);
    char* dot = strrchr(base, '.');
    char* sep = cv_last_sep(base);
    if (dot && (!sep || dot > sep)) *dot = 0;
    snprintf(path, sizeof path, "%s_%s.%s", base, step_tag(tag, sizeof tag), vtk ? "vtk" : "csv");
    const float* sc = G.has_field && G.field_src != 1 && !G.elem_mode ? G.scalar : NULL;
    bool ok = vtk ? cv_export_vtk(path, &G.frd, G.disp, sc, G.field_label, G.vis)
                  : cv_export_csv(path, &G.frd, G.disp, sc, G.field_label, G.vis);
    snprintf(G.note, sizeof G.note, ok ? "saved %s" : "could not write %s", path);
    G.note_t = cv_now();
    cv_msg_add(&G.msgs, 0, false, G.note);
    if (ok) CV_EXPORTED(path);
    return ok;
}

/* "saved <path>" (the status bar's note, a link to the file) or "could not write <path>" */
static void saved_note(const char* path, bool ok) {
    snprintf(G.note, sizeof G.note, ok ? "saved %s" : "could not write %s", path);
    G.note_t = cv_now();
    cv_msg_add(&G.msgs, 0, false, G.note);
    if (ok) CV_EXPORTED(path);
}

/* a still the user asked for (the Export picture, quick or rendered) waits here while the system's
   "save as" is open; def: the name beside the model it offers */
static struct { unsigned char* px; int w, h; char def[1100]; } g_still;

static void still_write(const char* path, const unsigned char* px, int w, int h) {
    saved_note(path, cv_write_png_rgba(path, px, w, h));
}

/* ask where a still goes: not in scripted runs (--export, --render, --shot, --ui-test: the
   system's dialogs off), nor while another dialog is open */
static bool still_ask(void) {
    return !G.native_dlg_missing && !G.dlg_running && !O.export_kind && !O.render_n && !O.shot_path && !O.report;
}

/* the view as drawn (panels excluded) as <model>_step<N>.png beside the model, numbered so
   nothing is overwritten, or where the Save dialog says; app_picture.c set it up */
void export_now(void) {
    char base[1024], path[1100], tag[24];
    const char* pext = G.pic_webp && G.seq_left == 0 ? ".webp" : ".png";
    snprintf(base, sizeof base, "%s", G.path);
    char* dot = strrchr(base, '.');
    char* sep = cv_last_sep(base);
    if (dot && (!sep || dot > sep)) *dot = 0;
    int k = 0;
    if (G.seq_left > 0 && G.seq_steps) {
        int frame = app_interp_on() ? G.seq_total - G.seq_left + 1 : app_step_pos() + 1;   /* a frame per sub-step */
        snprintf(path, sizeof path, "%s_steps%03d.png", base, frame);
    } else if (G.seq_left > 0) {
        snprintf(path, sizeof path, "%s_%s_anim%02d.png", base, step_tag(tag, sizeof tag), G.seq_total - G.seq_left);
    } else do {
        if (k == 0) snprintf(path, sizeof path, "%s_%s%s", base, step_tag(tag, sizeof tag), pext);
        else snprintf(path, sizeof path, "%s_%s_%d%s", base, step_tag(tag, sizeof tag), k, pext);
        k++;
    } while (cv_file_size(path) > 0 && k < 1000);
    /* 2 px in from each side: the neighbouring panels draw their borders on the edge */
    int x = G.vp_x + 2, y = G.vp_y + 2, w = G.vp_w - 4, h = G.vp_h - 4;
    if (G.seq_left == 0 && still_ask()) {     /* a still: the picture now, where it goes once the dialog says */
        unsigned char* px = cv_read_png_region(x, y, w, h, sapp_height(), app_picture_alpha() ? G.bg : NULL);
        char abs[1100];
        if (px && cv_abs_path(path, abs, sizeof abs) && cv_filedlg_save_start("", abs, CV_DLG_SAVE_PNG)) {
            free(g_still.px);
            g_still.px = px; g_still.w = w; g_still.h = h;
            snprintf(g_still.def, sizeof g_still.def, "%s", path);
            G.dlg_kind = CV_DLG_SAVE_PNG;
            G.dlg_running = true;
            return;
        }
        if (px) { still_write(path, px, w, h); free(px); return; }
    }
    bool ok = cv_save_png_region(path, x, y, w, h, sapp_height(), app_picture_alpha() && G.seq_left == 0 ? G.bg : NULL);
    saved_note(path, ok);
}

/* the save dialog's answer for the still it holds: written where it said (.png added to a
   bare name), nothing on Cancel, the usual place when there was no dialog after all */
void app_still_done(int st, const char* path) {
    if (!g_still.px) return;
    char p[1100];
    snprintf(p, sizeof p, "%s", st == CV_DLG_DONE ? path : g_still.def);
    if (st == CV_DLG_CANCELLED) {
        snprintf(G.note, sizeof G.note, "picture not saved");
        G.note_t = cv_now();
    } else if (cv_path_add_ext(p, sizeof p, G.pic_webp ? ".webp" : ".png")) still_write(p, g_still.px, g_still.w, g_still.h);
    else saved_note(p, false);
    free(g_still.px);
    g_still.px = NULL;
}

static void cleanup(void) {
    if (app_busy()) cv_thread_join(&G.job.thread);
    if (!O.shot_path && !O.report && !O.nopts && !O.ui_test) settings_save(sapp_width(), sapp_height());   /* scripted runs leave the file alone */
    settings_free();
    cv_ndof_close();
    cv_render_closing();
    app_render_free();
    unload();
    cv_render_shutdown();
    cv_snk_before_shutdown();
    snk_shutdown();
    sg_shutdown();
    if (O.ui_test && ui_test_result() != 0) exit(1);     /* failed, or closed before the end */
}

/* A drag and what it does, fixed when the button goes down:
     left: orbit (shift: pan, ctrl: box zoom, alt: roll; X/Y/Z held: about that world axis);
           on a label: the label moves (NAV_LABEL), as a press on a window is the window's
     right / middle: pan (ctrl: zoom by dragging up and down)
   A click without moving: left probes, middle centres the view on the point. */
enum { NAV_LABEL = 100 };
static struct { bool down; int button, mode; float x0, y0, x, y; bool moved, pivot_on; v3 pivot; cv_camera cam0; } drag;
static float g_mx, g_my;                 /* last mouse position, for the keys that act at the cursor */
static double g_wheel_t;                 /* last wheel zoom: a run of turns is one step of the view history */

static bool in_view(float x, float y) {
    return x >= G.vp_x && y >= G.vp_y && x < G.vp_x + G.vp_w && y < G.vp_y + G.vp_h;
}

static void nav_mark(int mode, v3 p) { G.nav_mode = mode; G.nav_pt = p; }

static void note(const char* s) { snprintf(G.note, sizeof G.note, "%s", s); G.note_t = cv_now(); }

static void roll_by(float a) {
    if (!cam_roll(a)) note("Rotation set to free: a turntable cannot roll");
}

/* one mouse move of a drag */
static void drag_move(float dx, float dy, bool shift) {
    v3 eye0, f0, r0, u0;
    cam_basis(&G.cam, &eye0, &f0, &r0, &u0);
    int mode = drag.mode;
    if (mode == CV_NAV_ROTATE && shift) mode = CV_NAV_PAN;
    switch (mode) {
        case CV_NAV_PAN: {
            /* the point of the model that was grabbed stays under the cursor: in
               perspective a pixel is worth more the deeper the point lies. Off the
               model (or parallel projection, where depth does not matter): the target's. */
            float depth = G.cam.dist;
            if (drag.pivot_on && !G.cam.ortho) depth = CV_MAX(v3_dot(v3_sub(drag.pivot, eye0), f0), 1e-6f * G.cam.dist);
            float k = 2.f * depth * tanf(G.cam.fovy * 0.5f) / (float)CV_MAX(G.vp_h, 1);
            G.cam.target = v3_add(G.cam.target, v3_add(v3_scale(r0, -dx * k), v3_scale(u0, dy * k)));
            nav_mark(CV_NAV_PAN, drag.pivot_on ? drag.pivot : G.cam.target);
            break;
        }
        case CV_NAV_ZOOM: {                          /* drag up: closer */
            float f = app_zoom_factor(powf(1.01f, dy));
            if (G.zoom_cursor) G.cam.target = v3_add(drag.pivot, v3_scale(v3_sub(G.cam.target, drag.pivot), f));
            G.cam.dist *= f;
            nav_mark(CV_NAV_ZOOM, G.zoom_cursor ? drag.pivot : G.cam.target);
            break;
        }
        case CV_NAV_ROLL: {                          /* the angle swept about the view centre */
            float cx = G.vp_x + 0.5f * G.vp_w, cy = G.vp_y + 0.5f * G.vp_h;
            float a = atan2f(drag.y - cy, drag.x - cx) - atan2f(drag.y - dy - cy, drag.x - dx - cx);
            if (a > 3.14159265f) a -= 6.2831853f;
            if (a < -3.14159265f) a += 6.2831853f;
            roll_by(-a);
            nav_mark(CV_NAV_ROLL, G.cam.target);
            break;
        }
        case CV_NAV_BOX:
            G.nav_box[2] = drag.x; G.nav_box[3] = drag.y;
            G.nav_mode = CV_NAV_BOX;
            break;
        case CV_NAV_LASSO: {                         /* a point every few pixels */
            const float* l = G.lasso + 2 * (G.lasso_n - 1);
            if (G.lasso_n < (int)(CV_COUNT(G.lasso) / 2) && fabsf(drag.x - l[0]) + fabsf(drag.y - l[1]) >= 3.f) {
                G.lasso[2 * G.lasso_n] = drag.x; G.lasso[2 * G.lasso_n + 1] = drag.y; G.lasso_n++;
            }
            G.nav_mode = CV_NAV_LASSO;
            break;
        }
        case CV_NAV_LOOK: {                          /* flight: turn about the eye, not the target */
            cam_orbit(-dx * 0.004f, dy * 0.004f);
            v3 eye1, f1, r1, u1;
            cam_basis(&G.cam, &eye1, &f1, &r1, &u1);
            G.cam.target = v3_add(eye0, v3_scale(f1, G.cam.dist));
            break;
        }
        default: {                                   /* orbit */
            v3 pv = drag.pivot_on ? drag.pivot : G.cam.target;
            const float k = 0.008f;
            int ax = g_keys[SAPP_KEYCODE_X] ? 0 : g_keys[SAPP_KEYCODE_Y] ? 1 : g_keys[SAPP_KEYCODE_Z] ? 2 : -1;
            if (ax >= 0) {                           /* ParaView: about a world axis only */
                v3 w = v3_make(ax == 0, ax == 1, ax == 2);
                float s = v3_dot(w, u0) < 0 ? -1.f : 1.f;      /* follow the mouse when the axis points down */
                cam_turn(w, -s * (fabsf(dx) >= fabsf(dy) ? dx : dy) * k, pv);
            } else {
                cam_orbit_about(-dx * k, dy * k, drag.pivot_on, drag.pivot);
            }
            G.orbit_pivot_on = drag.pivot_on;         /* the 3D mouse turns about it too */
            G.orbit_pivot = drag.pivot;
            nav_mark(CV_NAV_ROTATE, drag.pivot_on ? drag.pivot : G.cam.target);
            break;
        }
    }
}

/* Ctrl/Cmd combinations ccxview itself uses (or a text box edits with): consumed before
   the browser sees them, also while the palette or a text box owns the keyboard. Ctrl+V
   stays out so the browser's paste event fires; Ctrl+R/S/T/W/N & co stay the browser's.
   A plain character key is never consumed while typing: on the web, consuming its key-down
   cancels the browser's key-press, and the text box or palette never gets its CHAR event. */
static bool app_ctrl_key(sapp_keycode k, bool shift) {
    switch (k) {
        case SAPP_KEYCODE_K: case SAPP_KEYCODE_O: case SAPP_KEYCODE_L: case SAPP_KEYCODE_F: case SAPP_KEYCODE_E:
        case SAPP_KEYCODE_Z: case SAPP_KEYCODE_Y: case SAPP_KEYCODE_A: case SAPP_KEYCODE_C: case SAPP_KEYCODE_X:
        case SAPP_KEYCODE_0: case SAPP_KEYCODE_KP_0: case SAPP_KEYCODE_EQUAL: case SAPP_KEYCODE_KP_ADD:
        case SAPP_KEYCODE_MINUS: case SAPP_KEYCODE_KP_SUBTRACT:
        case SAPP_KEYCODE_1: case SAPP_KEYCODE_2: case SAPP_KEYCODE_3:
        case SAPP_KEYCODE_4: case SAPP_KEYCODE_5: case SAPP_KEYCODE_6:
        case SAPP_KEYCODE_RIGHT: case SAPP_KEYCODE_LEFT: case SAPP_KEYCODE_UP: case SAPP_KEYCODE_DOWN:
            return true;
        case SAPP_KEYCODE_P: return shift;     /* Ctrl+Shift+P: the palette; Ctrl+P stays print */
        default: return false;
    }
}

static void event(const sapp_event* ev) {
    if (app_pvd_running() && ui_pvd_event(ev)) return;   /* the progress box alone takes input meanwhile */
    double pt = cv_pnow();
    /* any input: a few frames to draw it and let Nuklear settle; a mouse only passing by, fewer of them */
    if (ev->type == SAPP_EVENTTYPE_MOUSE_MOVE && !drag.down && !(ev->modifiers & (SAPP_MODIFIER_LMB | SAPP_MODIFIER_RMB | SAPP_MODIFIER_MMB))) app_wake_hover();
    else app_wake();
    if (ev->type == SAPP_EVENTTYPE_MOUSE_DOWN || ev->type == SAPP_EVENTTYPE_MOUSE_SCROLL || ev->type == SAPP_EVENTTYPE_KEY_DOWN ||
        ev->type == SAPP_EVENTTYPE_TOUCHES_BEGAN) app_view_anim_finish();     /* navigating: the view change ends at once */
    app_edit_event(ev);
    if (ev->type == SAPP_EVENTTYPE_MOUSE_SCROLL && g_nk) ui_wheel_focus(g_nk);
    bool wheel = ev->type == SAPP_EVENTTYPE_MOUSE_SCROLL;
    bool over_ui = g_nk && ui_mouse_captured(g_nk, wheel);
    /* Nuklear scrolls its active window wherever the mouse is: a wheel turn over the
       3D view is the view's alone, or the sidebar would scroll while the model zooms */
    if (ev->type == SAPP_EVENTTYPE_MOUSE_DOWN) ui_mouse_mods = ev->modifiers;   /* Ctrl+click on a modern slider types a value */
    bool handled = wheel && !over_ui ? false : snk_handle_event(ev);
    /* Nuklear counts a hovered display-only overlay (the ids, the navigation mark) as its
       own, so with one up every press in the view was taken for the interface. A press is
       the view's unless a window that takes input is under it or a text box is being edited. */
    bool nk_busy = handled && (over_ui || (g_nk && ui_text_focus(g_nk)));

    switch (ev->type) {
        case SAPP_EVENTTYPE_FILES_DROPPED:
#if CV_OS_WEB
            cv_web_fetch_drops();
#else
            {                                /* the model first, then the STLs as its imported geometry */
                const char* p[CV_MESH_N + 8];
                int n = CV_MIN(sapp_get_num_dropped_files(), (int)CV_COUNT(p));
                for (int i = 0; i < n; i++) p[i] = sapp_get_dropped_file_path(i);
                app_open_files(p, n);
            }
#endif
            break;
        case SAPP_EVENTTYPE_MOUSE_DOWN:
            if (ui_palette_shown() && !over_ui) { ui_palette_close(); break; }   /* a click beside the palette only closes it */
            if (G.menu_on && !over_ui) { G.menu_on = false; if (ev->mouse_button == SAPP_MOUSEBUTTON_LEFT) break; }   /* a click beside the menu only closes it */
            if (!over_ui && !nk_busy && in_view(ev->mouse_x, ev->mouse_y)) {
                bool ctrl = (ev->modifiers & (SAPP_MODIFIER_CTRL | SAPP_MODIFIER_SUPER)) != 0;
                bool alt = (ev->modifiers & SAPP_MODIFIER_ALT) != 0, shift = (ev->modifiers & SAPP_MODIFIER_SHIFT) != 0;
                bool left = ev->mouse_button == SAPP_MOUSEBUTTON_LEFT;
                drag.down = true; drag.moved = false; drag.button = ev->mouse_button;
                drag.x0 = drag.x = ev->mouse_x; drag.y0 = drag.y = ev->mouse_y;
                drag.cam0 = G.cam;
                G.box_pick = left && !G.flight && ((ctrl && shift) || G.box_arm);   /* max in a box, not a zoom */
                drag.mode = G.flight ? (left ? CV_NAV_LOOK : CV_NAV_PAN)
                          : left ? (ctrl || G.box_pick ? CV_NAV_BOX : alt ? CV_NAV_ROLL : shift ? CV_NAV_PAN : CV_NAV_ROTATE)
                          : ctrl ? CV_NAV_ZOOM : CV_NAV_PAN;
                if (drag.mode == CV_NAV_ROTATE && G.show_select && G.sel_tool == CV_ST_LASSO) {   /* the lasso tool: a drag draws it */
                    drag.mode = CV_NAV_LASSO;
                    G.lasso[0] = drag.x0; G.lasso[1] = drag.y0; G.lasso_n = 1;
                }
                else if (drag.mode == CV_NAV_ROTATE && app_pin_click(ev->mouse_x, ev->mouse_y)) { drag.down = false; break; }
                else if (drag.mode == CV_NAV_ROTATE && app_label_grab(ev->mouse_x, ev->mouse_y)) { drag.mode = NAV_LABEL; break; }
                /* rotate about the part of the model that was grabbed; off the model, about the target */
                bool on = false;
                drag.pivot_on = false;
                if ((drag.mode == CV_NAV_ROTATE && G.orbit_cursor) || drag.mode == CV_NAV_PAN)
                    drag.pivot_on = app_cursor_point(ev->mouse_x, ev->mouse_y, &drag.pivot, &on) && on;
                if (drag.mode == CV_NAV_ROTATE && G.orbit_cursor && !drag.pivot_on && G.orbit_box)   /* off the model: a wall of its box */
                    drag.pivot_on = app_box_point(ev->mouse_x, ev->mouse_y, &drag.pivot);
                else if (drag.mode == CV_NAV_ZOOM && !app_cursor_point(ev->mouse_x, ev->mouse_y, &drag.pivot, &on))
                    drag.pivot = G.cam.target;
                if (drag.mode == CV_NAV_BOX) {
                    G.nav_box[0] = G.nav_box[2] = drag.x0; G.nav_box[1] = G.nav_box[3] = drag.y0;
                }
            }
            break;
        case SAPP_EVENTTYPE_MOUSE_UP:
            if (drag.down && !drag.moved && drag.button == SAPP_MOUSEBUTTON_LEFT && drag.mode != CV_NAV_BOX) {
                if (drag.mode == NAV_LABEL) {
                    int pi = app_label_grabbed_pin();
                    if (pi >= 0) app_pin_select(pi);
                } else if (G.sel_tool == CV_ST_NONE || !G.show_select) {
                    G.pin_sel = -1;
                    do_pick(ev->mouse_x, ev->mouse_y);
                } else app_sel_click(ev->mouse_x, ev->mouse_y);   /* a selection tool is armed: the click is its */
            }
            if (drag.down && !drag.moved && drag.button == SAPP_MOUSEBUTTON_LEFT && drag.mode == CV_NAV_BOX && !G.box_pick)
                app_sel_ctrl_click(ev->mouse_x, ev->mouse_y);   /* Ctrl+click, no box zoom: in or out of the selection */
            if (drag.down && !drag.moved && drag.button == SAPP_MOUSEBUTTON_RIGHT && !G.flight)   /* a right click: the menu */
                app_menu_open(ev->mouse_x, ev->mouse_y);
            if (drag.down && !drag.moved && drag.button == SAPP_MOUSEBUTTON_MIDDLE && !G.flight) {
                app_view_push();
                app_center_at(ev->mouse_x, ev->mouse_y);
            }
            if (drag.down && drag.mode == CV_NAV_LASSO && drag.moved && !app_lasso_select(G.lasso, G.lasso_n))
                cv_msg_add(&G.msgs, 0, false, "lasso: no shown element lies wholly in it");
            if (drag.down && drag.mode == CV_NAV_BOX && drag.moved) {
                if (G.box_pick) {
                    G.box_arm = false;
                    if (!app_box_select(G.nav_box[0], G.nav_box[1], G.nav_box[2], G.nav_box[3]))
                        cv_msg_add(&G.msgs, 0, false, G.nav_box[2] < G.nav_box[0] ? "box: no shown element has a node in it"
                                                                                  : "box: no shown element lies wholly in it (drag right to left to take the ones it crosses)");
                } else {
                    app_view_push();
                    app_box_zoom(G.nav_box[0], G.nav_box[1], G.nav_box[2], G.nav_box[3]);
                }
            }
            drag.down = false;
            G.nav_live = false;
            app_label_release();
            break;
        case SAPP_EVENTTYPE_MOUSE_MOVE:
            g_mx = ev->mouse_x; g_my = ev->mouse_y;
            app_clip_hover(g_mx, g_my, !over_ui && !drag.down && in_view(g_mx, g_my));
            app_label_hover(g_mx, g_my, !over_ui && !drag.down && in_view(g_mx, g_my));
            if (G.loaded && G.probe_hover_preview && !over_ui && !drag.down && in_view(g_mx, g_my) &&
                app_label_hovered_tag() == -2 && !G.flight && !G.playing && !app_busy()) {
                static double last_hov;
                double now = cv_now();
                if (now - last_hov >= 0.03) {
                    last_hov = now;
                    float o[3], rd[3];
                    cv_pick hp;
                    if (app_pick(g_mx, g_my, &hp, o, rd)) {
                        G.hover = hp; G.hover_on = true;
                        G.hover_face = G.hover_edge[0] = G.hover_edge[1] = G.hover_edge[2] = UINT32_MAX;
                        app_pick_face_edge(&hp, o, rd, &G.hover_face, G.hover_edge);
                    } else G.hover_on = false;
                }
            } else G.hover_on = false;
            if (drag.down) {
                float dx = ev->mouse_x - drag.x, dy = ev->mouse_y - drag.y;
                drag.x = ev->mouse_x; drag.y = ev->mouse_y;
                float lim = drag.mode == CV_NAV_BOX && !G.box_pick ? 6.f : 4.f;   /* a Ctrl+click shaken a little is no box zoom */
                if (!drag.moved && fabsf(drag.x - drag.x0) + fabsf(drag.y - drag.y0) > lim) {
                    drag.moved = true;
                    if (drag.mode == NAV_LABEL) { app_label_drag(drag.x - drag.x0, drag.y - drag.y0); break; }   /* the first move whole */
                    if (drag.mode != CV_NAV_BOX && drag.mode != CV_NAV_LASSO) {   /* the view before the drag, for Ctrl+Z */
                        cv_camera now = G.cam;
                        G.cam = drag.cam0; app_view_push(); G.cam = now;
                    }
                }
                if (!drag.moved && (drag.mode == CV_NAV_BOX || drag.mode == CV_NAV_LASSO || drag.mode == NAV_LABEL)) break;    /* a click, not a box */
                if (drag.mode == NAV_LABEL) { app_label_drag(dx, dy); break; }
                G.nav_live = drag.mode != CV_NAV_LOOK;
                drag_move(dx, dy, (ev->modifiers & SAPP_MODIFIER_SHIFT) != 0);
            }
            break;
        case SAPP_EVENTTYPE_MOUSE_SCROLL:
            if (!over_ui && in_view(ev->mouse_x, ev->mouse_y)) {
                if (G.flight) G.fly_speed = CV_MIN(CV_MAX(G.fly_speed * powf(1.2f, ev->scroll_y), 0.005f), 10.f);
                else {
                    double now = cv_now();
                    if (now - g_wheel_t > 0.5) app_view_push();
                    g_wheel_t = now;
                    /* toward the cursor: scaling the view about the point under it keeps that point in place */
                    float f = app_zoom_factor(powf(0.88f, G.wheel_invert ? -ev->scroll_y : ev->scroll_y));
                    v3 p; bool on;
                    if (G.zoom_cursor && app_cursor_point(ev->mouse_x, ev->mouse_y, &p, &on))
                        G.cam.target = v3_add(p, v3_scale(v3_sub(G.cam.target, p), f));
                    G.cam.dist *= f;
                }
            }
            break;
        case SAPP_EVENTTYPE_CHAR:            /* by the character: [ and ] lie elsewhere on other keyboards */
            if ((g_nk && ui_text_focus(g_nk)) || ui_palette_shown()) break;
            if (ev->char_code == '[') G.scene_on = !G.scene_on;
            else if (ev->char_code == ']') G.insp_on = !G.insp_on;
            break;
        case SAPP_EVENTTYPE_KEY_UP:
            if ((int)ev->key_code >= 0 && (int)ev->key_code < (int)SAPP_MAX_KEYCODES) g_keys[ev->key_code] = false;
            break;
        case SAPP_EVENTTYPE_UNFOCUSED:
            memset(g_keys, 0, sizeof g_keys);
            cv_ndof_clear();                     /* a held cap or button must not outlive the focus */
            break;
        case SAPP_EVENTTYPE_KEY_DOWN: {
            const bool c = (ev->modifiers & (SAPP_MODIFIER_CTRL | SAPP_MODIFIER_SUPER)) != 0;
            const bool shift = (ev->modifiers & SAPP_MODIFIER_SHIFT) != 0;
            const bool alt = (ev->modifiers & SAPP_MODIFIER_ALT) != 0;
            /* On the web, character keys normally bubble to the browser so it can make
               CHAR events; sapp_consume_event() stops the browser's own action (Ctrl+K
               focusing its address bar, Ctrl+O its file dialog ...). Nuklear already
               does this for Ctrl+C/X; Ctrl+V is left alone so the paste event fires. */
            if (ev->key_code == SAPP_KEYCODE_F1) {    /* as in VS Code: non-character, safe in a browser */
                if (G.ui_palette) ui_palette_open(NULL); else ui_focus_search();
                sapp_consume_event();
                break;
            }
            if (c && G.ui_palette && (ev->key_code == SAPP_KEYCODE_K || (ev->key_code == SAPP_KEYCODE_P && shift))) {
                ui_palette_open(NULL);
                sapp_consume_event();
                break;
            }
            if (ui_palette_shown()) {                 /* its keys alone */
                ui_palette_key(ev->key_code, c, alt);
                if (c && !alt && app_ctrl_key(ev->key_code, shift)) sapp_consume_event();   /* never a plain character: see app_ctrl_key */
                break;
            }
            if (ev->key_code == SAPP_KEYCODE_ESCAPE) { app_render_cancel(); ui_search_escape(); ui_fpick_escape(); }
            if (ev->key_code == SAPP_KEYCODE_K && c) { ui_focus_search(); sapp_consume_event(); break; }   /* even in a text box */
            /* typing in a text box. Not nk_busy: that is true whenever the cursor is over
               any Nuklear window (legend, gizmo, the hint bar), and a look drag in flight
               sweeps the cursor over them, which would drop the movement keys */
            if (g_nk && ui_text_focus(g_nk)) {
                if (c && !alt && app_ctrl_key(ev->key_code, shift))
                    sapp_consume_event();              /* Ctrl+V still makes the browser's paste event */
                break;
            }
            if ((int)ev->key_code >= 0 && (int)ev->key_code < (int)SAPP_MAX_KEYCODES) g_keys[ev->key_code] = true;
            bool ctrl = c;
            if (G.flight && !ev->key_repeat && !ctrl) {
                if (ev->key_code == SAPP_KEYCODE_ESCAPE) { app_set_flight(false); sapp_consume_event(); break; }
                /* movement keys belong to the flight while it runs */
                switch (ev->key_code) {
                    case SAPP_KEYCODE_W: case SAPP_KEYCODE_A: case SAPP_KEYCODE_S: case SAPP_KEYCODE_D:
                    case SAPP_KEYCODE_E: case SAPP_KEYCODE_Q: case SAPP_KEYCODE_SPACE:
                        sapp_consume_event();
                        goto key_done;
                    default: break;
                }
            }
            switch (ev->key_code) {
                case SAPP_KEYCODE_ESCAPE: app_pick_cancel(); sapp_consume_event(); break;
                case SAPP_KEYCODE_0: case SAPP_KEYCODE_KP_0:
                    if (ctrl) { ui_zoom(0); sapp_consume_event(); }
                    break;
                case SAPP_KEYCODE_R: if (!ctrl) { app_view(CV_VIEW_ISO); sapp_consume_event(); } break;
                case SAPP_KEYCODE_V: if (!ctrl) { app_render_view(!G.render_view); sapp_consume_event(); } break;
                case SAPP_KEYCODE_H: if (!ctrl) { G.hide_panels = !G.hide_panels; sapp_consume_event(); } break;
                case SAPP_KEYCODE_T: if (!ctrl) { G.probe_tag = !G.probe_tag; sapp_consume_event(); } break;
                case SAPP_KEYCODE_S: if (!ctrl && !G.flight) { G.show_select = !G.show_select; sapp_consume_event(); } break;
                case SAPP_KEYCODE_1: case SAPP_KEYCODE_2: case SAPP_KEYCODE_3:
                case SAPP_KEYCODE_4: case SAPP_KEYCODE_5: case SAPP_KEYCODE_6:
                    if (!ctrl) { app_view(CV_VIEW_PX + (ev->key_code - SAPP_KEYCODE_1)); sapp_consume_event(); }
                    else { ui_panel_tab(ev->key_code - SAPP_KEYCODE_1); sapp_consume_event(); }     /* Ctrl+1..5: the left panel's tabs */
                    break;
                /* Windows and the web name keys by their place on a US keyboard: on a German
                   one the + key arrives as ] and the - key as /, so those count too */
                case SAPP_KEYCODE_EQUAL: case SAPP_KEYCODE_KP_ADD: case SAPP_KEYCODE_RIGHT_BRACKET:
                    if (ctrl) { ui_zoom(+1); sapp_consume_event(); }
                    else if (ev->key_code != SAPP_KEYCODE_RIGHT_BRACKET) { G.deform_scale *= 1.25f; G.deform_auto = false; sapp_consume_event(); }
                    break;
                case SAPP_KEYCODE_MINUS: case SAPP_KEYCODE_KP_SUBTRACT: case SAPP_KEYCODE_SLASH:
                    if (ctrl) { ui_zoom(-1); sapp_consume_event(); }
                    else if (ev->key_code != SAPP_KEYCODE_SLASH) { G.deform_scale /= 1.25f; G.deform_auto = false; sapp_consume_event(); }
                    break;
                case SAPP_KEYCODE_O: if (ctrl) { app_open_dialog(CV_DLG_MODEL); sapp_consume_event(); } break;
                case SAPP_KEYCODE_L: if (ctrl) { ui_focus_open(); sapp_consume_event(); } break;
                case SAPP_KEYCODE_F:
                    if (ctrl) { G.find_open = true; sapp_consume_event(); }
                    else { app_view_push(); app_fit(); sapp_consume_event(); }
                    break;
                case SAPP_KEYCODE_E: if (ctrl) { app_export_png(); sapp_consume_event(); } break;
                case SAPP_KEYCODE_G: if (!ctrl && !ev->key_repeat) { app_set_flight(!G.flight); sapp_consume_event(); } break;
                case SAPP_KEYCODE_SPACE: app_play_toggle(); sapp_consume_event(); break;
                case SAPP_KEYCODE_Z: if (ctrl) { app_view_undo(shift ? +1 : -1); sapp_consume_event(); } break;
                case SAPP_KEYCODE_Y: if (ctrl) { app_view_undo(+1); sapp_consume_event(); } break;
                case SAPP_KEYCODE_C:
                    if (!ctrl && !G.flight && in_view(g_mx, g_my)) {
                        app_view_push();
                        app_center_at(g_mx, g_my);
                        sapp_consume_event();
                    }
                    break;
                case SAPP_KEYCODE_N:
                    if (!ctrl && !G.flight && in_view(g_mx, g_my)) {
                        cv_camera c0 = G.cam;
                        if (app_normal_to(g_mx, g_my)) { cv_camera n = G.cam; G.cam = c0; app_view_push(); G.cam = n; }
                        else note("Normal to: point at a face of the model");
                        sapp_consume_event();
                    }
                    break;
                /* arrows: steps; Ctrl: turn the view 15 degrees (Shift: 90), Alt: roll */
                case SAPP_KEYCODE_RIGHT: case SAPP_KEYCODE_LEFT: case SAPP_KEYCODE_UP: case SAPP_KEYCODE_DOWN: {
                    int k = ev->key_code;
                    if ((ctrl || alt) && !G.flight) {
                        float a = (shift ? 90.f : 15.f) * 3.14159265f / 180.f;
                        app_view_push();
                        if (alt) { if (k == SAPP_KEYCODE_LEFT || k == SAPP_KEYCODE_RIGHT) roll_by(k == SAPP_KEYCODE_RIGHT ? -a : a); }
                        else if (k == SAPP_KEYCODE_LEFT || k == SAPP_KEYCODE_RIGHT) cam_orbit(k == SAPP_KEYCODE_RIGHT ? -a : a, 0);
                        else cam_orbit(0, k == SAPP_KEYCODE_UP ? -a : a);
                        sapp_consume_event();
                    }
                    else if (k == SAPP_KEYCODE_RIGHT) { app_step_by(1); sapp_consume_event(); }
                    else if (k == SAPP_KEYCODE_LEFT) { app_step_by(-1); sapp_consume_event(); }
                    break;
                }
                case SAPP_KEYCODE_HOME:  app_set_pos(0); sapp_consume_event(); break;
                case SAPP_KEYCODE_END:   app_set_pos(app_step_count() - 1); sapp_consume_event(); break;
                default: break;
            }
        key_done:
            break;
        }
        default: break;
    }
    cv_padd(CV_PF_NAV, cv_pnow() - pt);
}

/* sokol's logger, plus the software fallback: a fatal GL context error on the
   window backend restarts the process with a software rasteriser. */
static void app_log(const char* tag, uint32_t level, uint32_t item, const char* msg, uint32_t line,
                    const char* file, void* user) {
    /* llvmpipe & co strip unused shader globals; sokol then warns on every start */
    if (level >= 2 && tag && strcmp(tag, "sg") == 0 && !cv_log_verbose() &&
        (item == SG_LOGITEM_GL_UNIFORMBLOCK_NAME_NOT_FOUND_IN_SHADER || item == SG_LOGITEM_GL_IMAGE_SAMPLER_NAME_NOT_FOUND_IN_SHADER))
        return;
    cv_logf("%s: %s%s (item %u, line %u)", tag ? tag : "?", level == 0 ? "PANIC " : level == 1 ? "error " : level == 2 ? "warning " : "",
            msg ? msg : "", item, line);
    if (level == 0 && tag && strcmp(tag, "sapp") == 0) {
        bool gl_fail =
            CV_OS_WINDOWS ? item >= SAPP_LOGITEM_WIN32_WGL_FIND_PIXELFORMAT_FAILED && item <= SAPP_LOGITEM_WIN32_WGL_CREATE_CONTEXT_ATTRIBS_FAILED_OTHER
          : CV_OS_LINUX   ? item >= SAPP_LOGITEM_LINUX_GLX_LOAD_LIBGL_FAILED && item <= SAPP_LOGITEM_LINUX_GLX_CREATE_WINDOW_FAILED
          : false;
        if (gl_fail) cv_gpu_fallback();       /* returns only when no fallback exists */
    }
    slog_func(tag, level, item, msg, line, file, user);
}

const char* const cv_pk_names[CV_PK_N] = { "node", "element", "face", "edge" };
const char* const cv_tag_names[CV_TAG_N] = { "face", "edge", "components", "node", "element", "checks", "nodes", "selection", "ip" };

/* --tag-groups: a number (the bits) or names with commas, "none" */
static int tag_groups_arg(const char* v) {
    if (*v >= '0' && *v <= '9') return CV_MIN(atoi(v), (1 << CV_TAG_N) - 1);
    int m = 0;
    char t[200];
    snprintf(t, sizeof t, "%s", v);
    for (char* w = strtok(t, ", "); w; w = strtok(NULL, ", ")) {
        int k = -1;
        for (int q = 0; q < CV_TAG_N; q++) if (!strcmp(w, cv_tag_names[q])) k = q;
        if (k >= 0) m |= 1 << k;
        else if (strcmp(w, "none")) {
            fprintf(stderr, "ccxview: --tag-groups %s: face, edge, components, node, element, checks (failure, mesh), "
                            "nodes (the element's), selection, ip (.dat points), none, or a number\n", w);
            return -1;
        }
    }
    return m;
}

sapp_desc sokol_main(int argc, char* argv[]) {
#if CV_OS_WEB
    cv_web_init();
    cv_web_set_title("ccxview " CV_VERSION);   /* the tab shows the version before the first frame's title */
#endif
    cv_attach_console();                      /* --check, --help etc. from a terminal (Windows; nothing elsewhere) */
    cv_gpu_remember_args(argc, argv);
    bool software = cv_gpu_is_software_run();
    const char* check = NULL;
    const char* serve = NULL, * serve_dir = NULL;
    bool size_set = false, crash_test = false;
    { char lp[2048]; const char* l = cv_getenv("CCXVIEW_LOG", lp, sizeof lp); if (l) cv_log_open(l); }
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--shot") && i + 1 < argc) O.shot_path = argv[++i];
        else if (!strcmp(argv[i], "--describe")) { O.describe = true; if (!O.shot_path) O.shot_path = ""; }
        else if (!strcmp(argv[i], "--render") && i + 2 < argc) { O.render_n = atoi(argv[i + 1]); O.shot_path = argv[i + 2]; i += 2; }
        else if (!strcmp(argv[i], "--report") && i + 1 < argc) O.report = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) O.shot_frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--browse")) O.browse = 1;
        else if (!strcmp(argv[i], "--browse-stl")) O.browse = 2;
        else if (!strcmp(argv[i], "--fly")) O.fly = true;
        else if (!strcmp(argv[i], "--mesh-window")) O.mesh_window = true;
        else if (!strcmp(argv[i], "--measure-window")) O.measure_window = true;
        else if (!strcmp(argv[i], "--rebar-window")) O.rebar_window = true;
        else if (!strcmp(argv[i], "--selection-window")) O.select_window = true;
        else if (!strcmp(argv[i], "--select") && i + 1 < argc && O.nselect < 32) O.select[O.nselect++] = argv[++i];
        else if (!strcmp(argv[i], "--details")) O.details = true;
        else if (!strcmp(argv[i], "--about")) O.about = true;
        else if (!strcmp(argv[i], "--samples-window")) O.samples_window = true;
        else if (!strcmp(argv[i], "--sample") && i + 1 < argc) {     /* ID or ID:name=value,...: the path sample:ID... */
            static char sp[400];
            snprintf(sp, sizeof sp, "sample:%s", argv[++i]);
            O.argv_path = sp;
        }
        else if (!strcmp(argv[i], "--look") && i + 1 < argc && O.nopts < 31) {   /* the faces' light: shading + look */
            const char* l = argv[++i];
            int k = !strcmp(l, "flat") ? 0 : !strcmp(l, "headlight") ? 1 : !strcmp(l, "studio") ? 2 : -1;
            static const char* views[] = { "iso", "+x", "-x", "+y", "-y", "+z", "-z" };   /* or a view direction */
            int d = -1;
            for (int v = 0; v < 7; v++) if (!strcasecmp(l, views[v])) d = v;
            if (d >= 0) O.look = d;
            else if (k < 0) fprintf(stderr, "ccxview: --look %s: flat, headlight, studio or iso, +x, -x, +y, -y, +z, -z\n", l);
            else if (k == 2) { O.opts[O.nopts++] = "render_view=1"; O.opts[O.nopts++] = "shading=1"; O.opts[O.nopts++] = "look=1"; }
            else { O.opts[O.nopts++] = "render_view=0"; O.opts[O.nopts++] = k ? "plain_shading=1" : "plain_shading=0"; }
        }
        else if (!strcmp(argv[i], "--title-block") && O.nopts < 32) O.opts[O.nopts++] = "title_on=1";
        else if (!strcmp(argv[i], "--title-window") && O.nopts < 31) { O.opts[O.nopts++] = "title_on=1"; O.opts[O.nopts++] = "title_edit=1"; }
        else if (!strcmp(argv[i], "--deck-window")) O.deck_window = true;
        else if (!strcmp(argv[i], "--contact-window")) O.contact_window = true;
        else if (!strcmp(argv[i], "--no-panels")) O.no_panels = true;
        else if (!strcmp(argv[i], "--glass") && O.nopts < 31) {      /* [alpha]: the panels' opacity */
            static char ga[48];
            O.opts[O.nopts++] = "ui_glass=1";
            if (i + 1 < argc && (isdigit((unsigned char)argv[i + 1][0]) || argv[i + 1][0] == '.')) {
                snprintf(ga, sizeof ga, "ui_glass_alpha=%.10s", argv[++i]);
                O.opts[O.nopts++] = ga;
            }
        }
        else if (!strcmp(argv[i], "--inspector") && i + 1 < argc && O.nopts < 32) O.opts[O.nopts++] = atoi(argv[++i]) ? "insp_on=1" : "insp_on=0";
        else if (!strcmp(argv[i], "--probe-tag") && i + 1 < argc && O.nopts < 32) O.opts[O.nopts++] = atoi(argv[++i]) ? "probe_tag=1" : "probe_tag=0";
        else if (!strcmp(argv[i], "--tag-groups") && i + 1 < argc && O.nopts < 32) {
            static char opt[32];
            int m = tag_groups_arg(argv[++i]);
            if (m >= 0) { snprintf(opt, sizeof opt, "tag_groups=%d", m); O.opts[O.nopts++] = opt; }
        }
        else if (!strcmp(argv[i], "--pick-kind") && i + 1 < argc && O.nopts < 32) {   /* "node,edge": the kinds ticked */
            static char opt[32], t[200];
            snprintf(t, sizeof t, "%s", argv[++i]);
            int m = 0;
            for (char* w = strtok(t, ", "); w && m >= 0; w = strtok(NULL, ", ")) {
                int k = -1;
                for (int q = 0; q < CV_PK_N; q++) if (!strcmp(w, cv_pk_names[q])) k = q;
                m = k < 0 ? -1 : m | 1 << k;
            }
            if (m > 0) { snprintf(opt, sizeof opt, "pick_kinds=%d", m); O.opts[O.nopts++] = opt; }
            else fprintf(stderr, "ccxview: --pick-kind %s: node, element, face, edge, comma separated\n", argv[i]);
        }
        else if (!strcmp(argv[i], "--cel") && i + 1 < argc && O.ncel < 4) O.cel[O.ncel++] = argv[++i];
        else if (!strcmp(argv[i], "--set-alpha") && i + 1 < argc && O.nset_alpha < 8) O.set_alpha[O.nset_alpha++] = argv[++i];
        else if (!strcmp(argv[i], "--labels") && i + 1 < argc) O.labels = argv[++i];
        else if (!strcmp(argv[i], "--range") && i + 1 < argc) O.range_set = sscanf(argv[++i], "%f,%f", &O.range[0], &O.range[1]) == 2;
        else if (!strcmp(argv[i], "--probe-at") && i + 1 < argc) O.probe_set = sscanf(argv[++i], "%f,%f", &O.probe_at[0], &O.probe_at[1]) == 2;
        else if (!strcmp(argv[i], "--menu") && i + 1 < argc) O.menu_set = sscanf(argv[++i], "%f,%f", &O.menu[0], &O.menu[1]) == 2;
        else if (!strcmp(argv[i], "--box") && i + 1 < argc)
            O.box_set = sscanf(argv[++i], "%f,%f,%f,%f", &O.box[0], &O.box[1], &O.box[2], &O.box[3]) == 4;
        else if (!strcmp(argv[i], "--fly-clip") || !strcmp(argv[i], "--fly-hide")) {
            O.fly = true; O.fly_clip = argv[i][6] == 'c' ? CV_EYE_CUT : CV_EYE_HIDE;
            char* end;
            if (i + 1 < argc) { float v = strtof(argv[i + 1], &end); if (end != argv[i + 1] && !*end && v > 0) { O.fly_depth = v; i++; } }
        }
        else if (!strcmp(argv[i], "--clip-node") && i + 1 < argc) O.clip_node = (uint32_t)strtoul(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--clip-3") && i + 1 < argc)
            sscanf(argv[++i], "%u,%u,%u", &O.clip3[0], &O.clip3[1], &O.clip3[2]);
        else if (!strcmp(argv[i], "--gauss")) O.gauss = true;
        else if (!strcmp(argv[i], "--cgx")) O.cgx = true;
        else if (!strcmp(argv[i], "--mirror") && i + 1 < argc)
            for (const char* c = argv[++i]; *c; c++) {
                int k = (*c | 32) - 'x';
                if (k >= 0 && k < 3) O.mirror[k] = true;
            }
        else if (!strcmp(argv[i], "--gp")) O.gp = true;
        else if (!strcmp(argv[i], "--vectors")) O.vectors = true;
        else if (!strcmp(argv[i], "--tensor") && i + 1 < argc) {
            O.tensor = cv_glyph_style(argv[++i]);
            if (O.tensor < 0)
                fprintf(stderr, "ccxview: --tensor %s: ellipsoid, superquadric, cross, schultz-kindlmann, reynolds or hwy\n", argv[i]);
        }
        else if (!strcmp(argv[i], "--trajectories") && i + 1 < argc) {
            const char* t = argv[++i];
            O.traj = !strcmp(t, "s1") ? 0 : !strcmp(t, "s3") ? 1 : !strcmp(t, "both") ? 2 : -1;
            if (O.traj < 0) fprintf(stderr, "ccxview: --trajectories %s: s1, s3 or both\n", t);
        }
        else if (!strcmp(argv[i], "--csys") && i + 1 < argc) {   /* global | cylx | cyly | cylz | sph, then ,x,y,z */
            const char* t = argv[++i];
            static const char* const nm[] = { "global", "cylx", "cyly", "cylz", "sph" };
            size_t n = strcspn(t, ",");
            O.csys = -1;
            for (int k = 0; k < 5; k++) if (strlen(nm[k]) == n && !strncmp(t, nm[k], n)) O.csys = k;
            if (t[n] == ',') O.csys_o_set = sscanf(t + n + 1, "%f,%f,%f", &O.csys_o[0], &O.csys_o[1], &O.csys_o[2]) == 3;
            if (O.csys < 0 || (t[n] == ',' && !O.csys_o_set))
                fprintf(stderr, "ccxview: --csys %s: global, cylx, cyly, cylz or sph, then ,x,y,z for the point\n", t);
        }
        else if (!strcmp(argv[i], "--conv")) O.conv = true;
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) {
            int w, h;
            if (sscanf(argv[++i], "%dx%d", &w, &h) == 2 && w >= 64 && h >= 64) { O.win_w = w; O.win_h = h; size_set = true; }
            else fprintf(stderr, "ccxview: --size %s ignored: WxH, at least 64x64\n", argv[i]);
        }
        else if (!strcmp(argv[i], "--software")) software = true;
        else if (!strcmp(argv[i], "--crash-test")) crash_test = true;
        else if (!strcmp(argv[i], "--log") && i + 1 < argc) cv_log_open(argv[++i]);
        else if (!strcmp(argv[i], "--verbose")) cv_log_set_verbose(true);
        else if (!strcmp(argv[i], "--check") && i + 1 < argc) check = argv[++i];
        else if (!strcmp(argv[i], "--serve") && i + 1 < argc) serve = argv[++i];
        else if (!strcmp(argv[i], "--serve-dir") && i + 1 < argc) serve_dir = argv[++i];
        else if (!strcmp(argv[i], "--ui-test") && i + 1 < argc) O.ui_test = argv[++i];
        else if (!strcmp(argv[i], "--toolbar") && i + 1 < argc && O.nopts < 32) {      /* the bar's ids for this run: "id,id,|,id" */
            static char tb_opt[1100];
            snprintf(tb_opt, sizeof tb_opt, "toolbar_pins=%s", argv[++i]);
            O.opts[O.nopts++] = tb_opt;
        }
        else if (!strcmp(argv[i], "--tab") && i + 1 < argc && O.nopts < 32) {          /* the left panel's tab for this run */
            static const char* const tabs[CV_PTAB_N] = { "model", "results", "view", "render", "export" };
            static char tab_opt[24];
            int k = 0;
            while (k < CV_PTAB_N && strcmp(argv[i + 1], tabs[k])) k++;
            if (k < CV_PTAB_N) { snprintf(tab_opt, sizeof tab_opt, "panel_tab=%d", k); O.opts[O.nopts++] = tab_opt; }
            else fprintf(stderr, "ccxview: --tab %s: model, results, view, render or export\n", argv[i + 1]);
            i++;
        }
        else if (!strcmp(argv[i], "--settings") && O.nopts < 32) O.opts[O.nopts++] = "settings_open=1";
        else if (!strcmp(argv[i], "--toolbar-window") && O.nopts < 32) O.opts[O.nopts++] = "tbar_edit=1";
        else if (!strcmp(argv[i], "--search") && i + 1 < argc) ui_search_set(argv[++i]);
        else if (!strcmp(argv[i], "--palette")) {      /* the palette open, a query typed when the next word is no file */
            FILE* pf = i + 1 < argc ? cv_fopen(argv[i + 1], "rb") : NULL;
            if (pf) fclose(pf);
            const char* q = i + 1 < argc && argv[i + 1][0] != '-' && !pf ? argv[++i] : NULL;
            ui_palette_open(q);
        }
        else if (!strcmp(argv[i], "--field-picker")) {   /* the top bar's field picker open, a query typed when the next word is no file */
            FILE* pf = i + 1 < argc ? cv_fopen(argv[i + 1], "rb") : NULL;
            if (pf) fclose(pf);
            ui_fpick_open(i + 1 < argc && argv[i + 1][0] != '-' && !pf ? argv[++i] : NULL);
        }
        else if (!strcmp(argv[i], "--check-cmds")) { int bad = cv_cmds_check(stdout); printf("%d features, %d problems\n", cv_cmd_count(), bad); exit(bad != 0); }
        else if (!strcmp(argv[i], "--version") || !strcmp(argv[i], "-v")) { printf("ccxview %s\n", CV_VERSION); exit(0); }
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h") || !strcmp(argv[i], "-?")) { cv_help_print(stdout, CV_VERSION); exit(0); }
        else if (!strcmp(argv[i], "--field") && i + 1 < argc) O.field = argv[++i];
        else if (!strcmp(argv[i], "--calc") && i + 1 < argc) O.calc = argv[++i];
        else if (!strcmp(argv[i], "--formula-lib") && i + 1 < argc) O.formula_lib = argv[++i];
        else if (!strcmp(argv[i], "--fail") && i + 1 < argc) O.fail = argv[++i];
        else if (!strcmp(argv[i], "--mesh") && i + 1 < argc) O.mesh = argv[++i];
        else if (!strcmp(argv[i], "--target") && i + 1 < argc)
            O.target_set = sscanf(argv[++i], "%f,%f,%f", &O.target[0], &O.target[1], &O.target[2]) == 3;
        else if (!strcmp(argv[i], "--zoom") && i + 1 < argc) O.zoom = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--export")) {
            const char* k = i + 1 < argc ? argv[i + 1] : "";
            O.export_kind = !strcmp(k, "csv") ? 3 : !strcmp(k, "vtk") ? 4 : !strcmp(k, "seq") ? 5 : !strcmp(k, "mp4") ? 6
                          : !strcmp(k, "seqsteps") ? 7 : !strcmp(k, "mp4steps") ? 8 : !strcmp(k, "gif") ? 9 : !strcmp(k, "gifsteps") ? 10 : !strcmp(k, "pvd") ? 11 : !strcmp(k, "webp") ? 12 : !strcmp(k, "webpsteps") ? 13 : 1;
            if (O.export_kind != 1 || !strcmp(k, "png")) i++;
        }
        else if (!strcmp(argv[i], "--opt") && i + 1 < argc && O.nopts < 32) O.opts[O.nopts++] = argv[++i];
        else if (!strcmp(argv[i], "--find") && i + 1 < argc) O.find = argv[++i];
        else if (!strcmp(argv[i], "--view") && i + 1 < argc) O.view_file = argv[++i];
        else if (!strcmp(argv[i], "--no-sidecar")) O.no_sidecar = true;
        else if (!strcmp(argv[i], "--no-idle-skip")) O.no_idle_skip = true;
        else if (!strcmp(argv[i], "--max-fps") && i + 1 < argc) { O.max_fps = atoi(argv[++i]); O.max_fps_set = true; }
        else if (!strcmp(argv[i], "--watch")) O.watch = true;
        else if (!strcmp(argv[i], "--prof")) cv_prof_enable();
        else if (!strcmp(argv[i], "--prof-scenario") && i + 1 < argc) { cv_prof_enable(); cv_prof_scenario(argv[++i]); }
        else if (!strcmp(argv[i], "--prof-frames") && i + 1 < argc) {
            int n = atoi(argv[++i]);
            if (n > 0) { cv_prof_enable(); cv_prof_set_frames(n); }
        }
        else if (!strcmp(argv[i], "--compare") && i + 1 < argc) O.compare = argv[++i];
        else if (!strcmp(argv[i], "--stl") && i + 1 < argc) { if (O.nstl < CV_MESH_N) O.stl[O.nstl++] = argv[i + 1]; i++; }
        else if (!strcmp(argv[i], "--stl-alpha") && i + 1 < argc) O.stl_alpha = fminf(fmaxf((float)atof(argv[++i]), 0.f), 1.f);
        else if (!strcmp(argv[i], "--path") && i + 1 < argc) O.path_ids = argv[++i];
        else if (!strcmp(argv[i], "--measure") && i + 1 < argc && O.nmeasure < 16) O.measure[O.nmeasure++] = argv[++i];
        else if (!strcmp(argv[i], "--label-offset") && i + 1 < argc && O.nlabel_off < 16) O.label_off[O.nlabel_off++] = argv[++i];
        else if (!strcmp(argv[i], "--history") && i + 1 < argc) O.hist_id = atol(argv[++i]);
        else if (!strcmp(argv[i], "--linearize") && i + 1 < argc) O.lin_ids = argv[++i];
        else if (!strcmp(argv[i], "--integrate") && i + 1 < argc) O.integ = argv[++i];
        else if (!strcmp(argv[i], "--integrate-csv") && i + 1 < argc) O.integ_csv = argv[++i];
        else if (!strcmp(argv[i], "--background") && i + 1 < argc && O.nopts < 32) {
            static const char* const opt[CV_BG_N] = { "bg_mode=0", "bg_mode=1", "bg_mode=2", "bg_mode=3", "bg_mode=4" };
            const char* v = argv[++i];
            int k = -1;
            for (int j = 0; j < CV_BG_N; j++) if (!strcasecmp(v, cv_bg_names[j])) k = j;
            if (k < 0) fprintf(stderr, "ccxview: --background %s: plain, abaqus, ansys, studio or white\n", v);
            else O.opts[O.nopts++] = opt[k];
        }
        else if (!strcmp(argv[i], "--render-view") && i + 1 < argc && O.nopts < 32) {   /* the master switch: on | off */
            const char* v = argv[++i];
            if (!strcasecmp(v, "on") || !strcmp(v, "1")) O.opts[O.nopts++] = "render_view=1";
            else if (!strcasecmp(v, "off") || !strcmp(v, "0")) O.opts[O.nopts++] = "render_view=0";
            else fprintf(stderr, "ccxview: --render-view %s: on or off\n", v);
        }
        else if (!strcmp(argv[i], "--bg") && i + 1 < argc) {
            const char* v = argv[++i];
            O.bg_set = true;
            if (!strcmp(v, "white")) O.bg[0] = O.bg[1] = O.bg[2] = 1.f;
            else if (!strcmp(v, "black")) O.bg[0] = O.bg[1] = O.bg[2] = 0.f;
            else if (sscanf(v, "%f,%f,%f", &O.bg[0], &O.bg[1], &O.bg[2]) != 3) O.bg_set = false;
        }
        else if (!strcmp(argv[i], "--set") && i + 1 < argc && O.nsets < 8) O.sets[O.nsets++] = argv[++i];
        else if (!strcmp(argv[i], "--hide-set") && i + 1 < argc && O.nhide_sets < 8) O.hide_sets[O.nhide_sets++] = argv[++i];
        else if (!strcmp(argv[i], "--step") && i + 1 < argc) O.step = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--at-pos") && i + 1 < argc) O.at_pos = atof(argv[++i]);
        else if (!strcmp(argv[i], "--at-t0")) O.at_t0 = true;
        else if (!strcmp(argv[i], "--gp-under")) O.gp_under = true;
        else if (!strcmp(argv[i], "--xray")) O.xray = true;
        else if (!strcmp(argv[i], "--no-faces")) O.no_faces = true;
        else if (!strcmp(argv[i], "--no-edges")) O.no_edges = true;
        else if (!strcmp(argv[i], "--outline") && i + 1 < argc) {
            const char* v = argv[++i];
            O.outline = !strcmp(v, "off") ? 0.f : !strcmp(v, "on") ? CV_CREASE_DEG : fminf(fmaxf((float)atof(v), 0.1f), 180.f);
        }
        else if (!strcmp(argv[i], "--gp-size") && i + 1 < argc) O.gp_size = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--elem-avg") && i + 1 < argc) {
            const char* v = argv[++i];
            O.elem_avg = !strcmp(v, "none") ? CV_EN_AVG_NONE : !strcmp(v, "scalar") ? CV_EN_AVG_SCALAR : !strcmp(v, "tensor") ? CV_EN_AVG_TENSOR : -1;
            if (O.elem_avg < 0) fprintf(stderr, "ccxview: --elem-avg none|scalar|tensor\n");
        }
        else if (!strcmp(argv[i], "--shell-side") && i + 1 < argc) {
            const char* v = argv[++i];
            O.shell_side = !strcmp(v, "both") ? CV_EN_BOTH : !strcmp(v, "top") ? CV_EN_TOP : !strcmp(v, "bottom") ? CV_EN_BOTTOM : -1;
            if (O.shell_side < 0) fprintf(stderr, "ccxview: --shell-side both|top|bottom\n");
        }
        else if (!strcmp(argv[i], "--avg-pct") && i + 1 < argc) O.avg_pct = fmaxf((float)atof(argv[++i]), 0.f);
        else if (!strcmp(argv[i], "--crop") && i + 1 < argc)
            O.crop_set = sscanf(argv[++i], "%f,%f,%f,%f,%f,%f", &O.crop[0], &O.crop[1], &O.crop[2],
                                &O.crop[3], &O.crop[4], &O.crop[5]) == 6;
        else if (!strcmp(argv[i], "--faces") && i + 1 < argc) {
            static const char* n[FM_N] = { "field", "type", "material", "group", "plain", "set", "section" };
            i++;
            for (int k = 0; k < FM_N; k++) if (!strcmp(argv[i], n[k])) O.faces = k;
        }
        else if (argv[i][0] == '-' && argv[i][1] && strncmp(argv[i], "-psn_", 5)) {   /* not a file (-psn_: macOS Finder) */
            if (cv_help_knows(argv[i])) fprintf(stderr, "ccxview: %s: its value is missing, or it was given too many times (see ccxview --help)\n", argv[i]);
            else fprintf(stderr, "ccxview: unknown option %s (see ccxview --help)\n", argv[i]);
            exit(2);
        }
        else O.argv_path = argv[i];
    }
    if (check) exit(app_check(check));      /* headless: parse, print the messages, no window */
    if (serve) {
        if (!serve_dir) { fprintf(stderr, "--serve FILE needs --serve-dir DIR\n"); exit(2); }
        exit(cv_serve(serve, serve_dir));
    }
    if (O.integ_csv) {                       /* headless: the integrals' CSV, no window */
        if (!O.integ || !O.argv_path) { fprintf(stderr, "--integrate-csv OUT needs a model and --integrate KIND:TARGET\n"); exit(1); }
        exit(app_integ_headless(O.argv_path, O.integ, O.field, O.integ_csv));
    }
    if (!size_set && !O.ui_test) settings_window_size(&O.win_w, &O.win_h);
    cv_log_install_crash_handler(".", "ccxview " CV_VERSION);
    if (crash_test) crash_test_a();
    if (software) cv_gpu_software_mode();
    if (cv_has_env("CCXVIEW_FAKE_NO_GPU") && !software) {   /* testing the fallback path */
        fprintf(stderr, "ccxview: CCXVIEW_FAKE_NO_GPU set, pretending the GL context failed\n");
        cv_gpu_fallback();
    }
    return (sapp_desc){
        .init_cb = init,
        .frame_cb = frame,
        .cleanup_cb = cleanup,
        .event_cb = event,
#if CV_OS_WEB
        .html5.canvas_selector = "#canvas",    /* the canvas follows the page: no width / height here */
        .max_dropped_files = 8,                /* a .frd with its siblings */
#else
        .width = O.win_w,
        .height = O.win_h,
        .max_dropped_files = CV_MESH_N + 8,  /* a model with its STLs */
#endif
        .sample_count = 4,
        .high_dpi = true,
        .enable_dragndrop = true,
        .enable_clipboard = true,
        .clipboard_size = 1 << 20,           /* "copy all" in the message window */
        .max_dropped_file_path_length = 4096,
        .window_title = "ccxview",
        .gl = { .major_version = 4, .minor_version = 1 },
        .logger.func = app_log,
    };
}

