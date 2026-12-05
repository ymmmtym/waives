# MyFirstMultibandCompressor — 3 バンド・コンプレッサー

`plugins/MyFirstMultibandCompressor/`。低域・中域・高域を別々のしきい値とレシオで圧縮する。
クロスオーバーは 4 次 Linkwitz-Riley（LR4）。

```
入力
  → LP4(LOW XOVER)                     → 低域
  → HP4(LOW XOVER) → LP4(HIGH XOVER)   → 中域
  → HP4(LOW XOVER) → HP4(HIGH XOVER)   → 高域
  → 各バンド: ピーク検出 → しきい値 / レシオ → アタック / リリース包絡
  → 3 バンドを加算 → OUTPUT → MIX → 出力
```

- 中域と高域はどちらも `HP4(LOW XOVER)` から分岐するので、3 バンドの合計は LR4 の
  all-pass になる。圧縮しない状態（全バンド 1:1）ではレベルが平坦なまま
- 検出は左右の絶対値の大きい方を使うステレオリンク。包絡はバンドごとに 1 本なので、
  片側だけが大きいときも定位が動かない
- クロスオーバー周波数が変わったときだけ係数を更新する。LOW が HIGH を追い越さないよう
  `HIGH >= LOW * 1.05` にクランプする
- レイテンシは 0 サンプル。MIX 0 % とホスト側バイパスはドライに一致する。
  3 バンドの合計は LR4 の all-pass なので位相は周波数ごとに回るが、これは一定の遅延では
  ないため `setLatencySamples()` では補正できない。MIX を中間にすると、位相の回った
  圧縮音とドライを混ぜるので、クロスオーバー付近で打ち消しが起きることがある

## パラメータ

| 表示名 | ID | 範囲 | デフォルト | 説明 |
|--------|-----|------|-----------|------|
| Low Crossover | `crossoverLow` | 60 – 800 Hz | 200 Hz | 低域と中域の境目 |
| High Crossover | `crossoverHigh` | 800 – 8000 Hz | 2000 Hz | 中域と高域の境目 |
| Low Threshold | `thresholdLow` | -60 – 0 dB | -20 dB | 低域が圧縮を始めるレベル |
| Mid Threshold | `thresholdMid` | -60 – 0 dB | -20 dB | 中域が圧縮を始めるレベル |
| High Threshold | `thresholdHigh` | -60 – 0 dB | -20 dB | 高域が圧縮を始めるレベル |
| Low Ratio | `ratioLow` | 1 – 20 : 1 | 2 : 1 | 低域の圧縮比 |
| Mid Ratio | `ratioMid` | 1 – 20 : 1 | 2 : 1 | 中域の圧縮比 |
| High Ratio | `ratioHigh` | 1 – 20 : 1 | 2 : 1 | 高域の圧縮比 |
| Attack | `attack` | 0.1 – 100 ms | 10 ms | 3 バンド共通のアタック |
| Release | `release` | 10 – 1000 ms | 150 ms | 3 バンド共通のリリース |
| Output | `output` | -12 – +12 dB | 0 dB | バンド加算後の出力ゲイン |
| Mix | `mix` | 0 – 100 % | 100 % | ドライと圧縮音のブレンド |
| Bypass | `bypass` | off / on | off | 20 ms クロスフェード付きの素通し |

ヘッドレステストは、全バンド 1:1 でクロスオーバー合計が ±0.05 dB に収まること、
80 Hz の大音量が低域だけで約 15 dB 下がること、同じ設定で 5 kHz が動かないこと、
1 kHz が中域だけで下がること、Mix 0 % と各バイパス経路がドライに一致すること、
出力トリム、速いアタックほど早く下がること、メーターのピークホールド、
表示文字列の往復、状態の保存・復元、エディタのノブを確認している。

## 信号処理

| 項目 | 内容 |
|------|------|
| クロスオーバー | LR4（Butterworth Q = 0.7071 の biquad 2 段）。低域 = LP4(low)、中域 = HP4(low)→LP4(high)、高域 = HP4(low)→HP4(high) |
| 検出 | バンドごとに左右の `abs()` の大きい方。ゲインは 1 本を両チャンネルに掛ける |
| ゲイン計算 | dB 領域で `(1 - 1/ratio) * over`。しきい値以下は 1.0 |
| 包絡 | 1 ポール。目標ゲインが現在値より小さいときアタック係数、大きいときリリース係数 |
| スムージング | Output と Mix は `juce::SmoothedValue`（20 ms） |
| レイテンシ | 0 サンプル |
| バイパス | 遅延が無いので Mix を 0 にするクロスフェードが時間整合する。`processBlockBypassed()` も同じ経路 |
| メーター | `std::atomic<float>` のピークホールド。読むたびに 0 へ exchange する |

`processBlock()` 内で確保するものは無い。フィルタの状態は `Biquad` の `float` 2 つだけ。
