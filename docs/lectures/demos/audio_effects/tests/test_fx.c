/* test_fx.c — 自動測試（make test）
 *
 * 每個效果器至少一個可自動比對的測試：送進弦波或脈衝，把輸出的振幅、頻譜或長度
 * 和理論值比較。每個測試前面的註解寫了理論值是怎麼來的。
 *
 * 測試函式回傳：T_PASS、T_FAIL，或 T_TODO（效果器回傳 FX_ENOTIMPL）。
 * 只要有任何一項不是 PASS，程式回傳非 0，make test 就會失敗。
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "fx.h"
#include "wav.h"
#include "dsp_util.h"

#define T_PASS 0
#define T_FAIL 1
#define T_TODO 2

#define FS 44100

/* 條件不成立時印出位置並讓測試失敗 */
#define CHECK(cond, ...) \
    do { if (!(cond)) { printf("    line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); rc = T_FAIL; } } while (0)

/* ---------- 測試工具（已實作，可直接使用） ---------- */

/* 產生立體聲弦波：amp · sin(2π f n / fs)，兩聲道相同 */
static int gen_sine(audio_t *a, double f, double amp, double seconds)
{
    if (audio_alloc(a, FS, 2, (size_t)(seconds * FS)) != FX_OK) return FX_ENOMEM;
    for (size_t n = 0; n < a->frames; n++) {
        double v = amp * sin(2.0 * M_PI * f * (double)n / FS);
        a->data[2 * n] = a->data[2 * n + 1] = v;
    }
    return FX_OK;
}

/* 產生立體聲脈衝：amp · δ[n] */
static int gen_impulse(audio_t *a, double amp, double seconds)
{
    if (audio_alloc(a, FS, 2, (size_t)(seconds * FS)) != FX_OK) return FX_ENOMEM;
    a->data[0] = a->data[1] = amp;
    return FX_OK;
}

/* 量測聲道 c 在頻率 f 的弦波振幅：對 [start, start + len) 這段訊號與 e^{-j2πfn/fs} 做內積，
 *   A = (2/len) | Σ x[n] e^{-j2πfn/fs} |
 * len 取 f 的整數個週期時沒有頻譜洩漏。start 用來跳過暫態，只量穩態。 */
static double amp_at(const audio_t *a, int c, double f, size_t start, size_t len)
{
    double re = 0.0, im = 0.0;
    if (start + len > a->frames) return -1.0;
    for (size_t n = start; n < start + len; n++) {
        double w = 2.0 * M_PI * f * (double)n / a->fs;
        re += a->data[n * a->ch + c] * cos(w);
        im -= a->data[n * a->ch + c] * sin(w);
    }
    return 2.0 * sqrt(re * re + im * im) / (double)len;
}

static double to_db(double ratio) { return 20.0 * log10(ratio + 1e-300); }

/* 以命令列字串陣列執行效果器串接 */
static int run(const audio_t *in, audio_t *out, int argc, const char **argv)
{
    return fx_run_chain(in, out, argc, (char **)argv);
}

/* ---------- 基本功能 ---------- */

/* WAV 寫出再讀回，取樣值誤差應小於 1 LSB（1/32768） */
static int test_wav_roundtrip(void)
{
    int rc = T_PASS;
    audio_t a, b = {0, 0, 0, NULL};
    long clipped = -1;
    if (gen_sine(&a, 1000.0, 0.5, 0.1) != FX_OK) return T_FAIL;
    CHECK(wav_write("test_tmp.wav", &a, &clipped) == FX_OK, "wav_write failed");
    CHECK(clipped == 0, "unexpected clipping: %ld", clipped);
    CHECK(wav_read("test_tmp.wav", &b) == FX_OK, "wav_read failed");
    if (b.data) {
        CHECK(b.fs == a.fs && b.ch == a.ch && b.frames == a.frames, "header mismatch");
        double maxerr = 0.0;
        for (size_t i = 0; b.frames == a.frames && i < a.frames * 2; i++)
            maxerr = fmax(maxerr, fabs(a.data[i] - b.data[i]));
        CHECK(maxerr <= 1.0 / 32768.0, "max error %g > 1 LSB", maxerr);
    }
    remove("test_tmp.wav");
    audio_free(&a); audio_free(&b);
    return rc;
}

/* gain -6.0206 dB：1 kHz 弦波振幅應變為一半 */
static int test_gain(void)
{
    int rc = T_PASS;
    const char *args[] = { "gain", "-6.0206" };
    audio_t in, out = {0, 0, 0, NULL};
    if (gen_sine(&in, 1000.0, 0.5, 1.0) != FX_OK) return T_FAIL;
    int r = run(&in, &out, 2, args);
    if (r == FX_ENOTIMPL) { audio_free(&in); return T_TODO; }
    CHECK(r == FX_OK, "effect returned %d", r);
    if (r == FX_OK) {
        double a = amp_at(&out, 0, 1000.0, 0, FS / 2);
        CHECK(fabs(a - 0.25) < 1e-4, "amplitude %.5f, expected 0.25", a);
    }
    audio_free(&in); audio_free(&out);
    return rc;
}

/* tremolo 10 0.8：輸入 0.5·sin(2π·1000 n/fs)。
 * 理論值：1000 Hz 振幅 A(1 - d/2) = 0.3，旁帶 990、1010 Hz 振幅各 A·d/4 = 0.1。
 * 量測長度 1 秒，三個頻率都是整數個週期。 */
static int test_tremolo(void)
{
    int rc = T_PASS;
    const char *args[] = { "tremolo", "10", "0.8" };
    audio_t in, out = {0, 0, 0, NULL};
    if (gen_sine(&in, 1000.0, 0.5, 1.0) != FX_OK) return T_FAIL;
    int r = run(&in, &out, 3, args);
    if (r == FX_ENOTIMPL) { audio_free(&in); return T_TODO; }
    CHECK(r == FX_OK, "effect returned %d", r);
    if (r == FX_OK) {
        CHECK(out.frames == in.frames, "length changed");
        for (int c = 0; c < 2; c++) {
            double a0 = amp_at(&out, c, 1000.0, 0, FS);
            double lo = amp_at(&out, c,  990.0, 0, FS);
            double hi = amp_at(&out, c, 1010.0, 0, FS);
            CHECK(fabs(a0 - 0.3) < 1e-3, "ch%d: carrier %.4f, expected 0.3", c, a0);
            CHECK(fabs(lo - 0.1) < 1e-3, "ch%d: 990 Hz %.4f, expected 0.1", c, lo);
            CHECK(fabs(hi - 0.1) < 1e-3, "ch%d: 1010 Hz %.4f, expected 0.1", c, hi);
        }
    }
    audio_free(&in); audio_free(&out);
    return rc;
}

/* ---------- eq 與 echo ---------- */

/* eq lowpass 4000：1 kHz 應幾乎不變（±1 dB），10 kHz 至少衰減 12 dB。
 * 跳過前 0.25 秒的暫態，量測 0.5 秒的穩態。 */
static int test_eq_lowpass(void)
{
    int rc = T_PASS;
    const char *args[] = { "eq", "lowpass", "4000" };
    const double freqs[2] = { 1000.0, 10000.0 };
    for (int i = 0; i < 2; i++) {
        audio_t in, out = {0, 0, 0, NULL};
        if (gen_sine(&in, freqs[i], 0.5, 1.0) != FX_OK) return T_FAIL;
        int r = run(&in, &out, 3, args);
        if (r == FX_ENOTIMPL) { audio_free(&in); return T_TODO; }
        CHECK(r == FX_OK, "effect returned %d", r);
        if (r == FX_OK) {
            for (int c = 0; c < 2; c++) {
                double db = to_db(amp_at(&out, c, freqs[i], FS / 4, FS / 2) / 0.5);
                if (i == 0) CHECK(fabs(db) < 1.0, "ch%d: 1 kHz gain %.2f dB, expected within +-1 dB", c, db);
                else        CHECK(db < -12.0,     "ch%d: 10 kHz gain %.2f dB, expected < -12 dB", c, db);
            }
        }
        audio_free(&in); audio_free(&out);
    }
    return rc;
}

/* echo 0.1 0.5：輸入 0.5·δ[n]，D = 4410。
 * y[n] = x[n] + g y[n-D] 的脈衝響應在 n = 0, D, 2D 應為 0.5, 0.25, 0.125，其餘為 0。 */
static int test_echo_impulse(void)
{
    int rc = T_PASS;
    const char *args[] = { "echo", "0.1", "0.5" };
    const size_t D = 4410;
    audio_t in, out = {0, 0, 0, NULL};
    if (gen_impulse(&in, 0.5, 1.0) != FX_OK) return T_FAIL;
    int r = run(&in, &out, 3, args);
    if (r == FX_ENOTIMPL) { audio_free(&in); return T_TODO; }
    CHECK(r == FX_OK, "effect returned %d", r);
    if (r == FX_OK) {
        CHECK(out.frames >= in.frames, "output shorter than input");
        for (int c = 0; c < 2 && out.frames > 2 * D + 1; c++) {
            CHECK(fabs(out.data[0 * 2 + c]       - 0.5)   < 1e-6, "ch%d: y[0] = %g", c, out.data[c]);
            CHECK(fabs(out.data[D * 2 + c]       - 0.25)  < 1e-6, "ch%d: y[D] = %g", c, out.data[D * 2 + c]);
            CHECK(fabs(out.data[2 * D * 2 + c]   - 0.125) < 1e-6, "ch%d: y[2D] = %g", c, out.data[2 * D * 2 + c]);
            CHECK(fabs(out.data[(D / 2) * 2 + c])         < 1e-9, "ch%d: y[D/2] should be 0", c);
            CHECK(fabs(out.data[(D + 1) * 2 + c])         < 1e-9, "ch%d: y[D+1] should be 0", c);
        }
    }
    audio_free(&in); audio_free(&out);
    return rc;
}

/* ---------- 其餘效果器與共用元件的測試 ---------- */

/* 一段訊號的 RMS 與最大絕對值（聲道 c，[start, start + len)） */
static double rms_of(const audio_t *a, int c, size_t start, size_t len)
{
    double s = 0.0;
    if (start + len > a->frames) return -1.0;
    for (size_t n = start; n < start + len; n++)
        s += a->data[n * a->ch + c] * a->data[n * a->ch + c];
    return sqrt(s / (double)len);
}

static double peak_of(const audio_t *a)
{
    double m = 0.0;
    for (size_t i = 0; i < a->frames * (size_t)a->ch; i++) {
        if (!isfinite(a->data[i])) return INFINITY;   /* NaN／Inf 一律視為失敗 */
        m = fmax(m, fabs(a->data[i]));
    }
    return m;
}

/* FFT：δ[n] 的 DFT 全為 1；cos(2π·3n/16) 只在 k = 3、13 有值（各 N/2）；FFT 後 IFFT 回到原訊號 */
static int test_fft(void)
{
    int rc = T_PASS;
    enum { N = 16 };
    double re[N], im[N], x[N];

    for (int n = 0; n < N; n++) { re[n] = (n == 0); im[n] = 0.0; }
    CHECK(fft(re, im, N, 0) == FX_OK, "fft failed");
    for (int k = 0; k < N; k++)
        CHECK(fabs(re[k] - 1.0) < 1e-12 && fabs(im[k]) < 1e-12, "delta: X[%d] = %g%+gj", k, re[k], im[k]);

    for (int n = 0; n < N; n++) { x[n] = re[n] = cos(2.0 * M_PI * 3 * n / N); im[n] = 0.0; }
    fft(re, im, N, 0);
    for (int k = 0; k < N; k++) {
        double expect = (k == 3 || k == N - 3) ? N / 2.0 : 0.0;
        CHECK(fabs(re[k] - expect) < 1e-9 && fabs(im[k]) < 1e-9, "cos: X[%d] = %g%+gj", k, re[k], im[k]);
    }
    fft(re, im, N, 1);
    for (int n = 0; n < N; n++)
        CHECK(fabs(re[n] - x[n]) < 1e-12 && fabs(im[n]) < 1e-12, "ifft: x[%d] = %g", n, re[n]);

    CHECK(fft(re, im, 12, 0) == FX_EARG, "N = 12 should be rejected");
    return rc;
}

/* eq highshelf 4000 0.7071 6：低頻（100 Hz）增益 0 dB，高頻（15 kHz）增益 +6 dB */
static int test_eq_highshelf(void)
{
    int rc = T_PASS;
    const char *args[] = { "eq", "highshelf", "4000", "0.7071", "6" };
    const double freqs[2] = { 100.0, 15000.0 }, expect[2] = { 0.0, 6.0 };
    for (int i = 0; i < 2; i++) {
        audio_t in, out = {0, 0, 0, NULL};
        if (gen_sine(&in, freqs[i], 0.2, 1.0) != FX_OK) return T_FAIL;
        int r = run(&in, &out, 5, args);
        CHECK(r == FX_OK, "effect returned %d", r);
        if (r == FX_OK) {
            double db = to_db(amp_at(&out, 0, freqs[i], FS / 4, FS / 2) / 0.2);
            CHECK(fabs(db - expect[i]) < 0.5, "%.0f Hz gain %.2f dB, expected %.1f dB", freqs[i], db, expect[i]);
        }
        audio_free(&in); audio_free(&out);
    }
    return rc;
}

/* reverb 1.0 1.0：輸入脈衝，由能量衰減曲線估計 T60，應接近 1 秒。
 * Schroeder 反向積分：E(t) = Σ_{n≥t} y²[n]；取 -5 dB 到 -35 dB 的時間乘以 2 */
static int test_reverb_rt60(void)
{
    int rc = T_PASS;
    const char *args[] = { "reverb", "1.0", "1.0" };
    audio_t in, out = {0, 0, 0, NULL};
    if (gen_impulse(&in, 0.5, 0.5) != FX_OK) return T_FAIL;
    int r = run(&in, &out, 3, args);
    CHECK(r == FX_OK, "effect returned %d", r);
    if (r == FX_OK) {
        CHECK(out.frames >= in.frames + FS, "tail too short: %lu frames", (unsigned long)out.frames);
        double total = 0.0, e = 0.0;
        long t5 = -1, t35 = -1;
        for (size_t n = 0; n < out.frames; n++) total += out.data[2 * n] * out.data[2 * n];
        CHECK(total > 0.0, "output is silent");
        for (size_t n = 0; total > 0.0 && n < out.frames; n++) {
            double db = 10.0 * log10((total - e) / total + 1e-30);   /* n 之後剩下的能量 */
            if (t5  < 0 && db < -5.0)  t5  = (long)n;
            if (t35 < 0 && db < -35.0) t35 = (long)n;
            e += out.data[2 * n] * out.data[2 * n];
        }
        double t60 = 2.0 * (double)(t35 - t5) / FS;
        CHECK(t5 >= 0 && t35 > t5, "decay curve never reached -35 dB");
        CHECK(t60 > 0.8 && t60 < 1.2, "estimated T60 = %.3f s, expected about 1.0 s", t60);
    }
    audio_free(&in); audio_free(&out);
    return rc;
}

/* vibrato 5 2：只改變音高，不改變音量，所以 RMS 不變；
 * 但 1 kHz 的能量被分散到旁帶，載波振幅明顯下降 */
static int test_vibrato(void)
{
    int rc = T_PASS;
    const char *args[] = { "vibrato", "5", "2" };
    audio_t in, out = {0, 0, 0, NULL};
    if (gen_sine(&in, 1000.0, 0.5, 1.0) != FX_OK) return T_FAIL;
    int r = run(&in, &out, 3, args);
    CHECK(r == FX_OK, "effect returned %d", r);
    if (r == FX_OK) {
        CHECK(out.frames == in.frames, "length changed");
        double rms = rms_of(&out, 0, FS / 5, 4 * FS / 5);            /* 整數個 LFO 週期 */
        double car = amp_at(&out, 0, 1000.0, FS / 5, 4 * FS / 5);
        CHECK(fabs(rms - 0.5 / sqrt(2.0)) < 0.01, "RMS %.4f, expected %.4f", rms, 0.5 / sqrt(2.0));
        CHECK(car < 0.3, "carrier amplitude %.4f, expected well below 0.5", car);
    }
    audio_free(&in); audio_free(&out);
    return rc;
}

/* flanger 與 chorus：輸出是原訊號與延遲訊號的加權平均（權重和為 1），
 * 所以峰值不會超過輸入峰值；長度不變；而且確實改變了訊號 */
static int test_delay_mod(const char **args, int argc)
{
    int rc = T_PASS;
    audio_t in, out = {0, 0, 0, NULL};
    if (gen_sine(&in, 1000.0, 0.5, 1.0) != FX_OK) return T_FAIL;
    int r = run(&in, &out, argc, args);
    CHECK(r == FX_OK, "effect returned %d", r);
    if (r == FX_OK) {
        CHECK(out.frames == in.frames, "length changed");
        CHECK(peak_of(&out) <= 0.5 + 1e-9, "peak %.4f exceeds input peak 0.5", peak_of(&out));
        double diff = 0.0;
        for (size_t n = FS / 4; n < in.frames; n++)
            diff = fmax(diff, fabs(out.data[2 * n] - in.data[2 * n]));
        CHECK(diff > 0.05, "output is (almost) identical to input");
    }
    audio_free(&in); audio_free(&out);
    return rc;
}

static int test_flanger(void)
{
    const char *args[] = { "flanger", "0.5", "3" };
    return test_delay_mod(args, 3);
}

static int test_chorus(void)
{
    const char *args[] = { "chorus", "1", "3" };
    return test_delay_mod(args, 3);
}

/* distortion：
 * (1) 輸入 1 kHz，奇對稱的非線性產生 3 kHz 諧波。
 * (2) 輸入 5 kHz，第 7 諧波 35 kHz 會混疊到 44.1 - 35 = 9.1 kHz。
 *     不過取樣（L = 1）時看得到這個成分；4 倍過取樣後應小很多。 */
static int test_distortion(void)
{
    int rc = T_PASS;
    const char *a4[] = { "distortion", "20", "4" }, *a1[] = { "distortion", "20", "1" };
    audio_t in, o1 = {0, 0, 0, NULL}, o4 = {0, 0, 0, NULL};

    if (gen_sine(&in, 1000.0, 0.5, 1.0) != FX_OK) return T_FAIL;
    int r = run(&in, &o4, 3, a4);
    CHECK(r == FX_OK, "effect returned %d", r);
    if (r == FX_OK) {
        CHECK(o4.frames == in.frames, "length changed");
        CHECK(peak_of(&o4) < 1.0, "peak %.3f, output would clip", peak_of(&o4));
        CHECK(amp_at(&o4, 0, 3000.0, 0, FS) > 0.1, "3 kHz harmonic %.4f, expected > 0.1", amp_at(&o4, 0, 3000.0, 0, FS));
    }
    audio_free(&in); audio_free(&o4);

    if (gen_sine(&in, 5000.0, 0.5, 1.0) != FX_OK) return T_FAIL;
    int r1 = run(&in, &o1, 3, a1), r4 = run(&in, &o4, 3, a4);
    CHECK(r1 == FX_OK && r4 == FX_OK, "effect returned %d / %d", r1, r4);
    if (r1 == FX_OK && r4 == FX_OK) {
        double al1 = amp_at(&o1, 0, 9100.0, 0, FS), al4 = amp_at(&o4, 0, 9100.0, 0, FS);
        CHECK(al1 > 0.03, "L=1: 9.1 kHz alias %.4f, expected to be visible", al1);
        CHECK(al4 < al1 / 10.0, "L=4: 9.1 kHz alias %.4f, expected < 1/10 of L=1 (%.4f)", al4, al1);
    }
    audio_free(&in); audio_free(&o1); audio_free(&o4);
    return rc;
}

/* stretch 2：長度變兩倍，1 kHz 仍是 1 kHz */
static int test_stretch(void)
{
    int rc = T_PASS;
    const char *args[] = { "stretch", "2" };
    audio_t in, out = {0, 0, 0, NULL};
    if (gen_sine(&in, 1000.0, 0.5, 1.0) != FX_OK) return T_FAIL;
    int r = run(&in, &out, 2, args);
    CHECK(r == FX_OK, "effect returned %d", r);
    if (r == FX_OK) {
        CHECK(out.frames == 2 * in.frames, "length %lu, expected %lu", (unsigned long)out.frames, (unsigned long)(2 * in.frames));
        double a1 = amp_at(&out, 0, 1000.0, FS / 2, FS), a2 = amp_at(&out, 0, 2000.0, FS / 2, FS);
        CHECK(a1 > 0.35 && a1 < 0.55, "1 kHz amplitude %.4f, expected about 0.5", a1);
        CHECK(a2 < 0.02, "2 kHz amplitude %.4f, expected about 0", a2);
    }
    audio_free(&in); audio_free(&out);
    return rc;
}

/* pitch 12：高八度，1 kHz 變成 2 kHz，長度不變 */
static int test_pitch(void)
{
    int rc = T_PASS;
    const char *args[] = { "pitch", "12" };
    audio_t in, out = {0, 0, 0, NULL};
    if (gen_sine(&in, 1000.0, 0.5, 1.0) != FX_OK) return T_FAIL;
    int r = run(&in, &out, 2, args);
    CHECK(r == FX_OK, "effect returned %d", r);
    if (r == FX_OK) {
        CHECK(out.frames == in.frames, "length changed");
        double a1 = amp_at(&out, 0, 1000.0, FS / 4, FS / 2), a2 = amp_at(&out, 0, 2000.0, FS / 4, FS / 2);
        CHECK(a2 > 0.35 && a2 < 0.55, "2 kHz amplitude %.4f, expected about 0.5", a2);
        CHECK(a1 < 0.02, "1 kHz amplitude %.4f, expected about 0", a1);
    }
    audio_free(&in); audio_free(&out);
    return rc;
}

/* spectrogram：1 kHz 輸入、N = 1024，CSV 每列最大值應在第 round(1000·1024/44100) = 23 欄；
 * 音訊必須原樣通過 */
static int test_spectrogram(void)
{
    int rc = T_PASS;
    const char *args[] = { "spectrogram", "test_tmp.csv" };
    audio_t in, out = {0, 0, 0, NULL};
    if (gen_sine(&in, 1000.0, 0.5, 0.5) != FX_OK) return T_FAIL;
    int r = run(&in, &out, 2, args);
    CHECK(r == FX_OK, "effect returned %d", r);
    if (r == FX_OK) {
        CHECK(out.frames == in.frames, "length changed");
        for (size_t i = 0; out.frames == in.frames && i < in.frames * 2; i++)
            if (out.data[i] != in.data[i]) { CHECK(0, "audio was modified at sample %lu", (unsigned long)i); break; }

        FILE *fp = fopen("test_tmp.csv", "r");
        CHECK(fp != NULL, "CSV not written");
        if (fp) {
            int col = 0, best = -1;
            double v, vmax = -1e300;
            while (fscanf(fp, "%lf", &v) == 1) {             /* 只讀第一列 */
                if (v > vmax) { vmax = v; best = col; }
                col++;
                int ch = fgetc(fp);
                if (ch != ',') break;
            }
            fclose(fp);
            CHECK(col == 513, "row has %d columns, expected 513", col);
            CHECK(best == 23, "peak at column %d, expected 23", best);
        }
    }
    remove("test_tmp.csv");
    audio_free(&in); audio_free(&out);
    return rc;
}

/* 串接：一次執行「eq lowpass 4000 echo 0.1 0.5」應等於分兩次執行 */
static int test_chain(void)
{
    int rc = T_PASS;
    const char *both[] = { "eq", "lowpass", "4000", "echo", "0.1", "0.5" };
    audio_t in, a = {0, 0, 0, NULL}, b = {0, 0, 0, NULL}, c = {0, 0, 0, NULL};
    if (gen_sine(&in, 1000.0, 0.3, 0.5) != FX_OK) return T_FAIL;
    int r1 = run(&in, &a, 6, both);
    int r2 = run(&in, &b, 3, both);
    int r3 = (r2 == FX_OK) ? run(&b, &c, 3, both + 3) : r2;
    CHECK(r1 == FX_OK && r3 == FX_OK, "effects returned %d / %d / %d", r1, r2, r3);
    if (r1 == FX_OK && r3 == FX_OK) {
        CHECK(a.frames == c.frames, "length differs");
        for (size_t i = 0; a.frames == c.frames && i < a.frames * 2; i++)
            if (a.data[i] != c.data[i]) { CHECK(0, "sample %lu differs", (unsigned long)i); break; }
    }
    audio_free(&in); audio_free(&a); audio_free(&b); audio_free(&c);
    return rc;
}

/* 不合法的參數應回傳 FX_EARG，且不留下輸出（畫面上會印出對應的錯誤訊息，屬正常現象） */
static int test_bad_args(void)
{
    int rc = T_PASS;
    const char *unstable[] = { "echo", "0.1", "1.5" };          /* |g| ≥ 1：不穩定 */
    const char *nyquist[]  = { "eq", "lowpass", "30000" };      /* f0 ≥ fs/2 */
    const char *missing[]  = { "tremolo", "5" };                /* 少一個參數 */
    const char *unknown[]  = { "nosuchfx", "1" };
    const char **cases[] = { unstable, nyquist, missing, unknown };
    const int    argcs[] = { 3, 3, 2, 2 };
    audio_t in;
    if (gen_sine(&in, 1000.0, 0.5, 0.1) != FX_OK) return T_FAIL;
    for (int i = 0; i < 4; i++) {
        audio_t out = {0, 0, 0, NULL};
        int r = run(&in, &out, argcs[i], cases[i]);
        CHECK(r == FX_EARG, "'%s': returned %d, expected FX_EARG", cases[i][0], r);
        CHECK(out.data == NULL, "'%s': output left allocated", cases[i][0]);
        audio_free(&out);
    }
    audio_free(&in);
    return rc;
}

/* ---------- 主程式 ---------- */

typedef struct { const char *name; int (*fn)(void); } test_t;

static const test_t tests[] = {
    { "wav roundtrip",    test_wav_roundtrip },
    { "gain -6 dB",       test_gain },
    { "tremolo sideband", test_tremolo },
    { "eq lowpass 4000",  test_eq_lowpass },
    { "echo impulse",     test_echo_impulse },
    { "fft",              test_fft },
    { "eq highshelf +6",  test_eq_highshelf },
    { "reverb T60",       test_reverb_rt60 },
    { "vibrato",          test_vibrato },
    { "flanger",          test_flanger },
    { "chorus",           test_chorus },
    { "distortion alias", test_distortion },
    { "stretch x2",       test_stretch },
    { "pitch +12",        test_pitch },
    { "spectrogram",      test_spectrogram },
    { "chain",            test_chain },
    { "bad arguments",    test_bad_args },
};

int main(void)
{
    int n = (int)(sizeof(tests) / sizeof(tests[0]));
    int count[3] = {0, 0, 0};
    const char *label[3] = { "PASS", "FAIL", "NOT IMPLEMENTED" };

    for (int i = 0; i < n; i++) {
        int r = tests[i].fn();
        if (r < 0 || r > 2) r = T_FAIL;
        count[r]++;
        printf("[%s] %s\n", label[r], tests[i].name);
    }
    printf("\n%d passed, %d failed, %d not implemented (total %d)\n",
           count[T_PASS], count[T_FAIL], count[T_TODO], n);
    return (count[T_FAIL] || count[T_TODO]) ? 1 : 0;
}
