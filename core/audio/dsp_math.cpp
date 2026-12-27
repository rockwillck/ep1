#include "dsp_math.h"

namespace elz {
namespace dsp {

float g_sin_lut[512];
float g_midi_hz[128];
float g_svf_g_lut[256];

void init_tables() {
    for (int i = 0; i < 512; i++) {
        g_sin_lut[i] = sinf(TWO_PI * ((float)i / 512.0f));
    }
    for (int n = 0; n < 128; n++) {
        g_midi_hz[n] = 440.0f * powf(2.0f, ((float)(n - 69)) / 12.0f);
    }
    for (int i = 0; i < 256; i++) {
        float n = (float)i / 255.0f;
        float fc = clampf(40.0f * powf(400.0f, n), 25.0f, 18500.0f);
        g_svf_g_lut[i] = tanf(PI * fc * INV_SR);
    }
}

} // namespace dsp
} // namespace elz
