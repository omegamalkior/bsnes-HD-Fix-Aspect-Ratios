// snes_uw_probe.c — High-speed headless continuous-play, all-aspect-ratio widescreen bug detector for bsnes_hd_fix_libretro
// Pure C / Win32 LoadLibrary harness: zero windows, zero audio APIs, zero network sockets.
// Audits checkpoints IN-PLACE during continuous play so PPU wsAge / wsOld VRAM write timestamps remain 100% intact!
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#endif

struct retro_variable { const char *key; const char *value; };
struct retro_game_info { const char *path; const void *data; size_t size; const char *meta; };
struct retro_system_info { const char *library_name; const char *library_version; const char *valid_extensions; bool need_fullpath; bool block_extract; };
struct retro_game_geometry { unsigned base_width; unsigned base_height; unsigned max_width; unsigned max_height; float aspect_ratio; };
struct retro_system_timing { double fps; double sample_rate; };
struct retro_system_av_info { struct retro_game_geometry geometry; struct retro_system_timing timing; };
enum retro_log_level { RETRO_LOG_DEBUG = 0, RETRO_LOG_INFO, RETRO_LOG_WARN, RETRO_LOG_ERROR };
typedef void (*retro_log_printf_t)(enum retro_log_level level, const char *fmt, ...);
struct retro_log_callback { retro_log_printf_t log; };

typedef bool (*retro_environment_t)(unsigned cmd, void *data);
typedef void (*retro_video_refresh_t)(const void *data, unsigned width, unsigned height, size_t pitch);
typedef void (*retro_audio_sample_t)(int16_t left, int16_t right);
typedef size_t (*retro_audio_sample_batch_t)(const int16_t *data, size_t frames);
typedef void (*retro_input_poll_t)(void);
typedef int16_t (*retro_input_state_t)(unsigned port, unsigned device, unsigned index, unsigned id);

enum {
    BTN_B      = 1 << 0,
    BTN_Y      = 1 << 1,
    BTN_SELECT = 1 << 2,
    BTN_START  = 1 << 3,
    BTN_UP     = 1 << 4,
    BTN_DOWN   = 1 << 5,
    BTN_LEFT   = 1 << 6,
    BTN_RIGHT  = 1 << 7,
    BTN_A      = 1 << 8,
    BTN_X      = 1 << 9,
    BTN_L      = 1 << 10,
    BTN_R      = 1 << 11
};

static const char *ALL_RATIOS[8] = {
    "4:3", "16:10", "5:3", "16:9", "19.5:9", "2:1", "21:9", "32:9"
};

static char g_system_dir[512] = ".";
static char g_save_dir[512]   = ".";
static const char *g_widescreen = "none";
static const char *g_igwin      = "outside";
static const char *g_scale      = "2x";
static bool g_var_updated       = false;
static uint16_t g_pad           = 0;

#define MAX_W 2048
#define MAX_H 512

typedef struct {
    unsigned w;
    unsigned h;
    uint32_t *px;
} FrameBuf;

static bool g_do_capture = false;
static FrameBuf g_cur_fb = {0, 0, NULL};
static unsigned g_last_w = 0, g_last_h = 0;

static void silent_log(enum retro_log_level level, const char *fmt, ...) {
    (void)level; (void)fmt;
}

static bool env_cb(unsigned cmd, void *data) {
    unsigned base_cmd = cmd & 0xffff;
    switch (base_cmd) {
        case 9:
            if (data) *(const char **)data = g_system_dir;
            return true;
        case 31:
            if (data) *(const char **)data = g_save_dir;
            return true;
        case 10:
            if (data && *(const unsigned *)data == 1) return true;
            return false;
        case 15: {
            struct retro_variable *v = (struct retro_variable *)data;
            if (!v || !v->key) return false;
            if (!strcmp(v->key, "bsnes_mode7_widescreen")) { v->value = g_widescreen; return true; }
            if (!strcmp(v->key, "bsnes_mode7_scale"))      { v->value = g_scale; return true; }
            if (!strcmp(v->key, "bsnes_mode7_wsMode"))     { v->value = "all"; return true; }
            if (!strcmp(v->key, "bsnes_mode7_igwin"))      { v->value = g_igwin; return true; }
            if (!strcmp(v->key, "bsnes_mode7_igwinx"))     { v->value = "128"; return true; }
            if (!strcmp(v->key, "bsnes_mode7_wsLevelEdge")){ v->value = "ON"; return true; }
            if (!strcmp(v->key, "bsnes_mode7_wsOld"))      { v->value = "ON"; return true; }
            if (!strcmp(v->key, "bsnes_mode7_wsNoRepeat")) { v->value = "OFF"; return true; }
            if (!strcmp(v->key, "bsnes_mode7_wsStale"))    { v->value = "OFF"; return true; }
            if (!strcmp(v->key, "bsnes_mode7_wsobj"))      { v->value = "safe"; return true; }
            if (!strcmp(v->key, "bsnes_mode7_wsBgCol"))    { v->value = "auto"; return true; }
            if (!strcmp(v->key, "bsnes_mode7_wsbg1"))      { v->value = "auto horz and vert"; return true; }
            if (!strcmp(v->key, "bsnes_mode7_wsbg2"))      { v->value = "auto horz and vert"; return true; }
            if (!strcmp(v->key, "bsnes_mode7_wsbg3"))      { v->value = "auto horz and vert"; return true; }
            if (!strcmp(v->key, "bsnes_mode7_wsbg4"))      { v->value = "auto horz and vert"; return true; }
            if (!strcmp(v->key, "bsnes_mode7_perspective")){ v->value = "auto (wide)"; return true; }
            if (!strcmp(v->key, "bsnes_mode7_supersample")){ v->value = "none"; return true; }
            if (!strcmp(v->key, "bsnes_mode7_mosaic"))     { v->value = "1x scale"; return true; }
            if (!strcmp(v->key, "bsnes_mode7_bgGrad"))     { v->value = "4"; return true; }
            if (!strcmp(v->key, "bsnes_mode7_windRad"))    { v->value = "0"; return true; }
            if (!strcmp(v->key, "bsnes_mode7_strWin"))     { v->value = "OFF"; return true; }
            if (!strcmp(v->key, "bsnes_mode7_wsMarker"))   { v->value = "none"; return true; }
            if (!strcmp(v->key, "bsnes_ppu_fast"))         { v->value = "ON"; return true; }
            if (!strcmp(v->key, "bsnes_ppu_deinterlace"))  { v->value = "ON"; return true; }
            if (!strcmp(v->key, "bsnes_ppu_no_sprite_limit")){ v->value = "ON"; return true; }
            if (!strcmp(v->key, "bsnes_ppu_no_vram_blocking")){ v->value = "OFF"; return true; }
            if (!strcmp(v->key, "bsnes_ppu_show_overscan")){ v->value = "OFF"; return true; }
            if (!strcmp(v->key, "bsnes_dsp_fast"))         { v->value = "ON"; return true; }
            if (!strcmp(v->key, "bsnes_dsp_cubic"))        { v->value = "OFF"; return true; }
            if (!strcmp(v->key, "bsnes_dsp_echo_shadow"))  { v->value = "OFF"; return true; }
            if (!strcmp(v->key, "bsnes_coprocessor_delayed_sync")) { v->value = "ON"; return true; }
            if (!strcmp(v->key, "bsnes_coprocessor_prefer_hle"))   { v->value = "ON"; return true; }
            if (!strcmp(v->key, "bsnes_entropy"))          { v->value = "None"; return true; }
            if (!strcmp(v->key, "bsnes_video_aspectcorrection"))   { v->value = "OFF"; return true; }
            if (!strcmp(v->key, "bsnes_run_ahead_frames")) { v->value = "OFF"; return true; }
            if (!strcmp(v->key, "bsnes_cpu_overclock"))    { v->value = "100"; return true; }
            return false;
        }
        case 17:
            if (data) *(bool *)data = g_var_updated;
            g_var_updated = false;
            return true;
        case 27: {
            struct retro_log_callback *cb = (struct retro_log_callback *)data;
            if (cb) cb->log = silent_log;
            return true;
        }
        case 32:
        case 37:
        case 11:
        case 16:
        case 34:
        case 35:
        case 53:
        case 54:
            return true;
        case 52:
            if (data) *(unsigned *)data = 1;
            return true;
        case 64:
            if (data) *(bool *)data = true;
            return true;
        default:
            return false;
    }
}

static void video_cb(const void *data, unsigned width, unsigned height, size_t pitch) {
    g_last_w = width;
    g_last_h = height;
    if (!g_do_capture || !data || !g_cur_fb.px) return;
    if (width > MAX_W) width = MAX_W;
    if (height > MAX_H) height = MAX_H;
    g_cur_fb.w = width;
    g_cur_fb.h = height;
    const uint8_t *src = (const uint8_t *)data;
    for (unsigned y = 0; y < height; y++) {
        const uint32_t *srow = (const uint32_t *)(src + y * pitch);
        uint32_t *drow = g_cur_fb.px + y * width;
        for (unsigned x = 0; x < width; x++) {
            drow[x] = srow[x] & 0x00ffffffu;
        }
    }
}

static void audio_cb(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t audio_batch_cb(const int16_t *d, size_t frames) { (void)d; return frames; }
static void input_poll_cb(void) {}
static int16_t input_state_cb(unsigned port, unsigned dev, unsigned idx, unsigned id) {
    (void)idx;
    if (port != 0 || (dev & 0xff) != 1) return 0;
    if (id == 256) return (int16_t)g_pad;
    if (id < 16) return (g_pad >> id) & 1;
    return 0;
}

static FrameBuf alloc_fb(void) {
    FrameBuf fb;
    fb.w = 0; fb.h = 0;
    fb.px = (uint32_t *)calloc(MAX_W * MAX_H, sizeof(uint32_t));
    return fb;
}

static void copy_fb(FrameBuf *dst, const FrameBuf *src) {
    dst->w = src->w;
    dst->h = src->h;
    if (src->w && src->h) {
        memcpy(dst->px, src->px, (size_t)src->w * src->h * sizeof(uint32_t));
    }
}

static inline int pix_luma(uint32_t c) {
    int r = (c >> 16) & 0xff;
    int g = (c >> 8) & 0xff;
    int b = c & 0xff;
    return (r * 77 + g * 150 + b * 29) >> 8;
}

static inline bool pix_close(uint32_t a, uint32_t b, int tol) {
    if (a == b) return true;
    int dr = abs((int)((a >> 16) & 0xff) - (int)((b >> 16) & 0xff));
    int dg = abs((int)((a >> 8) & 0xff)  - (int)((b >> 8) & 0xff));
    int db = abs((int)(a & 0xff)         - (int)(b & 0xff));
    return dr <= tol && dg <= tol && db <= tol;
}

static void measure_frame_vitality(const FrameBuf *fb, int *nonblack_permille, int *distinct_buckets, uint64_t *grid_hash) {
    if (!fb->w || !fb->h) { *nonblack_permille = 0; *distinct_buckets = 0; *grid_hash = 0; return; }
    uint8_t seen[512] = {0};
    int nb = 0, total = 0, buckets = 0;
    uint64_t h = 1469598103934665603ULL;
    for (unsigned y = 16; y + 16 < fb->h; y += 8) {
        const uint32_t *row = fb->px + y * fb->w;
        for (unsigned x = 16; x + 16 < fb->w; x += 8) {
            uint32_t c = row[x];
            total++;
            if (pix_luma(c) > 6) nb++;
            unsigned idx = (((c >> 21) & 7) << 6) | (((c >> 13) & 7) << 3) | ((c >> 5) & 7);
            if (!seen[idx]) { seen[idx] = 1; buckets++; }
            h ^= c;
            h *= 1099511628211ULL;
        }
    }
    *nonblack_permille = total ? (nb * 1000 / total) : 0;
    *distinct_buckets = buckets;
    *grid_hash = h;
}

static uint16_t choose_smart_input(int frame, bool gameplay_locked, int stall_windows) {
    (void)gameplay_locked;
    if (frame < 50) return 0;

    // PHASE A (frames 50..1650): Structured multi-wave Boot -> Title -> File Select -> RPG Name Grid -> Intro Skip
    // Never stop early just because an attract-mode background scrolls!
    if (frame < 1650) {
        // Wave 1 (50..420): Standard Start -> Menu/1P -> Confirm A (boots 70% of arcade/platformer/racing games immediately)
        if (frame < 420) {
            if (frame >= 70  && frame < 76)  return BTN_START;
            if (frame >= 150 && frame < 156) return BTN_START;
            if (frame >= 220 && frame < 226) return BTN_A;
            if (frame >= 280 && frame < 286) return BTN_A;
            // Brief movement + map-node enter check in case game already started (e.g. SMW/Contra/F-Zero)
            if (frame >= 320 && frame < 370) return BTN_RIGHT | BTN_B;
            if (frame >= 380 && frame < 388) return BTN_A;
            return 0;
        }
        // Wave 2 (420..1050): Slower logos + File Select + RPG Name Registration Grid + Re-confirm File 1 (ALttP, Super Metroid, DKC, Chrono, FF)
        if (frame < 1050) {
            int s = frame - 420;
            if (s >= 10  && s < 16)  return BTN_START;
            if (s >= 70  && s < 76)  return BTN_A;
            if (s >= 120 && s < 126) return BTN_START;
            if (s >= 170 && s < 176) return BTN_A;
            // Name-entry "END" confirm (Start -> A, then Downx3/Rightx3 -> Start -> A, then File 1 launch A/Start!)
            if (s >= 220 && s < 226) return BTN_START;
            if (s >= 250 && s < 256) return BTN_A;
            if (s >= 280 && s < 310) return (s % 10 < 4) ? BTN_DOWN : 0;
            if (s >= 310 && s < 340) return (s % 10 < 4) ? BTN_RIGHT : 0;
            if (s >= 350 && s < 356) return BTN_START;
            if (s >= 385 && s < 391) return BTN_A;
            if (s >= 430 && s < 436) return BTN_A;
            if (s >= 480 && s < 486) return BTN_START;
            if (s >= 530 && s < 536) return BTN_A;
            if (s >= 580 && s < 586) return BTN_A;
            return 0;
        }
        // Wave 3 (1050..1650): Intro dialogue / story text fast-advance + World Map stage-enter + 1 skippable-cutscene Start
        {
            int s = frame - 1050;
            if (s == 200 || s == 201 || s == 202 || s == 203) return BTN_START;
            if (s == 450 || s == 451 || s == 452 || s == 453) return BTN_START;
            // Alternate rapid A/B dialog skip with brief directional + A map-node entry
            if (s >= 250 && s < 310) return BTN_RIGHT;
            if (s >= 315 && s < 323) return BTN_A;
            if (s >= 330 && s < 380) return BTN_DOWN;
            if (s >= 385 && s < 393) return BTN_B;
            return (s % 18 < 5) ? BTN_A : ((s % 18 >= 9 && s % 18 < 13) ? BTN_B : 0);
        }
    }

    // Emergency unstick if visual screen hash has been 100% static for >= 5 consecutive 15-frame windows (e.g. stage-select / dialog / game-over menu)
    if (stall_windows >= 5) {
        int u = frame % 120;
        if (u < 15) return (u < 6) ? BTN_A : 0;
        if (u >= 25 && u < 45) return BTN_RIGHT;
        if (u >= 50 && u < 56) return BTN_A;
        if (u >= 70 && u < 76) return BTN_START;
        if (u >= 90 && u < 96) return BTN_B;
        return 0;
    }

    // PHASE B (frames 1650+): Rich 4-Direction Traversal + World-Map Node Entry + Doors/Stairs + Mode 7 Controls
    // No Start button here so active gameplay is NEVER paused!
    int c = (frame - 1650) % 1000;
    uint16_t p = 0;
    if (c < 60) {
        // World-Map / Stage-Select node entry beat: stand still & tap A, move Right briefly, stand still & tap B/A
        if (c >= 8  && c < 15) return BTN_A;
        if (c >= 22 && c < 40) return BTN_RIGHT;
        if (c >= 46 && c < 53) return BTN_A | BTN_B;
        return 0;
    } else if (c < 360) {
        // Run Right + jump + action (2D side-scrollers, racing gas B, beat-em-ups)
        p = BTN_RIGHT | BTN_Y;
        if (c % 44 < 15) p |= BTN_B;
        if (c % 66 < 10) p |= BTN_A;
        if (c % 90 < 5)  p |= BTN_X;
    } else if (c < 490) {
        // Walk Down + Right/Left + A/B (exits indoor RPG/Zelda bedrooms like Link's House door at bottom, climbs down ladders/pipes!)
        p = BTN_DOWN;
        if (c >= 410 && c < 445) p |= BTN_RIGHT;
        else if (c >= 445 && c < 475) p |= BTN_LEFT;
        if (c % 22 < 5) p |= BTN_A;
        if (c % 35 < 6) p |= BTN_B;
    } else if (c < 620) {
        // Run Left + jump (tests left level-edge camera pan & reverse scroll streaming!)
        p = BTN_LEFT | BTN_Y;
        if (c % 42 < 13) p |= BTN_B;
        if (c % 60 < 8)  p |= BTN_A;
    } else if (c < 720) {
        // Walk Up + Right + A (enters north doors, caves, staircases, RPG towns!)
        p = BTN_UP | ((c % 30 < 15) ? BTN_RIGHT : 0);
        if (c % 20 < 5) p |= BTN_A;
    } else if (c < 950) {
        // Deep push Right + gas/jump + L/R shoulder (Mode 7 drift/turn + Super Metroid aim/shoot + action push!)
        p = BTN_RIGHT | BTN_B;
        if (c % 36 < 12) p |= BTN_A;
        if (c % 22 < 6)  p |= BTN_Y | BTN_X;
        if (c % 70 < 18) p |= BTN_R;
        else if (c % 70 >= 35 && c % 70 < 50) p |= BTN_L;
    } else {
        // Brief neutral A/B dialog/goal clear burst
        if (c % 14 < 5) p = BTN_A;
        else if (c % 14 >= 7 && c % 14 < 11) p = BTN_B;
    }
    return p;
}

typedef struct {
    unsigned width;
    unsigned height;
    int eval_frames;
    int widened_frames;
    int center_corrupt_frames;
    int max_center_mismatch_lines;
    int scroll_pillarbox_frames;
    int black_sky_frames;
    int wing_repeat_512_frames;
    int wing_repeat_1024_frames;
    int foreign_wing_frames;
    int hud_bleed_frames;
    int seam_sliver_frames;
    int max_panned_diff_permille;
} RatioStats;

static void analyze_wide_pair(
    const FrameBuf *B,
    const FrameBuf *B_prev,
    const FrameBuf *F,
    const uint16_t *bgregs,
    int scene_scroll,
    RatioStats *st,
    int *out_severity
) {
    *out_severity = 0;
    if (!B->w || !B->h || !F->w || !F->h || F->h != B->h || F->w <= B->w) return;
    st->width = F->w;
    st->height = F->h;
    st->eval_frames++;

    const int W0 = (int)B->w;
    const int H  = (int)B->h;
    const int W  = (int)F->w;
    const int pad = (W - W0) / 2;
    if (pad < 16) return;

    int c_nb = 0, c_tot = 0, edgeL_nb = 0, edgeR_nb = 0, edge_tot = 0;
    for (int y = 24; y < H - 24; y += 4) {
        const uint32_t *brow = B->px + y * W0;
        for (int x = 16; x < W0 - 16; x += 8) {
            c_tot++;
            if (pix_luma(brow[x]) > 8) c_nb++;
        }
        edge_tot++;
        if (pix_luma(brow[8]) > 8 || pix_luma(brow[16]) > 8) edgeL_nb++;
        if (pix_luma(brow[W0 - 9]) > 8 || pix_luma(brow[W0 - 17]) > 8) edgeR_nb++;
    }
    int center_nb_pct = c_tot ? (c_nb * 100 / c_tot) : 0;
    if (center_nb_pct < 15) return;

    int best_shift = 0;
    int best_hits = -1;
    {
        int hits = 0, samples = 0;
        for (int y = H / 4; y < (3 * H) / 4; y += 8) {
            const uint32_t *brow = B->px + y * W0;
            const uint32_t *frow = F->px + y * W;
            for (int x = 24; x < W0 - 24; x += 8) {
                samples++;
                if (pix_close(brow[x], frow[pad + x], 6)) hits++;
            }
        }
        best_hits = hits;
        if (hits < (samples * 94) / 100) {
            for (int sh = -pad; sh <= pad; sh += 2) {
                if (sh == 0) continue;
                int h2 = 0;
                for (int y = H / 4; y < (3 * H) / 4; y += 8) {
                    const uint32_t *brow = B->px + y * W0;
                    const uint32_t *frow = F->px + y * W;
                    for (int x = 24; x < W0 - 24; x += 8) {
                        if (pix_close(brow[x], frow[pad + sh + x], 6)) h2++;
                    }
                }
                if (h2 > best_hits) { best_hits = h2; best_shift = sh; }
            }
        }
    }

    int mismatch_lines = 0;
    int pan_diff_px = 0, pan_tot_px = 0;
    for (int y = 8; y < H - 8; y += 2) {
        const uint32_t *brow = B->px + y * W0;
        const uint32_t *frow = F->px + y * W;
        int bad_sh = 0, bad_0 = 0, cols = 0;
        for (int x = 8; x < W0 - 8; x += 4) {
            cols++;
            if (!pix_close(brow[x], frow[pad + best_shift + x], 8)) bad_sh++;
            if (!pix_close(brow[x], frow[pad + x], 8)) bad_0++;
        }
        int best_bad = bad_sh < bad_0 ? bad_sh : bad_0;
        if (best_bad > cols / 6) mismatch_lines += 2;

        if (best_shift != 0 && bad_sh <= bad_0 && y >= 48 && y < H - 32) {
            for (int x = 4; x < W0 - 4; x += 2) {
                if (x < 96 || x >= W0 - 96) {
                    pan_tot_px++;
                    if (!pix_close(brow[x], frow[pad + best_shift + x], 10)) pan_diff_px++;
                }
            }
        }
    }
    if (mismatch_lines > st->max_center_mismatch_lines) st->max_center_mismatch_lines = mismatch_lines;
    if (mismatch_lines > 24) {
        st->center_corrupt_frames++;
        *out_severity += 50;
    }
    if (pan_tot_px > 0) {
        int perm = (pan_diff_px * 1000) / pan_tot_px;
        if (perm > st->max_panned_diff_permille) st->max_panned_diff_permille = perm;
        if (perm > 45) *out_severity += 25;
    }

    int natL = pad + best_shift;
    int natR = natL + W0;
    if (natL < 0) natL = 0;
    if (natR > W) natR = W;

    int wing_nb = 0, wing_tot = 0;
    int sky_center_nb = 0, sky_center_luma_sum = 0, sky_center_tot = 0;
    int sky_wing_black = 0, sky_wing_tot = 0;
    int low_wing_nb = 0, low_wing_tot = 0;

    for (int y = 24; y < H - 24; y += 4) {
        const uint32_t *frow = F->px + y * W;
        const uint32_t *brow = B->px + y * W0;
        bool is_sky_band = (y >= 40 && y < H / 3);
        bool is_low_band = (y >= H / 2 && y < (5 * H) / 6);

        if (is_sky_band) {
            for (int x = 32; x < W0 - 32; x += 16) {
                int l = pix_luma(brow[x]);
                sky_center_tot++;
                sky_center_luma_sum += l;
                if (l > 16) sky_center_nb++;
            }
        }

        for (int x = 4; x < natL - 8; x += 4) {
            int l = pix_luma(frow[x]);
            wing_tot++;
            if (l > 8) wing_nb++;
            if (is_sky_band) { sky_wing_tot++; if (l <= 4) sky_wing_black++; }
            if (is_low_band) { low_wing_tot++; if (l > 8) low_wing_nb++; }
        }
        for (int x = natR + 8; x < W - 4; x += 4) {
            int l = pix_luma(frow[x]);
            wing_tot++;
            if (l > 8) wing_nb++;
            if (is_sky_band) { sky_wing_tot++; if (l <= 4) sky_wing_black++; }
            if (is_low_band) { low_wing_tot++; if (l > 8) low_wing_nb++; }
        }
    }

    int wing_nb_pct = wing_tot ? (wing_nb * 100 / wing_tot) : 0;
    if (wing_nb_pct >= 12) st->widened_frames++;

    int bg_mode = bgregs ? ((bgregs[5] >> 4) & 7) : 1;
    bool edges_colorful = edge_tot > 0 && (edgeL_nb * 100 / edge_tot > 35) && (edgeR_nb * 100 / edge_tot > 35);

    if (wing_tot >= 64 && wing_nb_pct <= 6 && edges_colorful && (scene_scroll >= 12 || bg_mode == 7)) {
        st->scroll_pillarbox_frames++;
        *out_severity += 20;
    }

    if (low_wing_tot >= 32 && sky_wing_tot >= 32 && sky_center_tot > 0) {
        int low_nb_pct = low_wing_nb * 100 / low_wing_tot;
        int c_sky_pct  = sky_center_nb * 100 / sky_center_tot;
        int c_sky_luma = sky_center_luma_sum / sky_center_tot;
        int w_sky_blk  = sky_wing_black * 100 / sky_wing_tot;
        if (low_nb_pct >= 35 && c_sky_pct >= 75 && c_sky_luma >= 38 && w_sky_blk >= 82) {
            st->black_sky_frames++;
            *out_severity += 30;
        }
    }

    if (wing_nb_pct >= 15) {
        int rep512_rows = 0, tested512_rows = 0;
        int rep1024_rows = 0, tested1024_rows = 0;
        for (int y = 40; y < H - 32; y += 4) {
            const uint32_t *frow = F->px + y * W;
            uint32_t prev = frow[natL + 16];
            int transitions = 0, nonblack = 0;
            for (int x = natL + 16; x < natR - 16; x += 4) {
                uint32_t c = frow[x];
                if (pix_luma(c) > 10) nonblack++;
                if (!pix_close(c, prev, 12)) { transitions++; prev = c; }
            }
            if (transitions < 10 || nonblack < 20) continue;

            int m512 = 0, n512 = 0;
            for (int x = 8; x + 512 < W - 8; x += 4) {
                if (x < natL - 12 || (x + 512) > natR + 12) {
                    if (pix_luma(frow[x]) > 8 || pix_luma(frow[x + 512]) > 8) {
                        n512++;
                        if (pix_close(frow[x], frow[x + 512], 4)) m512++;
                    }
                }
            }
            if (n512 >= 16) {
                tested512_rows++;
                if (m512 * 100 / n512 >= 86) rep512_rows++;
            }

            if (W >= 1060) {
                int m1024 = 0, n1024 = 0;
                for (int x = 8; x + 1024 < W - 8; x += 4) {
                    if (pix_luma(frow[x]) > 8 || pix_luma(frow[x + 1024]) > 8) {
                        n1024++;
                        if (pix_close(frow[x], frow[x + 1024], 4)) m1024++;
                    }
                }
                if (n1024 >= 16) {
                    tested1024_rows++;
                    if (m1024 * 100 / n1024 >= 86) rep1024_rows++;
                }
            }
        }
        if (tested512_rows >= 14 && rep512_rows * 100 / tested512_rows >= 55) {
            st->wing_repeat_512_frames++;
            *out_severity += 35;
        }
        if (tested1024_rows >= 14 && rep1024_rows * 100 / tested1024_rows >= 55) {
            st->wing_repeat_1024_frames++;
            *out_severity += 25;
        }
    }

    if (bgregs && wing_nb_pct >= 10) {
        bool any_foreign = false;
        for (int i = 0; i < 4; i++) {
            uint16_t flags = bgregs[i * 12 + 8];
            uint16_t en    = bgregs[i * 12 + 6];
            if ((en & 3) && ((flags >> 4) & 0x0f)) {
                any_foreign = true;
            }
        }
        if (any_foreign) {
            // Verify wings actually contain multi-color tile structure (not just uniform non-black cgram[0] backdrop after wsOld hid the layer!)
            int wing_trans = 0;
            for (int y = 36; y < H - 36 && wing_trans < 8; y += 12) {
                const uint32_t *fr = F->px + y * W;
                uint32_t pL = fr[4], pR = fr[W - 5];
                for (int x = 8; x < natL - 8; x += 4) if (!pix_close(fr[x], pL, 6)) { wing_trans++; pL = fr[x]; }
                for (int x = natR + 8; x < W - 4; x += 4) if (!pix_close(fr[x], pR, 6)) { wing_trans++; pR = fr[x]; }
            }
            if (wing_trans >= 8) {
                st->foreign_wing_frames++;
                *out_severity += 15;
            }
        }
    }

    if (B_prev && B_prev->w == B->w && scene_scroll >= 12 && pad >= 64) {
        int bands[2][2] = { {10, 44}, {H - 44, H - 10} };
        bool hud_bled = false;
        for (int b = 0; b < 2; b++) {
            int y0 = bands[b][0], y1 = bands[b][1];
            int static_hits = 0, static_tot = 0, center_trans = 0;
            int wing_trans = 0, wing_nb_hud = 0, wing_hud_tot = 0;
            for (int y = y0; y < y1; y += 3) {
                const uint32_t *br  = B->px + y * W0;
                const uint32_t *bpr = B_prev->px + y * W0;
                const uint32_t *fr  = F->px + y * W;
                uint32_t prevc = br[32];
                for (int x = 32; x < W0 - 32; x += 8) {
                    static_tot++;
                    if (br[x] == bpr[x]) static_hits++;
                    if (!pix_close(br[x], prevc, 16)) { center_trans++; prevc = br[x]; }
                }
                uint32_t prevL = fr[8], prevR = fr[W - 9];
                for (int x = 8; x < pad - 12; x += 4) {
                    wing_hud_tot += 2;
                    if (pix_luma(fr[x]) > 10) wing_nb_hud++;
                    if (pix_luma(fr[W - 1 - x]) > 10) wing_nb_hud++;
                    if (!pix_close(fr[x], prevL, 16)) { wing_trans++; prevL = fr[x]; }
                    if (!pix_close(fr[W - 1 - x], prevR, 16)) { wing_trans++; prevR = fr[W - 1 - x]; }
                }
            }
            if (static_tot > 0 && (static_hits * 100 / static_tot >= 96) && center_trans >= 18 &&
                wing_hud_tot > 0 && (wing_nb_hud * 100 / wing_hud_tot >= 20) && wing_trans >= 22) {
                hud_bled = true;
            }
        }
        if (hud_bled) {
            st->hud_bleed_frames++;
            *out_severity += 20;
        }
    }

    if (pad >= 36) {
        int sliver_L = 0, sliver_R = 0, rows_checked = 0;
        for (int y = 32; y < H - 32; y += 4) {
            const uint32_t *fr = F->px + y * W;
            rows_checked++;
            if (natL >= 38) {
                bool near_nb = false, far_nb = false;
                for (int x = natL - 18; x <= natL - 2; x += 2) if (pix_luma(fr[x]) > 14) near_nb = true;
                for (int x = natL - 36; x <= natL - 22; x += 2) if (pix_luma(fr[x]) > 4) far_nb = true;
                if (near_nb && !far_nb) sliver_L++;
            }
            if (natR + 36 < W) {
                bool near_nb = false, far_nb = false;
                for (int x = natR + 2; x <= natR + 18; x += 2) if (pix_luma(fr[x]) > 14) near_nb = true;
                for (int x = natR + 22; x <= natR + 36; x += 2) if (pix_luma(fr[x]) > 4) far_nb = true;
                if (near_nb && !far_nb) sliver_R++;
            }
        }
        if (rows_checked > 0 && ((sliver_L * 100 / rows_checked >= 25) || (sliver_R * 100 / rows_checked >= 25))) {
            st->seam_sliver_frames++;
            *out_severity += 25;
        }
    }
}

static void dump_ppm_2x_downsampled(const char *path, const FrameBuf *fb) {
    if (!path || !path[0] || !fb || !fb->w || !fb->h) return;
    FILE *f = fopen(path, "wb");
    if (!f) return;
    unsigned ow = fb->w / 2, oh = fb->h / 2;
    fprintf(f, "P6\n%u %u\n255\n", ow, oh);
    uint8_t *rowbuf = (uint8_t *)malloc(ow * 3);
    for (unsigned y = 0; y < oh; y++) {
        const uint32_t *s = fb->px + (y * 2) * fb->w;
        for (unsigned x = 0; x < ow; x++) {
            uint32_t c = s[x * 2];
            rowbuf[x * 3 + 0] = (c >> 16) & 0xff;
            rowbuf[x * 3 + 1] = (c >> 8)  & 0xff;
            rowbuf[x * 3 + 2] = c & 0xff;
        }
        fwrite(rowbuf, 1, ow * 3, f);
    }
    free(rowbuf);
    fclose(f);
}

static double wall_sec(void) {
#ifdef _WIN32
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
#endif
}

int main(int argc, char **argv) {
    if (argc < 6) {
        fprintf(stderr, "Usage: snes_uw_probe <core.dll> <rom> <sys_dir> <save_dir> <explore_frames> [evidence_prefix]\n");
        return 2;
    }
    const char *core_path = argv[1];
    const char *rom_path  = argv[2];
    snprintf(g_system_dir, sizeof(g_system_dir), "%s", argv[3]);
    snprintf(g_save_dir,   sizeof(g_save_dir),   "%s", argv[4]);
    int explore_frames    = atoi(argv[5]);
    if (explore_frames < 300) explore_frames = 300;
    const char *ev_prefix = (argc >= 7) ? argv[6] : "";
    const char *force_ar  = (argc >= 8) ? argv[7] : "";
    int force_frame       = (argc >= 9) ? atoi(argv[8]) : 0;
    bool forced_locked    = false;

    double t0 = wall_sec();

#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    HMODULE hLib = LoadLibraryA(core_path);
    if (!hLib) {
        printf("{\"status\":\"core_load_failed\",\"err\":%lu}\n", (unsigned long)GetLastError());
        return 1;
    }
    #define SYM(name) ((void *)GetProcAddress(hLib, name))
#endif

    void (*p_set_env)(retro_environment_t)          = SYM("retro_set_environment");
    void (*p_set_vid)(retro_video_refresh_t)        = SYM("retro_set_video_refresh");
    void (*p_set_aud)(retro_audio_sample_t)         = SYM("retro_set_audio_sample");
    void (*p_set_audb)(retro_audio_sample_batch_t)  = SYM("retro_audio_sample_batch");
    if (!p_set_audb) p_set_audb                     = SYM("retro_set_audio_sample_batch");
    void (*p_set_poll)(retro_input_poll_t)          = SYM("retro_set_input_poll");
    void (*p_set_in)(retro_input_state_t)           = SYM("retro_set_input_state");
    void (*p_init)(void)                            = SYM("retro_init");
    void (*p_deinit)(void)                          = SYM("retro_deinit");
    bool (*p_load)(const struct retro_game_info *)  = SYM("retro_load_game");
    void (*p_unload)(void)                          = SYM("retro_unload_game");
    void (*p_av_info)(struct retro_system_av_info *)= SYM("retro_get_system_av_info");
    unsigned (*p_region)(void)                      = SYM("retro_get_region");
    void (*p_run)(void)                             = SYM("retro_run");
    size_t (*p_ser_size)(void)                      = SYM("retro_serialize_size");
    bool (*p_ser)(void *, size_t)                   = SYM("retro_serialize");
    bool (*p_unser)(const void *, size_t)           = SYM("retro_unserialize");
    void *(*p_mem)(unsigned)                        = SYM("retro_get_memory_data");

    if (!p_set_env || !p_init || !p_load || !p_run || !p_ser_size || !p_ser || !p_unser) {
        printf("{\"status\":\"missing_exports\"}\n");
        return 1;
    }

    g_widescreen = "none";
    g_igwin      = "outside";
    g_scale      = "2x";
    g_var_updated = false;

    p_set_env(env_cb);
    p_set_vid(video_cb);
    p_set_aud(audio_cb);
    p_set_audb(audio_batch_cb);
    p_set_poll(input_poll_cb);
    p_set_in(input_state_cb);
    p_init();

    struct retro_game_info gi = { rom_path, NULL, 0, NULL };
    if (!p_load(&gi)) {
        printf("{\"status\":\"rom_load_failed\"}\n");
        p_deinit();
        return 0;
    }

    struct retro_system_av_info avi;
    memset(&avi, 0, sizeof(avi));
    if (p_av_info) p_av_info(&avi);
    unsigned reg = p_region ? p_region() : 0;

    g_cur_fb     = alloc_fb();
    FrameBuf fb_B0 = alloc_fb();
    FrameBuf fb_B1 = alloc_fb();
    FrameBuf fb_ig = alloc_fb();
    FrameBuf fb_best_ev   = alloc_fb();
    FrameBuf fb_best_base = alloc_fb();

    RatioStats rstats[8];
    memset(rstats, 0, sizeof(rstats));
    int max_igwin_clobber_permille = 0;
    int wide_off_shift_px = 0;
    int best_ev_severity = 0;
    int best_ev_ratio = -1;
    int best_ev_frame = 0;

    uint8_t *ckpt_buf = NULL;
    size_t ckpt_cap = 0;
    bool ckpt_done[5] = {false, false, false, false, false};
    int checkpoints_audited = 0;
    int last_ckpt_frame = -999;

    int total_frames = 0;
    bool gameplay_locked = false;
    int stall_windows = 0;
    uint64_t prev_hash = 0;
    uint16_t prev_h[4] = {0}, prev_v[4] = {0};
    uint16_t prev_cut[4] = {0};
    uint32_t first_scene_sig = 0;
    uint32_t last_audited_sig = 0;
    int distinct_scenes = 0;
    uint32_t seen_sigs[64] = {0};
    unsigned bg_modes_mask = 0;
    bool saw_col_win2 = false;
    bool saw_mmx = false;
    bool saw_smw = false;
    unsigned long long smw_unrec_total = 0;
    int window_scroll_accum = 0;
    int max_scroll_activity = 0;
    int max_vitality = 0;

    // Helper lambda-style block inside continuous exploration loop!
    for (int f = 0; f < explore_frames; f++) {
        g_pad = choose_smart_input(f, gameplay_locked, stall_windows);
        bool sample_now = (f % 15 == 14) || (f == explore_frames - 1);
        g_do_capture = sample_now;
        p_run();
        total_frames++;

        const uint16_t *bgr = p_mem ? (const uint16_t *)p_mem(0x424752) : NULL;
        const unsigned *smw = p_mem ? (const unsigned *)p_mem(0x534d57) : NULL;
        if (smw) {
            if (smw[3] || smw[1]) saw_smw = true;
            smw_unrec_total += smw[0];
        }

        int bg_mode = 0;
        bool col_win2 = false;
        bool scene_cut_now = false;
        uint32_t sig = 0;
        if (bgr) {
            bg_mode = (bgr[5] >> 4) & 7;
            bg_modes_mask |= (1u << bg_mode);
            uint16_t cw = bgr[52];
            if ((cw & 0x0f) == 2 || ((cw >> 4) & 0x0f) == 2) { col_win2 = true; saw_col_win2 = true; }
            if (bgr[53] & 1) saw_mmx = true;

            for (int i = 0; i < 4; i++) {
                uint16_t h = bgr[i * 12 + 3] & 1023;
                uint16_t v = bgr[i * 12 + 4] & 1023;
                uint16_t en = bgr[i * 12 + 6] & 3;
                uint16_t cut = bgr[i * 12 + 7];
                if (f > 0 && en) {
                    int dh = abs((int)h - (int)prev_h[i]);
                    int dv = abs((int)v - (int)prev_v[i]);
                    if (dh > 512) dh = 1024 - dh;
                    if (dv > 512) dv = 1024 - dv;
                    if (dh > 0 && dh < 32) window_scroll_accum += dh;
                    if (dv > 0 && dv < 32) window_scroll_accum += dv;
                    if (cut != prev_cut[i]) scene_cut_now = true;
                }
                prev_h[i] = h; prev_v[i] = v; prev_cut[i] = cut;
            }
            sig = ((uint32_t)bg_mode << 28)
                ^ ((uint32_t)(bgr[0] & 0x7fff) << 12)
                ^ ((uint32_t)(bgr[12] & 0x7fff))
                ^ ((uint32_t)(bgr[1] & 3) << 26)
                ^ ((uint32_t)(bgr[13] & 3) << 24);
        }

        if (!sample_now) continue;

        int nb_perm = 0, buckets = 0;
        uint64_t ghash = 0;
        measure_frame_vitality(&g_cur_fb, &nb_perm, &buckets, &ghash);
        if (nb_perm > max_vitality) max_vitality = nb_perm;

        int cur_scroll = window_scroll_accum;
        window_scroll_accum = 0;
        if (cur_scroll > max_scroll_activity) max_scroll_activity = cur_scroll;

        if (!gameplay_locked && f >= 1650 && cur_scroll >= 14 && nb_perm >= 160 && buckets >= 5) {
            gameplay_locked = true;
        }
        if (ghash == prev_hash) stall_windows++;
        else stall_windows = 0;
        prev_hash = ghash;

        if (nb_perm >= 150 && buckets >= 4 && sig != 0) {
            bool known = false;
            for (int k = 0; k < distinct_scenes && k < 64; k++) if (seen_sigs[k] == sig) { known = true; break; }
            if (!known && distinct_scenes < 64) seen_sigs[distinct_scenes++] = sig;
            if (!first_scene_sig) first_scene_sig = sig;
        }

        // Check if this moment triggers one of our 5 diverse in-place continuous-play checkpoints!
        int trigger = -1;
        bool hit_force_window = (force_frame > 0 && !forced_locked && f >= force_frame - 14 && f <= force_frame + 14);
        bool bright_enough = (nb_perm >= 150 && buckets >= 4) || hit_force_window || (f == explore_frames - 1 && checkpoints_audited == 0 && nb_perm >= 40);
        if (hit_force_window) {
            trigger = 4;
        } else if (bright_enough && (f - last_ckpt_frame >= 260 || f == explore_frames - 1)) {
            if (!ckpt_done[0] && f >= 130) {
                trigger = 0; // C0: Opening / Title
            } else if (!ckpt_done[1] && f >= 750 && (sig != first_scene_sig || f >= 1150)) {
                trigger = 1; // C1: Menu / File-Select / Intro / Early Screen
            } else if (!ckpt_done[2] && f >= 1800 && (cur_scroll >= 14 || (f >= 2250 && sig != last_audited_sig))) {
                trigger = 2; // C2: Active Gameplay Scrolling Scene!
            } else if (!ckpt_done[3] && f >= 2200 && (bg_mode == 7 || col_win2 || scene_cut_now || sig != last_audited_sig || f >= (explore_frames * 3) / 4)) {
                trigger = 3; // C3: Mode 7 / Color Window / Room Transition / Mid-game!
            } else if (!ckpt_done[4] && f >= explore_frames - 90) {
                trigger = 4; // C4: Deepest Exploration Gameplay State!
            }
        }

        if (trigger >= 0) {
            size_t ssz = p_ser_size();
            if (ssz > ckpt_cap) {
                uint8_t *nbuf = (uint8_t *)realloc(ckpt_buf, ssz);
                if (nbuf) { ckpt_buf = nbuf; ckpt_cap = ssz; }
            }
            if (ssz > 0 && ckpt_buf && p_ser(ckpt_buf, ssz)) {
                ckpt_done[trigger] = true;
                checkpoints_audited++;
                last_ckpt_frame = f;
                last_audited_sig = sig;
                uint16_t hold_pad = (cur_scroll >= 10 || gameplay_locked) ? (BTN_RIGHT | BTN_B) : 0;

                // 1. Baseline "none" (igwin="outside") for 10 frames (call p_unser first so libco tick matches all 8 ratio runs!)
                g_widescreen = "none";
                g_igwin      = "outside";
                g_var_updated = true;
                p_unser(ckpt_buf, ssz);
                g_pad = hold_pad;
                for (int k = 1; k <= 10; k++) {
                    g_do_capture = (k == 3 || k == 10);
                    p_run();
                    total_frames++;
                    if (k == 3)  copy_fb(&fb_B0, &g_cur_fb);
                    if (k == 10) copy_fb(&fb_B1, &g_cur_fb);
                }

                // 2. Check 21:9 igwin="outside" vs 21:9 igwin="none" ground truth on non-Mode-7 scenes!
                const uint16_t *bgr_now = p_mem ? (const uint16_t *)p_mem(0x424752) : NULL;
                bool has_any_win = col_win2;
                if (bgr_now) {
                    if (bgr_now[52] != 0) has_any_win = true;
                    for (int i = 0; i < 4; i++) if (bgr_now[i * 12 + 6] & 0xfc) has_any_win = true;
                }
                bool have_ig_ref = false;
                if (has_any_win && bg_mode != 7) {
                    g_widescreen = "21:9";
                    g_igwin      = "none";
                    g_var_updated = true;
                    p_unser(ckpt_buf, ssz);
                    g_pad = hold_pad;
                    for (int k = 1; k <= 10; k++) {
                        g_do_capture = (k == 10);
                        p_run();
                        total_frames++;
                    }
                    copy_fb(&fb_ig, &g_cur_fb);
                    have_ig_ref = (fb_ig.w > 0 && fb_ig.h > 0);
                }

                // 3. Sweep ALL 8 active widescreen aspect ratios IN-PLACE (rewinding only 10 frames so wsAge stays intact!)
                for (int r = 0; r < 8; r++) {
                    g_widescreen = ALL_RATIOS[r];
                    g_igwin      = "outside";
                    g_var_updated = true;
                    p_unser(ckpt_buf, ssz);
                    g_pad = hold_pad;

                    for (int k = 1; k <= 10; k++) {
                        g_do_capture = (k == 3 || k == 10);
                        p_run();
                        total_frames++;
                        const unsigned *smw2 = p_mem ? (const unsigned *)p_mem(0x534d57) : NULL;
                        if (smw2) smw_unrec_total += smw2[0];

                        if (r == 6 && k == 10 && have_ig_ref && g_cur_fb.w == fb_ig.w && g_cur_fb.h == fb_ig.h) {
                            int diff = 0, tot = 0;
                            for (unsigned y = 16; y + 16 < fb_ig.h; y += 4) {
                                const uint32_t *r1 = g_cur_fb.px + y * g_cur_fb.w;
                                const uint32_t *r2 = fb_ig.px + y * fb_ig.w;
                                for (unsigned x = 16; x + 16 < fb_ig.w; x += 4) {
                                    tot++;
                                    if (!pix_close(r1[x], r2[x], 6)) diff++;
                                }
                            }
                            int perm = tot ? (diff * 1000 / tot) : 0;
                            if (perm > max_igwin_clobber_permille) max_igwin_clobber_permille = perm;
                        }

                        if (k == 3 || k == 10) {
                            const uint16_t *bgr2 = p_mem ? (const uint16_t *)p_mem(0x424752) : NULL;
                            const FrameBuf *B_ref  = (k == 3) ? &fb_B0 : &fb_B1;
                            const FrameBuf *B_prev = (k == 10) ? &fb_B0 : NULL;
                            int sev = 0;
                            analyze_wide_pair(B_ref, B_prev, &g_cur_fb, bgr2, cur_scroll, &rstats[r], &sev);
                            int bonus = (r >= 6 && sev > 0) ? 10 : 0;
                            bool match_force_now = (!forced_locked && force_ar[0] && !strcmp(ALL_RATIOS[r], force_ar)
                                && ((force_frame > 0 && hit_force_window && ((abs((f + k) - force_frame) <= 4) || k == 10))
                                 || (force_frame <= 0 && k == 10)));
                            if (match_force_now && force_frame > 0 && hit_force_window) {
                                forced_locked = true;
                                best_ev_severity = sev > 0 ? (sev + bonus) : 1;
                                best_ev_ratio = r;
                                best_ev_frame = f + k;
                                copy_fb(&fb_best_ev, &g_cur_fb);
                                copy_fb(&fb_best_base, B_ref);
                            } else if (!forced_locked && ((sev > 0 && (sev + bonus) > best_ev_severity) || (match_force_now && best_ev_severity == 0))) {
                                if (sev > 0) best_ev_severity = sev + bonus;
                                best_ev_ratio = r;
                                best_ev_frame = f + k;
                                copy_fb(&fb_best_ev, &g_cur_fb);
                                copy_fb(&fb_best_base, B_ref);
                            }
                        }
                    }

                    // V9 Live Switch-Back Check on deep or scrolling checkpoint
                    if (r == 7 && (trigger == 2 || trigger == 4)) {
                        g_widescreen = "none";
                        g_var_updated = true;
                        for (int k = 0; k < 2; k++) {
                            g_do_capture = (k == 1);
                            p_run();
                            total_frames++;
                        }
                        if (g_cur_fb.w != fb_B1.w && fb_B1.w > 0) {
                            wide_off_shift_px = 999;
                        }
                    }
                }

                // 4. Restore exact continuous-play state and return to widescreen="none" seamlessly!
                g_widescreen = "none";
                g_igwin      = "outside";
                g_var_updated = true;
                p_unser(ckpt_buf, ssz);
            }
        }
    }

    bool dumped_ev = false;
    if (ev_prefix[0] && (best_ev_severity >= 25 || force_ar[0]) && fb_best_ev.w > 0) {
        char p1[600], p2[600];
        snprintf(p1, sizeof(p1), "%s_wide.ppm", ev_prefix);
        snprintf(p2, sizeof(p2), "%s_base.ppm", ev_prefix);
        dump_ppm_2x_downsampled(p1, &fb_best_ev);
        dump_ppm_2x_downsampled(p2, &fb_best_base);
        dumped_ev = true;
    }

    free(ckpt_buf);
    free(g_cur_fb.px); free(fb_B0.px); free(fb_B1.px); free(fb_ig.px);
    free(fb_best_ev.px); free(fb_best_base.px);

    p_unload();
    p_deinit();

    double elapsed = wall_sec() - t0;
    double fps = elapsed > 0.0 ? (total_frames / elapsed) : 0.0;

    printf("{\"status\":\"%s\",\"region\":\"%s\",\"frames\":%d,\"ms\":%.1f,\"fps\":%.1f,"
           "\"scenes\":%d,\"distinct_sigs\":%d,\"gameplay_scroll\":%s,\"max_scroll\":%d,\"max_vitality\":%d,"
           "\"bg_modes\":%u,\"col_win2\":%s,\"smw\":%s,\"mmx\":%s,\"smw_unrec\":%llu,"
           "\"igwin_clobber_perm\":%d,\"wide_off_err\":%d,\"ev_dumped\":%s,\"ev_ratio\":\"%s\",\"ev_frame\":%d,\"ev_sev\":%d,\"ratios\":{",
           (max_vitality < 50) ? "blank_boot" : "ok",
           (reg == 1) ? "PAL" : "NTSC",
           total_frames, elapsed * 1000.0, fps,
           checkpoints_audited, distinct_scenes,
           gameplay_locked ? "true" : "false",
           max_scroll_activity, max_vitality,
           bg_modes_mask,
           saw_col_win2 ? "true" : "false",
           saw_smw ? "true" : "false",
           saw_mmx ? "true" : "false",
           smw_unrec_total,
           max_igwin_clobber_permille,
           wide_off_shift_px,
           dumped_ev ? "true" : "false",
           (best_ev_ratio >= 0) ? ALL_RATIOS[best_ev_ratio] : "",
           best_ev_frame, best_ev_severity);

    for (int r = 0; r < 8; r++) {
        const RatioStats *rs = &rstats[r];
        printf("\"%s\":{\"w\":%u,\"h\":%u,\"n\":%d,\"wide\":%d,\"cc\":%d,\"cml\":%d,"
               "\"spb\":%d,\"bsky\":%d,\"r512\":%d,\"r1024\":%d,\"fw\":%d,\"hud\":%d,\"sliv\":%d,\"pdiff\":%d}%s",
               ALL_RATIOS[r], rs->width, rs->height, rs->eval_frames, rs->widened_frames,
               rs->center_corrupt_frames, rs->max_center_mismatch_lines,
               rs->scroll_pillarbox_frames, rs->black_sky_frames,
               rs->wing_repeat_512_frames, rs->wing_repeat_1024_frames,
               rs->foreign_wing_frames, rs->hud_bleed_frames,
               rs->seam_sliver_frames, rs->max_panned_diff_permille,
               (r == 7) ? "" : ",");
    }
    printf("}}\n");
    fflush(stdout);
    return 0;
}
