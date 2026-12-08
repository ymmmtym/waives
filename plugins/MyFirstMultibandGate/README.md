# MyFirstMultibandGate — 3 バンドのマルチバンドゲート

低域・中域・高域を Linkwitz-Riley（LR4）で 3 分割し、それぞれに独立したゲートを
掛けるプラグイン。ドラムのバスで「キックだけ残してハイハットの被りを落とす」、
「ベースの鳴っていない帯域のノイズを閉じる」といった使い方を想定している。
全帯域が開いているときは分割がオールパスとして合成されるので、レベルは動かない。

## パラメータ

| ID | 表示 | 範囲 | 既定 | 内容 |
|----|------|------|------|------|
| `lowSplit`  | Low split  | 40 Hz – 800 Hz（対数）  | 200 Hz  | 低域と中域の分割周波数 |
| `highSplit` | High split | 400 Hz – 16 kHz（対数） | 2 kHz   | 中域と高域の分割周波数 |
| `threshold` | Threshold  | -80 – 0 dB             | -30 dB  | 帯域が開くレベル |
| `range`     | Range      | 0 – 80 dB              | 40 dB   | 閉じた帯域をどこまで下げるか。0 dB でゲート自体を無効化 |
| `attack`    | Attack     | 0.1 – 100 ms（対数）    | 2 ms    | 開く速さ |
| `release`   | Release    | 5 – 2000 ms（対数）     | 150 ms  | 閉じる速さ（検波器の落ち方も同じ時定数） |
| `listen`    | Listen     | Off / Low / Mid / High | Off     | 帯域ソロ。ゲートのゲインは掛けずに帯域そのものを聴く |
| `bypass`    | Bypass     | on / off               | off     | ドライへクロスフェードして素通し |

`highSplit` が `lowSplit` の 1.5 倍未満になると、その下限にクランプされる
（中域が消えるより、順序を保つほうが良いため）。

## 信号処理

- **分割** `Source/MultibandGateDsp.h` の `Split` / `Crossover`。LR4（バターワース 2 段、
  Q = 0.7071）を 2 か所に置き、`low = LP(lowSplit)`、
  `mid = LP(highSplit)` を `HP(lowSplit)` に通したもの、`high = HP(highSplit)` を
  `HP(lowSplit)` に通したもの。分割係数の再計算は 32 サンプルごと。
- **検波** 帯域ごとに L/R の絶対値の最大値を取り、ステレオリンクで 1 つのエンベロープを
  動かす。片側だけが大きいときにゲートが閉じて定位が動くのを防ぐ。検波器は
  瞬時に上がり、`release` の時定数で落ちる。
- **ゲート** エンベロープを dB に直し、`threshold` を 3 dB のヒステリシスで跨いだときに
  開閉を決める。ゲインは dB 領域で `attack` / `release` の一次平滑を掛けるので、
  レンジが深くても閉じ際にチャープしない。`range = 0 dB` は「ゲート無効」として
  クロスオーバーごと迂回する。
- **バイパス** 20 ms の `SmoothedValue` でドライへクロスフェードする。このプラグインは
  レイテンシを持たないので、`processBlockBypassed()` も同じ経路でドライを出す。

すべてのバッファと係数は `prepareToPlay()` で用意し、`processBlock()` の中では
確保もロックもしない。エディタは `Timer` で 10 Hz にゲインリダクションを表示する。
