/* w810phone [ВАРИАНТ] — телефон W810 в окне без рамки. Справка: README.md. */
#include "w810i/canvas.h"
#include "w810i/disks.h"
#include "w810i/emulator.h"
#include "w810i/host.h"
#include "w810i/keyboard.h"
#include "w810i/text.h"
#include "w810i/touch.h"
#include <lh/os/app.h>
#include <lh/os/app/backend/system.h>
#include <lh/os/env.h>
#include <lh/os/fs/dir.h>
#include <lh/os/fs/path.h>
#include <lh/os/shared.h>
#include <lh/os/system/fs/path.h>
#include <lh/os/tick.h>
#include <lh/os/window.h>
#include <lh/os/window/backend/system.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WHITE 0xebebebffu
#define GREY 0xccccccffu
#define ORANGE 0xff8a20ffu
#define PI 3.14159265f
#define TICK_MS 10
#define TUNE_MS 30000
#define TUNE_NEAR_KHZ 400 /* дальше — быстрый ход */
#define TUNE_ANSWER_MS 250
#define FILES_WAIT_MS 90000  /* телефон включается и показывает диски */
#define FILES_LEAVE_MS 20000 /* сам просит перезагрузку после отключения */

typedef enum Action { ACT_SAVE, ACT_FILES, ACT_PLAY, ACT_POWER, ACT_TOP, ACT_MINIMIZE, ACT_CLOSE, ACT_DISCARD,
                      ACT_COUNT } Action;
static const Message action_text[ACT_COUNT] = {
    MSG_ACT_SAVE, MSG_ACT_FILES, MSG_ACT_PLAY, MSG_ACT_POWER, MSG_ACT_TOP, MSG_ACT_MINIMIZE, MSG_ACT_CLOSE, MSG_ACT_DISCARD};
/* Диски отдаёт сама прошивка: телефон перезагружается в режим передачи файлов и обратно. */
typedef enum Files { FILES_NONE, FILES_CONNECTING, FILES_OPEN, FILES_FAILED, FILES_WRITING, FILES_BUSY, FILES_LEAVING,
                     FILES_COUNT } Files;
static const Message files_text[FILES_COUNT] = {
    MSG_NONE, MSG_FILES_CONNECTING, MSG_FILES_OPEN, MSG_FILES_FAILED, MSG_FILES_WRITING, MSG_FILES_BUSY, MSG_FILES_LEAVING};

typedef struct App {
    lh_os_app_t app;
    lh_os_window_t window;
    Canvas face, screen, view; /* корпус, экран телефона, готовая картинка окна */
    EmulatorConfig config;
    Emulator *phone;
    Files files;
    uint64_t files_at; /* когда началось ожидание */
    Disks *disks;
    Restart next;
    bool restarting; /* сохраняем память и запускаем телефон заново с next */
    bool leaving;    /* окно закроется, когда телефон отдаст диски */
    bool off_seen;   /* на просьбу телефона уже ответили */
    KeyQueue keys;
    Touch touch;
    int tune; /* частота, к которой ведём приёмник; 0 — не ведём */
    Key tune_key; /* зажатая ради этого кнопка */
    uint64_t tune_at, tune_pressed;
    bool tune_drag; /* шкалу держат мышью */
    uint64_t changed_at; /* когда экран телефона менялся */
    float scale, k; /* точка экрана телефона и пиксель фото в единицах окна */
    int width, height;
    unsigned serial, shown;
    Status status;
    Language language; /* как в телефоне; помним и пока он выключен */
    Key mouse, hover;
    Key held[256]; /* какую кнопку зажала клавиша; +1, 0 — никакую */
    bool top, menu, dirty, fresh;
    bool closing, finished; /* сохраняем перед выходом; сохранять больше нечего */
    Box menu_box;
    int menu_item;
    /* сценарий --do для проверок */
    char *script;
    uint64_t script_at, stats_at;
    unsigned stats_shown, stats_sound;
    int failed;
} App;

static float px(float x) { return (x - CROP_X); }
static Box area(const App *a, float x0, float y0, float x1, float y1)
{
    int x = (int)roundf(px(x0) * a->k), y = (int)roundf((y0 - CROP_Y) * a->k);
    return (Box){x, y, (int)roundf(px(x1) * a->k) - x, (int)roundf((y1 - CROP_Y) * a->k) - y};
}
static Box lcd(const App *a)
{
    return (Box){(int)roundf(px(LCD_X) * a->k), (int)roundf((LCD_Y - CROP_Y) * a->k),
                 (int)roundf(SCREEN_W * a->scale), (int)roundf(SCREEN_H * a->scale)};
}
static Key hit(const App *a, float x, float y) { return key_at(x / a->k + CROP_X, y / a->k + CROP_Y); }

static const char *say(const App *a, Message message) { return message_text(a->language, message); }

/* ---- рисование ---- */
static void outline(App *a, Key key)
{
    const KeyInfo *info = &key_info[key];
    float cx = RING_X, cy = RING_Y, rx = RING_R, ry = RING_R, from = 0, sweep = 2 * PI;
    if (info->x1 && !info->oval) {
        canvas_border(&a->view, area(a, info->x0, info->y0, info->x1, info->y1), 2, ORANGE);
        return;
    }
    if (info->oval) {
        cx = (info->x0 + info->x1) / 2.f; cy = (info->y0 + info->y1) / 2.f;
        rx = (info->x1 - info->x0) / 2.f; ry = (info->y1 - info->y0) / 2.f;
    } else if (key >= KEY_UP && key <= KEY_RIGHT) {
        float middle = key == KEY_RIGHT ? 0 : key == KEY_DOWN ? 0.5f : key == KEY_LEFT ? 1 : 1.5f;
        from = (middle - 0.25f) * PI; sweep = PI / 2;
    } else {
        return;
    }
    canvas_arc(&a->view, px(cx) * a->k, (cy - CROP_Y) * a->k, rx * a->k, ry * a->k, from, sweep, 3, ORANGE);
}
static int menu_row(const App *a) { return a->scale > 24 / 14.f ? (int)(14 * a->scale) : 24; }
static void draw_menu(App *a)
{
    Box box = a->menu_box;
    int row = menu_row(a);
    float size = row * 0.55f;
    canvas_fill(&a->view, box, 0x2b2d31f8);
    canvas_border(&a->view, box, 1, 0x606369ff);
    for (int i = 0; i < ACT_COUNT; i++) {
        Box line = {box.x + 1, box.y + row * i + 1, box.w - 2, row};
        if (i == a->menu_item) { canvas_fill(&a->view, line, 0xc44f00ff); }
        if (i == ACT_TOP && a->top) {
            canvas_fill(&a->view, (Box){line.x + row / 4, line.y + row / 3, row / 3, row / 3}, WHITE);
        }
        text_draw(&a->view, line.x + row * 0.8f, line.y + (row - size * 1.2f) / 2, size, WHITE, say(a, action_text[i]));
    }
}
static void draw_screen(App *a)
{
    Canvas part = canvas_part(&a->view, lcd(a));
    canvas_scale(&a->screen, &part);
}
static bool trouble(const App *a) { return message_is_fatal(a->status.text); }
static void draw(App *a)
{
    memcpy(a->view.pixels, a->face.pixels, (size_t)a->view.stride * a->view.height);
    if (a->serial) { draw_screen(a); }
    for (int i = 0; i < KEY_COUNT; i++) { if (a->keys.down >> i & 1) { outline(a, (Key)i); } }
    /* надписи — на тёмном окошке внизу корпуса; останов важнее подсказки */
    char note[sizeof(a->status.detail) + 200];
    if (a->hover != KEY_NONE && !a->closing && !trouble(a)) {
        const KeyInfo *info = &key_info[a->hover];
        snprintf(note, sizeof(note), "%s", info->label ? info->label : say(a, info->text));
    } else if (a->files && !a->restarting && !trouble(a)) {
        snprintf(note, sizeof(note), "%s", say(a, files_text[a->files]));
    } else {
        snprintf(note, sizeof(note), "%s%s%s", say(a, a->status.text), a->status.detail[0] ? ": " : "", a->status.detail);
    }
    text_draw_box(&a->view, px(805) * a->k, (2530 - CROP_Y) * a->k, 540 * a->k, 6 * a->scale, GREY, note);
    if (a->menu) { draw_menu(a); }
}
static void present(App *a, Box part)
{
    lh_os_window_surface_t surface;
    lh_math_rect_t damage;
    lh_os_window_surface_init(&surface, a->view.pixels, a->view.width, a->view.height, a->view.stride);
    lh_math_rect_init(&damage, part.x, part.y, part.w, part.h);
    lh_os_window_present(&a->window, &surface, &damage);
}

/* ---- меню ---- */
static int clamp(int v, int max) { return v > max ? max : v < 0 ? 0 : v; }
static void open_menu(App *a, float x, float y)
{
    int row = menu_row(a), h = row * ACT_COUNT + 2;
    float w = 0;
    for (int i = 0; i < ACT_COUNT; i++) { w = fmaxf(w, text_width(say(a, action_text[i]), row * 0.55f)); }
    w += row * 1.3f;
    a->menu_box = (Box){clamp((int)x, a->width - (int)w), clamp((int)y, a->height - h), (int)w, h};
    a->menu = a->dirty = true;
    a->menu_item = -1;
}
static int menu_at(const App *a, float x, float y)
{
    Box b = a->menu_box;
    if (x < b.x || y < b.y || x >= b.x + b.w || y >= b.y + b.h) { return -1; }
    return clamp((int)(y - b.y - 1) / menu_row(a), ACT_COUNT - 1);
}
static void click_key(App *a, Key key) { keys_press(&a->keys, key); keys_release(&a->keys, key); }
static bool on_screen(const App *a, float x, float y)
{
    Box b = lcd(a);
    return x >= b.x && y >= b.y && x < b.x + b.w && y < b.y + b.h;
}
static void stop_tuning(App *a)
{
    if (a->tune && a->tune_key != KEY_NONE) { keys_release(&a->keys, a->tune_key); }
    a->tune = 0;
}
static void start_tuning(App *a, int khz)
{
    if (!a->tune) { a->tune_key = KEY_NONE; a->tune_pressed = 0; }
    a->tune = emulator_station_near(a->phone, khz);
    a->tune_at = lh_os_tick_ms64();
}
/* Телефон умеет только шаг в 0,1 МГц и быстрый ход, пока кнопка зажата: смотрим, где он сейчас. */
static void tune_step(App *a, uint64_t now)
{
    int khz = emulator_radio(a->phone), away = a->tune - khz;
    if (!khz || (int64_t)(now - a->tune_at) > TUNE_MS || !touch_is_radio(a->screen.pixels)) { stop_tuning(a); return; }
    Key want = abs(away) < 50 ? KEY_NONE : away > 0 ? KEY_RIGHT : KEY_LEFT;
    bool far = abs(away) > TUNE_NEAR_KHZ;
    if (a->tune_key != KEY_NONE) {
        if (want == a->tune_key && far) { return; }
        keys_release(&a->keys, a->tune_key);
        a->tune_key = KEY_NONE;
        a->tune_pressed = now;
    } else if (!a->keys.count && (int64_t)(now - a->tune_pressed) > TUNE_ANSWER_MS) {
        if (want == KEY_NONE) { if (!a->tune_drag) { stop_tuning(a); } return; }
        if (far) { keys_press(&a->keys, want); a->tune_key = want; } else { click_key(a, want); }
        a->tune_pressed = now;
    }
}
static int tuning_at(const App *a, float x)
{
    int khz;
    touch_radio((int)((x - lcd(a).x) * SCREEN_W / lcd(a).w), SCREEN_H * 3 / 4, &khz);
    return khz;
}
static void touch(App *a, float x, float y)
{
    Box b = lcd(a);
    int row = (int)((y - b.y) * SCREEN_H / b.h), khz;
    if (a->serial && touch_is_radio(a->screen.pixels)) {
        Key key = touch_radio((int)((x - b.x) * SCREEN_W / b.w), row, &khz);
        if (khz) { start_tuning(a, khz); a->tune_drag = true; return; }
        if (key != KEY_NONE) { a->mouse = key; keys_press(&a->keys, key); return; } /* держат стрелку — держим кнопку */
        if (row < SCREEN_H * 7 / 8) { return; }
    }
    if (!a->serial || a->keys.count) { return; } /* прошлые нажатия ещё не дошли */
    click_key(a, touch_start(&a->touch, a->screen.pixels, (int)((x - b.x) * SCREEN_W / b.w), (int)((y - b.y) * SCREEN_H / b.h), lh_os_tick_ms64()));
}
static void finish(App *a) { a->finished = true; lh_os_app_quit(&a->app); }
/* Память сломавшегося или ещё не включившегося телефона не сохраняем. */
static bool worth_saving(App *a) { return !a->finished && a->phone && a->serial && !trouble(a) && emulator_alive(a->phone); }
static void set_status(App *a, Message text)
{
    a->status = (Status){.text = text};
    draw(a);
    present(a, (Box){0, 0, a->width, a->height});
}
static void start_phone(App *a, const Restart *start)
{
    a->config.start = *start;
    a->phone = emulator_start(&a->config);
    a->serial = 0;
    a->files = start->files ? FILES_CONNECTING : FILES_NONE;
    a->files_at = lh_os_tick_ms64();
    a->off_seen = a->restarting = false;
    a->dirty = true;
}
static void restart_now(App *a)
{
    set_status(a, MSG_STARTING);
    disks_free(a->disks);
    a->disks = NULL;
    emulator_stop(a->phone);
    a->tune = 0;
    keys_release_all(&a->keys);
    start_phone(a, &a->next);
}
/* Память телефона переживает перезагрузку: сначала сохраняем её. */
static void restart_phone(App *a, const Restart *next)
{
    a->next = *next;
    a->next.unplugged = a->files != FILES_NONE && !next->files; /* иначе телефон снова начнёт передачу */
    if (!worth_saving(a)) { restart_now(a); return; }
    a->restarting = true;
    emulator_save(a->phone);
}
static void close_files(App *a)
{
    if (a->files == FILES_WRITING || a->files == FILES_LEAVING) { return; }
    if (trouble(a) || !emulator_alive(a->phone)) { restart_phone(a, &(Restart){0}); return; }
    a->files = FILES_WRITING;
    if (a->disks) { disks_close(a->disks); }
    a->dirty = true;
}
static void toggle_files(App *a)
{
    if (a->files) { close_files(a); }
    else if (!a->closing && !a->restarting) { restart_phone(a, &restart_for_files); }
}
/* Подключение дисков, пока телефон отдаёт их компьютеру. */
static void files_step(App *a, uint64_t now)
{
    Files old = a->files;
    DisksState state = a->disks ? disks_state(a->disks) : DISKS_CLOSED;
    int port = emulator_usb_port(a->phone);
    if (old == FILES_CONNECTING || old == FILES_FAILED) {
        if (!a->disks && port >= 0 && old == FILES_CONNECTING) {
            Host host = {.work = a->config.work, .distro = a->config.distro};
            a->disks = disks_open(&host, a->config.variant, port, a->config.card_mb > 0);
        } else if (a->disks && state == DISKS_READY) {
            a->files = FILES_OPEN;
        } else if (state == DISKS_FAILED || now - a->files_at > FILES_WAIT_MS || trouble(a)) {
            a->files = FILES_FAILED;
        }
    } else if (old == FILES_WRITING) {
        if (state == DISKS_BUSY) { a->files = FILES_BUSY; a->leaving = false; }
        if (state == DISKS_CLOSED || state == DISKS_FAILED) {
            disks_free(a->disks);
            a->disks = NULL;
            emulator_unplug(a->phone); /* телефон это заметит и попросит перезагрузку */
            a->files = FILES_LEAVING;
            a->files_at = now;
        }
    } else if (old == FILES_LEAVING && now - a->files_at > FILES_LEAVE_MS && !a->restarting) {
        restart_phone(a, &(Restart){0});
    }
    if (a->files != old) { a->dirty = true; }
}
static void act(App *a, int action)
{
    a->menu = false;
    a->dirty = true;
    switch (action) {
    case ACT_SAVE: if (!a->files && !a->restarting) { emulator_save(a->phone); } break;
    case ACT_FILES: toggle_files(a); break;
    case ACT_PLAY: click_key(a, KEY_PLAY_PAUSE); break;
    case ACT_POWER: click_key(a, KEY_POWER); break;
    case ACT_TOP: a->top = !a->top; lh_os_window_set_topmost(&a->window, a->top); break;
    case ACT_MINIMIZE: lh_os_window_minimize(&a->window); break;
    case ACT_CLOSE:
        if (a->closing) { break; }
        if (a->files && !trouble(a) && emulator_alive(a->phone)) { /* сначала дописать файлы и отключить кабель */
            a->leaving = true;
            close_files(a);
            break;
        }
        if (!worth_saving(a)) { finish(a); break; }
        a->closing = true;
        emulator_save(a->phone);
        break;
    case ACT_DISCARD: finish(a); break;
    default: break;
    }
}

/* ---- ввод ---- */
static void on_input(lh_self_ptr context, const lh_input_event_ptr e)
{
    App *a = context;
    float x = lh_input_event_get_x(e) / (float)LH_INPUT_COORD_ONE, y = lh_input_event_get_y(e) / (float)LH_INPUT_COORD_ONE;
    lh_input_button_t button = lh_input_event_get_button(e);
    unsigned code = lh_input_event_get_scancode(e) % 256;
    switch (lh_input_event_get_kind(e)) {
    case lh_input_kind_pointer_leave: a->hover = KEY_NONE; a->menu_item = -1; a->dirty = true; break;
    case lh_input_kind_focus_out:
        keys_release_all(&a->keys);
        memset(a->held, 0, sizeof(a->held));
        a->mouse = KEY_NONE;
        a->tune = 0;
        a->tune_drag = false;
        a->menu = false;
        a->dirty = true;
        break;
    case lh_input_kind_key_down: {
        if (lh_input_event_is_repeat(e)) { break; }
        if (a->menu) {
            if (lh_input_event_get_key(e) == lh_key_escape) { act(a, -1); }
            break;
        }
        Key key = key_from_keyboard(e);
        if (key == KEY_NONE) { break; }
        a->held[code] = key + 1;
        a->touch.active = false;
        stop_tuning(a);
        keys_press(&a->keys, key);
        break;
    }
    case lh_input_kind_key_up: /* отпускаем то, что нажали: Shift мог измениться раньше */
        if (a->held[code]) {
            keys_release(&a->keys, a->held[code] - 1);
            a->held[code] = 0;
        }
        break;
    case lh_input_kind_pointer_down:
        if (a->menu) {
            act(a, button == lh_input_button_primary ? menu_at(a, x, y) : -1);
        } else if (button == lh_input_button_secondary) {
            open_menu(a, x, y);
        } else if (button == lh_input_button_primary) {
            a->mouse = hit(a, x, y);
            a->touch.active = false;
            stop_tuning(a);
            if (a->files && on_screen(a, x, y)) { close_files(a); break; }
            if (on_screen(a, x, y)) { touch(a, x, y); break; }
            if (a->mouse != KEY_NONE) { keys_press(&a->keys, a->mouse); break; }
            lh_os_window_start_move(&a->window); /* за корпус окно двигает сама система */
        }
        break;
    case lh_input_kind_pointer_cancel:
    case lh_input_kind_pointer_up:
        if (button != lh_input_button_primary && lh_input_event_get_kind(e) == lh_input_kind_pointer_up) { break; }
        a->tune_drag = false;
        if (a->mouse != KEY_NONE) { keys_release(&a->keys, a->mouse); a->mouse = KEY_NONE; }
        break;
    case lh_input_kind_pointer_move: {
        int item = a->menu ? menu_at(a, x, y) : -1;
        Key key = a->menu ? KEY_NONE : hit(a, x, y);
        if (item != a->menu_item || key != a->hover) { a->dirty = true; }
        a->menu_item = item;
        a->hover = key;
        if (a->tune && a->tune_drag) { start_tuning(a, tuning_at(a, x)); }
        break;
    }
    case lh_input_kind_wheel:
        if (!a->menu && a->keys.count < 6 && lh_input_event_get_dy(e)) { /* быстрый прокрут не копит очередь */
            bool up = lh_input_event_get_dy(e) > 0, radio = a->serial && touch_is_radio(a->screen.pixels);
            stop_tuning(a);
            click_key(a, radio ? up ? KEY_RIGHT : KEY_LEFT : up ? KEY_UP : KEY_DOWN);
        }
        break;
    default: break;
    }
}
/* Alt+F4 и панель задач — то же, что «Закрыть»: сначала сохраняем. */
static lh_bool_t on_close_request(lh_os_window_t *window, lh_ptr context)
{
    (void)window;
    App *a = context;
    act(a, ACT_CLOSE);
    return a->finished;
}
static void on_close(lh_os_window_t *window, lh_os_window_close_reason_t reason, lh_ptr context)
{
    (void)window; (void)reason;
    lh_os_app_quit(&((App *)context)->app);
}

/* ---- сценарий --do: wait:мс tap:кнопка click:кнопка touch:x,y menu:номер shot:файл stats status ---- */
static void click(App *a, float x, float y)
{
    static const lh_input_kind_t kinds[] = {lh_input_kind_pointer_down, lh_input_kind_pointer_up};
    for (int i = 0; i < 2; i++) {
        lh_input_event_t e;
        lh_input_event_init_pointer(&e, kinds[i], lh_input_device_kind_mouse, 0, lh_input_button_primary,
                                    lh_input_coord_from_int((int)x), lh_input_coord_from_int((int)y), lh_os_tick_ms());
        lh_os_window_on_native_input(&a->window, &e);
    }
}
static void shot(App *a, const char *path)
{
    draw(a);
    if (!canvas_save(&a->view, path)) { fprintf(stderr, "снимок не записан: %s\n", path); a->failed = 1; }
    a->dirty = true;
}
static void run_script(App *a, uint64_t now)
{
    while (a->script && now >= a->script_at) {
        char *step = a->script, *next = strchr(step, ' ');
        if (next) { *next++ = 0; }
        a->script = next;
        char *arg = strchr(step, ':');
        if (arg) { *arg++ = 0; } else { arg = ""; }
        Key key = key_by_name(arg);
        if (!strcmp(step, "wait")) { a->script_at = now + atoi(arg); }
        else if (!strcmp(step, "tap") && key != KEY_NONE) { click_key(a, key); }
        else if (!strcmp(step, "click") && key != KEY_NONE) {
            float x, y;
            key_center(key, &x, &y);
            click(a, px(x) * a->k, (y - CROP_Y) * a->k);
        } else if (!strcmp(step, "touch")) {
            char *comma = strchr(arg, ',');
            Box b = lcd(a);
            click(a, b.x + (atoi(arg) + 0.5f) * a->scale, b.y + ((comma ? atoi(comma + 1) : 0) + 0.5f) * a->scale);
        } else if (!strcmp(step, "menu")) {
            open_menu(a, a->width / 3.f, a->height / 3.f);
            if (*arg) { click(a, a->menu_box.x + 5, a->menu_box.y + menu_row(a) * (atoi(arg) + 0.5f)); }
        } else if (!strcmp(step, "shot")) { shot(a, arg); }
        else if (!strcmp(step, "stats")) {
            unsigned packets = 0, loud = 0, gaps = 0;
            emulator_sound_stats(a->phone, &packets, &loud, &gaps);
            float seconds = (now - a->stats_at) / 1000.f;
            printf("stats radio=%d fps=%.1f sound=%u/%u (%.1f/s) gaps=%u status=[%s]\n", emulator_radio(a->phone), (a->shown - a->stats_shown) / seconds, packets, loud,
                   (packets - a->stats_sound) / seconds, gaps, say(a, a->files ? files_text[a->files] : a->status.text));
            a->stats_sound = packets;
            fflush(stdout);
            a->stats_at = now;
            a->stats_shown = a->shown;
        } else { fprintf(stderr, "непонятный шаг: %s:%s\n", step, arg); a->failed = 1; }
        if (!a->script && !a->closing) { finish(a); } /* проверки память не сохраняют */
    }
}

/* ---- шаг окна ---- */
static void show(App *a)
{
    if (a->dirty || (a->fresh && a->menu)) { /* меню может закрывать экран */
        draw(a);
        present(a, (Box){0, 0, a->width, a->height});
    } else if (a->fresh) {
        draw_screen(a);
        present(a, lcd(a));
    }
    a->dirty = a->fresh = false;
}
static void on_tick(lh_os_window_t *window, lh_ptr context)
{
    (void)window;
    App *a = context;
    static uint32_t pixels[SCREEN_W * SCREEN_H];
    uint64_t now = lh_os_tick_ms64();
    run_script(a, now);
    while (keys_step(&a->keys, now)) {
        emulator_keys(a->phone, a->keys.down);
        a->dirty = true;
    }
    if (emulator_frame(a->phone, pixels, &a->serial)) {
        for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
            uint8_t *p = a->screen.pixels + i * 4;
            p[0] = pixels[i] >> 16; p[1] = pixels[i] >> 8; p[2] = pixels[i]; p[3] = 255;
        }
        a->shown++;
        a->fresh = true;
        a->changed_at = now;
    }
    if (a->touch.active && !a->keys.count && !a->keys.down) {
        click_key(a, touch_step(&a->touch, a->screen.pixels, now - a->changed_at > 60, now));
    }
    if (a->tune) { tune_step(a, now); }
    if (a->closing) { /* не сохранилось — окно остаётся, причина внизу корпуса */
        SaveState state = emulator_save_state(a->phone);
        if (state == SAVE_DONE) { finish(a); }
        if (state == SAVE_FAILED) { a->closing = false; }
    }
    if (a->restarting && !a->closing) {
        SaveState state = emulator_save_state(a->phone);
        if (state == SAVE_DONE) { restart_now(a); return; }
        if (state == SAVE_FAILED) { a->restarting = false; a->files = FILES_NONE; }
    }
    Restart next;
    if (!a->restarting && !a->closing && emulator_restart(a->phone, &next)) {
        if (a->leaving) { a->closing = true; emulator_save(a->phone); } else { restart_phone(a, &next); }
    }
    if (a->files && !a->restarting && !a->closing) { files_step(a, now); }
    if (!a->off_seen && emulator_powered_off(a->phone)) { a->off_seen = true; act(a, ACT_CLOSE); }
    Status status;
    emulator_status(a->phone, &status);
    if (status.text != a->status.text || strcmp(status.detail, a->status.detail)) { a->status = status; a->dirty = true; }
    char code[3];
    Language language = emulator_language(a->phone, code) ? language_by_code(code) : a->language;
    if (language != a->language) { a->language = language; a->menu = false; a->dirty = true; }
    show(a);
}

/* ---- запуск ---- */
/* Папка программы с «/» на конце или пустая строка. */
static void program_dir(char *out, size_t size)
{
    lh_os_shared_t self;
    lh_str_t text;
    lh_os_shared_init(&self);
    lh_str_init(&text);
    const char *path = lh_os_shared_bind_executable(&self) ? lh_os_fs_path_to_cstr(lh_os_shared_get_path(&self), &text) : NULL;
    snprintf(out, size, "%s", path ? path : "");
    size_t n = strlen(out);
    while (n && out[n - 1] != '/' && out[n - 1] != '\\') { n--; }
    out[n] = 0;
    lh_str_deinit(&text);
    lh_os_shared_deinit(&self);
}
/* Журнал — в папке настроек пользователя: %APPDATA% или ~/.local/share. */
static void log_path(char *out, size_t size, const char *variant)
{
    const char *base = lh_os_env_get("APPDATA"), *home = lh_os_env_get("HOME");
    char dir[900];
    snprintf(dir, sizeof(dir), "%s/w810/phone", base ? base : home ? home : ".");
    if (!base && home) { snprintf(dir, sizeof(dir), "%s/.local/share/w810/phone", home); }
    lh_fs_path_t path;
    lh_str_view_t text;
    lh_fs_path_init(&path);
    lh_str_view_init(&text, dir);
    lh_fs_path_set(&path, text, lh_os_system_fs_path_style_native());
    lh_os_fs_dir_create_tree(&path);
    lh_fs_path_deinit(&path);
    snprintf(out, size, "%s/phone-%s.log", dir, variant);
}
static bool setup(App *a, float scale)
{
    static const float scales[] = {2, 1.5f, 1};
    lh_os_app_backend_t app;
    lh_os_window_backend_t window;
    lh_math_rect_t room;
    lh_os_app_init(&a->app);
    lh_os_window_init(&a->window);
    lh_os_app_backend_system_init(&app);
    lh_os_window_backend_system_init(&window);
    lh_os_app_install_backend(&a->app, &app, NULL);
    lh_os_app_install_window_backend(&a->app, &window, NULL);
    int height = lh_os_app_try_get_work_area(&a->app, &room) ? (int)lh_math_rect_get_height(&room) : 1040;
    for (int i = 0; !scale && i < 3; i++) {
        if (CROP_H * SCREEN_W * scales[i] / LCD_W <= height || i == 2) { scale = scales[i]; }
    }
    a->scale = scale;
    a->k = SCREEN_W * scale / LCD_W;
    a->width = (int)roundf(CROP_W * a->k);
    a->height = (int)roundf(CROP_H * a->k);

    char base[900], path[1024];
    Canvas photo, icon;
    program_dir(base, sizeof(base));
    snprintf(path, sizeof(path), "%sassets/font.png", base);
    if (!text_init(path)) { fprintf(stderr, "нет файла %s\n", path); return false; }
    snprintf(path, sizeof(path), "%sassets/face.png", base);
    if (!canvas_load(&photo, path)) { fprintf(stderr, "нет файла %s\n", path); return false; }
    a->face = canvas_new(a->width, a->height);
    a->view = canvas_new(a->width, a->height);
    a->screen = canvas_new(SCREEN_W, SCREEN_H);
    canvas_scale(&photo, &a->face); /* один раз: дальше корпус только копируется */
    canvas_free(&photo);

    lh_os_window_set_frame_v(&a->window, lh_os_window_frame_own);
    lh_os_window_set_translucent_v(&a->window, lh_bool_true); /* щелчки мимо корпуса уходят дальше */
    lh_os_window_set_placement_v(&a->window, lh_os_window_placement_center);
    lh_os_window_set_on_input(&a->window, on_input, a);
    lh_os_window_set_on_close(&a->window, on_close, a);
    lh_os_window_set_on_close_request(&a->window, on_close_request, a);
    if (!lh_os_window_open(&a->app, &a->window, "W810i", a->width, a->height)) {
        fprintf(stderr, "не удалось открыть окно\n");
        return false;
    }
    snprintf(path, sizeof(path), "%sassets/icon.png", base);
    if (canvas_load(&icon, path)) {
        lh_os_window_surface_t surface;
        lh_os_window_surface_init(&surface, icon.pixels, icon.width, icon.height, icon.stride);
        lh_os_window_set_icon(&a->window, &surface);
        canvas_free(&icon);
    }
    return true;
}
static int usage(void)
{
    fprintf(stderr, "w810phone [ВАРИАНТ] [--scale N] [--shift 2..6] [--card МБ] [--mute]\n"
                    "          [--work ПАПКА] [--distro WSL] [--qemu ИМЯ] [--bootrom ФАЙЛ] [--log ФАЙЛ] [--do \"ШАГИ\"]\n");
    return 2;
}
static bool safe_name(const char *s) { return *s && s[0] != '-' && !s[strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")]; }

int main(int argc, char **argv)
{
    Host host = host_default();
    EmulatorConfig c = {.variant = "desk", .work = host.work, .distro = host.distro,
                        .qemu = "qemu-ea031", .shift = 3, .card_mb = 512};
    App *a = calloc(1, sizeof(*a));
    float scale = 0;
    char *script = NULL;
    for (int i = 1; i < argc; i++) {
        const char *o = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(o, "--mute")) { c.mute = true; continue; }
        if (o[0] != '-') { c.variant = o; continue; }
        if (!v) { return usage(); }
        i++;
        if (!strcmp(o, "--scale")) { scale = (float)atof(v); }
        else if (!strcmp(o, "--shift")) { c.shift = atoi(v); }
        else if (!strcmp(o, "--card")) { c.card_mb = atoi(v); }
        else if (!strcmp(o, "--work")) { c.work = v; }
        else if (!strcmp(o, "--distro")) { c.distro = v; }
        else if (!strcmp(o, "--qemu")) { c.qemu = v; }
        else if (!strcmp(o, "--log")) { c.log = v; }
        else if (!strcmp(o, "--bootrom")) { c.bootrom = v; }
        else if (!strcmp(o, "--do")) { a->script = script = strdup(v); }
        else { return usage(); }
    }
    if (!safe_name(c.variant) || c.shift < 2 || c.shift > 6 || (c.card_mb && (c.card_mb < 16 || c.card_mb > 2048)) || (scale && (scale < 1 || scale > 4))) { return usage(); }
    char log[1024];
    if (!c.log) {
        log_path(log, sizeof(log), c.variant);
        c.log = log;
    }
    if (!setup(a, scale)) { return 1; }
    a->config = c;
    start_phone(a, &(Restart){0});
    a->mouse = a->hover = KEY_NONE;
    a->stats_at = lh_os_tick_ms64();
    on_tick(&a->window, a);
    lh_os_window_set_on_tick(&a->window, on_tick, a, TICK_MS);
    lh_os_app_run(&a->app);
    lh_os_window_deinit(&a->window); /* окно исчезает сразу, телефон выключается следом */
    disks_free(a->disks);
    emulator_stop(a->phone);
    int code = a->failed;
    lh_os_app_deinit(&a->app);
    text_free();
    canvas_free(&a->face);
    canvas_free(&a->view);
    canvas_free(&a->screen);
    free(script);
    free(a);
    return code;
}
