# MyFirstStereoWidener — ステレオ・ワイドナー

`plugins/MyFirstStereoWidener/`。ミッド / サイドで側面成分だけを操作するワイドナー。
幅を広げすぎたときの低域のぼやけを抑えるベースモノと、出力トリム / ミックスを持つ。

```
入力 L/R
  → side = (L - R) / 2
  → BASS MONO: side の低域をローパスして取り除く（低域をセンターへ）
  → WIDTH: side を 0 – 200 % で増減
  → L = L + (width × side - side), R = R - (width × side - side)
  → OUTPUT
  → MIX（ドライとクロスフェード）
  → 出力
```

- **Width 100 % / Bass Mono off / Output 0 dB / Mix 100 % は完全な素通し**。
  side を元の L/R からの差分として扱うので、100 % のとき delta が厳密に 0 になります
- **Bass Mono** は side に 12 dB/oct のローパスを掛け、その分を side から引きます。
  低域の側面成分だけが消え、5 kHz 以上の side はほぼそのまま残ります
- モノラル入力では Width は効きません（side が 0 のため）。Output と Mix は有効です
- バイパスは 20 ms のクロスフェード。レイテンシは 0 サンプルなので時間軸はずれません

## パラメータ

| 表示名 | ID | 範囲 | デフォルト | 説明 |
|--------|-----|------|-----------|------|
| Width | `width` | 0 – 200 % | 100 % | side のゲイン。0 % でモノ、200 % で side 2 倍 |
| Bass Mono | `bassMono` | 0 – 300 Hz | Off (0 Hz) | この周波数以下の side をセンターへ畳む |
| Output | `output` | -24 – +24 dB | 0 dB | ワイド化後の出力ゲイン |
| Mix | `mix` | 0 – 100 % | 100 % | ドライとワイド化音のブレンド |
| Bypass | `bypass` | off / on | off | 20 ms クロスフェード付きの素通し |

ヘッドレステストは、中立設定が完全な素通しになること、Width 200 % で L - R が 2 倍に
なること、Width 0 % でモノになること、Bass Mono が 40 Hz の side を消して 5 kHz を
残すこと、Output -6 dB がレベルを半分にすること、Mix 0 % と各バイパス経路がドライに
一致すること、モノラルで Width が無視されること、状態の保存・復元、エディタのノブを
確認している。

## 信号処理

| 項目 | 内容 |
|------|------|
| サイド信号 | `side = (L - R) / 2` を 1 本だけ作り、左右へ同じ delta を足し引きする |
| ベースモノ | side に RBJ ローパス（Q 0.707）を掛け、その分を side から引く。低域の側面成分だけが消える |
| 幅 | `delta = width × shapedSide - side`。100 % で delta が厳密に 0 になる |
| スムージング | Width / Bass Mono / Output / Mix は `juce::SmoothedValue`（20 ms） |
| レイテンシ | 0 サンプル |
| バイパス | Mix を 0 にするクロスフェード。`processBlockBypassed()` も同じ経路 |
| モノラル | Width は無効、Output と Mix は有効 |

`processBlock()` 内で確保するものは無い。状態は `Biquad` 1 つと `SmoothedValue` だけ。
