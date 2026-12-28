#include <pebble.h>
#include <time.h>

// Pure-C port of the Vitality watchface. It mirrors the Alloy build's data
// flow (a once-per-minute redraw plus the same health reads) and carries the
// same counters (draws / queries) so the two implementations can be compared
// for battery-effort baselining. The UI is intentionally lean (built-in fonts,
// simple bar) because the point is the work-per-minute, not pixel fidelity.

static Window *s_window;
static TextLayer *s_time, *s_date, *s_l1, *s_l2, *s_l3, *s_batt;
static Layer *s_bar;

static int s_steps = 0, s_avg = 0, s_dist = 0, s_rest = 0, s_act = 0;
static int s_battery = 100;

static uint32_t c_draws = 0, c_queries = 0;

#define STEP_GOAL 10000

static const char *DAYS[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
static const char *MONS[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                             "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

static void bar_update(Layer *layer, GContext *ctx) {
    GRect b = layer_get_bounds(layer);
    graphics_context_set_fill_color(ctx, GColorVeryLightBlue);
    graphics_fill_rect(ctx, b, 0, GCornerNone);
    int fill = (s_steps * b.size.w) / STEP_GOAL;
    if (fill > b.size.w) fill = b.size.w;
    graphics_context_set_fill_color(ctx, GColorBlue);
    graphics_fill_rect(ctx, GRect(0, 3, fill, b.size.h - 6), 0, GCornerNone);
    int mark = (s_avg * b.size.w) / STEP_GOAL;
    if (mark > b.size.w) mark = b.size.w;
    graphics_context_set_fill_color(ctx, GColorWhite);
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
    static char b_time[16], b_date[32], b_l1[16], b_l2[16], b_l3[16], b_batt[16];

    int h = t.tm_hour;
    snprintf(b_time, sizeof b_time, "%d:%02d", h, t.tm_min);
    text_layer_set_text(s_time, b_time);

    snprintf(b_date, sizeof b_date, "%s, %s %d", DAYS[t.tm_wday], MONS[t.tm_mon], t.tm_mday);
    text_layer_set_text(s_date, b_date);

    snprintf(b_l1, sizeof b_l1, "%d st", s_steps);
    text_layer_set_text(s_l1, b_l1);

    int feet = (s_dist * 328) / 100;
    if (feet < 5280) snprintf(b_l2, sizeof b_l2, "%d ft", feet);
    else snprintf(b_l2, sizeof b_l2, "%d mi", feet / 5280);
    text_layer_set_text(s_l2, b_l2);

    snprintf(b_l3, sizeof b_l3, "%d cal", s_rest + s_act);
    text_layer_set_text(s_l3, b_l3);

    snprintf(b_batt, sizeof b_batt, "%d%%", s_battery);
    text_layer_set_text(s_batt, b_batt);

    layer_mark_dirty(s_bar);
}

static void minute_handler(struct tm *tick_time, TimeUnits units) {
    c_draws++;
    APP_LOG(APP_LOG_LEVEL_INFO, "VITALITYC t=%lld draws=%u queries=%u",
            (long long) time(NULL), c_draws, c_queries);
    update_all();
}

static TextLayer *make_text(GRect frame, GFont font, bool center) {
    TextLayer *l = text_layer_create(frame);
    text_layer_set_font(l, font);
    text_layer_set_text_color(l, GColorWhite);
    text_layer_set_background_color(l, GColorClear);
    if (center) text_layer_set_text_alignment(l, GTextAlignmentCenter);
    return l;
}

static void init(void) {
    s_window = window_create();
    window_set_background_color(s_window, GColorBlue);
    Layer *root = window_get_root_layer(s_window);

    s_time = make_text(GRect(0, 8, 200, 50), fonts_get_system_font(FONT_KEY_BITHAM_42_BOLD), true);
    s_date = make_text(GRect(0, 62, 200, 30), fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD), true);
    s_l1 = make_text(GRect(0, 105, 160, 26), fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), true);
    s_l2 = make_text(GRect(0, 130, 160, 26), fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), true);
    s_l3 = make_text(GRect(0, 155, 160, 26), fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), true);
    s_batt = make_text(GRect(150, 105, 50, 20), fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD), true);

    layer_add_child(root, text_layer_get_layer(s_time));
    layer_add_child(root, text_layer_get_layer(s_date));
    layer_add_child(root, text_layer_get_layer(s_l1));
    layer_add_child(root, text_layer_get_layer(s_l2));
    layer_add_child(root, text_layer_get_layer(s_l3));
    layer_add_child(root, text_layer_get_layer(s_batt));

    s_bar = layer_create(GRect(0, 206, 200, 22));
    layer_set_update_proc(s_bar, bar_update);
    layer_add_child(root, s_bar);

    tick_timer_service_subscribe(MINUTE_UNIT, minute_handler);
    update_all();
    window_stack_push(s_window, true);
}

static void deinit(void) {
    window_stack_pop(true);
    window_destroy(s_window);
}

int main(void) {
    init();
    app_event_loop();
    deinit();
    return 0;
}