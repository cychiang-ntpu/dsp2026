/* fx_reverb.c — 殘響（Reverb）：Schroeder comb + all-pass
 *
 *   reverb <rt60_s> [mix=0.3]
 *   例：reverb 0.8        殘響時間 0.8 秒
 *
 * Schroeder 殘響器：N 個並聯的回授 comb filter，後面串接數個 all-pass filter。
 *
 *              ┌─ comb 1 ─┐
 *   x[n] ──┬──┼─ comb 2 ─┼── Σ ── all-pass 1 ── all-pass 2 ── r[n]
 *          │   ├─ comb 3 ─┤
 *          │   └─ comb 4 ─┘
 *          └────────────────────────────────────────── 與 r[n] 依 mix 混合 → y[n]
 *
 *   y[n] = (1 - mix) x[n] + mix · r[n]
 *
 * 回授 comb（延遲 D_i、增益 g_i）：
 *
 *   c[n] = x[n - D_i] + g_i c[n - D_i]          H(z) = z^-D / (1 - g z^-D)
 *
 *   每繞一圈（D_i 點）振幅乘 g_i。要在 T60 秒內衰減 60 dB：
 *
 *   g_i = 10^( -3 D_i / (fs · T60) )
 *
 * All-pass（延遲 D、增益 g）：
 *
 *   v[n] = -g u[n] + u[n - D] + g v[n - D]      H(z) = (-g + z^-D) / (1 - g z^-D)
 *
 *   |H(e^jω)| = 1（對所有 ω），只改變相位，用來增加回音密度而不改變音色。
 *   想一想：怎麼證明 |H| = 1？（零點是極點的共軛倒數。）
 *
 * 常用參數（Schroeder 原始設計的量級，44.1 kHz 時請換算成取樣點數）：
 *   comb 延遲      29.7、37.1、41.1、43.7 ms（彼此不成整數比，避免回音重疊）
 *   all-pass 延遲  5.0、1.7 ms，g = 0.7
 *   延遲換算成點數後最好取互質的整數。
 *
 * 進階：Moorer 在 comb 的回授路徑加一階低通，模擬空氣與牆面對高頻的吸收：
 *   c[n] = x[n - D] + g · LP{c}[n - D]，LP：w[n] = (1 - d) u[n] + d w[n - 1]
 *
 * 輸出長度：比輸入多 T60 + 0.1 秒，讓殘響衰減完。四個 comb 的輸出取平均後再進 all-pass。
 *
 * 參考文獻：
 *   [8] M. R. Schroeder, "Natural sounding artificial reverberation,"
 *       Journal of the Audio Engineering Society, vol. 10, no. 3, pp. 219–223, 1962.
 *   [9] J. A. Moorer, "About this reverberation business,"
 *       Computer Music Journal, vol. 3, no. 2, pp. 13–28, 1979.
 *   [2] Oppenheim & Schafer, Discrete-Time Signal Processing, 3rd ed., Sec. 5.5（All-Pass Systems）。
 *   [5] J. O. Smith III, Physical Audio Signal Processing,
 *       https://ccrma.stanford.edu/~jos/pasp/ （Schroeder Reverberators、Freeverb）。
 */
#include <stdio.h>
#include <math.h>
#include "fx.h"
#include "dsp_util.h"

int fx_reverb(const audio_t *in, audio_t *out, int argc, char **argv)
{
    double rt60, mix;
    if (argc < 1 || argc > 2) return FX_EARG;
    if (fx_arg_double(argc, argv, 0, 0.0, &rt60) != FX_OK) return FX_EARG;
    if (fx_arg_double(argc, argv, 1, 0.3, &mix)  != FX_OK) return FX_EARG;
    if (rt60 <= 0.0 || mix < 0.0 || mix > 1.0) {
        fprintf(stderr, "reverb: need rt60_s > 0 and 0 <= mix <= 1\n");
        return FX_EARG;
    }

    enum { NCOMB = 4, NAP = 2 };
    static const double comb_ms[NCOMB] = { 29.7, 37.1, 41.1, 43.7 };
    static const double ap_ms[NAP]     = { 5.0, 1.7 };
    const double ap_g = 0.7;

    int    fs = in->fs, ch = in->ch;
    size_t tail = (size_t)(rt60 * fs) + (size_t)(0.1 * fs);   /* 殘響尾巴：T60 再加 0.1 秒 */
    size_t N = in->frames + tail;
    if (audio_alloc(out, fs, ch, N) != FX_OK) return FX_ENOMEM;

    size_t Dc[NCOMB], Da[NAP];
    double gc[NCOMB];
    for (int i = 0; i < NCOMB; i++) {
        Dc[i] = (size_t)(comb_ms[i] * 1e-3 * fs + 0.5);
        gc[i] = pow(10.0, -3.0 * (double)Dc[i] / (fs * rt60));   /* T60 秒內衰減 60 dB */
    }
    for (int i = 0; i < NAP; i++)
        Da[i] = (size_t)(ap_ms[i] * 1e-3 * fs + 0.5);

    int rc = FX_OK;
    for (int c = 0; c < ch && rc == FX_OK; c++) {
        /* 每個聲道各一組延遲線 */
        delayline_t comb[NCOMB] = {{0}}, ap[NAP] = {{0}};
        for (int i = 0; i < NCOMB; i++) if (delay_init(&comb[i], Dc[i]) != FX_OK) rc = FX_ENOMEM;
        for (int i = 0; i < NAP; i++)   if (delay_init(&ap[i],   Da[i]) != FX_OK) rc = FX_ENOMEM;

        for (size_t n = 0; rc == FX_OK && n < N; n++) {
            double x = (n < in->frames) ? in->data[n * ch + c] : 0.0;

            /* 並聯 comb：c[n] = x[n-D] + g c[n-D]。
             * 延遲線存 s[n] = x[n] + g c[n]，則 c[n] = s[n-D]。
             * 還沒寫入 s[n] 之前，delay_read(D-1) 讀到的就是 s[n-D]。 */
            double r = 0.0;
            for (int i = 0; i < NCOMB; i++) {
                double co = delay_read(&comb[i], Dc[i] - 1);
                delay_write(&comb[i], x + gc[i] * co);
                r += co;
            }
            r /= NCOMB;

            /* 串接 all-pass：w[n] = u[n] + g w[n-D]，v[n] = -g w[n] + w[n-D]
             * 合起來就是 H(z) = (-g + z^-D) / (1 - g z^-D) */
            for (int i = 0; i < NAP; i++) {
                double wd = delay_read(&ap[i], Da[i] - 1);
                double w  = r + ap_g * wd;
                delay_write(&ap[i], w);
                r = -ap_g * w + wd;
            }

            out->data[n * ch + c] = (1.0 - mix) * x + mix * r;
        }

        for (int i = 0; i < NCOMB; i++) delay_free(&comb[i]);
        for (int i = 0; i < NAP; i++)   delay_free(&ap[i]);
    }
    if (rc != FX_OK) audio_free(out);
    return rc;
}
