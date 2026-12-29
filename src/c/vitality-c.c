#include <pebble.h>
#include <time.h>

// Pure-C port of the Vitality watchface. It mirrors the Alloy build's data
// flow (a once-per-minute redraw plus the same health reads) and carries the
// same counters (draws / queries) so the two implementations can be compared
// for battery-effort baselining. The layout and fonts match the JS/Emery
// build: black header with Roboto Condensed Bold time and Cuyabra Bold date,
// three centred Cuyabra health lines, Bluetooth rune and circular
// VecTerminus battery gauge on the right, step-goal bar. The fonts are
// compiled into the app as native 'font' resources.
//
// Settings work the same way as in the JS build: the phone side runs the
// bundled Clay config page (src/pkjs) and sends the saved values as an
// AppMessage; the watch receives them through app_message and keeps them in
// persistent storage (the native counterpart of the JS build's localStorage).
// Known limitation: the native SDK exposes no 12/24-hour clock preference,
// so the time is always shown in 24-hour form here.

#define HEADER_H   105   // black header block

// --- Settings ---------------------------------------------------------------

typedef struct {
    int language;     // 0 EN, 1 ES, 2 DE, 3 NL, 4 FR, 5 IT
    int date_format;  // 0 "DayName, Month Day", 1 "DayName, Day Month"
    bool leading_zero;
    bool hour12;       // 12-hour clock (wrapped 1-12, as the JS build does)
    bool bt_vibrate;
    int top_info, mid_info, bot_info;  // 0 Steps, 1 Distance, 2 Calories,
                                       // 3 Sleep, 4 Deep Sleep, 5 Active Time
    int step_goal;    // 0 = use the daily step average as the target
    uint32_t fg, bg, time_color, date_color, text_color, icon_color,
             prog, prog_bg, avg;       // 0xRRGGBB
} Settings;

static Settings s_set;
static void settings_sanitize(void);

// Persistent-storage keys (persist_* is the native watch-side store).
// IMPORTANT: these values are positional, so persisted data written by an
// older build is keyed by the position it had then. Always append new keys
// at the end; inserting one in the middle shifts every later slot and makes
// the new build read old values from the wrong keys.
enum {
    PKEY_LANGUAGE, PKEY_DATE_FORMAT, PKEY_LEADING_ZERO, PKEY_BT_VIBRATE,
    PKEY_TOP_INFO, PKEY_MID_INFO, PKEY_BOT_INFO, PKEY_STEP_GOAL,
    PKEY_FG, PKEY_BG, PKEY_TIME_COLOR, PKEY_DATE_COLOR, PKEY_TEXT_COLOR,
    PKEY_ICON_COLOR, PKEY_PROG, PKEY_PROG_BG, PKEY_AVG,
    PKEY_HOUR12  // appended last (added after the first persisted release)
};

// Localised day / month names, same tables as the JS build (from the
// original Vitality).
static const char *LANG_DAYS[6][7] = {
    {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday",
     "Saturday"},
    {"Domingo", "Lunes", "Martes", "Miercoles", "Jueves", "Viernes",
     "Sabado"},
    {"Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag",
     "Samstag"},
    {"Zondag", "Maandag", "Dinsdag", "Woensdag", "Donderdag", "Vrijdag",
     "Zaterdag"},
    {"Dimanche", "Lundi", "Mardi", "Mercredi", "Jeudi", "Vendredi",
     "Samedi"},
    {"Domenica", "Lunedi", "Martedi", "Mercoledi", "Giovedi", "Venerdi",
     "Sabato"}
};
static const char *LANG_MONS[6][12] = {
    {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct",
     "Nov", "Dec"},
    {"Ene", "Feb", "Mar", "Abr", "May", "Jun", "Jul", "Ago", "Sep", "Oct",
     "Nov", "Dic"},
    {"Jan", "Feb", "Mar", "Apr", "Mai", "Jun", "Jul", "Aug", "Sep", "Okt",
     "Nov", "Dez"},
    {"Jan", "Feb", "Maa", "Apr", "Mei", "Jun", "Jul", "Aug", "Sep", "Okt",
     "Nov", "Dec"},
    {"Jan", "Fev", "Mar", "Avr", "Mai", "Juin", "Juil", "Aou", "Sep", "Oct",
     "Nov", "Dec"},
    {"Gen", "Feb", "Mar", "Apr", "Mag", "Giu", "Lug", "Ago", "Set", "Ott",
     "Nov", "Dic"}
};

static void settings_defaults(void) {
    s_set.language = 0;
    s_set.date_format = 0;
    s_set.leading_zero = false;
    s_set.hour12 = false;
    s_set.bt_vibrate = false;
    s_set.top_info = 0;
    s_set.mid_info = 1;
    s_set.bot_info = 2;
    s_set.step_goal = 10000;
    s_set.fg = 0x000000;
    s_set.bg = 0x0055AA;
    s_set.time_color = 0xFFFFFF;
    s_set.date_color = 0x00AAFF;
    s_set.text_color = 0xFFFFFF;
    s_set.icon_color = 0xFFFFFF;
    s_set.prog = 0x0055AA;
    s_set.prog_bg = 0x00AAFF;
    s_set.avg = 0xFFFFFF;
}

static void settings_load(void) {
    settings_defaults();
    if (!persist_exists(PKEY_LANGUAGE)) return;
    s_set.language = persist_read_int(PKEY_LANGUAGE);
    s_set.date_format = persist_read_int(PKEY_DATE_FORMAT);
    s_set.leading_zero = persist_read_int(PKEY_LEADING_ZERO) != 0;
    // Only overwrite the default when the key exists: an older build never
    // wrote it, and a missing read returns -1 (which would mean "on").
    if (persist_exists(PKEY_HOUR12)) s_set.hour12 = persist_read_int(PKEY_HOUR12) != 0;
    s_set.bt_vibrate = persist_read_int(PKEY_BT_VIBRATE) != 0;
    s_set.top_info = persist_read_int(PKEY_TOP_INFO);
    s_set.mid_info = persist_read_int(PKEY_MID_INFO);
    s_set.bot_info = persist_read_int(PKEY_BOT_INFO);
    s_set.step_goal = persist_read_int(PKEY_STEP_GOAL);
    s_set.fg = persist_read_int(PKEY_FG);
    s_set.bg = persist_read_int(PKEY_BG);
    s_set.time_color = persist_read_int(PKEY_TIME_COLOR);
    s_set.date_color = persist_read_int(PKEY_DATE_COLOR);
    s_set.text_color = persist_read_int(PKEY_TEXT_COLOR);
    s_set.icon_color = persist_read_int(PKEY_ICON_COLOR);
    s_set.prog = persist_read_int(PKEY_PROG);
    s_set.prog_bg = persist_read_int(PKEY_PROG_BG);
    s_set.avg = persist_read_int(PKEY_AVG);
    settings_sanitize();
}

static void settings_save(void) {
    persist_write_int(PKEY_LANGUAGE, s_set.language);
    persist_write_int(PKEY_DATE_FORMAT, s_set.date_format);
    persist_write_int(PKEY_LEADING_ZERO, s_set.leading_zero ? 1 : 0);
    persist_write_int(PKEY_HOUR12, s_set.hour12 ? 1 : 0);
    persist_write_int(PKEY_BT_VIBRATE, s_set.bt_vibrate ? 1 : 0);
    persist_write_int(PKEY_TOP_INFO, s_set.top_info);
    persist_write_int(PKEY_MID_INFO, s_set.mid_info);
    persist_write_int(PKEY_BOT_INFO, s_set.bot_info);
    persist_write_int(PKEY_STEP_GOAL, s_set.step_goal);
    persist_write_int(PKEY_FG, s_set.fg);
    persist_write_int(PKEY_BG, s_set.bg);
    persist_write_int(PKEY_TIME_COLOR, s_set.time_color);
    persist_write_int(PKEY_DATE_COLOR, s_set.date_color);
    persist_write_int(PKEY_TEXT_COLOR, s_set.text_color);
    persist_write_int(PKEY_ICON_COLOR, s_set.icon_color);
    persist_write_int(PKEY_PROG, s_set.prog);
    persist_write_int(PKEY_PROG_BG, s_set.prog_bg);
    persist_write_int(PKEY_AVG, s_set.avg);
}

// Clay serialises select values as strings and the other components as
// ints, so extract a number from either tuple shape (a cstring read as
// int32 would yield the first four bytes of the text).
static int32_t tuple_int(const Tuple *t) {
    switch (t->type) {
    case TUPLE_CSTRING: {
        int32_t v = 0;
        for (const char *s = t->value->cstring; *s >= '0' && *s <= '9'; s++) {
            v = v * 10 + (*s - '0');
        }
        return v;
    }
    case TUPLE_UINT:
        return t->length == 1 ? t->value->uint8
             : t->length == 2 ? t->value->uint16 : t->value->uint32;
    case TUPLE_INT:
        return t->length == 1 ? t->value->int8
             : t->length == 2 ? t->value->int16 : t->value->int32;
    default:
        return 0;
    }
}

// Keep stored values inside the valid ranges so a corrupt or legacy
// persist value can never blank a health line.
static void settings_sanitize(void) {
    if (s_set.language < 0 || s_set.language > 5) s_set.language = 0;
    if (s_set.date_format != 0 && s_set.date_format != 1) s_set.date_format = 0;
    if (s_set.top_info < 0 || s_set.top_info > 5) s_set.top_info = 0;
    if (s_set.mid_info < 0 || s_set.mid_info > 5) s_set.mid_info = 1;
    if (s_set.bot_info < 0 || s_set.bot_info > 5) s_set.bot_info = 2;
}

// --- Widgets ----------------------------------------------------------------

static Window *s_window;
static TextLayer *s_time, *s_date, *s_l1, *s_l2, *s_l3, *s_batt;
static Layer *s_chrome, *s_bar;
// Two battery-number sizes: 14px fits 2 digits, but "100" (24px) would
// overhang the 22px inner circle, so 3 digits drop to 12px (20.6px).
static GFont s_vec14, s_vec12;

static int s_steps = 0, s_avg = 0, s_dist = 0, s_rest = 0, s_act = 0;
static int s_sleep = 0, s_sleep_r = 0, s_active = 0;
static int s_battery = 100;
static bool s_bt_connected = true;

static uint32_t c_draws = 0, c_queries = 0;

static GColor col(uint32_t rgb) { return GColorFromHEX(rgb); }

// 50% blend of icon and body, as the JS gauge track tint.
static GColor track_color(void) {
    uint32_t i = s_set.icon_color, b = s_set.bg;
    return GColorFromRGB((((i >> 16) & 0xff) + ((b >> 16) & 0xff)) >> 1,
                         (((i >> 8) & 0xff) + ((b >> 8) & 0xff)) >> 1,
                         (((i & 0xff) + (b & 0xff)) >> 1));
}

// Push the palette onto the text layers and window background.
static void apply_settings(void) {
    text_layer_set_text_color(s_time, col(s_set.time_color));
    text_layer_set_text_color(s_date, col(s_set.date_color));
    text_layer_set_text_color(s_l1, col(s_set.text_color));
    text_layer_set_text_color(s_l2, col(s_set.text_color));
    text_layer_set_text_color(s_l3, col(s_set.text_color));
    text_layer_set_text_color(s_batt, col(s_set.icon_color));
    window_set_background_color(s_window, col(s_set.bg));
}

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
    graphics_context_set_stroke_color(ctx, col(s_set.icon_color));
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
    graphics_context_set_fill_color(ctx, track_color());
    graphics_fill_circle(ctx, GPoint(cx, cy), 13);
    graphics_context_set_fill_color(ctx, col(s_set.bg));
    graphics_fill_circle(ctx, GPoint(cx, cy), 11);
    int sweep = (360 * s_battery + 50) / 100;
    if (sweep > 0) {
        graphics_context_set_fill_color(ctx, col(s_set.icon_color));
        graphics_fill_radial(ctx, GRect(cx - 13, cy - 13, 26, 26),
                             GOvalScaleModeFitCircle, 2,
                             DEG_TO_TRIGANGLE(0), DEG_TO_TRIGANGLE(sweep));
    }
}

static void chrome_update(Layer *layer, GContext *ctx) {
    // Body first, then the header block on top of it.
    graphics_context_set_fill_color(ctx, col(s_set.bg));
    graphics_fill_rect(ctx, layer_get_bounds(layer), 0, GCornerNone);
    graphics_context_set_fill_color(ctx, col(s_set.fg));
    graphics_fill_rect(ctx, GRect(0, 0, 200, HEADER_H), 0, GCornerNone);
    draw_bt(ctx, 176, 135);
    draw_batt(ctx, 176, 176);
}

static void bar_update(Layer *layer, GContext *ctx) {
    GRect b = layer_get_bounds(layer);
    graphics_context_set_fill_color(ctx, col(s_set.prog_bg));
    graphics_fill_rect(ctx, b, 0, GCornerNone);
    int target = s_set.step_goal > 0 ? s_set.step_goal
                 : (s_avg > 0 ? s_avg : 10000);
    int fill = (s_steps * b.size.w) / target;
    if (fill > b.size.w) fill = b.size.w;
    if (fill > 0) {
        graphics_context_set_fill_color(ctx, col(s_set.prog));
        graphics_fill_rect(ctx, GRect(0, 3, fill, b.size.h - 6), 0, GCornerNone);
    }
    int mark = (s_avg * b.size.w) / target;
    if (mark > b.size.w) mark = b.size.w;
    graphics_context_set_fill_color(ctx, col(s_set.avg));
    graphics_fill_rect(ctx, GRect(mark - 2, 0, 4, b.size.h), 0, GCornerNone);
}

// --- Health -----------------------------------------------------------------
// Rolling 24h sums, read once per draw for the union of metrics the
// configured lines and the bar need (the JS build re-reads per line; this
// keeps the same information with fewer queries).

static void read_health(void) {
    time_t now = time(NULL);
    time_t start = now - 24 * 3600;
    bool want_dist = s_set.top_info == 1 || s_set.mid_info == 1 ||
                     s_set.bot_info == 1;
    bool want_cal = s_set.top_info == 2 || s_set.mid_info == 2 ||
                    s_set.bot_info == 2;
    bool want_sleep = s_set.top_info == 3 || s_set.mid_info == 3 ||
                      s_set.bot_info == 3;
    bool want_deep = s_set.top_info == 4 || s_set.mid_info == 4 ||
                     s_set.bot_info == 4;
    bool want_active = s_set.top_info == 5 || s_set.mid_info == 5 ||
                       s_set.bot_info == 5;

    c_queries++;
    s_steps = health_service_sum(HealthMetricStepCount, start, now);
    c_queries++;
    s_avg = health_service_sum_averaged(HealthMetricStepCount, start, now,
                                        HealthServiceTimeScopeDaily);
    if (want_dist) {
        c_queries++;
        s_dist = health_service_sum(HealthMetricWalkedDistanceMeters, start, now);
    }
    if (want_cal) {
        c_queries++;
        s_rest = health_service_sum(HealthMetricRestingKCalories, start, now);
        c_queries++;
        s_act = health_service_sum(HealthMetricActiveKCalories, start, now);
    }
    if (want_sleep) {
        c_queries++;
        s_sleep = health_service_sum(HealthMetricSleepSeconds, start, now);
    }
    if (want_deep) {
        c_queries++;
        s_sleep_r = health_service_sum(HealthMetricSleepRestfulSeconds, start, now);
    }
    if (want_active) {
        c_queries++;
        s_active = health_service_sum(HealthMetricActiveSeconds, start, now);
    }
    s_battery = battery_state_service_peek().charge_percent;
}

// One configurable health line, formatted as the original did. The watch C
// library has no %f, so the first decimal is built with integer math.
static void fmt_line(int kind, char *buf, size_t n) {
    switch (kind) {
    case 0:
        snprintf(buf, n, "%d st", s_steps);
        break;
    case 1: {
        MeasurementSystem sys =
            health_service_get_measurement_system_for_display(
                HealthMetricWalkedDistanceMeters);
        if (sys == MeasurementSystemMetric) {
            if (s_dist < 1000) snprintf(buf, n, "%d m", s_dist);
            else snprintf(buf, n, "%d.%d km", s_dist / 1000, (s_dist / 100) % 10);
        } else {
            int feet = (s_dist * 328 + 50) / 100;  // metres * 3.28084, rounded
            if (feet < 5280) snprintf(buf, n, "%d ft", feet);
            else snprintf(buf, n, "%d.%d mi", feet / 5280, (feet * 10 / 5280) % 10);
        }
        break;
    }
    case 2:
        snprintf(buf, n, "%d cal", s_rest + s_act);
        break;
    case 3:
    case 4:
    case 5: {
        int sec = kind == 3 ? s_sleep : (kind == 4 ? s_sleep_r : s_active);
        const char *unit = kind == 3 ? " hs" : (kind == 4 ? " hds" : " hrs");
        snprintf(buf, n, "%d.%d%s", sec / 3600, (sec / 360) % 10, unit);
        break;
    }
    default:
        buf[0] = 0;
    }
}

static void update_all(void) {
    read_health();

    time_t now = time(NULL);
    struct tm t = *localtime(&now);
    // One buffer per layer: text_layer_set_text retains the pointer, so a
    // shared buffer would make every layer render the last-written string.
    static char b_time[16], b_date[40], b_l1[16], b_l2[16], b_l3[16], b_batt[8];

    int hour = t.tm_hour;
    if (s_set.hour12) hour = (hour % 12) ? (hour % 12) : 12;
    if (s_set.leading_zero)
        snprintf(b_time, sizeof b_time, "%02d:%02d", hour, t.tm_min);
    else
        snprintf(b_time, sizeof b_time, "%d:%02d", hour, t.tm_min);
    text_layer_set_text(s_time, b_time);

    int lang = (s_set.language >= 0 && s_set.language < 6) ? s_set.language : 0;
    if (s_set.date_format == 1)
        snprintf(b_date, sizeof b_date, "%s, %d %s", LANG_DAYS[lang][t.tm_wday],
                 t.tm_mday, LANG_MONS[lang][t.tm_mon]);
    else
        snprintf(b_date, sizeof b_date, "%s, %s %d", LANG_DAYS[lang][t.tm_wday],
                 LANG_MONS[lang][t.tm_mon], t.tm_mday);
    text_layer_set_text(s_date, b_date);

    fmt_line(s_set.top_info, b_l1, sizeof b_l1);
    text_layer_set_text(s_l1, b_l1);
    fmt_line(s_set.mid_info, b_l2, sizeof b_l2);
    text_layer_set_text(s_l2, b_l2);
    fmt_line(s_set.bot_info, b_l3, sizeof b_l3);
    text_layer_set_text(s_l3, b_l3);

    // Full battery shows "F" (one glyph) instead of "100", whose 24px
    // width at 14px would overhang the 22px gauge circle.
    int blen = s_battery >= 100 ? snprintf(b_batt, sizeof b_batt, "F")
                                : snprintf(b_batt, sizeof b_batt, "%d", s_battery);
    text_layer_set_font(s_batt, blen >= 3 ? s_vec12 : s_vec14);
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
    if (!connected && s_bt_connected && s_set.bt_vibrate) {
        vibes_double_pulse();
    }
    s_bt_connected = connected;
    layer_mark_dirty(s_chrome);
}

// --- Clay settings (AppMessage from the phone-side pkjs) ---------------------

static void inbox_received(DictionaryIterator *iter, void *context) {
    // MESSAGE_KEY_* are extern uint32_t (not compile-time constants), so
    // the keys are compared with if/else rather than a switch.
    Tuple *t = dict_read_first(iter);
    while (t != NULL) {
        if (t->key == MESSAGE_KEY_KEY_LANGUAGE) s_set.language = tuple_int(t);
        else if (t->key == MESSAGE_KEY_KEY_DATE_FORMAT) s_set.date_format = tuple_int(t);
        else if (t->key == MESSAGE_KEY_KEY_LEADING_ZERO) s_set.leading_zero = tuple_int(t) != 0;
        else if (t->key == MESSAGE_KEY_KEY_HOUR12) s_set.hour12 = tuple_int(t) != 0;
        else if (t->key == MESSAGE_KEY_KEY_BT_VIBRATE) s_set.bt_vibrate = tuple_int(t) != 0;
        else if (t->key == MESSAGE_KEY_KEY_TOP_INFO) s_set.top_info = tuple_int(t);
        else if (t->key == MESSAGE_KEY_KEY_MID_INFO) s_set.mid_info = tuple_int(t);
        else if (t->key == MESSAGE_KEY_KEY_BOT_INFO) s_set.bot_info = tuple_int(t);
        else if (t->key == MESSAGE_KEY_KEY_STEP_GOAL) s_set.step_goal = tuple_int(t);
        else if (t->key == MESSAGE_KEY_KEY_FG_COLOR) s_set.fg = tuple_int(t);
        else if (t->key == MESSAGE_KEY_KEY_BG_COLOR) s_set.bg = tuple_int(t);
        else if (t->key == MESSAGE_KEY_KEY_TIME_COLOR) s_set.time_color = tuple_int(t);
        else if (t->key == MESSAGE_KEY_KEY_DATE_COLOR) s_set.date_color = tuple_int(t);
        else if (t->key == MESSAGE_KEY_KEY_TEXT_COLOR) s_set.text_color = tuple_int(t);
        else if (t->key == MESSAGE_KEY_KEY_ICON_COLOR) s_set.icon_color = tuple_int(t);
        else if (t->key == MESSAGE_KEY_KEY_PROGRESS_COLOR) s_set.prog = tuple_int(t);
        else if (t->key == MESSAGE_KEY_KEY_PROGRESS_BG_COLOR) s_set.prog_bg = tuple_int(t);
        else if (t->key == MESSAGE_KEY_KEY_AVERAGE_COLOR) s_set.avg = tuple_int(t);
        t = dict_read_next(iter);
    }
    settings_sanitize();
    settings_save();
    apply_settings();
    update_all();
}

// --- Init / deinit -----------------------------------------------------------

static TextLayer *make_text(GRect frame, GFont font, GColor color) {
    TextLayer *l = text_layer_create(frame);
    text_layer_set_font(l, font);
    text_layer_set_text_color(l, color);
    text_layer_set_background_color(l, GColorClear);
    text_layer_set_text_alignment(l, GTextAlignmentCenter);
    return l;
}

static void init(void) {
    settings_load();

    s_window = window_create();
    window_set_background_color(s_window, col(s_set.bg));
    Layer *root = window_get_root_layer(s_window);

    s_chrome = layer_create(GRect(0, 0, 200, 228));
    layer_set_update_proc(s_chrome, chrome_update);
    layer_add_child(root, s_chrome);

    // Same faces as the JS build, compiled into the app as font resources:
    // Roboto Condensed Bold for the time, Cuyabra Bold for date/health,
    // VecTerminus Medium for the battery number.
    s_time = make_text(GRect(0, -6, 200, 80),
                       fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_ROBOTO_76)),
                       col(s_set.time_color));
    s_date = make_text(GRect(0, 73, 200, 28),
                       fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_CUYBRA_24)),
                       col(s_set.date_color));
    // Health lines sit 3px higher than the first pass: measured margins
    // were 16px above / 9px below, vs the original's scaled 12/11 and the
    // JS build's 13/12.
    s_l1 = make_text(GRect(0, 110, 200, 28),
                     fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_CUYBRA_24)),
                     col(s_set.text_color));
    s_l2 = make_text(GRect(0, 140, 200, 28),
                     fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_CUYBRA_24)),
                     col(s_set.text_color));
    s_l3 = make_text(GRect(0, 170, 200, 28),
                     fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_CUYBRA_24)),
                     col(s_set.text_color));
    s_vec14 = fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_VEC_14));
    s_vec12 = fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_VEC_12));
    s_batt = make_text(GRect(160, 168, 32, 16), s_vec14, col(s_set.icon_color));

    layer_add_child(root, text_layer_get_layer(s_time));
    layer_add_child(root, text_layer_get_layer(s_date));
    layer_add_child(root, text_layer_get_layer(s_l1));
    layer_add_child(root, text_layer_get_layer(s_l2));
    layer_add_child(root, text_layer_get_layer(s_l3));
    layer_add_child(root, text_layer_get_layer(s_batt));

    s_bar = layer_create(GRect(0, 206, 200, 22));
    layer_set_update_proc(s_bar, bar_update);
    layer_add_child(root, s_bar);

    apply_settings();

    s_bt_connected = bluetooth_connection_service_peek();
    bluetooth_connection_service_subscribe(bt_handler);

    // Settings arrive from the phone-side Clay page as an AppMessage.
    app_message_open(app_message_inbox_size_maximum(),
                     app_message_outbox_size_maximum());
    app_message_register_inbox_received(inbox_received);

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