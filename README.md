# waives

[![build](https://github.com/ymmmtym/waives/actions/workflows/build.yml/badge.svg)](https://github.com/ymmmtym/waives/actions/workflows/build.yml)
[![release](https://github.com/ymmmtym/waives/actions/workflows/release.yml/badge.svg)](https://github.com/ymmmtym/waives/releases)
[![license: AGPL v3](https://img.shields.io/badge/license-AGPL--3.0-blue.svg)](LICENSE)

JUCE 製オーディオプラグインのモノレポ。プラグインは 1 ディレクトリ 1 本で `plugins/` 以下に並ぶ。
Linux では VST3 / CLAP / スタンドアローンを、macOS では加えて AU をビルドする。

| プラグイン | 内容 | 形式 |
|-----------|------|------|
| [`MyFirstMasteringEQ`](plugins/MyFirstMasteringEQ/) | 8 バンド・ピーキング EQ（マスタリング用） | VST3 / CLAP / Standalone / AU |
| [`MyFirstTapeMachine`](plugins/MyFirstTapeMachine/) | テープ・シミュレーター（サチュレーション / ワウ・フラッター / ヒス） | VST3 / CLAP / Standalone / AU |
| [`MyFirstTubeAmp`](plugins/MyFirstTubeAmp/) | 真空管アンプ（2 段の真空管 / トーン・スタック / サグ / キャビネット） | VST3 / CLAP / Standalone / AU |
| [`MyFirstBusCompressor`](plugins/MyFirstBusCompressor/) | ステレオリンクのバスコンプレッサー（ソフトニー / メイクアップ / ミックス） | VST3 / CLAP / Standalone / AU |
| [`MyFirstChorus`](plugins/MyFirstChorus/) | ステレオ・コーラス（直角位相 LFO / フィードバック / ミックス） | VST3 / CLAP / Standalone / AU |
| [`MyFirstNoiseGate`](plugins/MyFirstNoiseGate/) | ノイズゲート（ヒステリシス / ホールド / 検出用 HPF） | VST3 / CLAP / Standalone / AU |
| [`MyFirstTransientShaper`](plugins/MyFirstTransientShaper/) | トランジェント・シェイパー（アタック / サステイン / 検出窓） | VST3 / CLAP / Standalone / AU |

```
plugins/<PluginName>/
├── CMakeLists.txt       # そのプラグインの差分だけを書く
├── Source/              # AudioProcessor / PluginEditor / DSP
└── tests/               # ヘッドレステスト（ctest に自動登録）
```

共通部分（JUCE の取得、出力フォーマット、警告フラグ、テスト用ハーネス）は
`CMakeLists.txt` と `cmake/WaivesPlugin.cmake` にまとめてある。

## プラグイン

### MyFirstMasteringEQ — 8 バンド・ピーキング EQ

`plugins/MyFirstMasteringEQ/`。バンドごとの Frequency / Gain / Q と Band Bypass、
バンド選択付きのノブ UI、8 バンドの合成カーブを描く周波数特性グラフ
（ノードをドラッグして操作できる）、10 ms クロスフェード付きのバイパス
（全体 / バンド単位）、バンド単位のソロ、**A/B 比較**、**スペクトラム表示**、
**2x / 4x オーバーサンプリング**を実装している。

#### オーバーサンプリング

バンドのフィルタを、セッションのサンプルレートの **2 倍 / 4 倍**で動かせる。
高い帯域のピーキングが Nyquist 近くで歪まなくなります（マスタリングでは 10 kHz 以上の
ブーストで差が出ます）。既定は **1x（オフ）** で、既存セッションの音は変わりません。

- パラメータ ID は `oversampling`（choice: `1x` / `2x` / `4x`）。v0.5.0 で追加したので
  バージョン・ヒントは 4（既存のオートメーション位置は動きません）
- `juce::dsp::Oversampling<float>`（polyphase IIR）を 2x と 4x の 2 つ用意し、
  **どちらも `prepareToPlay()` で初期化**します。切り替えは使う側を変えるだけなので、
  オーディオスレッドでメモリを確保しません
- 遅延は `setLatencySamples()` でホストに伝えます（2x で数十サンプル、4x でさらに増える）。
  DAW 側が自動で補正します
- 再生中の切り替えは、10 ms かけてドライに落とし → 切り替え → 10 ms で戻します。
  フィルタの状態をリセットする瞬間が耳に触らないようにするためです
- バンドのスムージング（20 ms / 10 ms）は**実時間**で定義し直すので、
  2x でも 4x でもノブの追従速度は変わりません

#### スペクトラム表示

グラフの背景に、**出力音のスペクトラム**を描く。EQ をかけた結果がそのまま見える。

- 2048 点の FFT（48 kHz で 1 ビン 23 Hz）。20 fps で更新し、山はすぐ上がり、
  1 フレーム 1.5 dB ずつゆっくり下がる
- **オーディオスレッドはリングバッファに書くだけ**（ロックなし・メモリ確保なし）。
  窓関数と FFT はメッセージスレッド（エディタのタイマー）で回す
- 縦軸は EQ カーブの ±20 dB とは別で、**上端 0 dB / 下端 −60 dB**
- エディタを閉じている間も書き込みは続く（数十サンプルに 1 回の加算のみ）が、
  FFT は回さない

#### A/B 比較

エディタの **A / B** ボタンは、パラメータ全体のスナップショットを 2 つ持つ。
押すと「いま聴いている設定」を今のスロットに保存してから、もう一方を呼び出す。
**COPY** は、いま聴いている設定を反対側のスロットへ複製する（B を A に合わせる）。

- 両方のスロットと、どちらが有効かはセッションに保存される
- スロットの切り替えはパラメータの書き換えなので、既存のスムージング
  （Gain 20 ms、バイパス 10 ms）がそのまま効き、クリックは出ない
- A/B はホストのオートメーションには出さない（聴き比べの道具であって音の一部ではない）

#### パラメータ

8 バンドのピーキング EQ を**直列**につないでいる。各バンドが Frequency / Gain / Q を持つ。

| バンド | Frequency | Gain | Q | Band Bypass |
|--------|-----------|------|----|-------------|
| 1 | `freq` | `gain` | `q` | `bypass1` |
| 2 | `freq2` | `gain2` | `q2` | `bypass2` |
| 3 | `freq3` | `gain3` | `q3` | `bypass3` |
| 4 | `freq4` | `gain4` | `q4` | `bypass4` |
| 5 | `freq5` | `gain5` | `q5` | `bypass5` |
| 6 | `freq6` | `gain6` | `q6` | `bypass6` |
| 7 | `freq7` | `gain7` | `q7` | `bypass7` |
| 8 | `freq8` | `gain8` | `q8` | `bypass8` |

バンド 1 だけ接尾辞がないのは、**v0.1.0（1 バンド版）の ID をそのまま残している**ため。
既存セッションを開くとバンド 1 に値が入り、バンド 2〜8 は 0 dB なので音は変わらない。

バンドは 3 世代に分かれて追加されている（1 は v0.1.0、2〜4 は v0.3.0、5〜8 は v0.4.0）。
AU はバージョン・ヒント順にパラメータを並べ、ホストはその位置でオートメーションを
覚えるので、**世代ごとにヒントを変えて**、公開済みのオートメーション位置が動かないように
している。

| 表示名 | 範囲 | デフォルト | スケール | 表示例 |
|--------|------|-----------|----------|--------|
| Frequency | 20 Hz – 20 kHz | 1 kHz | 対数（1 kHz が中央） | `1.00 kHz` / `440.0 Hz` |
| Gain | -18 – +18 dB | 0 dB | 線形（0.01 dB 刻み） | `6.00 dB` |
| Q | 0.1 – 10 | 1.0 | 対数（1.0 が中央） | `4.00` |
| Bypass | off / on | off | 2 値 | — |
| Band Bypass | off / on | off | 2 値 | — |

`bypass` は全バンドをまとめて素通しにする。`bypass1`〜`bypass8` は**そのバンドだけ**を
素通しにし、他のバンドはそのまま効き続ける。どちらも切り替えは 10 ms の
クロスフェードなので、クリックノイズは出ない。

**ソロはパラメータではない**。聴き比べのための一時的な状態なので、セッションには
保存されない（開き直すと解除されている）。

#### バンドの選び方

- **1〜8 のボタン**で編集するバンドを選ぶ。3 つのノブは選択中バンドの値に切り替わる
- **グラフのノードをドラッグ**すると、そのバンドの Frequency（横）と Gain（縦）が変わる。
  ノードをクリックするとそのバンドが選択され、ノブも追従する
- **ノードの上でマウスホイール**を回すと Q が変わる（上で狭く、下で広く）
- グラフには 8 バンドそれぞれの細いカーブ（バンドごとに色分け）と、
  その**合計を描く太いカーブ**が出る
- **SOLO** を押すと、選択中のバンドだけが聞こえる。他のバンドは 10 ms でフェードアウトし、
  解除すると元の音量に戻る。バンドを切り替えるとソロもそのバンドに移る
- **BAND OFF** は選択中のバンドだけを素通しにする（全体の Bypass とは別）
- ノブのダブルクリックでデフォルト値に戻る

バンドの色はボタンとグラフで共通（1 = 紫、2 = 緑青、3 = 橙、4 = 桃、
5 = 青、6 = 緑、7 = 朱、8 = 薄紫）。
同じ位置にノードが重なっているときは、選択中のバンドが優先して掴まれる。
Bypass 中・ソロで外れているバンドは、カーブが薄く、ノードが中抜きで描かれる。

#### プリセット

DAW のプリセットメニュー（`getNumPrograms()` / `setCurrentProgram()`）と、
エディタ左上のドロップダウンの両方から選べる。

| # | 名前 | Frequency | Gain | Q | 用途 |
|---|------|-----------|------|----|------|
| 1 | Flat | 1 kHz | 0 dB | 1.0 | 素通し（比較用の起点） |
| 2 | Low end trim | 80 Hz | -2 dB | 0.7 | 低域の膨らみを軽く整理 |
| 3 | Presence | 3 kHz | +1.5 dB | 1.0 | ボーカルの抜けを持ち上げる |
| 4 | Air | 12 kHz | +2 dB | 0.7 | 高域の空気感 |

- プリセットは**バンド 1 の値と、他バンドのゲイン 0 dB 化**をまとめて行う（他バンドの周波数と Q は残す）
- プリセットは Band Bypass をすべて解除する（ソロはそのまま）
- ノブを動かしても音はそのまま変わり、プリセット名は「最後に選んだもの」として残る
- セッションを保存すると選択中のプリセット番号も保存され、開き直すと名前が復元される

### MyFirstTapeMachine — テープ・シミュレーター

`plugins/MyFirstTapeMachine/`。テープの「録音 → 再生」を 1 本の信号経路として組んだもの。
キャラクターを作る 3 つ（サチュレーション、ワウ・フラッター、ヒス）を、それぞれ独立したノブにしてある。

信号経路:

```
入力トリム
  → プリエンファシス（+4 dB @ 3 kHz）
  → 遅延線（ワウ / フラッターで読み出し位置が揺れる）
  → サチュレーション（2 倍にオーバーサンプリング）
  → ヘッドバンプ（+2.5 dB @ 65 Hz）
  → ディエンファシス（-4 dB @ 3 kHz）
  → トーン（ローパス 2〜18 kHz）
  → DC カット
  → ヒス
  → MIX（遅延したドライと混ぜる）
  → 出力トリム
```

- **ワウ / フラッター**は遅延線の読み出し位置を LFO で動かしている。ワウは 0.63 Hz（最大 3 ms）、
  フラッターは 6.3 Hz と 9.7 Hz の 2 成分（最大 0.35 ms）。片方だけだと機械的に聞こえるため
- **サチュレーション**は非対称の tanh。バイアスをかけているので**偶数次倍音**が出る
  （対称なカーブだと奇数次だけになり、ファズっぽくなる）。小信号のゲインは 1 のままなので、
  DRIVE は音量ではなく質を変える
- 倍音が折り返して汚くならないよう、サチュレータだけ 2 倍にオーバーサンプリングしている
- 遅延線の分だけレイテンシーがある（48 kHz で約 3.6 ms）。`setLatencySamples()` で報告するので
  ホストが補正する
- MIX は**遅延したドライ**と混ぜる。遅延前のドライと混ぜると、その差がコムフィルターになるため

#### パラメータ

| 表示名 | ID | 範囲 | デフォルト | スケール | 説明 |
|--------|-----|------|-----------|----------|------|
| Input | `input` | -12 – +12 dB | 0 dB | 線形 | テープに送るレベル |
| Drive | `drive` | 0 – 10 | 2 | 線形 | サチュレーションの強さ。0 でほぼ素通し |
| Tone | `tone` | 2 – 18 kHz | 12 kHz | 対数 | 再生側の高域損失 |
| Wow | `wow` | 0 – 100 % | 25 % | 線形 | 遅い速度むら（最大 3 ms） |
| Flutter | `flutter` | 0 – 100 % | 15 % | 線形 | 細かい速度むら（最大 0.35 ms） |
| Hiss | `hiss` | -96 – -24 dB | -84 dB | 線形 | テープノイズの実効値。-96 dB で無音 |
| Mix | `mix` | 0 – 100 % | 100 % | 線形 | 遅延ドライとのミックス |
| Output | `output` | -12 – +12 dB | 0 dB | 線形 | 出力トリム |
| Bypass | `bypass` | off / on | off | 2 値 | 10 ms クロスフェード付きの素通し |

#### プリセット

| # | 名前 | Drive | Tone | Wow / Flutter | Hiss | 用途 |
|---|------|-------|------|---------------|------|------|
| 1 | Default | 2 | 12 kHz | 25 % / 15 % | -84 dB | 素のテープ |
| 2 | Warm slap | 5 | 9 kHz | 30 % / 20 % | -78 dB | 太く、少しだけ揺らす |
| 3 | Lo-fi cassette | 7 | 4.5 kHz | 60 % / 45 % | -66 dB | カセットの劣化 |
| 4 | Mastering glue | 1.5 | 16 kHz | 8 % / 4 % | -96 dB | マスターバスに薄く |
| 5 | Parallel crush | 9 | 6 kHz | 20 % / 10 % | -72 dB | MIX 40 % で潰す |

ヘッドレステストは、DRIVE を上げると THD が増えること、フルスケール入力でも出力が
1.0 を超えないこと、DRIVE 0 のときにレベルが入力と一致すること（-3.0 dB RMS）を確認している。

### MyFirstTubeAmp — 真空管アンプ

`plugins/MyFirstTubeAmp/`。プリアンプ段とパワー段の 2 段で、間にカップリング・コンデンサ、
後段にトーン・スタックと 4x12 のキャビネットを置いた構成。

```
入力
  → GAIN（+0〜+30 dB）
  → サグ（電源の落ち込み。5 ms で下がり 250 ms で戻る）
  → 真空管 1 段目（バイアス付き tanh）
  → カップリング・コンデンサ（20 Hz のハイパス）
  → 真空管 2 段目（パワー段。硬い tanh）
  ← ここまで 4 倍にオーバーサンプリング
  → トーン・スタック（BASS 100 Hz / MID 700 Hz / TREBLE 3.2 kHz / PRESENCE 2.6 kHz）
  → キャビネット（HPF 75 Hz / LPF 5 kHz / 900 Hz を -3 dB。ON/OFF 可）
  → DC カット
  → OUTPUT
```

- **1 段目は非対称**（グリッド・バイアス 0.15）。対称なカーブだと奇数次倍音しか出ず、真空管ではなくファズに聞こえます。バイアス分は `tanh(bias)` を引いて打ち消してあるので DC は乗りません
- **2 段目は対称で硬め**（`tanh(1.6x)/1.6`）。1 段目で付いた非対称を増幅して潰すのがパワー段の仕事
- **サグ**は整流した入力の包絡で入力ゲインを削ります。和音のアタックで一瞬沈んで戻る、あの挙動
- **キャビネット**は閉じた 4x12 の近似（下は出ない、上も出ない、900 Hz が引っ込む）。
  ON/OFF はフィルタを止めるのではなく**クロスフェード**するので、切り替えでクリックしません。
  自分の IR を使うときは OFF にします
- 2 段の非線形を 4 倍にオーバーサンプリング。ハード・クリップした信号は折り返しが最も耳に付くため、テープ（2 倍）より高い倍率にしています

#### パラメータ

| 表示名 | ID | 範囲 | デフォルト | 説明 |
|--------|-----|------|-----------|------|
| Gain | `gain` | 0 – +30 dB | 6 dB | 1 段目をどこまで叩くか |
| Bass | `bass` | -12 – +12 dB | +2 dB | 100 Hz のロー・シェルフ |
| Mid | `mid` | -12 – +12 dB | 0 dB | 700 Hz のベル |
| Treble | `treble` | -12 – +12 dB | +2 dB | 3.2 kHz のハイ・シェルフ |
| Presence | `presence` | 0 – +12 dB | +3 dB | 2.6 kHz のベル。実機と同じくブーストのみ |
| Sag | `sag` | 0 – 100 % | 30 % | 電源の落ち込み |
| Output | `output` | -24 – +12 dB | 0 dB | 出力トリム |
| Cabinet | `cabinet` | off / on | on | 4x12 のキャビネット |
| Bypass | `bypass` | off / on | off | 10 ms クロスフェード付きの素通し |

#### プリセット

| # | 名前 | Gain | Bass | Mid | Treble | Presence | Sag | Cabinet |
|---|------|------|------|-----|--------|----------|-----|---------|
| 1 | Default | 6 dB | +2 | 0 | +2 | +3 | 30 % | on |
| 2 | Clean headroom | 0 dB | +1 | 0 | +1 | +2 | 10 % | on |
| 3 | Crunch | 16 dB | +2 | +2 | +2 | +4 | 40 % | on |
| 4 | Lead | 24 dB | +3 | +4 | +3 | +6 | 55 % | on |
| 5 | Head only | 6 dB | +2 | 0 | +2 | +3 | 30 % | off |

ヘッドレステストは、GAIN とともに THD が増えること（0 dB で 3 %、18 dB で約 30 %、30 dB で約 38 %）、
フルスケール入力でも出力が暴れないこと、偶数次と奇数次が両方出ていること、各トーン・ノブが
それぞれの帯域だけを動かすこと、キャビネットの帯域制限、サグでレベルが落ち込むこと、
デフォルト・プリセットが入力レベルとほぼ同じで「温かいが汚くない」範囲に収まることを確認している。

### MyFirstBusCompressor — バスコンプレッサー

`plugins/MyFirstBusCompressor/`。マスターやバスに挿して音量を揃えるための、
ステレオリンク・ソフトニーのコンプレッサー。

```
入力
  → ピーク検出（左右の大きい方。ステレオリンク）
  → ソフトニー（THRESHOLD ± KNEE/2 でなめらかに圧縮へ入る）
  → アタック / リリースの 1 ポール包絡（左右で 1 つのゲインを共有）
  → MAKEUP
  → MIX（ドライとクロスフェード）
  → 出力
```

- **ステレオリンク**は左右の絶対値の大きい方で検出します。片側だけが大きいときに
  反対側まで同じだけ下がるので、定位が動きません
- **ソフトニー**は `over + knee/2` の二乗カーブ。ニー幅 0 dB なら通常のハードニーになります
- **ミックス**は遅延のないドライとクロスフェードするので、パラレル圧縮に使えます。
  ホスト側のバイパス（`processBlockBypassed()`）も同じクロスフェードを通ります
- ゲインリダクションは読み出すと 0 に戻るピークホールドで、エディタのメーターが減衰を付けます

#### パラメータ

| 表示名 | ID | 範囲 | デフォルト | 説明 |
|--------|-----|------|-----------|------|
| Threshold | `threshold` | -60 – 0 dB | -18 dB | 圧縮が始まるレベル |
| Ratio | `ratio` | 1 – 20 : 1 | 4 : 1 | しきい値を超えた分をどこまで下げるか |
| Attack | `attack` | 0.1 – 100 ms | 10 ms | ゲインリダクションが目標に達する速さ |
| Release | `release` | 10 – 1000 ms | 150 ms | 信号が下がったあと戻る速さ |
| Knee | `knee` | 0 – 24 dB | 6 dB | しきい値まわりのなめらかな遷移幅 |
| Makeup | `makeup` | -12 – +24 dB | 0 dB | 圧縮後の出力ゲイン |
| Mix | `mix` | 0 – 100 % | 100 % | ドライと圧縮音のブレンド |
| Bypass | `bypass` | off / on | off | 20 ms クロスフェード付きの素通し |

ヘッドレステストは、Ratio 1:1 が完全な素通しになること、4:1 / -20 dBFS で約 10.5 dB
下がること、6 dB のメイクアップがレベルを 2 倍にすること、Mix 0 % と各バイパス経路が
ドライに一致すること、速いアタックほど早く下がること、左右が同じゲインで下がること、
メーターが読むとクリアされること、状態の保存・復元、エディタのノブを確認している。

### MyFirstChorus — ステレオ・コーラス

`plugins/MyFirstChorus/`。モノラルの音源を左右に広げるための、1 タップの
コーラス。右チャンネルの LFO を左から 1/4 周期ずらしてあるので、
同じ音を入れても左右で遅延時間が変わります。

```
入力
  → モジュレーション付き遅延線（基準 12 ms、深さ 0–8 ms）
  → フィードバック（ウェットを入力へ戻す）
  → MIX（ドライとクロスフェード）
  → OUTPUT → 出力
```

- **直角位相 LFO** は 1 本の位相を左右で共有し、右だけ 1/4 周期ずらします。
  遅延時間が左右で違うので、定位が動かずに広がります
- **フィードバック**は 0–90 % に制限し、書き込み時に ±4 でクランプするので、
  大音量の入力でも発散しません
- **DEPTH 0 %** なら遅延は 12 ms で固定なので、コーラスではなく固定ディレイとして
  鳴ります（テストはこの性質でインパルスの位置を確認しています）
- バイパスはウェットを 0 にするクロスフェードなので、遅延のないドライに戻ります
- フィードバックがあるため、テールは 1 秒と報告します

#### パラメータ

| 表示名 | ID | 範囲 | デフォルト | 説明 |
|--------|-----|------|-----------|------|
| Rate | `rate` | 0.05 – 8 Hz | 0.6 Hz | LFO の速さ |
| Depth | `depth` | 0 – 100 % | 40 % | 遅延タップを振る幅（最大 8 ms） |
| Feedback | `feedback` | 0 – 90 % | 0 % | ウェットを入力へ戻す量 |
| Mix | `mix` | 0 – 100 % | 50 % | ドライとコーラスのブレンド |
| Output | `output` | -12 – +12 dB | 0 dB | ミックス後の出力ゲイン |
| Bypass | `bypass` | off / on | off | 20 ms クロスフェード付きの素通し |

ヘッドレステストは、Mix 0 % とパラメータ / ホスト両方のバイパスがドライに一致すること、
無音が無音のままであること、DEPTH 0 % でインパルスがちょうど 12 ms 後に戻ること、
直角位相 LFO で左右が別々に動くこと、フィードバックの繰り返しが減衰すること、
90 % フィードバックでも発散しないこと、状態の保存・復元を確認している。

### MyFirstNoiseGate — ノイズゲート

`plugins/MyFirstNoiseGate/`。無音区間のノイズ、ブリード、歯切れの悪いリリースを
落とすためのステレオリンク・ノイズゲート。

```
入力
  → 検出用 HPF（DETECT HPF。ランブルで開かないように）
  → ピーク検出（左右の大きい方。ステレオリンク）
  → しきい値との比較 + ヒステリシス + ホールド
  → 開閉に応じた 1 ポールのゲイン（ATTACK / RELEASE）
  → FLOOR（閉じているときの減衰量）
  → バイパスのクロスフェード
  → 出力
```

- **ヒステリシス**は「開くのは THRESHOLD、閉じるのは THRESHOLD − HYSTERESIS」。
  しきい値付近で行き来する信号でも、ゲートが細かく開閉してチャタリングしません
- **ホールド**は信号がしきい値を下回ってからも、指定時間だけ開いたままにします。
  余韻の切れ目でゲートが閉じて音が途切れるのを防ぎます
- **DETECT HPF** は検出側にだけ掛かるハイパスです。キックのランブルやハムで
  ゲートが開いてしまうのを防ぎ、音そのものは変えません
- **FLOOR** は閉じているときの減衰量です。0 dB にするとゲートは実質無効になり、
  そのときは係数だけでなくゲインも 1 のままなので出力は完全に素通しになります
- ステレオリンクなので、片側だけが大きいときに定位が動きません

#### パラメータ

| 表示名 | ID | 範囲 | デフォルト | 説明 |
|--------|-----|------|-----------|------|
| Threshold | `threshold` | -80 – 0 dB | -40 dB | ゲートが開くレベル |
| Hysteresis | `hysteresis` | 0 – 24 dB | 6 dB | 閉じるレベルをどれだけ下げるか |
| Attack | `attack` | 0.1 – 100 ms | 1 ms | ゲートが開く速さ |
| Hold | `hold` | 0 – 500 ms | 50 ms | 信号が下がってから開いたままにする時間 |
| Release | `release` | 5 – 2000 ms | 200 ms | ゲートが閉じる速さ |
| Floor | `floor` | -80 – 0 dB | -60 dB | 閉じているときの減衰量 |
| Detect HPF | `detectHpf` | 20 – 500 Hz | 80 Hz | 検出側だけのハイパス |
| Bypass | `bypass` | off / on | off | 20 ms クロスフェード付きの素通し |

ヘッドレステストは、開いたゲートが完全な素通しになること、閉じたゲートが FLOOR
ちょうど（-60 dB）まで下がること、Floor 0 dB が bit-exact な素通しになること、
ヒステリシスがあると帯の中では開いたまま・無いと同じレベルで閉じること、ホールドが
指定時間だけ開いたままにすること、左右リンク、両方のバイパス経路、メーターの
ピークホールド、パラメータの text 往復、状態の保存・復元、エディタのノブを確認している。

### MyFirstTransientShaper — トランジェント・シェイパー

`plugins/MyFirstTransientShaper/`。ドラムやベースの「アタックの強さ」と「余韻の量」を、
音量そのものを変えずに調整するエフェクト。コンプレッサーとは違い、レベルの大きさでは
なく「音の立ち上がりか、減衰か」を見てゲインを動かす。

```
入力
  → パワー包絡（速い 8 ms / 遅い DETECT）
  → 過渡成分 (fast - slow) / slow（-1 – +1 にクランプ）
  → ATTACK（正のとき）/ SUSTAIN（負のとき）を dB で掛ける
  → 1 ms スムージング
  → OUTPUT
  → MIX（ドライとクロスフェード）
  → 出力
```

- **2 つの包絡はどちらも信号のパワー（二乗）を平滑化**します。同じ定常音なら両者が
  同じ値に落ち着くので、サイン波を「アタック」と誤検出しません
- 立ち上がりでは速い包絡が先に上がるので過渡成分が正になり、**ATTACK** が掛かります。
  減衰では速い包絡が先に下がるので負になり、**SUSTAIN** が掛かります
- **DETECT** は「どこまでを余韻とみなすか」の時定数です。長くすると遅い包絡が
  なかなか追いつかず、アタックが長く出ます。速い包絡（8 ms）より短くすると
  過渡成分が負に振れ、アタックは掛からなくなります
- ゲインは 1 ms の 1 ポールで均すので、検出が無音フロアをまたいでもクリックしません
- ステレオリンクなので、片側だけのヒットでも定位が動きません
- レイテンシは 0 サンプル。ミックスとホスト側バイパス（`processBlockBypassed()`）は
  サンプル単位で揃ったドライへクロスフェードします

#### パラメータ

| 表示名 | ID | 範囲 | デフォルト | 説明 |
|--------|-----|------|-----------|------|
| Attack | `attack` | -24 – +24 dB | +6 dB | 立ち上がりを強調 / 抑制する量 |
| Sustain | `sustain` | -24 – +24 dB | 0 dB | 余韻を強調 / 抑制する量 |
| Detect | `detect` | 5 – 200 ms | 40 ms | 余韻とみなす長さ（遅い包絡の時定数） |
| Output | `output` | -24 – +12 dB | 0 dB | 整形後の出力ゲイン |
| Mix | `mix` | 0 – 100 % | 100 % | ドライと整形音のブレンド |
| Bypass | `bypass` | off / on | off | 20 ms クロスフェード付きの素通し |

ヘッドレステストは、0 dB 設定が bit-exact な素通しになること、定常音が過渡と
みなされないこと、ATTACK の増減がヒットの最初の 10 ms を動かすこと、DETECT が
長いほどアタックが出ること、SUSTAIN が減衰を持ち上げること、ミックス 0 %、
両方のバイパス経路、左右リンク、メーターのピークホールド、出力トリム、
パラメータの text 往復、状態の保存・復元、エディタのノブを確認している。

## 環境

| 項目 | 内容 |
|------|------|
| JUCE | 9.0.6（CMake の `FetchContent` で自動取得） |
| CLAP | [clap-juce-extensions](https://github.com/free-audio/clap-juce-extensions)（JUCE 本体には CLAP 出力がないため） |
| C++ | C++17 |
| ビルド | CMake + Ninja |

## すぐ使う（ビルド不要）

[Releases](https://github.com/ymmmtym/waives/releases) にビルド済みのバンドルがある。
`vMAJOR.MINOR.PATCH` タグ（例: `v0.6.0`）を push すると、全プラグインをビルドして
GitHub Release を作る。タグがバージョンの唯一の源。古いリリースには
`v0.5.0-e83ea8c` のような `v<バージョン>-<短い SHA>` 形式のものもある。

プラグイン × OS ごとに 1 つのアーカイブが付く。

| ファイル | 中身 |
|----------|------|
| `<Plugin>-linux.tar.gz` | VST3 / CLAP / Standalone |
| `<Plugin>-macos.tar.gz` | AU / VST3 / CLAP / Standalone（universal） |
| `SHA256SUMS` | 上記のチェックサム |

`<Plugin>` は `MyFirstMasteringEQ`、`MyFirstTapeMachine`、`MyFirstTubeAmp`、`MyFirstBusCompressor`、
`MyFirstChorus`、`MyFirstNoiseGate`。
展開すると `<Plugin>_artefacts/Release/`、`LICENSE`、`THIRD-PARTY-NOTICES.md` が出てくる。

### Linux

```bash
# 検証に失敗した時点で止める
set -e

# これから展開するアーカイブだけを検証する（両方落としていれば
# `sha256sum -c SHA256SUMS` でまとめて検証してもよい）
grep -F '  MyFirstMasteringEQ-linux.tar.gz' SHA256SUMS | sha256sum -c -

tar -xzf MyFirstMasteringEQ-linux.tar.gz

mkdir -p ~/.vst3 ~/.clap ~/.local/bin
cp -R MyFirstMasteringEQ_artefacts/Release/VST3/MyFirstMasteringEQ.vst3 ~/.vst3/
cp -R MyFirstMasteringEQ_artefacts/Release/CLAP/MyFirstMasteringEQ.clap ~/.clap/
install -Dm755 MyFirstMasteringEQ_artefacts/Release/Standalone/MyFirstMasteringEQ \
    ~/.local/bin/MyFirstMasteringEQ
```

### macOS

macOS には `sha256sum` が無いので `shasum` を使う。

```bash
# 検証に失敗した時点で止める
set -e

# これから展開するアーカイブだけを検証する（両方落としていれば
# `shasum -a 256 -c SHA256SUMS` でまとめて検証してもよい）
grep -F '  MyFirstMasteringEQ-macos.tar.gz' SHA256SUMS | shasum -a 256 -c -

tar -xzf MyFirstMasteringEQ-macos.tar.gz

mkdir -p ~/Library/Audio/Plug-Ins/{Components,VST3,CLAP}

# バンドル本体をコピーする（AU/ や VST3/ のディレクトリごとではない）
cp -R MyFirstMasteringEQ_artefacts/Release/AU/MyFirstMasteringEQ.component \
      ~/Library/Audio/Plug-Ins/Components/
cp -R MyFirstMasteringEQ_artefacts/Release/VST3/MyFirstMasteringEQ.vst3 \
      ~/Library/Audio/Plug-Ins/VST3/
cp -R MyFirstMasteringEQ_artefacts/Release/CLAP/MyFirstMasteringEQ.clap \
      ~/Library/Audio/Plug-Ins/CLAP/

# スタンドアローンは .app。そのまま起動するか /Applications へ移す
open MyFirstMasteringEQ_artefacts/Release/Standalone/MyFirstMasteringEQ.app
```

配布物はアドホック署名なので、Gatekeeper の隔離属性を外す必要がある（§7 を参照）。

自分でビルドする場合は §1 以降に進む。

## 1. Linux の依存パッケージ

Debian / Ubuntu:

```bash
sudo apt update
sudo apt install -y build-essential cmake ninja-build pkg-config git \
  libasound2-dev libfreetype-dev libfontconfig1-dev \
  libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxinerama-dev \
  libxrandr-dev libxrender-dev libxi-dev \
  libgl1-mesa-dev libglu1-mesa-dev libegl-dev \
  libcurl4-openssl-dev
```

`libxi-dev`（XInput2）と EGL は JUCE 9 で新たに必須になった。
Arch / Fedora では `alsa-lib`, `freetype2`, `fontconfig`, `libx11`, `libxcomposite`,
`libxcursor`, `libxext`, `libxinerama`, `libxrandr`, `libxrender`, `libxi`,
`mesa`, `libegl`, `curl` の開発パッケージを入れる。

## 2. ビルド

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
```

JUCE は初回の configure 時に `.cache/fetchcontent/` へダウンロードされる
（`build/` を消しても再ダウンロードされない）。

### 出力物

プラグインごとに `build/plugins/<PluginName>/<Target>_artefacts/Release/` へ出力される。
`MyFirstMasteringEQ` の場合はこうなる:

| 形式 | パス |
|------|------|
| VST3 | `build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/VST3/MyFirstMasteringEQ.vst3` |
| CLAP | `build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/CLAP/MyFirstMasteringEQ.clap` |
| Standalone | `build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/Standalone/MyFirstMasteringEQ` |

特定のプラグインだけビルドすることもできる:

```bash
cmake --build build --target MyFirstMasteringEQ_VST3
```

### ホストから見えるようにする

```bash
mkdir -p ~/.vst3 ~/.clap
cp -r build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/VST3/MyFirstMasteringEQ.vst3 ~/.vst3/
cp    build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/CLAP/MyFirstMasteringEQ.clap  ~/.clap/
```

## 3. インストール（プラグインを DAW から使えるようにする）

ビルドしただけでは DAW の一覧に出ない。ホストが探すディレクトリに置く必要がある。

### Linux（ユーザー単位・sudo 不要）

```bash
./scripts/install-linux.sh
```

`build/` 以下にある `*_artefacts/Release` をすべて探してインストールするので、
プラグインが増えてもスクリプトの変更は不要。特定のビルドディレクトリを使う場合は
`./scripts/install-linux.sh build-clang` のように渡す。

これで以下にコピーされる（例: `MyFirstMasteringEQ`）:

| 形式 | 置き場所 |
|------|---------|
| VST3 | `~/.vst3/MyFirstMasteringEQ.vst3` |
| CLAP | `~/.clap/MyFirstMasteringEQ.clap` |
| Standalone | `~/.local/bin/MyFirstMasteringEQ` |

システム全体に入れたい場合（要 sudo）:

```bash
sudo cp -r build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/VST3/MyFirstMasteringEQ.vst3 /usr/local/lib/vst3/
sudo cp    build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/CLAP/MyFirstMasteringEQ.clap /usr/local/lib/clap/
```

ホスト側で再スキャンする（Carla なら再起動、Reaper なら「プラグインを再スキャン」）。

### macOS

```bash
# 形式ごとの置き場所が無い場合は先に作る（初回インストール時）
mkdir -p ~/Library/Audio/Plug-Ins/Components \
         ~/Library/Audio/Plug-Ins/VST3 \
         ~/Library/Audio/Plug-Ins/CLAP

# AU（Logic 用）
cp -R build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/AU/MyFirstMasteringEQ.component \
      ~/Library/Audio/Plug-Ins/Components/
# VST3 / CLAP
cp -R build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/VST3/MyFirstMasteringEQ.vst3 \
      ~/Library/Audio/Plug-Ins/VST3/
cp -R build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/CLAP/MyFirstMasteringEQ.clap \
      ~/Library/Audio/Plug-Ins/CLAP/

# Gatekeeper の隔離属性を外し、ローカル署名を付ける
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/MyFirstMasteringEQ.component
codesign --force --deep -s - ~/Library/Audio/Plug-Ins/Components/MyFirstMasteringEQ.component

# AU の検証（aufx = エフェクト, Mfmq = PLUGIN_CODE, Myau = 製造元コード）
auval -v aufx Mfmq Myau
```

Logic は起動時に AU を再スキャンする。出てこない場合は Logic を終了して
`killall -9 AudioComponentRegistrar` してから起動し直す。

### ビルド時に自動コピーさせる

`CMakeLists.txt` の `COPY_PLUGIN_AFTER_BUILD FALSE` を `TRUE` にすると、
ビルドのたびにホストの標準ディレクトリへ自動でコピーされる（開発中は便利）。

## 4. 信号処理

### MyFirstMasteringEQ

ピーキング EQ（biquad）を自前で実装している。

| 項目 | 内容 |
|------|------|
| 係数計算 | `juce::dsp::IIR::ArrayCoefficients<float>::makePeakFilter()`（`std::array` 返し＝ヒープ確保なし） |
| フィルタ構造 | Transposed Direct Form II（`Source/PluginProcessor.h` の `Biquad`） |
| チャンネル | 左右で独立した状態を持つ（共有しない） |
| パラメータ取得 | `apvts.getRawParameterValue()` が返す `std::atomic<float>*` を毎ブロック `load()` |
| スムージング | `juce::SmoothedValue`（20 ms）。移動中は 32 サンプル単位で再チューニング（ホストのブロック長に左右されない） |
| レイテンシ | 0 サンプル |
| 0 dB 時 | 係数を厳密な恒等写像に差し替えて素通し（±0.001 dB 未満は無処理） |

`processBlock()` では **メモリ確保・ロック・`std::function` 呼び出しを行わない**。
係数更新は `std::array<float,5>` の代入だけで完結する。

> **0 dB を明示的に素通しにしている理由**: biquad は 0 dB で「数学的には」恒等写像だが、
> FMA（積和融合）が有効な CPU（Apple silicon など）では丸め誤差が残り bit-exact にならない。
> そのため ±0.001 dB 未満では恒等係数に差し替え、全プラットフォームで完全な素通しを保証する。

### MyFirstTapeMachine

| 項目 | 内容 |
|------|------|
| 遅延線 | チャンネルごとに `std::vector<float>`（`prepareToPlay()` で 1 回だけ確保）。線形補間で読み出す |
| ワウ / フラッター | 読み出し位置を LFO で動かす。位相はサンプルごとに進め、1 周期で折り返す |
| サチュレーション | `tanh(a·x + b) - tanh(b)` を a で割った非対称カーブ。2 倍にオーバーサンプリング（`juce::dsp::Oversampling`、IIR ハーフバンド） |
| フィルタ | pre/de-emphasis、ヘッドバンプ、トーン、DC カットはいずれも RBJ の係数式を自前で計算（`TapeElements.h`）。ヒープ確保なし。pre-emphasis は遅延線のあと・サチュレーターの直前に入り、de-emphasis がその後で戻す |
| ヒス | xorshift の白色ノイズをチャンネルごとに持つ。値は実効値（RMS）で解釈する |
| スムージング | `juce::SmoothedValue`（20 ms）。トーンの再チューニングは 64 サンプル単位 |
| レイテンシ | 遅延線の平均遅延（整数サンプル）+ オーバーサンプラーの遅延（整数化）を報告。48 kHz で約 3.6 ms |
| バイパス | MIX のドライ側と同じ「遅延させただけの入力」とクロスフェードするので、レイテンシ補償のあるホストでも時間軸がずれない。ホスト側のバイパス（`processBlockBypassed()`）も同じ経路を通る |

`processBlock()` 内で確保するものは無い。オーバーサンプラーも遅延線も `prepareToPlay()` で作る。

### MyFirstTubeAmp

| 項目 | 内容 |
|------|------|
| 非線形 | 1 段目 `tanh(x + b) - tanh(b)`（b = 0.15 のグリッド・バイアス）、2 段目 `tanh(1.6x)/1.6` |
| オーバーサンプリング | 4 倍（`juce::dsp::Oversampling`、IIR ハーフバンド）。遅延は `setLatencySamples()` で報告 |
| カップリング | 1 ポールのハイパス 1 段（`AmpElements.h`）。4 倍レートで動かす |
| サグ | 整流＋1 ポールの包絡（アタック 5 ms / リリース 250 ms）。ステレオはモノ和で 1 本の電源を共有 |
| トーン・スタック | 独立した 4 つの biquad（ロー・シェルフ / ベル / ハイ・シェルフ / ベル）。受動回路の相互作用は近似していない |
| キャビネット | HPF / LPF / ベルの 3 つ。常に動かしておき、ON/OFF はドライとのクロスフェードで切り替える |
| スムージング | 20 ms。トーンは 64 サンプル単位で係数を更新 |

### MyFirstBusCompressor

| 項目 | 内容 |
|------|------|
| 検出 | 左右の `abs()` の大きい方を使うピーク検出。ゲインは 1 本だけ計算して両チャンネルに掛ける |
| ゲイン計算 | dB 領域で `(1 - 1/ratio) * over`。ニー内は `(1 - 1/ratio) * (over + knee/2)^2 / (2 * knee)` |
| 包絡 | 1 ポール。目標ゲインが現在値より小さいときアタック係数、大きいときリリース係数。係数はブロックごとに `exp()` で計算 |
| スムージング | Makeup と Mix は `juce::SmoothedValue`（20 ms） |
| レイテンシ | 0 サンプル（ルックアヘッド無し） |
| バイパス | 遅延が無いので、Mix を 0 にするクロスフェードがそのまま時間整合する。`processBlockBypassed()` も同じ経路 |
| メーター | `std::atomic<float>` のピークホールド。読むたびに 0 へ exchange する |

`processBlock()` 内で確保するものは無い。状態は `float` 1 つと `std::atomic` だけ。

### MyFirstChorus

| 項目 | 内容 |
|------|------|
| 遅延線 | `waives::dsp::DelayLine`（チャンネルごとに 1 本、線形補間）。`prepareToPlay()` で 21 ms ぶんを確保 |
| LFO | 位相を 1 本だけ持ち、右チャンネルは +0.25 周期。`rate / sampleRate` で 1 サンプルずつ進める |
| 遅延時間 | 12 ms + depth × 8 ms × (0.5 + 0.5 sin(2πφ)) |
| フィードバック | 書き込み時に `input + 0.9 × wet` を ±4 にクランプ。0–90 % |
| スムージング | Output / Mix / Feedback は `juce::SmoothedValue`（20 ms） |
| レイテンシ | 0 サンプル（報告しない）。MIX のドライは遅延させない |
| バイパス | Mix を 0 にするクロスフェード。`processBlockBypassed()` も同じ経路 |
| テール | 1 秒（フィードバックが残るため） |

`processBlock()` 内で確保するものは無い。状態は `float` 数個と `std::atomic` だけ。

### MyFirstNoiseGate

| 項目 | 内容 |
|------|------|
| 検出 | チャンネルごとに `waives::dsp::Biquad` のハイパスを通し、`abs()` の大きい方を使うピーク検出。ゲインは 1 本だけ計算して全チャンネルに掛ける |
| 開閉判定 | `level >= threshold` で開き、`level < threshold - hysteresis` かつホールド切れで閉じる。ヒステリシス帯の中では状態を保つ |
| 包絡 | 1 ポール。目標ゲインが現在値より大きいときアタック係数、小さいときリリース係数。係数はブロックごとに `exp()` で計算 |
| スムージング | バイパスのクロスフェードだけ `juce::SmoothedValue`（20 ms） |
| レイテンシ | 0 サンプル |
| バイパス | 遅延が無いので、ドライへのクロスフェードがそのまま時間整合する。`processBlockBypassed()` も同じ経路 |
| メーター | `std::atomic<float>` のピークホールド。読むたびに 0 へ exchange する |

`processBlock()` 内で確保するものは無い。検出用フィルタは `prepareToPlay()` で
作った固定サイズの `std::array` で、係数の更新は `std::array<float,5>` の代入だけ。

### MyFirstTransientShaper

| 項目 | 内容 |
|------|------|
| 検出 | 左右の `abs()` の大きい方を二乗し、速い包絡（8 ms）と遅い包絡（DETECT）で平滑化。過渡成分は `(fast - slow) / slow` を -1 – +1 にクランプ |
| ゲイン計算 | 過渡成分が正なら `ATTACK × 過渡成分`、負なら `SUSTAIN × -過渡成分`。dB で計算して線形に戻す |
| 包絡 | 対称な 1 ポール（アタックとリリースが同じ係数）。定常音で両者が一致するので、波形のピークと平均の差で誤検出しない |
| スムージング | 整形ゲインは 1 ms の 1 ポール、Output と Mix は `juce::SmoothedValue`（20 ms） |
| レイテンシ | 0 サンプル |
| バイパス | 遅延が無いので、Mix を 0 にするクロスフェードがそのまま時間整合する。`processBlockBypassed()` も同じ経路 |
| メーター | `std::atomic<float>` のピークホールド。読むたびに 0 へ exchange する |

`processBlock()` 内で確保するものは無い。状態は `float` 3 つと `std::atomic` だけ。

## 5. テスト

```bash
ctest --test-dir build --output-on-failure
# または直接
./build/MyFirstMasteringEQTests_artefacts/Release/MyFirstMasteringEQTests
```

ホストもオーディオデバイスも使わずに、実際の `processBlock()` を呼んで検証する。

ホスト互換性の検証（CI でも毎回実行している。詳細は「8. ホスト互換性の自動検証」）:

```bash
pluginval --strictness-level 5 --skip-gui-tests --validate-in-process \
  build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/VST3/MyFirstMasteringEQ.vst3
clap-validator validate \
  build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/CLAP/MyFirstMasteringEQ.clap
```

### 処理コストの計測

`ctest` には入れていない手動実行のベンチマークがある（数値はマシン依存なので、
合否ではなく記録として扱う）:

```bash
./build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQBench_artefacts/Release/MyFirstMasteringEQBench
```

1 kHz の正弦波を 10 秒ぶん、ステレオで流したときの実測値
（Linux, x86_64, Release ビルド）。`1 band` と `8 bands` の 2 シナリオを出力する。

| サンプルレート | ブロック | 1 バンドのみ使用 | 8 バンドすべて使用 |
|----------------|----------|------------------|--------------------|
| 44.1 kHz | 64 | 0.314 % | 0.337 % |
| 44.1 kHz | 512 | 0.310 % | 0.310 % |
| 48 kHz | 64 | 0.337 % | 0.350 % |
| 48 kHz | 512 | 0.334 % | 0.335 % |
| 96 kHz | 512 | 0.660 % | 0.664 % |
| 192 kHz | 512 | 1.324 % | 1.334 % |

レイテンシは 0 サンプル（IIR のため）。48 kHz で 1 コアの 0.35 % 前後。

**使っていないバンドもコストはほぼ同じ**。0 dB のバンドは恒等フィルタになるが、
サンプルは 8 つの biquad をすべて通るため。それでも 1 バンドと 8 バンドの差は
この計測のばらつき（±0.03 % 程度）に埋もれる。ベンチマークは供試信号の生成も
同じ時間に含めているので、フィルタだけの差はここよりさらに小さい。

**数値は CPU・ビルド環境で変わる**ので、比較するときは同じマシンで測り直すこと。

## 6. CMake オプション

| オプション | 既定値 | 意味 |
|-----------|--------|------|
| `WAIVES_BUILD_CLAP` | `ON` | CLAP 形式をビルドする |
| `WAIVES_BUILD_TESTS` | `ON` | ヘッドレステストをビルドする |
| `WAIVES_BUILD_BENCHMARKS` | `ON` | 手動実行のベンチマークをビルドする（`ctest` には登録しない） |

出力形式は `cmake/WaivesPlugin.cmake` の `waives_add_plugin()` が決める
（Linux: `VST3 Standalone`、macOS では `if(APPLE)` で `AU` が追加される）。
各プラグインは形式を書かなくてよい。

## 7. macOS で AU をビルドする

AU は Apple の AudioUnit SDK と Objective-C++ を使うため **Linux ではビルドできない**
（クロスコンパイルも macOS SDK が必須で現実的でない）。macOS 上でビルドする:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"   # Universal（任意）
cmake --build build --parallel
```

出力: `build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/AU/MyFirstMasteringEQ.component`

```bash
# Logic から見えるようにする
mkdir -p ~/Library/Audio/Plug-Ins/Components
cp -R build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/AU/MyFirstMasteringEQ.component \
      ~/Library/Audio/Plug-Ins/Components/

# Apple 純正のバリデータで確認（aufx = effect, Mfmq = PLUGIN_CODE, Myau = 製造元コード）
auval -v aufx Mfmq Myau
```

### 実機での確認を 1 コマンドで

macOS 上なら、リリースのダウンロードから配置・署名・`auval`・`pluginval` までを
`scripts/verify-macos.sh` がまとめて行う:

```bash
./scripts/verify-macos.sh                          # 最新リリースを使う
./scripts/verify-macos.sh --tarball FILE           # 手元の tar.gz を使う
./scripts/verify-macos.sh --plugin MyFirstTapeMachine  # EQ 以外のプラグイン
./scripts/verify-macos.sh --au-only                # AU だけ入れる
./scripts/verify-macos.sh --dry-run                # 何をするかだけ表示する
```

### 「Apple は検証できませんでした」と出たら

リリースのバンドルは Apple の Developer ID で署名しておらず、notarize もしていない。
ブラウザで落としたファイルには隔離属性（`com.apple.quarantine`）が付くので、Gatekeeper が
起動を止める。壊れているわけではないので、次のどちらかで通す:

```bash
# 隔離属性を外す（standalone でも .component / .vst3 / .clap でも同じ）
xattr -dr com.apple.quarantine /Applications/MyFirstTapeMachine.app
codesign --force --deep -s - /Applications/MyFirstTapeMachine.app   # 任意
```

- macOS 15 以降: 一度起動を試したあと **システム設定 → プライバシーとセキュリティ** の
  「このまま開く」
- macOS 14 以前: アプリを**右クリック → 開く → 開く**
- `./scripts/verify-macos.sh --plugin MyFirstTapeMachine` はここまで自動でやる
- ダウンロードの健全性は次のコマンドで確認できる（`SHA256SUMS` は全プラグインぶんを持つので、
  落としたアーカイブの行だけを取り出してから照合する）:

  ```bash
  grep ' MyFirstTapeMachine-macos.tar.gz$' SHA256SUMS | shasum -a 256 -c -
  ```
- 自分の Mac でビルドしたものには隔離属性が付かないので、この作業は不要

Logic Pro に読み込んでからの確認項目は [docs/logic-pro-checklist.md](docs/logic-pro-checklist.md) にある。

### macOS 実機が無い場合

`.github/workflows/build.yml` が GitHub Actions の macOS ランナーで AU / VST3 / CLAP /
Standalone をビルドし、Artifact としてアップロードする。push 後は
**Actions → build → 最新の実行 → Artifacts → `MyFirstMasteringEQ-macos`** から
ダウンロードできる（手動実行は `workflow_dispatch`）。中身は
`MyFirstMasteringEQ-macos.tar.gz` なので、展開してから配置する
（`upload-artifact` はファイルの実行権限を落とすため、tar で包んでいる）:

```bash
# 展開先はこの後のコマンドが参照するパスに合わせる
mkdir -p build/plugins/MyFirstMasteringEQ
tar -xzf MyFirstMasteringEQ-macos.tar.gz -C build/plugins/MyFirstMasteringEQ
# → build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/ に AU / VST3 / CLAP / Standalone
```

ダウンロードした `.component` / `.app` は quarantine 属性が付くので、配置前に外す
（standalone はこれに加えてローカル署名が要る。詳細は上の
「Apple は検証できませんでした」を参照）:

```bash
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/MyFirstMasteringEQ.component
xattr -dr com.apple.quarantine /Applications/MyFirstMasteringEQ.app
codesign --force --deep -s - /Applications/MyFirstMasteringEQ.app
```

AU の検証は CI でも回している（`auval` と pluginval の AU ロード）。
リリースの macOS バンドルは universal（arm64 + x86_64）で、
`Info.plist` の `AudioComponents` は `aufx Mfmq Myau`。

## 8. Carla / DAW での動作確認

### Carla に読み込む

```bash
sudo apt install carla            # Ubuntu 22.04 系。24.04 では公式サイトの AppImage を使う
carla
```

1. Carla 起動 → **Engine → Engine driver** を `JACK` か `ALSA` にする
2. 左の **Add Plugin → VST3** から
   `build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/VST3/MyFirstMasteringEQ.vst3` を選ぶ
3. プラグインの GUI が開くので、ノブを回すと周波数特性グラフが追従することを確認
4. Carla の **Patchbay** タブで「音源 → MyFirstMasteringEQ → 出力」と配線する

CLAP 版は `build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/CLAP/MyFirstMasteringEQ.clap`。
Carla が CLAP 非対応の場合は VST3 を使う。

### 効果を耳で確認する

- **ホワイトノイズ**を流し、Frequency を 100 Hz → 1 kHz → 10 kHz と動かすと、
  持ち上がっている帯域の「シャー」が移動するのが分かる
- **サイン波**（1 kHz）を流し、Gain を +12 dB にすると音量が約 4 倍になる
- Gain を 0 dB に戻すと音が元どおりになる（= 0 dB は素通し）

### ホスト互換性の自動検証

CI（`.github/workflows/_build-plugin.yml`）が毎回実行し、失敗するとジョブが赤くなる:

| 対象 | ツール | 実行環境 | 結果 |
|------|--------|----------|------|
| VST3 | `pluginval --strictness-level 5 --skip-gui-tests` | Linux / macOS | SUCCESS |
| CLAP | `clap-validator` | Linux / macOS | 32 passed / 0 failed / 1 warning（仕様上想定内） |
| AU | `auval -v aufx Mfmq Myau` | macOS | PASS |

ツールは固定バージョン（pluginval 1.0.4 / clap-validator 0.4.1）を GitHub Releases から
取得してキャッシュしている。手元で同じ検証をする場合:

```bash
# pluginval（VST3）
pluginval --strictness-level 5 --skip-gui-tests --validate-in-process \
  build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/VST3/MyFirstMasteringEQ.vst3

# clap-validator（CLAP）
clap-validator validate \
  build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/CLAP/MyFirstMasteringEQ.clap
```

どちらも失敗すると非 0 で終了するので、スクリプトから呼んでも判定できる。

### よくあるトラブル

| 症状 | 原因 | 対処 |
|------|------|------|
| Carla の一覧にプラグインが出ない | VST3 の探索パスに入っていない | `~/.vst3/` にシンボリックリンクを張る: `ln -s "$PWD/build/plugins/MyFirstMasteringEQ/MyFirstMasteringEQ_artefacts/Release/VST3/MyFirstMasteringEQ.vst3" ~/.vst3/` |
| 読み込めるが音が出ない | ホスト側の配線（Patchbay）が未接続 | 音源 → プラグイン → 出力を配線する |
| ノブを回すとノイズ | （この実装では起きない想定）スムージングが効いていない | `prepareToPlay` で `SmoothedValue::reset()` を呼んでいるか確認 |
| 音が割れる | 上げすぎ | Gain は ±18 dB まで。マスタリング用途では ±3 dB 程度から始める |
| プラグインが落ちる | ホストとプラグインのバージョン不一致 | `pluginval` で再現するか切り分ける |
| グラフと音が違う | サンプルレート取得の失敗 | グラフは `getCurrentSampleRate()` を使う。0 のときは 48 kHz で描画 |

### エディタの操作

| 操作 | 動作 |
|------|------|
| ノブをドラッグ | 値を変更（Shift で微調整） |
| ノブを**ダブルクリック** | そのパラメータの既定値に戻る |
| Tab / Shift+Tab | ノブ・プリセット・Bypass の間でフォーカス移動 |
| 矢印キー | フォーカス中のノブを 1 ステップ動かす |
| ホバー | パラメータの説明がツールチップで出る |
| SOLO ボタン | 選択中のバンドだけを聴く（保存されない） |
| BAND OFF ボタン | 選択中のバンドだけを素通しにする |
| グラフのノードをドラッグ | そのバンドの Frequency（横）と Gain（縦）を変える |
| グラフのノードをクリック | そのバンドを選択する（ノブが追従する） |
| ノードの上でホイール | そのバンドの Q を変える（上で狭く、下で広く） |
| BYPASS | 10 ms のクロスフェードで素通しに切り替える |
| A / B ボタン | パラメータのスナップショットを切り替える（いまの設定は反対側に残る） |
| COPY ボタン | いま聴いている設定を反対側のスロットへ複製する |
| グラフの背景 | 出力音のスペクトラム（0 dB が上端、−60 dB が下端） |
| OS のメニュー | オーバーサンプリング（1x / 2x / 4x）。下部の情報行に現在の倍率と遅延が出る |

## 9. メモ

- ヘッドレス環境でスタンドアローンを起動確認する場合: `xvfb-run -a <binary>`
- CLAP の `clap-validator` はパラメータが 0 個のプラグインで `param-conversions`
  テストがバリデータ側のゼロ除算でクラッシュする（Step 3 でパラメータを追加すると解消）。

## 10. プラグインを追加する

既存のプラグインをコピーするのが早い。以下は `MyFirstMasteringEQ` を雛形にする例。

### 1. ディレクトリを作る

```bash
cp -r plugins/MyFirstMasteringEQ plugins/MySecondPlugin
rm -rf plugins/MySecondPlugin/build
```

### 2. ソースを書き換える

- `Source/PluginProcessor.h/.cpp` のクラス名（`MyFirstMasteringEQAudioProcessor`）
- `Source/PluginEditor.h/.cpp`
- `Source/PluginProcessor.cpp` の `createPluginFilter()` が返す型
- パラメータ ID は **プラグインごとに固有**にする（`ParamIDs` 名前空間）

### 3. `plugins/MySecondPlugin/CMakeLists.txt` を直す

```cmake
waives_add_plugin(MySecondPlugin
    COMPANY_NAME      "MyAudioLab"
    BUNDLE_ID         "com.myaudiolab.mysecondplugin"
    MANUFACTURER_CODE Myau        # 製造元コードは共通でよい
    PLUGIN_CODE       Msnd        # ← 必ず他と違う 4 文字にする
    DESCRIPTION       "..."
    CLAP_ID           "com.myaudiolab.mysecondplugin"
    CLAP_FEATURES     audio-effect
    SOURCES           ${MYEQ_SOURCES}
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)

waives_add_plugin_tests(MySecondPluginTests
    TEST_SOURCE  tests/ProcessorTest.cpp
    SOURCES      ${MYEQ_SOURCES}
    INCLUDE_DIRS Source
    LINK_LIBRARIES
        juce::juce_audio_utils
        juce::juce_dsp)
```

`PLUGIN_CODE` が重複していると configure 時にエラーで止まる（AU の識別子なので重複不可）。

### 4. 追加するだけでビルド対象になる

`plugins/<Name>/CMakeLists.txt` があれば、CMake / CI / release が自動で検出する。
root `CMakeLists.txt` の一覧更新は不要。

### 5. CI は自動で対象を決める

pull request では変更したプラグインだけ、main への push / release では全プラグインを
CI がビルドする（判定は `scripts/ci-plugins.sh`）。
workflow にプラグイン名を書く必要はない。

### 6. テストを書く

`tests/TestUtilities.h` の `check()` / `buffersMatch()` / `fillWithSine()` を再利用できる。
`waives_add_plugin_tests()` が `ctest` に自動登録するので、`ctest --test-dir build` で
全プラグインのテストがまとめて走る。

### 6. ビルドと確認

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
./scripts/install-linux.sh
```

## 11. リリースの運用

`vMAJOR.MINOR.PATCH` タグ（例: `v0.6.0`）を push すると、`release` ワークフローが
全プラグインをビルド・テスト・検証し、GitHub Release を公開する。タグがバージョンの
唯一の源で、CI はタグから `-DWAIVES_VERSION=X.Y.Z` を CMake に渡す。

- ビルドとテストだけ確認したいときは `gh workflow run release.yml`（publish しない）
- 同じタグで再実行した場合は、新しいリリースを作らず既存のタグに成果物を上書きする
  （`--clobber`）
- 成果物は Linux / macOS の tarball と `SHA256SUMS`。検証手順は「すぐ使う」を参照
- ローカルビルドは到達可能な最新のクリーンな semver タグ（無ければ `0.0.0`）を使う。
  JUCE のメタデータは `MAJOR.MINOR.PATCH` の数値 3 要素を前提にするため、
  `-rc1` や `+build` のようなプリリリース / ビルドメタデータは付けない

### リリース手順

1. `main` にリリースしたい変更をマージする
2. main の最新コミットにタグを打って push する:

   ```bash
   git switch main && git pull --ff-only
   git tag -a v0.6.0 -m "Waives 0.6.0"
   git push origin v0.6.0
   ```

3. `release` ワークフローが通ると、`v0.6.0` の Release に全プラグインのバンドルが付く

古い `v0.5.0-<sha7>` 形式のリリースは過去の記録として残す。古いリリースを消したい場合
（**不可逆**なので注意）:

```bash
gh release list
gh release delete v0.5.0-5815984 --cleanup-tag
```

## ライセンス

本リポジトリは **AGPL-3.0**（[LICENSE](LICENSE)）。第三者コンポーネントの表示は
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) にまとめてある。

### なぜ AGPL-3.0 なのか

- JUCE 9 は **AGPLv3 と商用 EULA のデュアルライセンス**（[JUCE Licensing FAQ](https://juce.com/get-juce/#licensing-faq)）。
  AGPL を選べば追加費用なしで利用できる。
- 商用 EULA 側は Starter が年間売上 $20,000 まで無料、Indie が $40/月（$300,000 まで）、
  Pro が $175/月（[JUCE 9 EULA 1.2](https://juce.com/legal/juce-9-licence/)）。

### 使う側の義務

- 改変していないバイナリを配布するときは、対応するソースを提供する（本リポジトリが該当）
- 改変版（バイナリを含む）を配布するときは、改変を含む対応するソースを提供し、
  同じ AGPL-3.0 で公開する

プラグインを DAW で使うだけなら、これらの義務は発生しない。

### クローズドソースで配布したい場合

- 著作権者（リポジトリ所有者）は自分のコードを別ライセンスでも提供できる。
  AGPL はあくまで第三者の利用条件を定めるもの
- JUCE 側は AGPL ではなく商用ライセンス（Starter 以上）に切り替える必要がある
- JUCE 9 EULA 2.3 は「フレームワークを、ソース開示を要求するオープンソースライセンスの
  対象にしないこと」を求めている。したがって **AGPL と商用 EULA は併用できない**
  （どちらか一方を選ぶ）

ライセンスを変更する場合は `LICENSE` を差し替え、この節と
`THIRD-PARTY-NOTICES.md` を更新すること。
