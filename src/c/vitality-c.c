#include <pebble.h>
#include <time.h>

// Pure-C port of the Vitality watchface. It mirrors the Alloy build's data
// flow (a once-per-minute redraw plus the same health reads) and carries the
// same counters (draws / queries) so the two implementations can be compared
// for battery-effort baselining. The layout and fonts match the JS/Emery
// build: black header with Roboto Condensed Bold time and Cuyabra Bold
// light-blue date, three centred Cuyabra health lines, Bluetooth rune and
// circular VecTerminus battery gauge on the right, step-goal bar. The fonts
// are compiled into the app as native 'font' resources.

#define HEADER_H   105   // black header block
#define STEP_GOAL  10000

// Default palette, same as the JS build's Clay defaults.
#define C_BODY     GColorFromHEX(0x0055AA)
#define C_HEAD     GColorBlack
#define C_TIME     GColorWhite
#define C_DATE     GColorFromHEX(0x00AAFF)
#define C_TEXT     GColorWhite
#define C_ICON     GColorWhite
#define C_PROG     GColorFromHEX(0x0055AA)
#define C_PROGBG   GColorFromHEX(0x00AAFF)
#define C_AVG      GColorWhite
// 50% blend of icon and body, as the JS track tint.
#define C_TRACK    GColorFromRGB(127, 170, 212)

static Window *s_window;
static TextLayer *s_time, *s_date, *s_l1, *s_l2, *s_l3, *s_batt;
static Layer *s_chrome, *s_bar;

static int s_steps = 0, s_avg = 0, s_dist = 0, s_rest = 0, s_act = 0;
static int s_battery = 100;
static bool s_bt_connected = true;

static uint32_t c_draws = 0, c_queries = 0;

static const char *DAYS[] = {"Sunday", "Monday", "Tuesday", "Wednesday",
                             "Thursday", "Friday", "Saturday"};
static const char *MONS[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                             "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

// Two-pixel-wide stroke: graphics_draw_line is 1px, so draw each segment
// twice with a 1px x-offset (matches the JS t=2 rune strokes).
static void line2(GContext *ctx, int x0, int y0, int x1, int y1) {
    graphics_draw_line(ctx, GPoint(x0, y0), GPoint(x1, y1));
    graphics_draw_line(ctx, GPoint(x0 + 1, y0), GPoint(x1 + 1, y1));
}

// Bluetooth rune: full-height stem, two closed right-side flags and two
// left arms, all on 45-degree segments (crisp on e-paper), same geometry as
// the accepted JS icon. Disconnected: two crossing diagonals.
static void draw_bt(GContext *ctx, int cx, int cy) {
    graphics_context_set_stroke_color(ctx, C_ICON);
    if (s_bt_connected) {
        line2(ctx, cx, cy - 12, cx, cy + 12);          // stem
        line2(ctx, cx, cy - 12, cx + 6, cy - 6);       // upper flag out
        line2(ctx, cx + 6, cy - 6, cx, cy);            // upper flag in
        line2(ctx, cx, cy, cx + 6, cy + 6);            // lower flag in
        line2(ctx, cx + 6, cy + 6, cx, cy + 12);       // lower flag out
        line2(ctx, cx - 7, cy - 7, cx, cy);            // left arms
        line2(ctx, cx, cy, cx - 7, cy + 7);
    } else {
        line2(ctx, cx - 7, cy - 8, cx + 7, cy + 8);
        line2(ctx, cx + 7, cy - 8, cx - 7, cy + 8);
    }
}

// Circular battery gauge: faint full-circle track, icon-coloured arc for the
// percentage (ring sector via fill_radial), percentage number on top.
static void draw_batt(GContext *ctx, int cx, int cy) {
    graphics_context_set_fill_color(ctx, C_TRACK);
    graphics_fill_circle(ctx, GPoint(cx, cy), 13);
    graphics_context_set_fill_color(ctx, C_BODY);
    graphics_fill_circle(ctx, GPoint(cx, cy), 11);
    int sweep = (360 * s_battery + 50) / 100;
    if (sweep > 0) {
        graphics_context_set_fill_color(ctx, C_ICON);
        graphics_fill_radial(ctx, GRect(cx - 13, cy - 13, 26, 26),
                             GOvalScaleModeFitCircle, 2,
                             DEG_TO_TRIGANGLE(0), DEG_TO_TRIGANGLE(sweep));
    }
}

static void chrome_update(Layer *layer, GContext *ctx) {
    // Body first, then the black header block on top of it.
    graphics_context_set_fill_color(ctx, C_BODY);
    graphics_fill_rect(ctx, layer_get_bounds(layer), 0, GCornerNone);
    graphics_context_set_fill_color(ctx, C_HEAD);
    graphics_fill_rect(ctx, GRect(0, 0, 200, HEADER_H), 0, GCornerNone);
    draw_bt(ctx, 176, 135);
    draw_batt(ctx, 176, 176);
}

static void bar_update(Layer *layer, GContext *ctx) {
    GRect b = layer_get_bounds(layer);
    graphics_context_set_fill_color(ctx, C_PROGBG);
    graphics_fill_rect(ctx, b, 0, GCornerNone);
    int fill = (s_steps * b.size.w) / STEP_GOAL;
    if (fill > b.size.w) fill = b.size.w;
    if (fill > 0) {
        graphics_context_set_fill_color(ctx, C_PROG);
        graphics_fill_rect(ctx, GRect(0, 3, fill, b.size.h - 6), 0, GCornerNone);
    }
    int mark = (s_avg * b.size.w) / STEP_GOAL;
    if (mark > b.size.w) mark = b.size.w;
    graphics_context_set_fill_color(ctx, C_AVG);
    graphics_fill_rect(ctx, GRect(mark - 2, 0, 4, b.size.h), 0, GCornerNone);
}

static void read_health(void) {
    time_t now = time(NULL);
    time_t start = now - 24 * 3600;
    c_queries++;
    s_steps = health_service_sum(HealthMetricStepCount, start, now);
    c_queries++;
    s_avg = health_service_sum_averaged(HealthMetricStepCount, start, now,
                                        HealthServiceTimeScopeDaily);
    c_queries++;
    s_dist = health_service_sum(HealthMetricWalkedDistanceMeters, start, now);
    c_queries++;
    s_rest = health_service_sum(HealthMetricRestingKCalories, start, now);
    c_queries++;
    s_act = health_service_sum(HealthMetricActiveKCalories, start, now);
    s_battery = battery_state_service_peek().charge_percent;
}

static void update_all(void) {
    read_health();

    time_t now = time(NULL);
    struct tm t = *localtime(&now);
    // One buffer per layer: text_layer_set_text retains the pointer, so a
    // shared buffer would make every layer render the last-written string.
    static char b_time[16], b_date[32], b_l1[16], b_l2[16], b_l3[16], b_batt[8];

    snprintf(b_time, sizeof b_time, "%d:%02d", t.tm_hour, t.tm_min);
    text_layer_set_text(s_time, b_time);

    snprintf(b_date, sizeof b_date, "%s, %s %d", DAYS[t.tm_wday], MONS[t.tm_mon], t.tm_mday);
    text_layer_set_text(s_date, b_date);

    snprintf(b_l1, sizeof b_l1, "%d st", s_steps);
    text_layer_set_text(s_l1, b_l1);

    int feet = (s_dist * 328) / 100;
    if (feet < 5280) snprintf(b_l2, sizeof b_l2, "%d ft", feet);
    // No %f in the watch C library: build the first decimal by hand.
    else snprintf(b_l2, sizeof b_l2, "%d.%d mi",
                  feet / 5280, (feet * 10 / 5280) % 10);
    text_layer_set_text(s_l2, b_l2);

    snprintf(b_l3, sizeof b_l3, "%d cal", s_rest + s_act);
    text_layer_set_text(s_l3, b_l3);

    snprintf(b_batt, sizeof b_batt, "%d", s_battery);
    text_layer_set_text(s_batt, b_batt);

    layer_mark_dirty(s_chrome);
    layer_mark_dirty(s_bar);
}

static void minute_handler(struct tm *tick_time, TimeUnits units) {
    c_draws++;
    APP_LOG(APP_LOG_LEVEL_INFO, "VITALITYC t=%lld draws=%u queries=%u",
            (long long) time(NULL), c_draws, c_queries);
    update_all();
}

static void bt_handler(bool connected) {
    s_bt_connected = connected;
    layer_mark_dirty(s_chrome);
}

static TextLayer *make_text(GRect frame, GFont font, GColor color) {
    TextLayer *l = text_layer_create(frame);
    text_layer_set_font(l, font);
    text_layer_set_text_color(l, color);
    text_layer_set_background_color(l, GColorClear);
    text_layer_set_text_alignment(l, GTextAlignmentCenter);
    return l;
}

static void init(void) {
    s_window = window_create();
    window_set_background_color(s_window, C_BODY);
    Layer *root = window_get_root_layer(s_window);

    s_chrome = layer_create(GRect(0, 0, 200, 228));
    layer_set_update_proc(s_chrome, chrome_update);
    layer_add_child(root, s_chrome);

    // Same faces as the JS build, compiled into the app as font resources:
    // Roboto Condensed Bold for the time, Cuyabra Bold for date/health,
    // VecTerminus Medium for the battery number.
    s_time = make_text(GRect(0, -6, 200, 80),
                       fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_ROBOTO_76)),
                       C_TIME);
    s_date = make_text(GRect(0, 73, 200, 28),
                       fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_CUYBRA_24)),
                       C_DATE);
    s_l1 = make_text(GRect(0, 116, 200, 26),
                     fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_CUYBRA_21)),
                     C_TEXT);
    s_l2 = make_text(GRect(0, 146, 200, 26),
                     fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_CUYBRA_21)),
                     C_TEXT);
    s_l3 = make_text(GRect(0, 176, 200, 26),
                     fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_CUYBRA_21)),
                     C_TEXT);
    s_batt = make_text(GRect(160, 168, 32, 16),
                       fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_VEC_14)),
                       C_ICON);

    layer_add_child(root, text_layer_get_layer(s_time));
    layer_add_child(root, text_layer_get_layer(s_date));
    layer_add_child(root, text_layer_get_layer(s_l1));
    layer_add_child(root, text_layer_get_layer(s_l2));
    layer_add_child(root, text_layer_get_layer(s_l3));
    layer_add_child(root, text_layer_get_layer(s_batt));

    s_bar = layer_create(GRect(0, 206, 200, 22));
    layer_set_update_proc(s_bar, bar_update);
    layer_add_child(root, s_bar);

    s_bt_connected = bluetooth_connection_service_peek();
    bluetooth_connection_service_subscribe(bt_handler);

    tick_timer_service_subscribe(MINUTE_UNIT, minute_handler);
    update_all();
    window_stack_push(s_window, true);
}

static void deinit(void) {
    bluetooth_connection_service_unsubscribe();
    window_stack_pop(true);
    window_destroy(s_window);
}

int main(void) {
    init();
    app_event_loop();
    deinit();
    return 0;
}