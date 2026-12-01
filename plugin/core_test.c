/* cc -O2 -w -Ifirmware/hal -Ifirmware/src -Ifirmware/gen -o build/plugin_core_test plugin/core_test.c plugin/drone_core.c
 * plays a chord through the library and writes build/plugin_core_test.wav and the screen (.ppm) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "drone_core.h"
int main(int argc, char **argv)
{
    static float l[44100 * 12], r[44100 * 12];
    static int16_t w[44100 * 12 * 2];
    int n = 0, i, eng = argc > 1 ? atoi(argv[1]) : 0, st;
    unsigned bytes, v[] = {16, 0x00020001u, 44100, 44100 * 4u, 0x00100004u};
    char state[4096];
    FILE *f;
    const uint16_t *fb;
    drone_init();
    drone_render(l, r, 4410); n += 4410;
    drone_param_set(DRONE_P_ENGINE, eng);
    drone_midi(0x90, 48, 100);
    for (i = 0; i < 40; i++) { drone_render(l + n, r + n, 441 * 5); n += 441 * 5; if (i == 10) { drone_midi(0x90, 55, 100); drone_midi(0x90, 63, 100); } }
    drone_midi(0x80, 48, 0); drone_midi(0x80, 55, 0); drone_midi(0x80, 63, 0);
    drone_enc(DRONE_ENC_KNOB1, 3); drone_button(DRONE_BTN_EDIT, 1);
    drone_render(l + n, r + n, 2000); n += 2000;
    drone_button(DRONE_BTN_EDIT, 0);
    drone_render(l + n, r + n, 44100 * 3); n += 44100 * 3;
    st = drone_state_size(); drone_state_get(state);
    printf("frames %d, state %d B, engine %d of %d, knob1 %d of %d, oct %d, leds %llx\n", n, st, drone_param_get(DRONE_P_ENGINE), drone_param_count(DRONE_P_ENGINE),
           drone_param_get(DRONE_P_KNOB1), drone_param_count(DRONE_P_KNOB1), drone_param_get(DRONE_P_OCT) - 3, (unsigned long long)drone_leds());
    drone_param_set(DRONE_P_ENGINE, 2); drone_render(l, r, 4410);
    drone_state_set(state, st); drone_render(l, r, 4410);
    printf("after the state came back: engine %d, knob1 %d\n", drone_param_get(DRONE_P_ENGINE), drone_param_get(DRONE_P_KNOB1));
    for (i = 0; i < n; i++) { w[2 * i] = (int16_t)(l[i] * 32767.f); w[2 * i + 1] = (int16_t)(r[i] * 32767.f); }
    bytes = (unsigned)n * 4u;
    f = fopen("build/plugin_core_test.wav", "wb");
    fwrite("RIFF", 1, 4, f); bytes += 36; fwrite(&bytes, 4, 1, f); bytes -= 36;
    fwrite("WAVEfmt ", 1, 8, f); fwrite(v, 4, 5, f); fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f); fwrite(w, 4, (size_t)n, f); fclose(f);
    fb = drone_screen();
    f = fopen("build/plugin_core_test.ppm", "wb"); fprintf(f, "P6 240 240 255\n");
    for (i = 0; i < 240 * 240; i++) { fputc((fb[i] >> 11) * 255 / 31, f); fputc((fb[i] >> 5 & 63) * 255 / 63, f); fputc((fb[i] & 31) * 255 / 31, f); }
    fclose(f);
    return 0;
}
