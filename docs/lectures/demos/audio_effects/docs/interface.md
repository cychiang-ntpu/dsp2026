# 效果器介面

    ./fx in.wav out.wav effect1 [params...] [effect2 [params...] ...]
    ./fx --list

- 輸入為 16-bit PCM WAV；輸出的取樣率、聲道數與位元數同輸入。
- 效果器由左到右依序套用；參數字串不可與任何效果器名稱相同。
- 成功時回傳 0；參數錯誤或檔案錯誤時印出訊息、回傳非 0，且不產生輸出檔。
- `fx --list` 每列印出一個效果器：「名稱 + 空白 + 參數說明」。
- 圖形介面會直接呼叫 `fx` 並讀 `--list` 的輸出，所以效果器名稱與既有參數的順序、單位不要更改；
  要擴充時，在既有參數之後新增有預設值的選用參數。

`[ ]` 內為選用參數，等號後為預設值。

## gain

    gain <dB>

| 參數 | 單位 | 範圍 | 預設 | 說明 |
|---|---|---|---|---|
| dB | dB | 任意 | 必填 | y[n] = 10^(dB/20) · x[n] |

輸出長度：同輸入。

## eq

    eq <lowpass|highpass|bandpass|lowshelf|highshelf> <f0_Hz> [Q=0.7071] [gain_dB=0]

| 參數 | 單位 | 範圍 | 預設 | 說明 |
|---|---|---|---|---|
| type | — | 五選一 | 必填 | 濾波器類型 |
| f0_Hz | Hz | 0 < f0 < fs/2 | 必填 | 截止／中心頻率 |
| Q | — | > 0 | 0.7071 | 品質因數；0.7071 為二階 Butterworth |
| gain_dB | dB | 任意 | 0 | 僅 lowshelf、highshelf 使用 |

二階 IIR（biquad）。輸出長度：同輸入。

## echo

    echo <delay_s> <feedback>

| 參數 | 單位 | 範圍 | 預設 | 說明 |
|---|---|---|---|---|
| delay_s | 秒 | > 0 | 必填 | 回音間隔 |
| feedback | — | −1 < g < 1 | 必填 | y[n] = x[n] + g·y[n−D] |

輸出長度：輸入加上回音衰減到 −60 dB 所需的時間，最多加 10 秒。
峰值增益為 1/(1−|g|)，輸入很大聲時會削波，可在前面接 `gain`。

## reverb

    reverb <rt60_s> [mix=0.3]

| 參數 | 單位 | 範圍 | 預設 | 說明 |
|---|---|---|---|---|
| rt60_s | 秒 | > 0 | 必填 | 殘響衰減 60 dB 所需時間 |
| mix | — | 0–1 | 0.3 | y = (1 − mix)·x + mix·殘響 |

Schroeder 殘響：4 個並聯 comb 加 2 個串接 all-pass。輸出長度：輸入加 rt60 + 0.1 秒。

## tremolo

    tremolo <rate_Hz> <depth>

| 參數 | 單位 | 範圍 | 預設 | 說明 |
|---|---|---|---|---|
| rate_Hz | Hz | > 0 | 必填 | LFO 頻率 |
| depth | — | 0–1 | 必填 | 增益在 1 − depth 與 1 之間擺動 |

輸出長度：同輸入。

## vibrato

    vibrato <rate_Hz> <width_ms>

| 參數 | 單位 | 範圍 | 預設 | 說明 |
|---|---|---|---|---|
| rate_Hz | Hz | > 0 | 必填 | LFO 頻率 |
| width_ms | 毫秒 | > 0 | 必填 | 延遲擺動的幅度（正負各 width_ms） |

輸出長度：同輸入（整體延遲約 width_ms）。

## flanger

    flanger <rate_Hz> <depth_ms> [feedback=0] [mix=0.5]

| 參數 | 單位 | 範圍 | 預設 | 說明 |
|---|---|---|---|---|
| rate_Hz | Hz | > 0 | 必填 | LFO 頻率 |
| depth_ms | 毫秒 | > 0 | 必填 | 延遲在 1 ms 與 1 ms + depth_ms 之間擺動 |
| feedback | — | −1 < g < 1 | 0 | 回授增益 |
| mix | — | 0–1 | 0.5 | y = (1 − mix)·x + mix·延遲訊號 |

輸出長度：同輸入。

## chorus

    chorus <rate_Hz> <depth_ms> [mix=0.5]

| 參數 | 單位 | 範圍 | 預設 | 說明 |
|---|---|---|---|---|
| rate_Hz | Hz | > 0 | 必填 | LFO 頻率 |
| depth_ms | 毫秒 | 0 < depth < 20 | 必填 | 延遲在 20 ms ± depth_ms 之間擺動 |
| mix | — | 0–1 | 0.5 | y = (1 − mix)·x + mix·三個 voice 的平均 |

輸出長度：同輸入。

## distortion

    distortion <drive_dB> [oversample=4]

| 參數 | 單位 | 範圍 | 預設 | 說明 |
|---|---|---|---|---|
| drive_dB | dB | 任意 | 必填 | 非線性之前的增益；越大越接近方波 |
| oversample | 倍 | 整數 1–16 | 4 | 過取樣倍率 L；1 表示不過取樣 |

y = 0.9·tanh(g·x)。輸出長度：同輸入（低通濾波器的延遲已補回）。

## stretch

    stretch <ratio>

| 參數 | 單位 | 範圍 | 預設 | 說明 |
|---|---|---|---|---|
| ratio | 倍 | 0.25–4 | 必填 | 輸出長度為輸入的 ratio 倍，音高不變 |

輸出長度：round(ratio × 輸入長度)。

## pitch

    pitch <semitones>

| 參數 | 單位 | 範圍 | 預設 | 說明 |
|---|---|---|---|---|
| semitones | 半音 | −24–24 | 必填 | 頻率乘上 2^(semitones/12)，可以是小數 |

輸出長度：同輸入。

## spectrogram

    spectrogram <out.csv> [N=1024] [hop=256]

| 參數 | 單位 | 範圍 | 預設 | 說明 |
|---|---|---|---|---|
| out.csv | 檔名 | — | 必填 | 輸出的 CSV 檔 |
| N | 點 | 2 的冪次 | 1024 | FFT 點數 |
| hop | 點 | ≥ 1 | 256 | frame 間隔 |

音訊原樣通過，輸出長度同輸入。
CSV 格式：每列一個 frame，共 N/2 + 1 欄，內容為 20·log10|X[m, k]|（dB）；多聲道先平均成單聲道。
第 m 列對應時間 m·hop/fs，第 k 欄對應頻率 k·fs/N。用 Python 繪圖：

```python
import numpy as np, matplotlib.pyplot as plt
S = np.loadtxt("s.csv", delimiter=",")
plt.imshow(S.T, origin="lower", aspect="auto", extent=[0, len(S) * 256 / 44100, 0, 22050])
plt.xlabel("time (s)"); plt.ylabel("frequency (Hz)"); plt.show()
```

## 範例

    ./fx input.wav output.wav eq lowpass 4000 echo 0.3 0.5 reverb 0.8
