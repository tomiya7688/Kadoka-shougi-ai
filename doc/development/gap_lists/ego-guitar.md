# 欠落リスト: エゴギターマシーン

- 目的: Issue #312 の完了条件ごとに、実装の有無と未達の理由を一覧にします。
- 状態: 実装後の状態（承認前。主担当が承認欄に日付を書く）
- 最終確認日: 2026-12-18

## 要約

Issue #312 の完了条件は 16 件です。達成は 5 件（manifest、根の Gumbel 選択、Sequential Halving、期限と取消、汎用 Preset との分離）、部分は 7 件、未達は 4 件です。未達は学習・対局・GPU 計測・リーグ接続で、この作業環境では実行できません。それぞれ理由を書きます。

## 参照

- 設計書: [EGO_GUITAR_V1.md](../../ai/EGO_GUITAR_V1.md)
- 実装: `tools/ego_guitar/`、テスト: `tests/ego_guitar_search_test.cpp`
- 親 Issue: #312（関連 #16 #302 #498 #500）

## 完了条件の表

| #   | 完了条件（Issue #312 本文）               | 状態  | 根拠または未達の理由                                                               |
| --- | --------------------------------- | --- | ------------------------------------------------------------------------ |
| 1   | 公式AI manifest                     | 達成  | `default_manifest()` と `validate_manifest()`。AI Pool 登録は #317・#323 のため未達 |
| 2   | Gumbel root search                | 達成  | `GumbelRootSearch::search`。NN の事前確率は未接続（呼び出し側が渡す）                        |
| 3   | Sequential Halving                | 達成  | 予算の round 配分、半数ずつの絞り込み、予算不足時の縮小                                          |
| 4   | vanilla PUCT baseline比較           | 部分  | `PuctRootBaseline` は実装済み。比較は合成問題のみ。実戦の比較は未実施                             |
| 5   | 10/16/32/64/128/256 sim benchmark | 部分  | 合成ベンチ（`kadoka_ego_guitar_synthetic_bench`）で測定。実戦の強さは未測定                  |
| 6   | wall-clock strength curve         | 未達  | 時間（ミリ秒）の測定と対局の強さが無い。GPU・NN が必要                                           |
| 7   | tactical safety/rescue            | 部分  | 強制候補と救済枠を実装。mate 検出・戦術検証器は未実装                                            |
| 8   | deadline-aware fallback           | 達成  | 期限・取消で停止し、合法手を返す。NN のバッチ待ちとの連携は #500 側                                   |
| 9   | adaptive batching                 | 部分  | `plan_batch` を実装。推論器への接続は未実施                                             |
| 10  | adaptive budget allocation        | 部分  | `allocate_budget` を実装。重みは仮値（#498）。学習による調整は未実施                            |
| 11  | low-budget search-aware training  | 未達  | 学習が無い。GPU と教師データが必要（#498・#500）                                           |
| 12  | same-time-control League A/B      | 未達  | リーグ・対局基盤への接続が無い                                                          |
| 13  | GTX1080 Standard benchmark        | 未達  | GPU が無く、計測できない                                                           |
| 14  | checkpoint/versioning             | 部分  | manifest の版（`v1`）のみ。checkpoint の保存・読込は未実装                                |
| 15  | 賢者メリースライム Expert I/F              | 部分  | `SearchResult` が候補・信頼度・使用量を返す。登録は #16 側                                  |
| 16  | 汎用Gumbel Presetとの分離               | 達成  | 名前空間 `kadoka::ego_guitar` の独立ライブラリ。汎用 Preset（#302）は参照のみ                  |

## 補足

- 数え方: 達成 5（1・2・3・8・16）、部分 7（4・5・7・9・10・14・15）、未達 4（6・11・12・13）。合計 16 件。
- 仮値（候補数、救済枠、c_visit、c_scale、予算の重み、バッチ上限）は、すべて #498 で確定します。
