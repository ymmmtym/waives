# MyFirstMultiTapDelay — マルチタップ・ディレイ

`plugins/MyFirstMultiTapDelay/`。TAP SPACING で決めた間隔に最大 8 個のタップを並べる
リズムディレイ。タップごとにレベルが DECAY dB ずつ下がり、WIDTH で左右に振り分け、
フィードバックは LOW CUT / HIGH CUT で整えます。

```
入力
  → 遅延線（TAP SPACING × タップ番号 で読み出し、線形補間）
  → タップ合計（偶数タップは左、奇数タップは右へ WIDTH の分だけ寄せる）
  → フィードバック経路: (タップ合計 / タップ数) → HPF (LOW CUT) → LPF (HIGH CUT) → FEEDBACK
  → MIX（ドライとクロスフェード）
  → 出力
```

## パラメータ

| ID | 表示 | 範囲 | 既定 | 内容 |
|----|------|------|------|------|
| `time` | Tap Spacing | 20〜500 ms | 120 ms | タップ間隔。タップ n は `time × n` の位置に出る |
| `taps` | Taps | 2〜8 | 4 | タップ数 |
| `decay` | Tap Decay | 0〜12 dB | 6 dB | 1 つ前のタップからのレベル差 |
| `feedback` | Feedback | 0〜90 % | 25 % | タップ合計を遅延線へ戻す量 |
| `lowCut` | Low Cut | 20〜1000 Hz | 120 Hz | フィードバック経路のハイパス |
| `highCut` | High Cut | 1〜18 kHz | 9 kHz | フィードバック経路のローパス |
| `width` | Width | 0〜100 % | 100 % | タップの左右への振り分け量 |
| `mix` | Mix | 0〜100 % | 30 % | ドライとタップのバランス |
| `bypass` | Bypass | on/off | off | ドライへクロスフェード |

## 信号処理

- 遅延線は `shared/WaivesDsp.h` の `DelayLine`。`prepareToPlay()` で
  `TAP SPACING の最大値 × 最大タップ数 + 余白`（4.5 秒）を確保し、
  `processBlock()` では確保もロックもしない。
- TAP SPACING は `juce::SmoothedValue` で 20 ms かけて追従するので、ノブを回すと
  テープのようにピッチが動き、クリックしません。
- タップの読み出しは線形補間。間隔が整数サンプルに落ちる設定では、タップは
  1 サンプル幅のインパルスのまま出ます。
- フィードバックは「タップ合計 ÷ タップ数」を書き戻すので、ループ利得は
  FEEDBACK 以下に収まります。8 タップ・DECAY 0 dB・FEEDBACK 90 % でも発振しません。
- フィードバック経路の biquad 係数は 32 サンプルごとに更新します（毎サンプルは不要）。
- MIX 0 % とホストバイパスはドライをそのまま返します。このプラグインはレイテンシを
  報告しないので、遅延補正は不要です。
- `processBlock()` の先頭で `juce::ScopedNoDenormals` を置き、無音が続いても
  非正規化数で処理が遅くならないようにしています。

## テスト

`tests/ProcessorTest.cpp` が実物の `AudioProcessor` をホスト無しで動かします。

- インパルス応答のタップが `TAP SPACING × n` の位置に 1 サンプル幅で出る
- DECAY がタップごとに 6 dB 下がる（比が 1/2、1/4）
- FEEDBACK 0 % では繰り返しが出ず、70 % では出る
- 最大タップ数・最大 FEEDBACK でも有界で NaN にならない
- MIX 0 % はビット一致のパススルー
- ホストバイパスはドライをビット一致で返す
- モノラルでも有限の出力
- パラメータの文字列が値へ戻る（clap-validator の param-conversions 用）
- 保存した状態が読み直せる
