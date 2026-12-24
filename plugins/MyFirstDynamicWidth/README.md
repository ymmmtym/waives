# MyFirstDynamicWidth — サイド信号に追従するダイナミック・ステレオ幅

`plugins/MyFirstDynamicWidth/`。ミッド / サイドのワイドナーにサイド信号の
エンベロープ検出を組み合わせた、マスタリング / ミックス用の幅調整です。
静かなパッセージでは広がり、大きなトランジェントでは静的設定の幅に戻るので、
「広いけど五月蝿い」を避けられます。

```
入力 L/R
  → M/S 変換（mid = (L+R)/2, side = (L-R)/2）
  → サイドのピーク検出（ATTACK / RELEASE）
  → OPENING = clamp((THRESHOLD - sideLevelDb) / 20 dB, 0, 1)
  → sideGain = WIDTH × (1 + DYNAMICS × OPENING)
  → BASS MONO: side の低域をハイパスで除去
  → mid ± side × sideGain
  → OUTPUT トリム
  → バイパスのクロスフェード
  → 出力 L/R
```

- **静的 WIDTH だけを使うと、`MyFirstStereoWidener` と同じ M/S ワイドナー**として
  動きます。`DYNAMICS 0 %` がデフォルトで、素の幅調整として使えます
- **DYNAMICS を上げるほど、サイドが THRESHOLD より静かなときに幅が開きます**。
  大きいサイド成分（＝もともと広い / 位相の開いた音）では WIDTH のままなので、
  サビで広がりすぎる、ということが起きません
- 検出はサイドの**ピーク**（1 ポール、ATTACK / RELEASE）で、左右リンクです。
  片側だけが暴れても幅がばたつかないよう、サイド成分そのものを見ています
- **BASS MONO** はサイドの低域を `waives::dsp::highPass`（12 dB/oct）で落とすので、
  幅を広げてもキックとベースはセンターに残ります。`Off`（デフォルト）で無効です
- WIDTH 0 % はサイドが完全に 0 になり、出力は **mid のみ = モノラル**になります
- 幅・ダイナミクス・出力は `juce::SmoothedValue`（20 ms）で追従し、クリックを出しません
- レイテンシは 0 サンプル。バイパスはドライへのクロスフェードで、時間ずれがありません

## パラメータ

| 表示名 | ID | 範囲 | デフォルト | 説明 |
|--------|-----|------|-----------|------|
| Width | `width` | 0 – 200 % | 100 % | サイドの静的ゲイン。0 % でモノ、200 % でサイド 2 倍 |
| Dynamics | `dynamics` | 0 – 100 % | 0 % | しきい値より静かなサイドをどこまで広げるか |
| Threshold | `threshold` | -60 – 0 dB | -20 dB | ダイナミックな広がりが始まるサイドのレベル |
| Attack | `attack` | 1 – 200 ms | 10 ms | 検出がサイドに追従する速さ |
| Release | `release` | 20 – 1000 ms | 200 ms | サイドが下がったあと幅が戻る速さ |
| Bass Mono | `bassMono` | Off / 20 – 500 Hz | Off | ここ以下をセンターに残す（サイドのハイパス） |
| Output | `output` | -24 – +24 dB | 0 dB | 幅段のあとの出力トリム |
| Bypass | `bypass` | off / on | off | 20 ms クロスフェード付きの素通し |

`DYNAMICS 0 %`（デフォルト）では検出結果がゲインに影響しないため、WIDTH と
BASS MONO だけの静的なワイドナーとして動作します。

## 信号処理

| 項目 | 内容 |
|------|------|
| M/S | `mid = 0.5 * (L + R)`、`side = 0.5 * (L - R)`。復元は `mid ± side * gain` |
| 検出 | サイドの全波整流 → 1 ポール（ATTACK / RELEASE 切替）。`-100 dB` を下限に dB 化 |
| ダイナミクス | `opening = clamp((threshold - sideDb) / 20, 0, 1)`、`gain = width * (1 + dynamics * opening)` |
| ゲイン上限 | `gain` は 4.0 でクランプ（200 % × 2 倍を超えない） |
| BASS MONO | サイドのみ `waives::dsp::highPass`（Q = 0.7071）。ブロックごとに再計算し、On/Off の切替時に状態をリセット |
| スムージング | width / dynamics / output / wet は `juce::SmoothedValue`（20 ms） |
| レイテンシ | 0 サンプル |
| バイパス | 遅延が無いのでドライへのクロスフェードがそのまま時間整合する。`processBlockBypassed()` も同じ経路 |
| モノラル | サイドが無いので M/S 段を通さず、出力トリムとバイパスのみ |

`processBlock()` 内で確保するものは無い。検出器とハイパスは固定サイズの
`float` ステートだけで、係数の更新は `std::array<float,5>` の代入のみ。

## テスト

ヘッドレステストは、`WIDTH 100 % / DYNAMICS 0 % / BASS MONO Off` が素通しに
なること、200 % でサイドが +6 dB・mid が変わらないこと、0 % で完全なモノラルに
なること、DYNAMICS が静かなサイドだけを広げること、BASS MONO が 60 Hz の
サイドを 15 dB 以上落として 5 kHz を変えないこと、OUTPUT トリム、両方の
バイパス経路、モノラルレイアウト、無音と急なパラメータ変更での安定性、
状態の保存・復元、パラメータの text 往復、エディタの配置を確認している。
