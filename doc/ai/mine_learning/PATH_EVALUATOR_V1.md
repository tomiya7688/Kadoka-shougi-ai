# 経路付き候補手評価器 v1

- 状態: v1 仕様（最小実装）
- 最終確認日: 2026-12-18
- 関連: [経路履歴 v1](PATH_HISTORY_V1.md)、Issue #57

## 要約

現在局面と経路履歴（`PathHistory`）を入力に、候補手を評価値の大きい順に並べる最小のモデル境界を定めます。学習済みの表が空のときは、入力順・評価値0の退避評価に切り替えます。

## 目的

経路を使う AI が、局面だけでなく「そこへ至った手順」を候補手の評価に使えるようにします。評価器の中身（学習か非学習か）は問いません。

## I/F

- `CandidateEvaluator`: `kind()` と `evaluate(request)` を持つ基底型です。
- `EvaluationRequest`: 現局面 `position_sfen`、経路履歴 `history`（所有しない）、候補手 `candidates_usi` を渡します。
- `EvaluationResult`: 順位付きの `ranked` と、退避評価を使ったかの `used_fallback` を返します。
- `TableCandidateEvaluator`: 着手ごとの評価値の表 `MoveScoreTable` と、任意の経路加点 `HistoryFeatureHook` を受け取ります。

## 規則

1. 入力検証: `history` が空でないこと、`history->current_position_sfen()` が `position_sfen` と一致すること、候補手が重複せず現局面の合法手であることを確かめます。合法性は `engine` の `move_from_usi` で確かめます。違反は `std::invalid_argument` で拒否します。
2. 退避評価（空モデル）: 表が空なら、全候補の評価値を0とし入力順のまま返します。このとき経路加点は使いません。
3. 順位付け: 評価値は「表の値 + 経路加点」です。評価値の大きい順に並べ、同点は入力順を保ちます。評価値は大小だけを意味し、確率や勝率ではありません。

## 経路加点の規則（v1）

`make_recent_move_hook(RecentMoveHookSettings{window, weight})` は、履歴末尾の直近 `window` 手に現れた着手と同じ候補へ `weight` を加えます。既定値は `window = 4`、`weight = -0.1`（#57 仮値。実測前の既定値で、採用の根拠にしません）。

## 学習済み表

- `build_move_score_table(samples)`: 学習 sample から表を作ります。着手の評価値は「選ばれた時の結果（1・0・-1）の合計」を「候補として現れた回数」で割った平均です。空の入力は拒否します。
- `write_move_score_table` / `read_move_score_table`: `kadoka.move_score_table.v1` の版行とタブ区切りの行で書き出し・復元します。重複、非有限値、版違いは拒否します。
- 実装: `tools/training_sample/include/kadoka/training_sample/move_score_table.hpp`

## 採用判定

`is_adopted(baseline, candidate, thresholds)` は、既存制約を満たし、経路寄与が `min_path_gain` 以上改善し、棋力の低下が `max_strength_loss` 以内のときだけ採用します。勝率の改善だけでは採用しません。閾値の既定値は #57 仮値で、実測後に定めます。

## Dataset Pool への保存

`save_samples_to_dataset_pool(pool, metadata, samples)` は、sample を `pool/samples/<dataset_id>.jsonl` に書き出して読み直し、一致を確かめてから `pool/registry`（`DatasetRegistry`）へ出自を登録します。登録に失敗した場合は書き出したファイルを消します。`load_samples_from_dataset_pool(pool, dataset_id)` で同じ順の sample を読み直します。sample の `moves_usi` を保存するため経路は失われません（#58）。

## 試験

`tests/path_evaluator_test.cpp` で、空モデルの退避、表による順位、同点の入力順、経路履歴が加点へ渡ること、直近着手の加点、退避時に加点を使わないこと、採用判定、不正入力の拒否を確かめます。`tests/training_sample_pool_test.cpp` で、評価表の生成と復元、Dataset Pool への保存と読み直し、重複と不正な出自の拒否を確かめます。

## 未決事項

- 採用条件の閾値（経路寄与・棋力）の実測値は未定です。v1 の既定値は #57 仮値です。
- 同一条件の未学習評価を回す実験コマンドは本仕様の範囲外です。
