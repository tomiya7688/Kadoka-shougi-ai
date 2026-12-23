# 音楽AI v1

- 目的: 棋譜を音（MoveEvent・NoteEvent）へ決定論的に写し、合法手の続きの音列を rule-based の楽曲評価で採点して、最も良い曲になる手を選ぶ公式AIの v1 仕様と、現時点の実装範囲を定めます。
- 承認: 未承認（主担当の判断待ち）
- 状態: v1 仕様（部分実装）。実装済みと未実装の内訳は「完了条件の状態」に書きます。
- 関連: Issue #362（本体）。依存の Core（#217 の履歴つき `SearchRequest`）は部分的に接続済みです。
- 最終確認日: 2026-12-23

## 要約

音楽AIは、着手を次の順で音に変えて評価します。

1. `make_move_event` が着手前の局面と合法手から `MoveEvent` を作ります。
2. `sonify` が `MoveEvent` を `NoteEvent`（音高・長さ・音量・手番）へ決定論的に写します（Sonifier 契約 `pure_music_sonifier_v1`）。
3. `MusicState` が対局の音列を差分で保持し、直近 `tail_size` 音と、音程の3つ組の出現数を更新します。
4. `evaluate_candidate` が候補の音を直近の音列に続けた窓を作り、`score_window` で6成分（跳躍・順次進行・同音連打・動機の再出現・新規性・解決）を求めて重み付き和にします。
5. `MusicMachine` が合法手の中から楽曲評価が最大の手を選びます。同点は手番側の視点の手の鍵が小さい方です。

評価の対象は1手ごとの音と、その直前の短い音列です。盤面の評価値や勝率は使いません。数値は仮の値で、リーグ結果から調整する入口（`MusicWeights::values`）を持ちます。

## 対象読者と使い方

音楽AIを使う、または写像・評価を拡張する C++ 開発者向けの仕様です。公式Pure は `kadoka::music_ai::MusicMachine` です。履歴つきの探索要求 `SearchRequest` を渡すと、履歴の隣り合う局面を合法手で結んで音列を作り直します。履歴が無い `search(Position, SearchLimits)` は空の音列から始めます。

写像の既定値（`SonifierPreset`）、評価の重み（`MusicWeights`）、音列の長さ（`tail_size`）を変えるときは、この文書の表と同じ作業で更新してください。

## 境界

- 対象: 着手の出来事（駒・移動元・移動先・取る駒・成り・打ち・王手）、音高・長さ・音量・手番、直近の音列の楽曲評価（跳躍・順次進行・同音連打・動機・新規性・解決）。
- 依存: `kadoka_shogi_core`（局面・合法手・終局判定・王手判定・`Engine`・`SearchRequest`）。
- 配置: 実装は `tools/music_ai/`（`include/kadoka/music_ai/music_ai.hpp` と `src/music_ai.cpp`）、テストは `tests/music_ai_test.cpp`、CMake の対象は `kadoka_shogi_music_ai` と `music_ai_test` です。
- 対象外: 学習モデル（learned Music Model）、Human Preference、多手先読み（multi-ply）、reward hacking の検出、ベンチマーク、自己対局実験、画面表示と音声出力（#323）、リーグへの登録（#16 / #317）。

## 入力と出力

| 項目     | 内容                                                             |
| ------ | -------------------------------------------------------------- |
| 入力（局面） | `Position`（着手前）と合法手 `Move`。履歴つきでは `SearchHistoryView` の局面列     |
| 入力（設定） | `MusicMachineOptions`（写像・重み・音列の長さ）                             |
| 出力     | `SearchResult`（選んだ手、`score_cp` は 0、`info` に楽曲評価・候補数・Sonifier版） |
| 投了     | 終局（詰み・合法手なし）と合法手が無い局面は `EngineAction::Resign` を返します            |
| 取消     | 1手先読みのため時間・ノードの制限は参照しません（取消点は無い）                               |

## MoveEvent（schema v1）

| フィールド      | 意味                    |
| ---------- | --------------------- |
| `ply`      | 1始まりの手数               |
| `mover`    | 着手した側                 |
| `piece`    | 動かした駒（打つ手では打った駒）      |
| `is_drop`  | 打つ手なら true            |
| `from`     | 移動元（打つ手では無し）          |
| `to`       | 移動先                   |
| `promote`  | 成ったなら true            |
| `capture`  | 駒を取ったなら true          |
| `captured` | 取った駒（取っていなければ None）   |
| `check`    | 着手後に相手が王手されているなら true |

座標は着手前の局面を基準にします。取る駒は手番側と色が違う駒だけを数えます。

## Sonifier 契約（pure_music_sonifier_v1）

Sonifier は、同じ `MoveEvent` と同じ `SonifierPreset` から、必ず同じ `NoteEvent` を作ります。座標は手番側の視点へ正規化します（後手は筋・段を反転）。そのため、盤面を180度回転して色を入れ替えた局面では、同じ形の手が同じ音になります。

| 項目   | 規則                                                                            |
| ---- | ----------------------------------------------------------------------------- |
| 音高   | 基準音高 + 12 × 段の区分（3段ごとの0..2） + 長音階の音度（筋を7で循環）。駒取りで +1、王手で +7、大駒で +12（仮の値、#362） |
| 長さ   | 打つ手は1、移動は2。駒取りで +1、成りで +1（仮の値、#362）                                           |
| 音量   | 基準64。王手で +16、駒取りで +16、成りで +8（仮の値、#362）                                        |
| 手番   | 黒は channel 0、白は channel 1                                                     |
| 緊張   | 駒取りまたは王手の音は `tense` にする                                                       |
| 開始位置 | 前の音の終わり（開始位置 + 長さ）。対局の先頭は 0                                                   |

音階は長音階（0,2,4,5,7,9,11 の半音）を使います（仮の値、#362）。`SonifierPreset` の既定値はすべて仮の値で、Issue #362 の実測・リーグ結果で決めます。

## 楽曲評価（rule-based MusicEvaluator）

窓は直近の `tail_size - 1` 音と候補の音です。成分は次のとおりです。各成分は 0..1 の割合で、音程の組や音の数で割って長さを正規化します。

| 成分           | 数え方                                     | 既定の重み（仮の値、#362） |
| ------------ | --------------------------------------- | --------------- |
| Leap（跳躍）     | 隣り合う音の組のうち、7半音を超える割合                    | -1.0            |
| Step（順次進行）   | 1〜2半音の組の割合                              | 0.5             |
| Repeat（同音連打） | 同じ音高が続く組の割合                             | -1.0            |
| Motif（動機）    | 直近3音と候補の4音が作る3つの音程が、それまでに出現した非自明な動機なら 1 | 1.0             |
| Novelty（新規性） | 窓の後ろの音のうち、窓の中で初めて現れる音高類の割合              | 0.5             |
| Release（解決）  | 緊張の音の次が緊張でない組の割合                        | 0.5             |

同音連打（音程の3つ組が全て0）は動機として数えません。これにより、単純な反復が動機として高く評価されることを防ぎます。

## MusicState（差分更新）

`MusicState` は全音列を持たず、次の情報だけを差分で更新します。

- 直近 `tail_size` 音（古い順）
- 追加した音の総数と、次の音の開始位置
- 音程の3つ組（3つの連続する音程）の出現数

音を1つ追加する計算は、音1つ分で済みます。出現数は追加済みの音だけから数えるため、候補の音は含みません。テスト `incremental_state_matches_recount` で、差分更新の結果が全音列からの数え直しと一致することを確かめます。

## 同点と先後反転

同点（重み付き和が等しい）は、手番側の視点で正規化した手の鍵の小さい方を選びます。鍵は移動元の筋・段（打つ手は 0,0）、移動先の筋・段、打つ駒、成りの順です。座標を正規化しているため、先後反転した局面でも同じ手が選ばれます。

## 完了条件の状態

Issue #362 本文の完了条件ごとの状態です。

| 完了条件                            | 状態       | 根拠（実装箇所）                                                   | 理由・後続                                                                           |
| ------------------------------- | -------- | ---------------------------------------------------------- | ------------------------------------------------------------------------------- |
| versioned Sonifier contract     | 達成       | `kSonifierVersion`、`sonify`（`music_ai.hpp`、`music_ai.cpp`） | 版は `pure_music_sonifier_v1`。写像を変えたら版を上げます。                                      |
| MoveEvent schema                | 達成       | `MoveEvent`、`make_move_event`                              | テスト `make_move_event_fields`。                                                   |
| first SonifierPreset            | 達成（仮の値）  | `SonifierPreset`                                           | 数値は仮の値で、#362 で実測して決めます。                                                         |
| rule-based MusicEvaluator       | 達成（仮の重み） | `score_window`、`MusicWeights`                              | 重みは仮の値（#362）。テスト `window_components_by_hand`。                                   |
| incremental MusicState          | 達成       | `MusicState::append`                                       | テスト `incremental_state_matches_recount`。                                        |
| legal-move Music selector       | 達成       | `MusicMachine::choose`                                     | テスト `choice_is_argmax_and_deterministic`、`zero_weights_pick_smallest_move_key`。 |
| multi-ply Music Search          | 未実装      | 対象外                                                        | 1手先読みのみ。多手先読みは #362 の後続。                                                        |
| reward hacking detection        | 未実装      | 対象外                                                        | 反復の抑制（同音連打の減点、動機の非自明性）のみ入れています。検出器は #362 の後続。                                   |
| Music/strength benchmark        | 未実装      | 対象外                                                        | 将棋の強さとの比較は #428 の採用条件で扱います。                                                     |
| Pure/Reference registration     | 一部       | `kPureName`                                                | 公式Pure の名前のみ。リーグ登録は #16 / #317 で扱います。                                           |
| AI Creation components          | 未実装      | 対象外                                                        | 再利用部品の整理は後続です。                                                                  |
| #323 visualization/audio export | 未実装      | 対象外                                                        | 画面表示と音声出力は #323 で扱います。                                                          |
| self-play experiment            | 未実装      | 対象外                                                        | 自己対局は後続です。                                                                      |

## 検証

テストは `music_ai_test` です。次の観点を確かめます。

- MoveEvent の各フィールド、不正な移動元の拒否
- Sonifier の決定性、値域、先後反転の不変性（音と選択）
- 窓の成分の手計算
- 差分更新と全音列の数え直しの一致
- 最大の手、同点の決定、空の候補（詰み）の投了、取消（時間制限）の無視
- 履歴つき探索と手作業の音列の一致、履歴の拒否（空、非合法な遷移）
- 不正な設定（音列が短い、重みが非有限）の拒否
