/* w810phone [ВАРИАНТ] — телефон W810 в окне без рамки. Справка: README.md. */
#include "w810i/emulator.h"
#include "w810i/text.h"
#include <SDL3/SDL_main.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const SDL_Color WHITE = {235, 235, 235, 255}, GREY = {204, 204, 204, 255};
#define ORANGE 0xff, 0x8a, 0x20, 0xff

typedef enum Action { ACT_SAVE, ACT_PLAY, ACT_POWER, ACT_TOP, ACT_MINIMIZE, ACT_CLOSE, ACT_COUNT } Action;
static const char *const action_text[ACT_COUNT] = {
    "Сохранить", "Пуск / пауза", "Кнопка питания", "Поверх всех окон", "Свернуть", "Закрыть (без сохранения)"};

typedef struct App {
    SDL_Window *window;
    SDL_Renderer *renderer;
    SDL_Texture *face, *screen;
    Emulator *phone;
    KeyQueue keys;
    float scale, k; /* точка экрана телефона и пиксель фото в единицах окна */
    int width, height;
    unsigned serial, shown;
    char status[256];
    Key mouse, hover;
    Key held[SDL_SCANCODE_COUNT]; /* какую кнопку зажала клавиша; +1, 0 — никакую */
    bool dragging, native_drag, top, menu, dirty, running;
    float drag_x, drag_y;
    SDL_FRect menu_box;
    int menu_item;
    /* сценарий --do для проверок */
    char *script;
    uint64_t script_at, stats_at;
    unsigned stats_shown, stats_sound;
    int failed;
} App;

static float px(float x) { return (x - CROP_X); }
static SDL_FRect area(const App *a, float x0, float y0, float x1, float y1)
{
    return (SDL_FRect){(x0 - CROP_X) * a->k, (y0 - CROP_Y) * a->k, (x1 - x0) * a->k, (y1 - y0) * a->k};
}
static Key hit(const App *a, float x, float y) { return key_at(x / a->k + CROP_X, y / a->k + CROP_Y); }

/* ---- рисование ---- */
static void outline(const App *a, Key key)
{
    const KeyInfo *info = &key_info[key];
    SDL_FPoint p[49];
    float cx = RING_X, cy = RING_Y, rx = RING_R, ry = RING_R, from = 0, sweep = 2 * SDL_PI_F;
    if (info->x1 && !info->oval) {
        SDL_FRect box = area(a, info->x0, info->y0, info->x1, info->y1);
        for (int i = 0; i < 2; i++) {
            SDL_RenderRect(a->renderer, &box);
            box = (SDL_FRect){box.x + 1, box.y + 1, box.w - 2, box.h - 2};
        }
        return;
    }
    if (info->oval) {
        cx = (info->x0 + info->x1) / 2.f; cy = (info->y0 + info->y1) / 2.f;
        rx = (info->x1 - info->x0) / 2.f; ry = (info->y1 - info->y0) / 2.f;
    } else if (key >= KEY_UP && key <= KEY_RIGHT) {
        float middle = key == KEY_RIGHT ? 0 : key == KEY_DOWN ? 0.5f : key == KEY_LEFT ? 1 : 1.5f;
        from = (middle - 0.25f) * SDL_PI_F; sweep = SDL_PI_F / 2;
    } else {
        return;
    }
    for (int width = 0; width < 3; width++) {
        for (int i = 0; i < 49; i++) {
            float t = from + sweep * i / 48;
            p[i].x = px(cx + rx * SDL_cosf(t)) * a->k - width * SDL_cosf(t);
            p[i].y = (cy + ry * SDL_sinf(t) - CROP_Y) * a->k - width * SDL_sinf(t);
        }
        SDL_RenderLines(a->renderer, p, 49);
    }
}
static float menu_row(const App *a) { return SDL_max(24, 14 * a->scale); }
static void draw_menu(const App *a)
{
    float row = menu_row(a), size = row * 0.55f;
    SDL_SetRenderDrawColor(a->renderer, 0x2b, 0x2d, 0x31, 0xf8);
    SDL_RenderFillRect(a->renderer, &a->menu_box);
    SDL_SetRenderDrawColor(a->renderer, 0x60, 0x63, 0x69, 0xff);
    SDL_RenderRect(a->renderer, &a->menu_box);
    for (int i = 0; i < ACT_COUNT; i++) {
        SDL_FRect line = {a->menu_box.x + 1, a->menu_box.y + row * i + 1, a->menu_box.w - 2, row - 1};
        if (i == a->menu_item) {
            SDL_SetRenderDrawColor(a->renderer, 0xc4, 0x4f, 0x00, 0xff);
            SDL_RenderFillRect(a->renderer, &line);
        }
        if (i == ACT_TOP && a->top) {
            SDL_FRect mark = {line.x + row * 0.25f, line.y + row * 0.35f, row * 0.3f, row * 0.3f};
            SDL_SetRenderDrawColor(a->renderer, WHITE.r, WHITE.g, WHITE.b, 255);
            SDL_RenderFillRect(a->renderer, &mark);
        }
        text_draw(a->renderer, line.x + row * 0.8f, line.y + (row - size * 1.2f) / 2, size, WHITE, action_text[i]);
    }
}
static void draw(App *a)
{
    SDL_SetRenderDrawColor(a->renderer, 0, 0, 0, 0);
    SDL_RenderClear(a->renderer);
    SDL_RenderTexture(a->renderer, a->face, NULL, &(SDL_FRect){0, 0, a->width, a->height});
    if (a->serial) {
        SDL_FRect lcd = {SDL_roundf(px(LCD_X) * a->k), SDL_roundf((LCD_Y - CROP_Y) * a->k),
                         SCREEN_W * a->scale, SCREEN_H * a->scale};
        SDL_RenderTexture(a->renderer, a->screen, NULL, &lcd);
    }
    SDL_SetRenderDrawColor(a->renderer, ORANGE);
    for (int i = 0; i < KEY_COUNT; i++) { if (a->keys.down >> i & 1) { outline(a, (Key)i); } }
    /* надписи — на тёмном окошке внизу корпуса; останов важнее подсказки */
    bool trouble = !strncmp(a->status, "ОСТ", strlen("ОСТ")) || !strncmp(a->status, "ош", strlen("ош"));
    const char *note = a->hover != KEY_NONE && !trouble ? key_info[a->hover].label : a->status;
    text_draw_box(a->renderer, px(805) * a->k, (2530 - CROP_Y) * a->k, 540 * a->k, 6 * a->scale, GREY, note);
    if (a->menu) { draw_menu(a); }
}

/* ---- меню ---- */
static void open_menu(App *a, float x, float y)
{
    float row = menu_row(a), w = 0;
    for (int i = 0; i < ACT_COUNT; i++) { w = SDL_max(w, text_width(action_text[i], row * 0.55f)); }
    w += row * 1.3f;
    a->menu_box = (SDL_FRect){SDL_clamp(x, 0, a->width - w), SDL_clamp(y, 0, a->height - row * ACT_COUNT - 2),
                              w, row * ACT_COUNT + 2};
    a->menu = a->dirty = true;
    a->menu_item = -1;
}
static int menu_at(const App *a, float x, float y)
{
    if (!SDL_PointInRectFloat(&(SDL_FPoint){x, y}, &a->menu_box)) { return -1; }
    return SDL_min((int)((y - a->menu_box.y) / menu_row(a)), ACT_COUNT - 1);
}
static void click_key(App *a, Key key) { keys_press(&a->keys, key); keys_release(&a->keys, key); }
static void act(App *a, int action)
{
    a->menu = false;
    a->dirty = true;
    switch (action) {
    case ACT_SAVE: emulator_save(a->phone); break;
    case ACT_PLAY: click_key(a, KEY_PLAY_PAUSE); break;
    case ACT_POWER: click_key(a, KEY_POWER); break;
    case ACT_TOP: a->top = !a->top; SDL_SetWindowAlwaysOnTop(a->window, a->top); break;
    case ACT_MINIMIZE: SDL_MinimizeWindow(a->window); break;
    case ACT_CLOSE: a->running = false; break;
    default: break;
    }
}

/* ---- ввод ---- */
static Key key_from_keyboard(const SDL_KeyboardEvent *e)
{
    bool shift = e->mod & SDL_KMOD_SHIFT;
    switch (e->scancode) { /* цифровой блок не зависит от NumLock */
    case SDL_SCANCODE_KP_ENTER: return KEY_SELECT;
    case SDL_SCANCODE_KP_MULTIPLY: return KEY_STAR;
    case SDL_SCANCODE_KP_PLUS: return KEY_VOLUME_UP;
    case SDL_SCANCODE_KP_MINUS: return KEY_VOLUME_DOWN;
    case SDL_SCANCODE_KP_0: return KEY_0;
    case SDL_SCANCODE_8: if (shift) { return KEY_STAR; } break;
    case SDL_SCANCODE_3: if (shift) { return KEY_HASH; } break;
    default: break;
    }
    static const Key digits[] = {KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9};
    if (e->scancode >= SDL_SCANCODE_KP_1 && e->scancode <= SDL_SCANCODE_KP_9) {
        return digits[e->scancode - SDL_SCANCODE_KP_1];
    }
    if (e->scancode >= SDL_SCANCODE_1 && e->scancode <= SDL_SCANCODE_9) { return digits[e->scancode - SDL_SCANCODE_1]; }
    switch (e->scancode) { /* по месту клавиши: русская раскладка не мешает */
    case SDL_SCANCODE_0: return KEY_0;
    case SDL_SCANCODE_UP: return KEY_UP;
    case SDL_SCANCODE_DOWN: return KEY_DOWN;
    case SDL_SCANCODE_LEFT: return KEY_LEFT;
    case SDL_SCANCODE_RIGHT: return KEY_RIGHT;
    case SDL_SCANCODE_RETURN: return KEY_SELECT;
    case SDL_SCANCODE_F1: return KEY_SOFT_LEFT;
    case SDL_SCANCODE_F2: return KEY_SOFT_RIGHT;
    case SDL_SCANCODE_ESCAPE: return KEY_BACK;
    case SDL_SCANCODE_BACKSPACE: return KEY_CLEAR;
    case SDL_SCANCODE_W: return KEY_WALKMAN;
    case SDL_SCANCODE_A: return KEY_ACTIVITY;
    case SDL_SCANCODE_P: return KEY_PLAY_PAUSE;
    case SDL_SCANCODE_EQUALS: return KEY_VOLUME_UP;
    case SDL_SCANCODE_MINUS: return KEY_VOLUME_DOWN;
    case SDL_SCANCODE_END: return KEY_POWER;
    default: return KEY_NONE;
    }
}
static SDL_HitTestResult SDLCALL drag_area(SDL_Window *w, const SDL_Point *p, void *opaque)
{
    (void)w;
    const App *a = opaque;
    return !a->menu && hit(a, p->x, p->y) == KEY_NONE ? SDL_HITTEST_DRAGGABLE : SDL_HITTEST_NORMAL;
}
static void on_event(App *a, const SDL_Event *e)
{
    switch (e->type) {
    case SDL_EVENT_QUIT: case SDL_EVENT_WINDOW_CLOSE_REQUESTED: a->running = false; break;
    case SDL_EVENT_WINDOW_EXPOSED: case SDL_EVENT_WINDOW_RESTORED: a->dirty = true; break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE: a->hover = KEY_NONE; a->dirty = true; break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        keys_release_all(&a->keys);
        SDL_zeroa(a->held);
        a->mouse = KEY_NONE;
        a->dragging = a->menu = false;
        a->dirty = true;
        break;
    case SDL_EVENT_KEY_DOWN: {
        if (e->key.repeat) { break; }
        if (a->menu) {
            if (e->key.scancode == SDL_SCANCODE_ESCAPE) { act(a, -1); }
            break;
        }
        Key key = key_from_keyboard(&e->key);
        if (key == KEY_NONE) { break; }
        a->held[e->key.scancode] = key + 1;
        keys_press(&a->keys, key);
        break;
    }
    case SDL_EVENT_KEY_UP: /* отпускаем то, что нажали: Shift мог измениться раньше */
        if (a->held[e->key.scancode]) {
            keys_release(&a->keys, a->held[e->key.scancode] - 1);
            a->held[e->key.scancode] = 0;
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (a->menu) {
            act(a, e->button.button == SDL_BUTTON_LEFT ? menu_at(a, e->button.x, e->button.y) : -1);
        } else if (e->button.button == SDL_BUTTON_RIGHT) {
            open_menu(a, e->button.x, e->button.y);
        } else if (e->button.button == SDL_BUTTON_LEFT) {
            a->mouse = hit(a, e->button.x, e->button.y);
            if (a->mouse != KEY_NONE) { keys_press(&a->keys, a->mouse); break; }
            a->dragging = !a->native_drag;
            a->drag_x = e->button.x;
            a->drag_y = e->button.y;
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e->button.button != SDL_BUTTON_LEFT) { break; }
        a->dragging = false;
        if (a->mouse != KEY_NONE) { keys_release(&a->keys, a->mouse); a->mouse = KEY_NONE; }
        break;
    case SDL_EVENT_MOUSE_MOTION: {
        if (a->dragging) {
            float x, y;
            SDL_GetGlobalMouseState(&x, &y);
            SDL_SetWindowPosition(a->window, (int)(x - a->drag_x), (int)(y - a->drag_y));
            break;
        }
        int item = a->menu ? menu_at(a, e->motion.x, e->motion.y) : -1;
        Key key = a->menu ? KEY_NONE : hit(a, e->motion.x, e->motion.y);
        if (item != a->menu_item || key != a->hover) { a->dirty = true; }
        a->menu_item = item;
        a->hover = key;
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        if (!a->menu && a->keys.count < 6 && e->wheel.y != 0) { /* быстрый прокрут не копит очередь */
            click_key(a, e->wheel.y > 0 ? KEY_UP : KEY_DOWN);
        }
        break;
    default: break;
    }
}

/* ---- сценарий --do: wait:мс tap:кнопка click:кнопка menu:номер shot:файл stats status ---- */
static void push_button(App *a, float x, float y, int button)
{
    SDL_Event e = {0};
    e.button.windowID = SDL_GetWindowID(a->window);
    e.button.button = button;
    e.button.x = x;
    e.button.y = y;
    e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    SDL_PushEvent(&e);
    e.type = SDL_EVENT_MOUSE_BUTTON_UP;
    SDL_PushEvent(&e);
}
static void shot(App *a, const char *path)
{
    draw(a);
    SDL_Surface *s = SDL_RenderReadPixels(a->renderer, NULL);
    if (!s || !SDL_SavePNG(s, path)) { fprintf(stderr, "снимок: %s\n", SDL_GetError()); a->failed = 1; }
    SDL_DestroySurface(s);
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
        if (!strcmp(step, "wait")) { a->script_at = now + SDL_atoi(arg); }
        else if (!strcmp(step, "tap") && key != KEY_NONE) { click_key(a, key); }
        else if (!strcmp(step, "click") && key != KEY_NONE) {
            float x, y;
            key_center(key, &x, &y);
            push_button(a, px(x) * a->k, (y - CROP_Y) * a->k, SDL_BUTTON_LEFT);
        } else if (!strcmp(step, "menu")) {
            open_menu(a, a->width / 3.f, a->height / 3.f);
            if (*arg) {
                float row = menu_row(a);
                push_button(a, a->menu_box.x + 5, a->menu_box.y + row * (SDL_atoi(arg) + 0.5f), SDL_BUTTON_LEFT);
            }
        } else if (!strcmp(step, "shot")) { shot(a, arg); }
        else if (!strcmp(step, "stats")) {
            unsigned packets, loud, gaps;
            emulator_sound_stats(a->phone, &packets, &loud, &gaps);
            float seconds = (now - a->stats_at) / 1000.f;
            printf("stats fps=%.1f sound=%u/%u (%.1f/s) gaps=%u status=[%s]\n", (a->shown - a->stats_shown) / seconds, packets, loud,
                   (packets - a->stats_sound) / seconds, gaps, a->status);
            a->stats_sound = packets;
            fflush(stdout);
            a->stats_at = now;
            a->stats_shown = a->shown;
        } else { fprintf(stderr, "непонятный шаг: %s:%s\n", step, arg); a->failed = 1; }
        if (!a->script) { a->running = false; }
    }
}

/* ---- запуск ---- */
static bool setup(App *a, float scale)
{
    SDL_Rect room = {0, 0, 1920, 1040};
    SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &room);
    static const float scales[] = {2, 1.5f, 1};
    for (size_t i = 0; !scale && i < SDL_arraysize(scales); i++) {
        if (CROP_H * SCREEN_W * scales[i] / LCD_W <= room.h || i == 2) { scale = scales[i]; }
    }
    a->scale = scale;
    a->k = SCREEN_W * scale / LCD_W;
    a->width = (int)SDL_roundf(CROP_W * a->k);
    a->height = (int)SDL_roundf(CROP_H * a->k);
    const char *base = SDL_GetBasePath();
    char face[1024], font[1024];
    SDL_snprintf(face, sizeof(face), "%sassets/face.png", base ? base : "");
    SDL_snprintf(font, sizeof(font), "%sassets/font.png", base ? base : "");
    SDL_Surface *s = SDL_LoadPNG(face);
    a->window = s ? SDL_CreateWindow("W810i", a->width, a->height,
        SDL_WINDOW_BORDERLESS | SDL_WINDOW_TRANSPARENT | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN) : NULL;
    a->renderer = a->window ? SDL_CreateRenderer(a->window, NULL) : NULL;
    if (!a->renderer || !text_init(a->renderer, font)) { SDL_DestroySurface(s); return false; }
    int pixels = a->width;
    SDL_GetWindowSizeInPixels(a->window, &pixels, NULL);
    SDL_SetRenderScale(a->renderer, (float)pixels / a->width, (float)pixels / a->width);
    SDL_SetRenderDrawBlendMode(a->renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderVSync(a->renderer, 1);
    /* уменьшаем один раз и плавно: линейная выборка при рисовании дала бы рябь на надписях */
    SDL_Surface *fit = SDL_ScaleSurface(s, pixels, (int)SDL_roundf((float)a->height * pixels / a->width), SDL_SCALEMODE_LINEAR);
    a->face = fit ? SDL_CreateTextureFromSurface(a->renderer, fit) : NULL;
    SDL_Surface *shape = fit ? SDL_ScaleSurface(fit, a->width, a->height, SDL_SCALEMODE_LINEAR) : NULL;
    if (shape) { SDL_SetWindowShape(a->window, shape); } /* щелчки мимо корпуса уходят дальше */
#ifndef SDL_PLATFORM_WINDOWS /* там значок окна берётся из .exe, со всеми размерами */
    char path[1024];
    SDL_snprintf(path, sizeof(path), "%sassets/icon.png", base ? base : "");
    SDL_Surface *icon = SDL_LoadPNG(path);
    if (icon) { SDL_SetWindowIcon(a->window, icon); }
    SDL_DestroySurface(icon);
#endif
    SDL_DestroySurface(shape); SDL_DestroySurface(fit); SDL_DestroySurface(s);
    a->screen = SDL_CreateTexture(a->renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, SCREEN_W, SCREEN_H);
    if (!a->face || !a->screen) { return false; }
    SDL_SetTextureScaleMode(a->screen, scale == SDL_floorf(scale) ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_PIXELART);
    /* Wayland не даёт программе двигать своё окно: просим об этом систему */
    const char *driver = SDL_GetCurrentVideoDriver();
    a->native_drag = driver && !strcmp(driver, "wayland");
    if (a->native_drag) { SDL_SetWindowHitTest(a->window, drag_area, a); }
    return true;
}
static int usage(void)
{
    fprintf(stderr, "w810phone [ВАРИАНТ] [--scale N] [--shift 2..6] [--card МБ] [--mute]\n"
                    "          [--work ПАПКА] [--distro WSL] [--qemu ИМЯ] [--log ФАЙЛ] [--do \"ШАГИ\"]\n");
    return 2;
}
static bool safe_name(const char *s) { return *s && s[0] != '-' && !s[strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")]; }

int main(int argc, char **argv)
{
    const char *work = SDL_getenv("W810_WORK");
    EmulatorConfig c = {.variant = "desk", .work = work ? work : "/root/w810/work", .distro = "Ubuntu-24.04",
                        .qemu = "qemu-ea031", .shift = 3, .card_mb = 512};
    App *a = calloc(1, sizeof(*a));
    float scale = 0;
    for (int i = 1; i < argc; i++) {
        const char *o = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(o, "--mute")) { c.mute = true; continue; }
        if (o[0] != '-') { c.variant = o; continue; }
        if (!v) { return usage(); }
        i++;
        if (!strcmp(o, "--scale")) { scale = (float)SDL_atof(v); }
        else if (!strcmp(o, "--shift")) { c.shift = SDL_atoi(v); }
        else if (!strcmp(o, "--card")) { c.card_mb = SDL_atoi(v); }
        else if (!strcmp(o, "--work")) { c.work = v; }
        else if (!strcmp(o, "--distro")) { c.distro = v; }
        else if (!strcmp(o, "--qemu")) { c.qemu = v; }
        else if (!strcmp(o, "--log")) { c.log = v; }
        else if (!strcmp(o, "--do")) { a->script = SDL_strdup(v); }
        else { return usage(); }
    }
    if (!safe_name(c.variant) || c.shift < 2 || c.shift > 6 || (c.card_mb && (c.card_mb < 16 || c.card_mb > 2048)) || (scale && (scale < 1 || scale > 4))) { return usage(); }
    char log[1024];
    if (!c.log) {
        char *pref = SDL_GetPrefPath("w810", "phone");
        SDL_snprintf(log, sizeof(log), "%sphone-%s.log", pref ? pref : "", c.variant);
        SDL_free(pref);
        c.log = log;
    }
    SDL_SetAppMetadata("W810i", NULL, "w810.phone");
    if (!SDL_Init(SDL_INIT_VIDEO) || !setup(a, scale)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "W810i", SDL_GetError(), NULL);
        return 1;
    }
    if (!c.mute) { SDL_InitSubSystem(SDL_INIT_AUDIO); } /* без звука телефон тоже работает */
    a->phone = emulator_start(&c);
    a->mouse = a->hover = KEY_NONE;
    a->running = a->dirty = true;
    a->stats_at = SDL_GetTicks();
    draw(a);
    SDL_RenderPresent(a->renderer);
    SDL_ShowWindow(a->window);

    uint32_t *pixels = malloc(SCREEN_W * SCREEN_H * sizeof(*pixels));
    while (a->running) {
        SDL_Event e;
        if (SDL_WaitEventTimeout(&e, 4)) {
            do { on_event(a, &e); } while (SDL_PollEvent(&e));
        }
        uint64_t now = SDL_GetTicks();
        run_script(a, now);
        while (keys_step(&a->keys, now)) {
            emulator_keys(a->phone, a->keys.down);
            a->dirty = true;
        }
        if (emulator_frame(a->phone, pixels, &a->serial)) {
            SDL_UpdateTexture(a->screen, NULL, pixels, SCREEN_W * sizeof(*pixels));
            a->shown++;
            a->dirty = true;
        }
        char status[sizeof(a->status)];
        emulator_status(a->phone, status, sizeof(status));
        if (strcmp(status, a->status)) { memcpy(a->status, status, sizeof(status)); a->dirty = true; }
        if (a->dirty) {
            a->dirty = false;
            draw(a);
            SDL_RenderPresent(a->renderer);
        }
    }
    SDL_HideWindow(a->window);
    emulator_stop(a->phone);
    int code = a->failed;
    text_free();
    SDL_DestroyTexture(a->face);
    SDL_DestroyTexture(a->screen);
    SDL_DestroyRenderer(a->renderer);
    SDL_DestroyWindow(a->window);
    free(pixels);
    free(a);
    SDL_Quit();
    return code;
}
