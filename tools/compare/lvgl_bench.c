/* LVGL rendering benchmark with a scene modelled on gamegui's control gallery
 * (bin/data/guitest/test.xml): three windows of controls over a dark
 * background, plus large text with outline / glow / shadow.
 *
 * Renders headless into an XRGB8888 buffer of W x H pixels (default
 * 2048x1536, the gallery's 1024x768 window at 2x) and times lv_refr_now().
 *
 *   lvgl_bench [--size W H] [--scale S] [--frames N] [--mode full|slider|idle]
 *              [--shot out.ppm]
 *
 * full:   the whole screen is invalidated every frame (what gamegui does)
 * slider: the slider, bar and percentage label change every frame (LVGL's
 *         normal partial redraw)
 * idle:   nothing changes
 *
 * Prints one line: LVBENCH mode w h units median_ms mean_ms p10_ms p90_ms
 */
#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int S = 2; /* pixels per logical unit */
#define U(x) ((int32_t)((x) * S))

static lv_obj_t* g_slider;
static lv_obj_t* g_bar;
static lv_obj_t* g_pct;

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static double cpu_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static uint32_t tick_cb(void) { return (uint32_t)now_ms(); }

static void flush_cb(lv_display_t* d, const lv_area_t* a, uint8_t* px)
{
    (void)a; (void)px;
    lv_display_flush_ready(d);
}

static const lv_font_t* font_body(void) { return S >= 2 ? &lv_font_montserrat_28 : &lv_font_montserrat_14; }
static const lv_font_t* font_small(void) { return S >= 2 ? &lv_font_montserrat_24 : &lv_font_montserrat_14; }
static const lv_font_t* font_big(void) { return S >= 2 ? &lv_font_montserrat_48 : &lv_font_montserrat_24; }

static lv_obj_t* label(lv_obj_t* p, const char* t, int x, int y, int w)
{
    lv_obj_t* l = lv_label_create(p);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, font_body(), 0);
    lv_obj_set_pos(l, U(x), U(y));
    if (w > 0) lv_obj_set_width(l, U(w));
    return l;
}

static lv_obj_t* box(lv_obj_t* p, int x, int y, int w, int h)
{
    lv_obj_t* o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, U(x), U(y));
    lv_obj_set_size(o, U(w), U(h));
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t* window(const char* title, int x)
{
    lv_obj_t* scr = lv_screen_active();
    lv_obj_t* w = box(scr, x, 10, 330, 430);
    lv_obj_set_style_bg_color(w, lv_color_hex(0xf0f0f0), 0);
    lv_obj_set_style_bg_opa(w, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(w, U(8), 0);
    lv_obj_set_style_clip_corner(w, true, 0);
    lv_obj_set_style_shadow_width(w, U(12), 0);
    lv_obj_set_style_shadow_offset_y(w, U(3), 0);
    lv_obj_set_style_shadow_opa(w, LV_OPA_40, 0);

    lv_obj_t* cap = box(w, 0, 0, 330, 32);
    lv_obj_set_style_bg_color(cap, lv_color_hex(0x4476ae), 0);
    lv_obj_set_style_bg_opa(cap, LV_OPA_COVER, 0);
    lv_obj_t* t = lv_label_create(cap);
    lv_label_set_text(t, title);
    lv_obj_set_style_text_font(t, font_body(), 0);
    lv_obj_set_style_text_color(t, lv_color_white(), 0);
    lv_obj_center(t);

    lv_obj_t* close = lv_button_create(cap);
    lv_obj_set_size(close, U(24), U(24));
    lv_obj_align(close, LV_ALIGN_RIGHT_MID, U(-6), 0);
    lv_obj_set_style_radius(close, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(close, lv_color_hex(0xf0f0f0), 0);
    lv_obj_t* x_ = lv_label_create(close);
    lv_label_set_text(x_, LV_SYMBOL_CLOSE);
    lv_obj_set_style_text_color(x_, lv_color_black(), 0);
    lv_obj_set_style_text_font(x_, font_small(), 0);
    lv_obj_center(x_);

    lv_obj_t* body = box(w, 0, 32, 330, 398);
    return body;
}

static lv_obj_t* field(lv_obj_t* p, const char* text, int x, int y, int w, int h, bool password)
{
    lv_obj_t* ta = lv_textarea_create(p);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_password_mode(ta, password);
    lv_textarea_set_text(ta, text);
    lv_obj_set_style_text_font(ta, font_body(), 0);
    lv_obj_set_pos(ta, U(x), U(y));
    lv_obj_set_size(ta, U(w), U(h));
    lv_obj_set_style_pad_top(ta, U(2), 0);
    lv_obj_set_style_pad_bottom(ta, U(2), 0);
    lv_obj_set_style_pad_left(ta, U(4), 0);
    lv_obj_set_style_radius(ta, U(4), 0);
    lv_obj_set_style_border_width(ta, S, 0);
    return ta;
}

static void build_window1(void)
{
    lv_obj_t* b = window("Basic controls", 10);
    label(b, "Label, left aligned", 16, 8, 0);
    lv_obj_t* l = label(b, "Label, centred and coloured", 16, 24, 298);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0x2050c0), 0);
    l = label(b, "Label, right aligned, small font", 16, 42, 298);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_font(l, font_small(), 0);

    lv_obj_t* btn = lv_button_create(b);
    lv_obj_set_pos(btn, U(16), U(64));
    lv_obj_set_size(btn, U(110), U(30));
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0xe4e4e8), 0);
    lv_obj_t* bl = lv_label_create(btn);
    lv_label_set_text(bl, "Button");
    lv_obj_set_style_text_color(bl, lv_color_black(), 0);
    lv_obj_set_style_text_font(bl, font_body(), 0);
    lv_obj_center(bl);
    label(b, "clicked 2 time(s)", 148, 70, 0);

    lv_obj_t* ib = lv_button_create(b);
    lv_obj_set_pos(ib, U(34), U(100));
    lv_obj_set_size(ib, U(22), U(22));
    lv_obj_set_style_radius(ib, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(ib, lv_color_hex(0xe4e4e8), 0);
    lv_obj_t* il = lv_label_create(ib);
    lv_label_set_text(il, LV_SYMBOL_CLOSE);
    lv_obj_set_style_text_color(il, lv_color_black(), 0);
    lv_obj_center(il);
    label(b, "image: clicked 1 time(s)", 148, 100, 0);

    lv_obj_t* cb = lv_checkbox_create(b);
    lv_checkbox_set_text(cb, "Checkbox");
    lv_obj_add_state(cb, LV_STATE_CHECKED);
    lv_obj_set_style_text_font(cb, font_body(), 0);
    lv_obj_set_pos(cb, U(16), U(126));
    cb = lv_checkbox_create(b);
    lv_checkbox_set_text(cb, "Checked at start");
    lv_obj_set_style_text_font(cb, font_body(), 0);
    lv_obj_set_pos(cb, U(16), U(148));
    label(b, "checked: first", 148, 136, 0);

    lv_obj_t* panel = box(b, 16, 170, 298, 56);
    lv_obj_set_style_bg_color(panel, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(panel, U(10), 0);
    lv_obj_set_style_border_width(panel, S, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(0xc8c8cc), 0);
    label(panel, "Panel with a password edit box", 8, 4, 0);
    field(panel, "1234567", 8, 26, 282, 24, true);

    const char* names[] = { "Edit box", "Numeric", "Key binder" };
    const char* vals[] = { "Edit me12", "4212", "bound to key 75" };
    for (int i = 0; i < 3; ++i) {
        label(b, names[i], 16, 244 + i * 30, 0);
        field(b, vals[i], 100, 240 + i * 30, 224, 24, false);
    }
    label(b, "Combo box", 16, 334, 0);
    lv_obj_t* dd = lv_dropdown_create(b);
    lv_dropdown_set_options(dd, "Red\nGreen\nBlue");
    lv_dropdown_set_selected(dd, 1);
    lv_obj_set_style_text_font(dd, font_body(), 0);
    lv_obj_set_pos(dd, U(100), U(330));
    lv_obj_set_size(dd, U(224), U(24));
    lv_obj_set_style_pad_top(dd, U(2), 0);
    lv_obj_set_style_pad_bottom(dd, U(2), 0);
}

static void build_window2(void)
{
    lv_obj_t* b = window("Values and scrolling", 350);
    label(b, "Slider (drag it, or use the wheel)", 16, 8, 0);
    g_slider = lv_slider_create(b);
    lv_obj_set_pos(g_slider, U(20), U(34));
    lv_obj_set_size(g_slider, U(200), U(6));
    lv_slider_set_value(g_slider, 70, LV_ANIM_OFF);
    g_pct = label(b, "70%", 268, 26, 0);

    label(b, "Progress bar (follows the slider)", 16, 54, 0);
    g_bar = lv_bar_create(b);
    lv_obj_set_pos(g_bar, U(16), U(80));
    lv_obj_set_size(g_bar, U(298), U(4));
    lv_bar_set_value(g_bar, 70, LV_ANIM_OFF);

    label(b, "Signed progress bar (grows from the middle)", 16, 96, 0);
    lv_obj_t* sb = lv_bar_create(b);
    lv_bar_set_mode(sb, LV_BAR_MODE_SYMMETRICAL);
    lv_bar_set_range(sb, -100, 100);
    lv_bar_set_value(sb, 40, LV_ANIM_OFF);
    lv_obj_set_pos(sb, U(16), U(122));
    lv_obj_set_size(sb, U(298), U(4));

    label(b, "Image bar", 16, 138, 0);
    lv_obj_t* ib = lv_bar_create(b);
    lv_obj_set_pos(ib, U(16), U(160));
    lv_obj_set_size(ib, U(298), U(12));
    lv_obj_set_style_radius(ib, U(6), 0);
    lv_obj_set_style_bg_color(ib, lv_color_hex(0x388e3c), LV_PART_INDICATOR);
    lv_bar_set_value(ib, 70, LV_ANIM_OFF);

    label(b, "Scroll bar", 16, 178, 0);
    lv_obj_t* vs = lv_slider_create(b);
    lv_obj_set_pos(vs, U(20), U(206));
    lv_obj_set_size(vs, U(4), U(160));
    lv_slider_set_value(vs, 32, LV_ANIM_OFF);
    label(b, "at 68%", 40, 202, 0);
    label(b, "Image boxes", 40, 230, 0);
    const char* syms[] = { LV_SYMBOL_GPS, LV_SYMBOL_EDIT, LV_SYMBOL_SHUFFLE, LV_SYMBOL_UP, LV_SYMBOL_DOWNLOAD };
    for (int i = 0; i < 5; ++i) {
        lv_obj_t* img = lv_label_create(b);
        lv_label_set_text(img, syms[i]);
        lv_obj_set_style_text_font(img, font_big(), 0);
        lv_obj_set_pos(img, U(40 + (i % 3) * 32), U(260 + (i / 3) * 44));
    }

    label(b, "Scroll pane", 140, 178, 0);
    lv_obj_t* pane = lv_obj_create(b);
    lv_obj_set_pos(pane, U(140), U(200));
    lv_obj_set_size(pane, U(184), U(182));
    lv_obj_set_style_pad_all(pane, U(4), 0);
    lv_obj_set_style_radius(pane, U(6), 0);
    lv_obj_set_scrollbar_mode(pane, LV_SCROLLBAR_MODE_ON);
    lv_obj_t* txt = lv_label_create(pane);
    lv_label_set_long_mode(txt, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(txt, U(160));
    lv_obj_set_style_text_font(txt, font_body(), 0);
    lv_label_set_text(txt,
        "This text is 420 units tall inside a pane of 180. Use the arrows, drag the thumb, "
        "click the track or turn the wheel. Line after line of text follows so that there is "
        "something to scroll through: one, two, three, four, five, six, seven, eight, nine, ten, "
        "eleven, twelve, thirteen, fourteen, fifteen, sixteen, seventeen, eighteen, nineteen, "
        "twenty, twenty-one, twenty-two, twenty-three, twenty-four, twenty-five.");
    lv_obj_scroll_to_y(pane, U(40), LV_ANIM_OFF);
}

static void build_window3(void)
{
    lv_obj_t* b = window("Lists and text", 690);
    label(b, "List box", 16, 8, 0);
    lv_obj_t* lb = lv_list_create(b);
    lv_obj_set_pos(lb, U(16), U(28));
    lv_obj_set_size(lb, U(140), U(90));
    const char* fruit[] = { "Apple", "Banana", "Cherry", "Damson", "Elderberry", "Fig" };
    for (int i = 0; i < 6; ++i) {
        lv_obj_t* btn = lv_list_add_button(lb, NULL, fruit[i]);
        lv_obj_set_style_pad_ver(btn, 0, 0);
        lv_obj_set_style_text_font(btn, font_body(), 0);
    }

    label(b, "Categorized list", 168, 8, 0);
    lv_obj_t* cl = lv_list_create(b);
    lv_obj_set_pos(cl, U(168), U(26));
    lv_obj_set_size(cl, U(150), U(110));
    lv_obj_set_style_bg_opa(cl, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(cl, 0, 0);
    const char* items[] = { "#Fruit", "Apple", "Banana", "#Vegetables", "Carrot", "Leek", "Onion" };
    for (int i = 0; i < 7; ++i) {
        lv_obj_t* it = items[i][0] == '#' ? lv_list_add_button(cl, LV_SYMBOL_DOWN, items[i] + 1)
                                          : lv_list_add_text(cl, items[i]);
        lv_obj_set_style_pad_ver(it, 0, 0);
        lv_obj_set_style_text_font(it, font_body(), 0);
    }

    label(b, "nothing picked", 16, 146, 0);
    label(b, "Markup text", 16, 172, 0);

    lv_obj_t* sp = lv_spangroup_create(b);
    lv_obj_set_pos(sp, U(16), U(192));
    lv_obj_set_size(sp, U(292), U(166));
    lv_obj_set_style_bg_color(sp, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(sp, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(sp, U(8), 0);
    lv_obj_set_style_border_width(sp, S, 0);
    lv_obj_set_style_border_color(sp, lv_color_hex(0xc8c8cc), 0);
    lv_obj_set_style_pad_all(sp, U(10), 0);
    lv_obj_set_style_text_font(sp, font_body(), 0);
    struct { const char* t; uint32_t c; } spans[] = {
        { "Markup text mixes styles in one block: ", 0x202020 }, { "red", 0xd02020 }, { ", ", 0x202020 },
        { "green", 0x208020 }, { " and ", 0x202020 }, { "blue", 0x2040d0 },
        { " words, bold and italic spans, an image in the line, a ", 0x202020 }, { "first link", 0x2040d0 },
        { " and a ", 0x202020 }, { "second link", 0x2040d0 }, { " to click, and a ", 0x202020 },
        { "word with a tooltip", 0x8a6a00 }, { ".\n\n    a list item\n\n    another list item", 0x202020 },
    };
    for (size_t i = 0; i < sizeof(spans) / sizeof(spans[0]); ++i) {
        lv_span_t* s = lv_spangroup_add_span(sp);
        lv_span_set_text(s, spans[i].t);
        lv_style_set_text_color(lv_span_get_style(s), lv_color_hex(spans[i].c));
    }
    label(b, "no link clicked", 16, 370, 0);
}

static void effect_label(const char* t, int x, uint32_t col, int outline, int glow, int shadow)
{
    lv_obj_t* scr = lv_screen_active();
    if (glow || shadow) {
        /* A blurred copy under the text: LVGL has no text glow or shadow. */
        lv_obj_t* g = lv_label_create(scr);
        lv_label_set_text(g, t);
        lv_obj_set_style_text_font(g, font_big(), 0);
        lv_obj_set_style_text_color(g, glow ? lv_color_hex(0x40c0ff) : lv_color_black(), 0);
        lv_obj_set_pos(g, U(x + (shadow ? 2 : 0)), U(522 + (shadow ? 2 : 0)));
        lv_obj_set_style_blur_radius(g, U(4), 0);
    }
    lv_obj_t* l = lv_label_create(scr);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, font_big(), 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_obj_set_pos(l, U(x), U(522));
    if (outline) {
        lv_obj_set_style_text_outline_stroke_width(l, U(1.5), 0);
        lv_obj_set_style_text_outline_stroke_color(l, lv_color_black(), 0);
        lv_obj_set_style_text_outline_stroke_opa(l, LV_OPA_COVER, 0);
    }
}

static void build_scene(void)
{
    lv_obj_t* scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x4e4f56), 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    build_window1();
    build_window2();
    build_window3();

    lv_obj_t* l = label(scr, "Right-click the background for a menu, hover the button for a tooltip, drag a window by its title, resize it by its corner grip.", 10, 450, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_style_text_font(l, font_small(), 0);
    l = label(scr, "Context menu: nothing chosen", 10, 472, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xf0e070), 0);

    effect_label("Outline", 10, 0xffffff, 1, 0, 0);
    effect_label("Glow", 260, 0xffffff, 0, 1, 0);
    effect_label("Soft shadow", 510, 0xffe060, 0, 0, 1);
    effect_label("All three", 760, 0xff8020, 1, 1, 1);

    l = label(scr, "Small text keeps its outline and shadow: the effects scale with the font, the glyphs stay pixel sharp.", 10, 572, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_style_text_outline_stroke_width(l, S, 0);
    lv_obj_set_style_text_outline_stroke_color(l, lv_color_black(), 0);
    lv_obj_set_style_text_outline_stroke_opa(l, LV_OPA_COVER, 0);
    l = label(scr, "Drawn from script: render:drawText(font, text, area, clip, format, colour, this.textEffects)", 10, 594, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0x80ffd0), 0);
    lv_obj_set_style_text_outline_stroke_width(l, S, 0);
    lv_obj_set_style_text_outline_stroke_color(l, lv_color_hex(0x004030), 0);
    lv_obj_set_style_text_outline_stroke_opa(l, LV_OPA_COVER, 0);
}

static int cmp_d(const void* a, const void* b)
{
    double x = *(const double*)a, y = *(const double*)b;
    return x < y ? -1 : x > y;
}

static void write_ppm(const char* path, const uint8_t* buf, int w, int h, int stride)
{
    FILE* f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint8_t* p = buf + y * stride + x * 4; /* B G R X */
            fputc(p[2], f); fputc(p[1], f); fputc(p[0], f);
        }
    fclose(f);
}

int main(int argc, char** argv)
{
    int w = 2048, h = 1536, frames = 1000, warm = 60;
    const char* mode = "full";
    const char* shot = NULL;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--size") && i + 2 < argc) { w = atoi(argv[++i]); h = atoi(argv[++i]); }
        else if (!strcmp(argv[i], "--scale") && i + 1 < argc) S = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--mode") && i + 1 < argc) mode = argv[++i];
        else if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
    }

    lv_init();
    lv_tick_set_cb(tick_cb);
    lv_display_t* disp = lv_display_create(w, h);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_XRGB8888);
    uint32_t stride = lv_draw_buf_width_to_stride(w, LV_COLOR_FORMAT_XRGB8888);
    size_t bytes = (size_t)stride * h;
    uint8_t* buf = aligned_alloc(64, (bytes + 63) & ~(size_t)63);
    lv_display_set_buffers(disp, buf, NULL, bytes, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(disp, flush_cb);
    /* Refresh only when told to: no timer-driven refresh. */
    lv_timer_t* refr = lv_display_get_refr_timer(disp);
    lv_timer_pause(refr);

    build_scene();
    lv_refr_now(disp);
    if (shot) write_ppm(shot, buf, w, h, stride);

    double* t = malloc(sizeof(double) * frames);
    double* c = malloc(sizeof(double) * frames);
    int v = 0;
    for (int i = 0; i < warm + frames; ++i) {
        double t0 = now_ms(), c0 = cpu_ms();
        if (!strcmp(mode, "full")) {
            lv_obj_invalidate(lv_screen_active());
        } else if (!strcmp(mode, "slider")) {
            v = (v + 1) % 101;
            lv_slider_set_value(g_slider, v, LV_ANIM_OFF);
            lv_bar_set_value(g_bar, v, LV_ANIM_OFF);
            lv_label_set_text_fmt(g_pct, "%d%%", v);
        }
        lv_timer_handler(); /* what an app calls each frame: timers, input, layout */
        lv_refr_now(disp);
        double dt = now_ms() - t0;
        double dc = cpu_ms() - c0;
        if (i >= warm) { t[i - warm] = dt; c[i - warm] = dc; }
    }
    double sum = 0;
    for (int i = 0; i < frames; ++i) sum += t[i];
    qsort(t, frames, sizeof(double), cmp_d);
    printf("LVBENCH %s %d %d %d %.3f %.3f %.3f %.3f\n", mode, w, h, LV_DRAW_SW_DRAW_UNIT_CNT,
           t[frames / 2], sum / frames, t[frames / 10], t[frames * 9 / 10]);
    qsort(c, frames, sizeof(double), cmp_d);
    printf("LVCPU %s %d %.3f\n", mode, LV_DRAW_SW_DRAW_UNIT_CNT, c[frames / 2]);
    return 0;
}
