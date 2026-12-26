/* Проверки без эмулятора: кнопки, очередь нажатий, процессы, профиль, кадр. */
#include "w810i/emulator.h"
#include "w810i/proc.h"
#include <cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int bad;
#define CHECK(x) do { if (!(x)) { printf("ОШИБКА %s:%d: %s\n", __FILE__, __LINE__, #x); bad++; } } while (0)

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--echo")) { /* мы же в роли дочернего процесса */
        for (int i = 2; i < argc; i++) { printf("[%s]", argv[i]); }
        printf("\n");
        fflush(stdout); /* иначе обе стороны ждут друг друга */
        for (int c; (c = getchar()) != EOF;) { putchar(c); }
        return 7;
    }
    for (int i = 0; i < KEY_COUNT; i++) {
        float x, y;
        CHECK(key_by_name(key_info[i].name) == (Key)i);
        if (i == KEY_PLAY_PAUSE) { continue; } /* на корпусе её нет */
        key_center((Key)i, &x, &y);
        CHECK(key_at(x, y) == (Key)i);
    }
    CHECK(key_at(800, 900) == KEY_NONE && key_at(0, 0) == KEY_NONE);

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
        "\"timebase\":{\"profile\":\"x\",\"icount_shift\":6},\"a\":{\"latency_ns\":128},\"b\":{\"latency_ns\":500}}", 3, "/c.img", 64);
    cJSON *j = cJSON_Parse(live);
    CHECK(live && strstr(live, "\"entry\":4276123456") && !strstr(live, "instruction_limit"));
    CHECK(live && strstr(live, "\"icount_shift\":3") && strstr(live, "\"latency_ns\":16") && strstr(live, "\"latency_ns\":500"));
    CHECK(cJSON_IsFalse(cJSON_GetObjectItem(j, "record_diagnostics")) && cJSON_IsFalse(cJSON_GetObjectItem(j, "research_guards")));
    CHECK(live && strstr(live, "\"memorystick_slot\":{\"profile\":\"pro-card\",\"image\":\"/c.img\",\"size_mb\":64}"));
    cJSON_Delete(j);
    cJSON_free(live);
    CHECK(!emulator_live_profile("{oops", 3, NULL, 0));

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
