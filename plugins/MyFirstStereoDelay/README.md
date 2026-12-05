# MyFirstStereoDelay — ステレオディレイ

`plugins/MyFirstStereoDelay/`。ピンポン（左右交互）に対応したディレイ。
フィードバック経路に HPF / LPF を入れてあるので、繰り返すたびに暗く・軽くなります。

```
入力
  → 遅延線（TIME、線形補間で読み出し）
  → フィードバック経路: HPF (LOW CUT) → LPF (HIGH CUT) → FEEDBACK
      → ピンポン ON: 左右を入れ替えて書き戻す
  → MIX（ドライとクロスフェード）
  → 出力
```

- TIME は 10 ms〜2000 ms。ノブを動かしたときは 20 ms かけて読み出し位置を動かすので、
  テープのようにピッチが動き、クリックしません
- 遅延線は `shared/WaivesDsp.h` の `DelayLine`（`prepareToPlay()` で 2 秒 + 余白を確保）。
  `processBlock()` 内では確保しません
- ピンポンはフィードバックの行き先を入れ替えるだけなので、左右で別々の遅延線を持ちながら
  同じ時間で回ります。モノラルでは無効
- バイパスは MIX を 0 にするクロスフェード。遅延線はバイパス中も動かし続けるので、
  戻した瞬間に古いテールが飛び出しません
- レイテンシは 0。ドライは入力そのままなので、時間補正は不要

## 信号処理

| 項目 | 内容 |
|------|------|
| 遅延線 | `shared/WaivesDsp.h` の `DelayLine` をチャンネルごとに 1 本。`prepareToPlay()` で 2.05 秒ぶん確保 |
| 読み出し | 線形補間。TIME は `juce::SmoothedValue`（20 ms）で追従 |
| フィードバック | `lowPass(highPass(tap)) * feedback`。係数はブロックごとに RBJ で計算 |
| ピンポン | 書き戻し先を左右で入れ替える（`feedbackSignal[1 - channel]`） |
| スムージング | TIME と MIX は 20 ms |
| レイテンシ | 0 サンプル |
| バイパス | MIX を 0 にするクロスフェード。遅延線は動かし続けるので、戻した瞬間に古いテールが出ない。`processBlockBypassed()` も同じ経路 |

`processBlock()` 内で確保するものは無い。状態は遅延線の `std::vector`（prepare で確保）と
biquad の `float` だけ。
