# 欠落リスト: エゴギターマシーン

- 目的: Issue #312 の完了条件ごとに、実装の有無と未達の理由を一覧にします。
- 状態: 実装後の状態（承認前。主担当が承認欄に日付を書く）
- 最終確認日: 2026-12-18

## 要約

Issue #312 の完了条件は 16 件です。達成は 7 件（manifest、根の Gumbel 選択、Sequential Halving、10〜256 の測定、期限と取消、チェックポイントの版、汎用 Preset との分離）、部分は 7 件、未達は 2 件です。

この版で実局面（engine の合法手生成・終局判定）に接続し、保留局面での最善手一致率、同一予算の自己対局、バッチ化の同値性、詰み1手の検出、CPU の学習と教師生成を実行しました。評価器は駒得の静的評価で、NN ではありません。未達は、NN と GPU（GTX1080）による計測、同一時間のリーグ対局です。

## 参照

- 設計書: [EGO_GUITAR_V1.md](../../ai/EGO_GUITAR_V1.md)
- 実装: `tools/ego_guitar/`（探索層・実局面接続・学習・ベンチ・チェックポイント）、テスト: `tests/ego_guitar_search_test.cpp`、`tests/ego_guitar_shogi_test.cpp`
- 親 Issue: #312（関連 #16 #302 #498 #500 #317 #323）

## 完了条件の表

| # | 完了条件（Issue #312 本文） | 状態 | 根拠または未達の理由 |
| --- | --- | --- | --- |
| 1 | 公式AI manifest | 達成 | `default_manifest()` と `validate_manifest()`。AI Pool 登録の接続点は #317・#323 |
| 2 | Gumbel root search | 達成 | `GumbelRootSearch::search` と `search_batched`（共通コア）。NN の事前確率は未接続（駒得の softmax で接続済み） |
| 3 | Sequential Halving | 達成 | 予算の round 配分、半数ずつの絞り込み、予算不足時の縮小 |
| 4 | vanilla PUCT baseline比較 | 部分 | 実局面で PUCT と同一予算の一致率・自己対局を実施（`eval`）。Policy-only・固定予算 MCTS・他の公式 AI との比較は未実施 |
| 5 | 10/16/32/64/128/256 sim benchmark | 達成 | 実局面（保留 50 局面、各予算 100 試行）で 10〜256 の一致率と時間を測定。自己対局は 16〜128 |
| 6 | wall-clock strength curve | 部分 | 手あたりの時間と、同一予算の自己対局を記録。同一時間で揃えた強さ曲線は未実施（Gumbel は 1 手あたり約 1.3 倍の時間） |
| 7 | tactical safety/rescue | 部分 | 詰み1手の検出（テスト済み）と駒取りの強制候補。効果は一致率で見えず（Gumbel+戦術救済 と Gumbel は同値）。mate-N・浅い検証器・不確実性による拡張は未実装 |
| 8 | deadline-aware fallback | 達成 | 期限・取消で停止し、合法手を返す。バッチ版も推論の呼び出しごとに確かめる |
| 9 | adaptive batching | 部分 | `plan_batch` を `search_batched` の推論の大きさに接続。保留局面で平均バッチ幅 12.85、逐次版と 50 件すべて一致。推論器は NN ではなく、GPU の遅延計測は未達（GTX1080 が無い） |
| 10 | adaptive budget allocation | 部分 | `allocate_budget` を実装。重みは仮値（#498）。原典の照合は、arxiv に接続できず、リポジトリにも原典が無いため未達 |
| 11 | low-budget search-aware training | 部分 | 学習器（numpy、CPU）と教師生成（256 sim の訪問分布）を実行。保留の一致率は静的版より低く（0.12 対 0.38）、KL は改善（0.89 対 1.64）。自己対局で有意差なし、採用せず。GPU・大規模データは未実施（#498・#500） |
| 12 | same-time-control League A/B | 未達 | リーグ・AI Pool の接続先が未実装（#317・#323）。接続点は設計書に記載。同一予算の自己対局は行 4 で実施 |
| 13 | GTX1080 Standard benchmark | 未達 | この環境に GPU が無く、計測できない（#498） |
| 14 | checkpoint/versioning | 達成 | 学習済みチェックポイント（`tools/ego_guitar/checkpoints/ego_prior_v1.txt`）は版 `v1`・特徴量数・指紋（sha256）を持つ。`load_linear_prior` が版違い・特徴量数違い・欠けた重みを拒否（テスト済み）。AI Pool への登録は #317 |
| 15 | 賢者メリースライム Expert I/F | 部分 | `SearchResult` が候補・信頼度・使用量を返す。登録と compute 配分は #16 側（未実装） |
| 16 | 汎用Gumbel Presetとの分離 | 達成 | 名前空間 `kadoka::ego_guitar` の独立ライブラリ。汎用 Preset（#302）は参照のみ |

## 補足

- 数え方: 達成 7（1・2・3・5・8・14・16）、部分 7（4・6・7・9・10・11・15）、未達 2（12・13）。合計 16 件。
- 選択の記録（設計書「採用判断」に 1 行ずつ）: 候補数は 32、最終手の雑音あり、c_visit 50、c_scale 1。
- 保留局面を自己対局の開始局面と一致率の両方に使いました。選択に偏りがあるため、新しい保留局面での確認が必要です（#498）。
- 仮値（候補数 32 の確定、救済枠 2、gumbel_scale 1、予算の重み、バッチ上限 32、最大待ち 2 ms）は、同じ行に #498 を書いて置きます。
- 学習データは 200 局面（訓練 150、保留 50）。教師は深さ2の minimax（評価の正解の代わり）。自己対局の相手も同じ評価器です。
