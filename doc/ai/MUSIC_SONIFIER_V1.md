# 音楽AI Sonifier と rule-based MusicEvaluator v1

- 目的: 棋譜の着手列を決定論的に音へ変換する Sonifier の契約と第1プリセット、音列を規則で採点する rule-based MusicEvaluator、手ごとに差分更新する MusicState の純粋部分を定めます。
- 状態: 一部実装（純粋部分のみ、テスト付き、CMake に登録済み）。Core・探索・学習・対局評価への接続は未実装です。着手選択（1手先）と退化の規則検出の純粋部分、MIDI 書き出しの符号化の純粋部分を追加しました。
- 最終確認日: 2026-12-24
- 関連: [音楽AI（Issue #362）の設計方針](../ai_catalog/ISSUES_428-357.md)、[PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md)、[MEI_PROMOTION_V1](MEI_PROMOTION_V1.md)

## 目的と利用

この機能は、将棋の強さではなく「音楽として良い棋譜」を測るための部品を提供します。Sonifier は着手列を音列へ写し、MusicEvaluator はその音列を点（0〜1000）にします。

部品は Core に依存しません。呼び出し側が Core の履歴と合法手から `MoveEvent` を作って渡します。同じ着手列と同じプリセットなら、同じ音列と同じ点になります。

## 実装範囲

| 完了条件（Issue #362）                | 状態                                  | 実装                                                    |
| ------------------------------- | ----------------------------------- | ----------------------------------------------------- |
| versioned Sonifier contract     | 実装済み                                | `kSonifierContractName`、`kSonifierContractVersion`（1） |
| MoveEvent schema                | 実装済み                                | `MoveEvent`、`validate_move_event`                     |
| first SonifierPreset            | 実装済み                                | `first_sonifier_preset()`                             |
| rule-based MusicEvaluator       | 実装済み                                | `evaluate_notes`、`EvaluatorConfig`                    |
| incremental MusicState          | 実装済み                                | `MusicState`（`append`、`append_move`、`score`）          |
| legal-move Music selector       | 純粋部分のみ実装（候補の列挙は Core の合法手。#217） | `select_music_move`（`music_selector.hpp`）             |
| multi-ply Music Search          | 未実装（依存: 探索と評価の接続）                   | -                                                     |
| reward hacking detection        | 規則検出のみ実装（held-out 評価器と対局評価は未実装）   | `detect_degeneracy`（`music_guard.hpp`）               |
| Music/strength benchmark        | 未実装（依存: 対局評価と棋力測定）                  | -                                                     |
| Pure/Reference registration     | 未実装（依存: Registry 登録）                | -                                                     |
| AI Creation components          | 未実装（依存: AI 作成ツール）                   | -                                                     |
| #323 visualization/audio export | 一部実装（MIDI の符号化のみ。GUI・保存・WAV は未実装） | `encode_midi`（`midi_export.hpp`）                     |
| self-play experiment            | 未実装（依存: 自己対局の基盤と学習）                 | -                                                     |

学習型の評価器（learned Music Model）と人間の選好（Human Preference）は、この版の対象外です。

## 契約とスキーマ

- 契約名は `shogi_sonification`、版は 1 です。写像を変えたら版を上げます。
- `MoveEvent` は Core 非依存の値です。`ply`（1 始まり）、`side`、`piece`（成る前の駒種）、`from`（打ちは無し）、`to`、`drop`、`promotes`、`captures`、`captured`、`check` を持ちます。
- `validate_move_event` は、ply が 1 以上、升が盤内（1〜9）、打ちは移動元を持たず成れない、移動は移動元を持つ、`captures` と `captured` が一致する、を確認します。合法性は検査しません。
- `sonify` は ply が 1, 2, 3 ... の連番であることを要求します。違えば音列を空にして理由を返します。空の着手列は空の音列を返します。

## 第1プリセット（first_sonifier_preset_v1）

| 項目        | 値                          | 根拠                          |
| --------- | -------------------------- | --------------------------- |
| 主音        | 60（C4）                     | MIDI の中央付近。#362             |
| 音階        | 0, 2, 4, 7, 9（五音音階）        | 不協和が少ない。#362                |
| 許容音域      | 48〜96                      | 音高の範囲を MIDI の標準範囲内に収める。#362 |
| 通常の強さ     | 80                         | MIDI の標準範囲（0〜127）の中央付近。#362 |
| 駒取り・王手の加算 | +20・+10                    | 強さの上限 127 を超えない範囲。#362      |
| 1手の長さ     | 240 ticks（PPQ 480 の 8 分音符） | MIDI の PPQ 480 に合わせる。#362   |
| 打ち・成りの加算  | 各 +240 ticks               | 1手の長さの倍。#362                |

音高は次の式で決めます。

```text
pitch = 主音 + (後手なら -12) + 音階[駒種番号 mod 5] + 12 * ((段 - 1) / 3)
```

開始位置は `(ply - 1) * 240` です。第1プリセットの値は #362 で実測して確定します。確定まで、この表の値を既定として扱います。

## rule-based 採点

採点は整数（0〜1000）で行います。各成分と重みは次のとおりです。

| 成分                   | 式                                                                       | 既定の重み     |
| -------------------- | ----------------------------------------------------------------------- | --------- |
| coherence（滑らかさ）      | 1000 - 100 * 平均跳躍（半音） - 500 * 大きな跳躍の割合（12 半音超）。0〜1000 に収める。音が1つ以下は 1000 | 300（#362） |
| repetition（同音反復の少なさ） | 1000 - 1000 * 反復の音数 / 音数。同音が3回以上続く run の長さ L に対し、L - 2 を数える             | 300（#362） |
| motif（動機の再現）         | 1000 * 再出現した非同音の3音の並び / 3音の並びの数                                         | 200（#362） |
| cadence（終止）          | 最後の音の音度が主音なら 1000、違えば 0                                                 | 200（#362） |

合計点は `(重み × 成分の和) / 1000` です。重みの和は 1000 である必要があります。同音だけの3音は動機として数えません。単純な反復で点を得られないようにするためです。

## 差分更新（MusicState）

`MusicState` は、音ごとに次の値だけを更新します。全音の再計算はしません。

- 追加した音の数、最後の音の音高、同音の連続数
- 音程の和、大きな跳躍の数
- 3音の並びの数、再出現の数、非同音の3音の並びと出現回数の表

`score()` は `evaluate_notes` と同じ式で点を返します。テストでは、各手の時点で両者が一致することを確認します。`append_move` は、検査と ply の連番を確認してから音を追加します。拒否時は状態を変えません。

## 設定値の一覧（#362）

以下の数値は仕様が固まるまでの設定値です。既存の類似実装が無いため、MIDI の標準範囲と PPQ 480 に合わせました。確定には同一条件の実測（音楽評価の一致、反復の減少）が必要です。

| 値                      | 場所                      | 確定に必要な測定              |
| ---------------------- | ----------------------- | --------------------- |
| 主音・音階・音域               | `first_sonifier_preset` | 人間の選好との比較（#362）       |
| 強さ・長さの加算               | `first_sonifier_preset` | 音量と長さの聴取評価（#362）      |
| 滑らかさの係数（100・500）       | `music_evaluator.cpp`   | 跳躍の分布と評価の一致（#362）     |
| 成分の重み（300・300・200・200） | `EvaluatorConfig`       | held-out 評価との一致（#362） |

## 検証

- `music_sonifier_test`（`tests/music_sonifier_test.cpp`）は次を確認します。
  - 第1プリセットの値と、全駒種・全段・両側・駒取り・王手・打ち・成りの組み合わせで音高が音域に収まること。
  - 妥当性の拒否（ply 0、盤外、打ちの移動元、captures の不一致、打つ手の成り）。
  - 同じ入力で同じ音列になること、連番でない ply の拒否。
  - 同音4回・6音の循環・大きな跳躍の既知の点。
  - 固定の擬似乱数による差分更新と全計算の一致（40 試行、各 30 手）。
  - `append_move` の拒否時に状態が変わらないこと。
  - 設定の検査（重みの和、主音の範囲、負の重み）と、不正な設定の例外。

## 着手選択と退化検出（純粋部分）

- `select_music_move` は、呼び出し側が作った合法手の候補ごとに `MusicState` の複製へ1手追加し、合計点が最大の候補を選びます。状態は変えません。取消は結果を捨てることです。
  - 終局は `Terminal`、候補が空は `NoCandidates`、手数の不正な候補があれば `Rejected`（理由に候補番号を入れる）を返します。
  - 同点は先頭の候補を選びます（決定論的）。
- `detect_degeneracy` は音列を規則で検査し、次の退化を理由として返します。しきい値は `DegeneracyConfig` で、既定値は #362 で実測後に確定します。
  - 同じ音の連続が `max_same_pitch_run` を超える（既定 4、#362）。
  - 音の種類が `min_distinct_pitches` 未満（既定 3、#362。音が `min_notes_for_diversity` 以上の時だけ）。
  - 最も多い3音の並びが全体の `max_trigram_share_permille` を超える（既定 500、#362）。
- 割合は千分率の整数で、同じ音列なら同じ結果です。学習型の検知と held-out 評価器は含みません。
- 試験は `music_selector_test`（`tests/music_selector_test.cpp`）です。

## MIDI 書き出し（純粋部分）

- `encode_midi` は、`MusicNote` の列を Standard MIDI File（形式 0・1トラック・PPQ 既定 480）のバイト列にします。ファイルへの保存は行いません（呼び出し側が保存します）。
  - 先頭にテンポ（既定 120 BPM、#362 の仮の値）と音色（既定 0、#362 の仮の値）を書きます。
  - 各音は発音と消音のイベントにし、時刻順に並べます。同時刻では消音を先に置きます。入力の順序には依存しません。
  - 差分時刻は MIDI の可変長数で書きます。0x0FFFFFFF を超える差分、範囲外の音高（0〜127）・強さ（1〜127）・長さ（1以上）・開始（0以上）、範囲外の設定は拒否し、`bytes` を空にします。
- 試験は `midi_export_test`（`tests/midi_export_test.cpp`）です。1音・可変長の差分・同時刻の並び・空の音列の既知のバイト列と、拒否の条件を確認します。
- WAV の書き出しと、#323 の GUI からの保存は含みません。

## 未解決事項

- Core からの `MoveEvent` 生成と合法手の列挙（#217 の履歴・合法手に依存）。
- 多手探索（探索と評価の接続に依存）と、held-out 評価器による reward hacking の検知（対局評価に依存）。
- 第2以降のプリセット、WAV の書き出しと GUI からの保存（#323 に依存）。
