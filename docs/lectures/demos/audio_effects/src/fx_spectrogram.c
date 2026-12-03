/* fx_spectrogram.c — 頻譜顯示／Spectrogram 輸出
 *
 *   spectrogram <out.csv> [N=1024] [hop=256]
 *   例：spectrogram before.csv echo 0.3 0.5 spectrogram after.csv
 *
 * 音訊原樣通過（out = in），另外把短時頻譜寫成 CSV，可放在效果器串接的任何位置，
 * 用來比較處理前後的頻譜。繪圖用 Python（matplotlib 的 imshow / pcolormesh）。
 *
 * 短時傅立葉轉換（time-dependent Fourier transform）：
 *
 *   X[m, k] = Σ_{n=0}^{N-1} x[n + mR] w[n] e^{-j2πkn/N}，  k = 0..N/2
 *
 *   m：frame 編號，對應時間 t = mR/fs
 *   k：頻率 bin，對應頻率 f = k·fs/N
 *   w[n]：分析視窗（Hann 或 Hamming）；R：hop
 *
 * 輸出 dB 值：
 *
 *   S[m, k] = 20 log10( |X[m, k]| + ε )
 *
 * 時間與頻率解析度的取捨：
 *   N 越大，頻率解析度 fs/N 越細，但每個 frame 涵蓋 N/fs 秒，時間上越模糊。
 *   視窗決定主瓣寬度（頻率解析度）與旁瓣高度（洩漏）。
 *
 * CSV 格式（固定，見 docs/interface.md）：
 *   每列一個 frame，共 N/2 + 1 欄；多聲道先混成單聲道 (L + R)/2。
 *
 * 實作細節：Hann 視窗；輸入比 N 短時補零輸出一個 frame。
 *
 * 參考文獻：
 *   [2] Oppenheim & Schafer, Discrete-Time Signal Processing, 3rd ed.,
 *       Sec. 10.3（The Time-Dependent Fourier Transform）、Sec. 10.2（視窗的影響）。
 *   [6] F. J. Harris, "On the use of windows for harmonic analysis with the discrete
 *       Fourier transform," Proc. IEEE, vol. 66, no. 1, pp. 51–83, 1978.
 *   [15] J. B. Allen and L. R. Rabiner, "A unified approach to short-time Fourier analysis
 *        and synthesis," Proc. IEEE, vol. 65, no. 11, pp. 1558–1564, 1977.
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "fx.h"
#include "dsp_util.h"

int fx_spectrogram(const audio_t *in, audio_t *out, int argc, char **argv)
{
    double dN, dhop;
    if (argc < 1 || argc > 3) return FX_EARG;
    const char *csv_path = argv[0];
    if (fx_arg_double(argc, argv, 1, 1024.0, &dN)   != FX_OK) return FX_EARG;
    if (fx_arg_double(argc, argv, 2, 256.0,  &dhop) != FX_OK) return FX_EARG;
    int N = (int)dN, hop = (int)dhop;
    if (N < 2 || (N & (N - 1)) != 0 || hop < 1) {
        fprintf(stderr, "spectrogram: N must be a power of 2 and hop >= 1\n");
        return FX_EARG;
    }

    double *w  = malloc((size_t)N * sizeof(double));
    double *re = malloc((size_t)N * sizeof(double));
    double *im = malloc((size_t)N * sizeof(double));
    FILE   *fp = fopen(csv_path, "w");
    if (!w || !re || !im || !fp || window_fill(w, N, WIN_HANN) != FX_OK) {
        if (!fp) perror(csv_path);
        if (fp) fclose(fp);
        free(w); free(re); free(im);
        return fp ? FX_ENOMEM : FX_EIO;
    }

    /* frame 數：輸入比 N 短時仍輸出一個 frame（不足的部分補零） */
    size_t nframes = (in->frames >= (size_t)N) ? 1 + (in->frames - (size_t)N) / (size_t)hop : 1;

    for (size_t m = 0; m < nframes; m++) {
        /* 取出第 m 個 frame：多聲道先平均成單聲道，再乘上視窗 */
        for (int n = 0; n < N; n++) {
            size_t idx = m * (size_t)hop + (size_t)n;
            double s = 0.0;
            if (idx < in->frames)
                for (int c = 0; c < in->ch; c++) s += in->data[idx * in->ch + c];
            re[n] = w[n] * s / in->ch;
            im[n] = 0.0;
        }
        fft(re, im, N, 0);

        /* 實數訊號的頻譜共軛對稱，只需輸出 k = 0..N/2 */
        for (int k = 0; k <= N / 2; k++) {
            double mag = sqrt(re[k] * re[k] + im[k] * im[k]);
            fprintf(fp, "%.2f%c", 20.0 * log10(mag + 1e-12), k == N / 2 ? '\n' : ',');
        }
    }

    fclose(fp);
    free(w); free(re); free(im);
    return audio_copy(in, out);   /* 音訊原樣通過 */
}
