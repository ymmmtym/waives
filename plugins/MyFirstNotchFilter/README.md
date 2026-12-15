# MyFirstNotchFilter — ステレオノッチフィルター

`plugins/MyFirstNotchFilter/`。任意の周波数を持ち上げずに削るノッチフィルター。
フィードバックの一点鳴き、部屋の共鳴、特定のハム成分などをピンポイントで下げる
のに使います。

```
入力
  → ノッチ（RBJ biquad、チャンネルごとに 1 本）
  → DEPTH（ドライとノッチのブレンド）
  → MIX（BYPASS はドライへ 20 ms クロスフェード）
  → 出力
```

- FREQUENCY は 20〜20000 Hz。ノッチの中心を決めます
- Q は 0.1〜20。大きいほど狭い帯域だけを削ります
- DEPTH は 0〜100 %。0 % は完全なパススルー、100 % でノッチをそのまま掛けます
- 周波数・Q・DEPTH は `juce::SmoothedValue`（20 ms）で追従し、係数は 32 サンプル
  ごとに計算し直します
- レイテンシは 0。テールもありません

## パラメータ

| パラメータ | ID | 範囲 | 既定 | 内容 |
|------------|----|------|------|------|
| Frequency | `frequency` | 20〜20000 Hz | 1000 Hz | ノッチの中心周波数 |
| Q | `q` | 0.1〜20 | 4.0 | ノッチの狭さ |
| Depth | `depth` | 0〜100 % | 100 % | ドライとノッチのブレンド |
| Bypass | `bypass` | On / Off | Off | ドライへ 20 ms でクロスフェード |

## 信号処理

| 項目 | 内容 |
|------|------|
| フィルタ | `shared/WaivesDsp.h` の `notch()`（RBJ cookbook、0 dB ピークゲイン） |
| 状態 | `shared/WaivesDsp.h` の `Biquad`（transposed direct form II、float 2 個） |
| 再計算 | 32 サンプルごと。周波数と Q はスムージング後の値を使う |
| DEPTH | `dry + depth × (notched − dry)`。0 % は恒等、100 % はフルノッチ |
| スムージング | FREQUENCY / Q / DEPTH / バイパスの MIX は 20 ms |
| レイテンシ | 0 サンプル |
| テール | 0 秒 |

`processBlock()` 内で確保するものは無い。`Biquad` の状態と `float` の
スムージング値だけを更新します。
