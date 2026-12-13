# MyFirstOscilloscope — トリガー付きステレオ・オシロスコープ

入力信号を波形として表示するだけのモニター系プラグイン。音声は一切加工せず、
入力バッファをそのまま出力へ渡す。スペクトラムアナライザーと違い、時間軸の
波形（位相、クリップ、DC オフセット、アタックの形）を読むための道具。

- 立ち上がり / 立ち下がりのエッジでトリガーし、画面の左端が同じ位相に揃う
- トリガーが掛からないときは Auto Trigger が最新の窓を表示する
- 表示する信号は Left / Right / Mid / Side から選べる
- Freeze で波形を固定、Display Gain は表示だけを拡大する
- 波形はリングバッファに貯めてメッセージスレッドで描く（音声スレッドはロックも確保もしない）

## パラメータ

| ID | 表示 | 範囲 | 既定 | 内容 |
|----|------|------|------|------|
| `timeMs` | Time | 0.2 – 100 ms | 10 ms | 画面に表示する時間幅 |
| `triggerLevel` | Trigger Level | -1.0 – 1.0 | 0.0 | トリガーするサンプル値 |
| `triggerEdge` | Trigger Edge | Rising / Falling | Rising | トリガーする向き |
| `autoTrigger` | Auto Trigger | on / off | on | トリガーが無いときに最新の窓を出す |
| `displayGain` | Display Gain | -24 – +24 dB | 0 dB | 表示だけの縦方向ズーム |
| `channel` | Channel | Left / Right / Mid / Side | Left | 表示する信号 |
| `freeze` | Freeze | on / off | off | 波形を固定する |
| `bypass` | Bypass | on / off | off | 取り込みを止める（音声は常に素通し） |

`timeMs` は 10 ms を中心にした対数カーブで、長い時間幅でもノブの分解能が
偏らないようにしている。

## 信号処理

- `Source/ScopeBuffer.h` が本体。音声スレッドの `push()` は固定長のリング
  （65536 サンプル）へ書き込むだけで、`std::atomic<int64_t>` の書き込み位置を
  進める。メッセージスレッドの `pullWindow()` はその位置をスナップショットし、
  後ろ向きにコピーする。読み手がリング 1 周分以上遅れた場合だけ古いサンプルが
  失われるが、表示用途では問題にならない。
- `pullWindow()` は窓と同じ長さの範囲をさらに後ろへ検索し、いちばん新しい
  クロス点を窓の先頭に合わせる。見つからなければ Auto Trigger のときだけ
  最新の窓を返す。
- Mid は `(L + R) / 2`、Side は `(L - R) / 2`。モノ入力では L/R/Mid が同じ、
  Side は無音になる。
- 音声スレッドで確保・解放・ロック・`std::function` 呼び出しはしない。窓の
  サイズはパラメータとサンプルレートから計算し、`pullWindow()` の上限
  （16384 サンプル）でクランプする。

## 使い方

1. トラックかバスに挿す。音は変わらない。
2. Time を周期に合わせると波形が止まって見える（例: 100 Hz なら 10 ms）。
3. 位相のズレを見るときは Left と Right を切り替える。Mid / Side でモノ互換も
   確認できる。
4. クリップや DC オフセットは、表示ゲインを下げずに ±1.0 の枠で読む。

## テスト

`tests/ProcessorTest.cpp` がヘッドレスで実物の `AudioProcessor` を動かす。

- 素通しが bit-exact であること（`processBlock` / `processBlockBypassed`）
- 100 Hz / 48 kHz で立ち上がり・立ち下がりのトリガー位置
- Auto Trigger のフォールバックと、無効時の「フレーム無し」
- Left / Right / Mid / Side の選択
- Freeze、時間幅、表示ゲイン、モノ入力、状態の保存と復元
