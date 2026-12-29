/* Проверки без эмулятора: кнопки, очередь нажатий, процессы, профиль, кадр. */
#include "w810i/disks.h"
#include "w810i/emulator.h"
#include "w810i/host.h"
#include "w810i/json.h"
#include "../src/w810i/font.h"
#include <lh/core/str/utf8.h>
#include "w810i/mbn.h"
#include "w810i/proc.h"
#include "w810i/touch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int bad;
#define CHECK(x) do { if (!(x)) { printf("ОШИБКА %s:%d: %s\n", __FILE__, __LINE__, #x); bad++; } } while (0)

static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) { p[i] = (uint8_t)(v >> 8 * i); } }

static void check_firmware(void)
{
    /* Три записи вразнобой: вторая и третья стыкуются, вторая пересекает границу банка. */
    static const struct { uint32_t address; int size; uint8_t fill; } want[] = {
        {0x46000002, 4, 3}, {0x44140000, 8, 1}, {0x45fffffe, 4, 2}};
    uint8_t file[0x380 + 3 + 3 * 8 + 16] = {0xba, 0xbe, 0, 3};
    size_t at = 0x380 + 3;
    put32(file + 0x2e8, 3);
    for (int i = 0; i < 3; i++) {
        put32(file + at, want[i].address); put32(file + at + 4, want[i].size);
        memset(file + at + 8, want[i].fill, want[i].size);
        at += 8 + want[i].size;
    }
    Span *s;
    const char *why;
    int n = mbn_load(file, sizeof(file), &s, &why);
    CHECK(n == 3);
    if (n == 3) {
        CHECK(s[0].address == 0x44140000 && s[0].size == 8 && s[1].address == 0x45fffffe && s[1].size == 2);
        CHECK(s[2].address == 0x46000000 && s[2].size == 6 && !memcmp(s[2].data, "\2\2\3\3\3\3", 6));
        char error[200];
        const char *good = ";note\r\n+44140000\r\n1: 0101 AAbb ; x\r\n2 : BB 0c\n";
        CHECK(vkp_apply(&s[0], good, strlen(good), error, sizeof(error)));
        CHECK(!memcmp(s[0].data, "\1\xaa\x0c\1", 4));
        const char *wrong[] = {"44140000: 02 03", "44140007: 0101 0202", "4413ffff: 01 02", "44140000: 01 0203",
                             "44140000 01 02", "44140000: 0101", ";", "44140000: 010 020", "1ffffffff: 01 02"};
        for (size_t i = 0; i < sizeof(wrong) / sizeof(*wrong); i++) {
            CHECK(!vkp_apply(&s[0], wrong[i], strlen(wrong[i]), error, sizeof(error)));
        }
        CHECK(!memcmp(s[0].data, "\1\xaa\x0c\1\1\1\1\1", 8));
    }
    spans_free(s, n);
    CHECK(!mbn_load(file, sizeof(file) - 1, &s, &why) && !mbn_load(file, 10, &s, &why));
    put32(file + 0x380 + 3, 0x45ffffff); /* наложение */
    CHECK(!mbn_load(file, sizeof(file), &s, &why));
}

/* Список из пяти строк по 23 точки: полоса на строке bar, текст — в первых rows строках. */
static uint8_t screen[SCREEN_W * SCREEN_H * 4];
static void paint(int x0, int y0, int x1, int y1, int r, int g, int b)
{
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            uint8_t *p = screen + (y * SCREEN_W + x) * 4;
            p[0] = (uint8_t)r; p[1] = (uint8_t)g; p[2] = (uint8_t)b; p[3] = 255;
        }
    }
}
static void paint_list(int bar, int rows, int height)
{
    paint(0, 0, SCREEN_W, SCREEN_H, 255, 100, 0);
    if (bar >= 0) { paint(0, 54 + bar * 23, 140, 54 + bar * 23 + height, 250, 250, 250); }
    for (int i = 0; i < rows; i++) { for (int x = 10; x < 60; x += 6) { paint(x, 60 + i * 23, x + 3, 70 + i * 23, 40, 40, 40); } }
}
static void check_touch(void)
{
    Touch t;
    TouchBar bar;
    paint_list(1, 4, 28);
    CHECK(touch_find_bar(screen, &bar) && bar.top == 77 && bar.bottom == 105 && !touch_is_grid(screen));
    CHECK(touch_start(&t, screen, 20, 210, 0) == KEY_SOFT_LEFT && touch_start(&t, screen, 160, 210, 0) == KEY_SOFT_RIGHT);
    CHECK(touch_start(&t, screen, 88, 210, 0) == KEY_SELECT && touch_start(&t, screen, 50, 90, 0) == KEY_SELECT && !t.active);
    CHECK(touch_start(&t, screen, 10, 30, 0) == KEY_LEFT && touch_start(&t, screen, 170, 30, 0) == KEY_RIGHT);
    CHECK(touch_start(&t, screen, 50, 160, 0) == KEY_NONE && !t.active); /* ниже последней строки */
    CHECK(touch_start(&t, screen, 50, 65, 0) == KEY_UP && t.active);
    paint_list(0, 4, 28);
    CHECK(touch_step(&t, screen, true, 200) == KEY_SELECT && !t.active);

    CHECK(touch_start(&t, screen, 50, 134, 0) == KEY_DOWN);
    CHECK(touch_step(&t, screen, true, 200) == KEY_NONE && t.active); /* экран ещё старый */
    paint_list(1, 5, 48); /* строка раскрылась и сдвинула соседей */
    CHECK(touch_step(&t, screen, false, 300) == KEY_NONE && touch_step(&t, screen, true, 300) == KEY_DOWN && t.active);
    paint_list(2, 5, 48);
    CHECK(touch_step(&t, screen, false, 900) == KEY_SELECT && !t.active);

    CHECK(touch_start(&t, screen, 50, 157, 0) == KEY_DOWN);
    paint_list(0, 5, 28);
    CHECK(touch_step(&t, screen, true, 200) == KEY_NONE && !t.active); /* ушли по кругу */
    CHECK(touch_start(&t, screen, 50, 157, 0) == KEY_DOWN);
    CHECK(touch_step(&t, screen, true, 5000) == KEY_NONE && !t.active); /* телефон не ответил */

    paint_list(-1, 0, 0);
    CHECK(!touch_find_bar(screen, &bar) && touch_start(&t, screen, 80, 100, 0) == KEY_NONE && !t.active);
    for (int i = 0; i < 12; i++) { for (int k = 0; k < 24; k += 4) {
        int x = 20 + i % 3 * 56 + k, y = 53 + i / 3 * 35;
        paint(x, y, x + 2, y + 20, 20, 60, 20);
    } }
    CHECK(touch_is_grid(screen) && touch_start(&t, screen, 30, 60, 0) == KEY_1 && touch_start(&t, screen, 30, 130, 0) == KEY_7);
    CHECK(touch_start(&t, screen, 30, 170, 0) == KEY_STAR && touch_start(&t, screen, 90, 170, 0) == KEY_0);
    CHECK(touch_start(&t, screen, 175, 195, 0) == KEY_HASH && !t.active);
    CHECK(!touch_is_radio(screen));

    int khz;
    paint(0, 0, SCREEN_W, SCREEN_H, 210, 200, 180);
    CHECK(!touch_is_radio(screen));
    for (int x = 24; x <= 147; x += 3) { paint(x, 166, x + 1, 168, 70, 60, 50); }
    CHECK(touch_is_radio(screen));
    CHECK(touch_radio(20, 135, &khz) == KEY_LEFT && !khz && touch_radio(155, 135, &khz) == KEY_RIGHT && touch_radio(90, 135, &khz) == KEY_SELECT);
    CHECK(touch_radio(153, 62, &khz) == KEY_UP && touch_radio(153, 99, &khz) == KEY_DOWN && touch_radio(40, 80, &khz) == KEY_NONE && !khz);
    CHECK(touch_radio(24, 167, &khz) == KEY_NONE && khz == 87500 && touch_radio(147, 167, &khz) == KEY_NONE && khz == 108000);
    CHECK(touch_radio(57, 180, &khz) == KEY_NONE && khz == 93000 && touch_radio(2, 167, &khz) == KEY_NONE && khz == 87500);
    int found[4];
    CHECK(emulator_read_stations("# 99.9 нет\n88.3 | FIP | x\n\n120 | y\n104.0 | Plaza 95 | z", found, 4) == 2 && found[0] == 88300 && found[1] == 104000);
}

static void check_json(void)
{
    static const char *const broken[] = {"", "{oops", "{\"a\":1,}", "[1] 2", "{\"a\":\"x"};
    for (size_t i = 0; i < sizeof(broken) / sizeof(*broken); i++) { CHECK(!json_parse(broken[i])); }
    CHECK(!json_parse(NULL) && !json_get(NULL, "a") && !json_text(NULL) && !json_is(NULL, lh_web_json_kind_object));
    Json *j = json_parse(" {\"a\":{\"b\":\"x\\\"\\u0416\\n\"},\"n\":4276123456,\"empty\":\"\",\"list\":[1]}\r\n");
    const char *b = json_text(json_get(json_get(j, "a"), "b")), *empty = json_text(json_get(j, "empty"));
    CHECK(b && !strcmp(b, "x\"Ж\n") && empty && !*empty);
    CHECK(!json_text(json_get(j, "n")) && !json_get(j, "B") && !json_get(json_get(j, "list"), "a"));
    json_put_text(j, "a", "C:\\w \"1\"");
    json_put_text(j, "new", "");
    json_remove(j, "list");
    json_remove(j, "нет такого");
    char *text = json_print(j, 0);
    CHECK(!strcmp(text, "{\"a\":\"C:\\\\w \\\"1\\\"\",\"n\":4276123456,\"empty\":\"\",\"new\":\"\"}"));
    free(text);
    json_free(j);
    json_free(NULL);
}

static void check_messages(void)
{
    CHECK(language_by_code("en") == LANG_EN && language_by_code("tr") == LANG_TR && language_by_code("ru") == LANG_RU);
    CHECK(language_by_code("zu") == LANG_EN && language_by_code("") == LANG_EN);
    for (int m = 0; m < MSG_COUNT; m++) {
        for (int l = 0; l < LANG_COUNT; l++) {
            const char *s = message_text((Language)l, (Message)m);
            if (!s || (m && !*s)) { printf("нет перевода: %d, язык %d\n", m, l); bad++; continue; }
            while (*s) { /* каждая буква есть в шрифте */
                uint32_t code = lh_str_utf8_get_next_code(&s);
                bool found = false;
                for (size_t i = 0; i < sizeof(font_glyphs) / sizeof(*font_glyphs); i++) { found |= font_glyphs[i].code == code; }
                if (!found) { printf("нет буквы U+%04X\n", (unsigned)code); bad++; }
            }
        }
    }
    CHECK(!message_is_fatal(MSG_SAVE_FAILED) && message_is_fatal(MSG_STOPPED) && message_is_fatal(MSG_NO_KEYPAD));
    for (int i = 0; i < KEY_COUNT; i++) { CHECK(!key_info[i].label == (key_info[i].text != MSG_NONE)); }
    char code[3] = "";
    CHECK(emulator_decode_language("000000004c04559c: 0x74 0x72 0x00\r\n", code) && !strcmp(code, "tr"));
    CHECK(!emulator_decode_language("000000004c04559c: 0x00 0x00 0x00\r\n", code) && !strcmp(code, "tr"));
    CHECK(!emulator_decode_language("Cannot access memory", code) && !emulator_decode_language(NULL, code));
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--echo")) { /* мы же в роли дочернего процесса */
        for (int i = 2; i < argc; i++) { printf("[%s]", argv[i]); }
        printf("\n");
        fflush(stdout); /* иначе обе стороны ждут друг друга */
        for (int c; (c = getchar()) != EOF;) { putchar(c); }
        return 7;
    }
    host_default(); /* память для lh */
    for (int i = 0; i < KEY_COUNT; i++) {
        float x, y;
        CHECK(key_by_name(key_info[i].name) == (Key)i);
        if (i == KEY_PLAY_PAUSE) { continue; } /* на корпусе её нет */
        key_center((Key)i, &x, &y);
        CHECK(key_at(x, y) == (Key)i);
    }
    CHECK(key_at(800, 900) == KEY_NONE && key_at(0, 0) == KEY_NONE);

    char folder[200];
    disks_folder(&(Host){.work = "/root/w810/work", .distro = "Ubuntu"}, "desk", folder, sizeof(folder));
#ifdef _WIN32
    CHECK(!strcmp(folder, "\\\\wsl.localhost\\Ubuntu\\root\\w810\\work\\files\\desk"));
#else
    CHECK(!strcmp(folder, "/root/w810/work/files/desk"));
#endif

    KeyQueue q = {0};
    keys_press(&q, KEY_5); keys_press(&q, KEY_5); /* повтор не считается */
    keys_release(&q, KEY_5); keys_press(&q, KEY_5); keys_release(&q, KEY_5);
    CHECK(q.count == 4);
    CHECK(keys_step(&q, 1000) && q.down == 1u << KEY_5);
    CHECK(!keys_step(&q, 1000 + KEY_HOLD_MS - 1) && keys_step(&q, 1000 + KEY_HOLD_MS) && !q.down);
    CHECK(!keys_step(&q, 1000 + KEY_HOLD_MS + KEY_GAP_MS - 1));
    CHECK(keys_step(&q, 1000 + KEY_HOLD_MS + KEY_GAP_MS) && q.down);
    for (int i = 0; i < 500; i++) { keys_press(&q, (Key)(i % KEY_COUNT)); keys_release(&q, (Key)(i % KEY_COUNT)); }
    keys_release_all(&q);
    for (uint64_t t = 2000; q.count && t < 100000; t += 10) { keys_step(&q, t); }
    CHECK(!q.count && !q.down); /* переполнение не оставляет залипших кнопок */

    const char *tricky[] = {argv[0], "--echo", "a b", "c\"d", "e\\", "f\\\"g", "", "$@ 3>&1", "ёж", NULL};
    Proc *p = proc_start(tricky, NULL, NULL);
    CHECK(p != NULL);
    if (p) {
        char *line = proc_read_line(p);
#ifdef _WIN32 /* argv в main — в кодировке системы, русские буквы тут не сравнить */
        CHECK(line && !strncmp(line, "[a b][c\"d][e\\][f\\\"g][][$@ 3>&1]", 31));
#else
        CHECK(line && !strcmp(line, "[a b][c\"d][e\\][f\\\"g][][$@ 3>&1][ёж]"));
#endif
        free(line);
        char *big = malloc(300000);
        memset(big, 'x', 300000);
        CHECK(proc_write(p, big, 30000));
        proc_close_input(p);
        size_t size = 0;
        char *back = proc_read_all(p, &size);
        CHECK(size == 30000 && !memcmp(back, big, size));
        free(back); free(big);
        int code = 0;
        CHECK(proc_wait(p, 5000, &code) && code == 7);
        proc_free(p);
    }
    const char *none[] = {"no-such-program-w810", NULL};
    p = proc_start(none, NULL, NULL);
    if (p) { int code = 0; CHECK(proc_wait(p, 5000, &code) && code == 127); proc_free(p); }

    char *live = emulator_live_profile("{\"entry\":4276123456,\"instruction_limit\":8000000000,\"record_diagnostics\":true,"
        "\"dtcm_reset_record\":{\"size\":28},\"regions\":[{\"address\":1,\"seeds\":[]},{\"address\":1275068416,\"seeds\":[]}],"
        "\"timebase\":{\"profile\":\"x\",\"icount_shift\":6},\"a\":{\"latency_ns\":128},\"b\":{\"latency_ns\":500}}", 3, "/c.img", 64, &restart_for_files, NULL);
    Json *j = json_parse(live);
    CHECK(live && strstr(live, "\"entry\":4276123456") && !strstr(live, "instruction_limit"));
    CHECK(live && strstr(live, "\"icount_shift\":3") && strstr(live, "\"latency_ns\":16") && strstr(live, "\"latency_ns\":500"));
    CHECK(!lh_web_json_node_get_bool_or(json_get(j, "record_diagnostics"), true) && !lh_web_json_node_get_bool_or(json_get(j, "research_guards"), true));
    CHECK(live && strstr(live, "\"memorystick_slot\":{\"profile\":\"pro-card\",\"image\":\"/c.img\",\"size_mb\":64}"));
    CHECK(strlen(restart_for_files.record) == 56 && live && strstr(live, restart_for_files.record));
    CHECK(live && strstr(live, "\"usb_cable\":\"linux-vhci\"") && strstr(live, "{\"address\":1,\"seeds\":[]}"));
    CHECK(live && strstr(live, "{\"address\":1275068416,\"seeds\":[{\"file\":\"input/warm.bin\",\"address\":1278109416}]}"));
    json_free(j);
    free(live);
    CHECK(!emulator_live_profile("{oops", 3, NULL, 0, &(Restart){0}, NULL));
    const char *rom_profile = "{\"timebase\":{},\"regions\":[{\"address\":4096,\"size\":4096,\"seeds\":[]}],"
        "\"executable_ranges\":[{\"start\":4096,\"end\":8192}],\"synthetic_kgen\":{\"profile\":\"sha1-le92-init-update-final-8040\"}}";
    live = emulator_live_profile(rom_profile, 3, NULL, 0, &(Restart){0}, NULL);
    CHECK(live && strstr(live, "synthetic_kgen") && !strstr(live, "db2010.bootrom")); free(live);
    live = emulator_live_profile(rom_profile, 3, NULL, 0, &(Restart){0}, "/tmp/private rom.raw");
    CHECK(live && !strstr(live, "synthetic_kgen") && strstr(live, "db2010.bootrom") &&
          strstr(live, "\"address\":4294901760") && strstr(live, "\"size\":16384") &&
          strstr(live, "\"readonly\":true") && strstr(live, "\"end\":4294918144") && strstr(live, "/tmp/private rom.raw"));
    CHECK(!emulator_live_profile(live, 3, NULL, 0, &(Restart){0}, "/tmp/second.raw")); free(live);
    CHECK(!emulator_live_profile(rom_profile, 3, NULL, 0, &(Restart){0}, "relative.raw"));
    CHECK(!emulator_live_profile("{\"timebase\":{},\"regions\":[],\"executable_ranges\":[{\"start\":4294901760,\"end\":4294918144}]}",
                                 3, NULL, 0, &(Restart){0}, "/tmp/rom.raw"));

    check_messages();
    check_json();
    check_firmware();
    check_touch();
    size_t n = SCREEN_W * SCREEN_H * 4;
    char *hex = malloc(n + 1);
    uint32_t *pixels = malloc(SCREEN_W * SCREEN_H * 4);
    memset(hex, '0', n);
    hex[n] = 0;
    memcpy(hex, "f80007e0001fffff", 16);
    CHECK(emulator_decode_frame(hex, pixels));
    CHECK(pixels[0] == 0xffff0000 && pixels[1] == 0xff00ff00 && pixels[2] == 0xff0000ff && pixels[3] == 0xffffffff);
    hex[9] = 'z';
    CHECK(!emulator_decode_frame(hex, pixels) && !emulator_decode_frame("00", pixels));
    free(hex); free(pixels);
    printf(bad ? "ошибок: %d\n" : "всё в порядке\n", bad);
    return bad != 0;
}
