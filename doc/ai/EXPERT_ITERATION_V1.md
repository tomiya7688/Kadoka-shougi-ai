# Expert Iteration v1

- 状態: 一部実装（教師目標の作成、生徒方策から prior への変換、prior と一様分布の混合、世代の provenance 記録と循環の継続判定まで。探索への接続と循環の反復は未実装）
- 最終確認日: 2026-12-24
- 関連: [Multi-engine Relabeling v1](MULTI_ENGINE_RELABELING_V1.md)、[Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)、[再評価 Priority Sampler v1](RELABEL_PRIORITY_SAMPLER_V1.md)

## 要約

Full や Search を遅い expert、Raw や Integrated を速い apprentice とみなし、expert の探索結果を apprentice の教師にします。教師は「指した手＝正解」にせず、探索の分布と評価を soft target にします。Full の手は信頼度つきの観測ラベルとして、上限付きの重みで混ぜます。

## 目的と使い方

Expert Iteration（ExIt）は、tree search による計画と、NN による一般化を分けて、互いを反復的に改善する学習方式です（Anthony, Tian, Barber, NeurIPS 2017）。

本 v1 では、1 局面分の教師目標を作る部品を提供します。学習器（`tools/learning_core/trainer.py`）は方策の目標を確率分布として受け取るため、ここで作った `pi` と `v` をそのまま渡せます。

## 教師目標の作り方

実装: `tools/learning_core/exit_targets.py`

1. 探索の方策目標を作る（soft target）
   - 評価値から作る: `search_policy_target(scores_cp, temperature_cp=100.0)`。softmax(評価値 / 温度)。
   - 訪問回数から作る: `visit_policy_target(visits, temperature=1.0)`。訪問回数の 1/温度 乗を正規化。
2. 価値目標を作る: `value_target_from_cp(score_cp, scale_cp=600.0)`。tanh(評価値 / 換算幅)。値ヘッドの tanh 出力（-1 から 1）に合わせます。
3. Full 手を信頼度で混ぜる: `build_exit_target(...)`
   - Full 手の重み = 信頼度（上限 `max_observed_weight`、既定 0.5）。
   - 信頼度が `min_confidence`（既定 0.5）未満、または観測手がない局面では Full 手を使わず、探索の分布と価値だけにします。
   - 方策は `(1 - 重み) * 探索の分布 + 重み * Full 手の one-hot`、価値は同じ重みで探索と Full の評価を混ぜます。
   - 戻り値は `ExitTarget(pi, v, observed_weight)`。`observed_weight` を記録すると、どの程度 Full を信じたかを後から確認できます。

### 既定値の根拠

- `temperature_cp = 100`: 評価差 100cp で重みが約 e 倍になる設定です。学習の検証で調整する対象とし、この値を最終値とは扱いません。
- `scale_cp = 600`: 値ヘッドの tanh 出力に合わせた換算の初期値です。
- `max_observed_weight = 0.5`: Full 手を絶対正解にしないための上限です。外部棋譜など低い出所の記録には、さらに低い上限を呼び出し側で渡します（D-46 の重み上限に対応）。
- `min_confidence = 0.5`: 信頼度が半分に満たない Full 手は教師に使いません。

## 生徒の方策を探索の prior にする

実装: `tools/learning_core/apprentice_guide.py`

- `guided_search_prior(apprentice_pi, legal_mask)`: 生徒の方策を合法手だけに絞り、合計 1 に正規化して prior にします。非合法手は 0 になります。
- 合法手の確率の合計が 0、合法手がない、次元が合わない場合は `ValueError` にします（一様分布への退避はしません）。
- 探索の prior と一様分布との混合は、次の `mix_prior_with_uniform` で行います（混合比の既定値は下記）。
- 戻り値を探索へ渡す経路は未実装のため、現時点では呼び出されません。

### prior と一様分布の混合

実装: `tools/learning_core/apprentice_guide.py` の `mix_prior_with_uniform(prior, legal_mask, epsilon=0.25)`

- 合法手だけの一様分布を作り、`(1 - epsilon) * prior + epsilon * 一様分布` を返します。非合法手は 0 のままで、合計は 1 です。
- 入力の prior は合計 1 である必要があります（合計が違えば `ValueError`）。
- Dirichlet ノイズは使いません。v1 は決定的な混合だけにして、再現性を検査しやすくします。

既定値の根拠（仮の値、Issue #233）:

- `epsilon = 0.25`: AlphaZero 系の根の雑音比（0.25）に倣う仮の値です。学習の検証で調整する対象とし、最終値とは扱いません。
- 退けた案: `epsilon = 0`（生徒の方策に固定され、探索の多様性が失われる）、`epsilon >= 0.5`（教師としての生徒の影響が強すぎて、探索の教師としての役割が薄れる）。

## 世代の provenance と循環の継続判定

実装: `tools/learning_core/exit_cycle.py`

- `summarize_generation(targets, generation, expert_label, apprentice_label)`: 1 世代分の `ExitTarget` の列から `ExItGenerationRecord` を作ります。重みが 0 より大きい目標を観測（Full 手を使った目標）として数え、観測の重みの平均を取ります。観測が 0 件なら平均は 0.0 です。
- `ExItGenerationRecord`: 世代番号、教師と生徒の識別名、教師目標の件数、観測件数、観測の平均重みを保持します。作成時に範囲と空文字を検査します。
- `ExItCyclePolicy(max_generations=3, min_teacher_count=1000)`: 世代数の上限と、次へ進むための最小の教師件数です。既定値はいずれも仮の値（Issue #233）で、学習の検証で決めます。
- `decide_next_generation(last, policy)`: 直前の世代の記録から `CycleDecision(proceed, reason)` を返します。教師件数が最小件数に満たなければ止め、次の世代番号が上限に達すれば止めます。

対局による採用判定（gate）は対局評価の仕様に依存するため、この判定には含めていません（依存項目）。

## 境界と未実装

- 未実装（依存: 探索側に生徒の方策を prior として渡す入力）: apprentice が次の探索を誘導すること。`guided_search_prior` と `mix_prior_with_uniform` は部品のみ提供します。
- 未実装（依存: 探索結果の訪問回数または候補評価値を取り出す経路、および ConfidenceScorer の出力を教師作成へ渡す配線）: 実行時の探索結果から本モジュールを呼ぶ処理。
- 未実装（依存: 上の 2 つと学習の反復ループ、対局評価の gate）: expert の生成、apprentice の学習、再探索を繰り返す循環。`exit_cycle` の判定は部品のみ提供します。
- 本 v1 は、ゲーム固有の盤面や合法手に依存しません。方策の次元と添字は呼び出し側が揃えます。
- 悪手ラベルは AI ごとに採る条件を変えます（D-45）。本モジュールは信頼度と上限を引数で受け取り、AI ごとに別の値を渡せます。

## 仕様不足（#233）

Issue 本文は背景と適用方針だけで、完了条件（数値・入出力の形式・採用判定）がありません。次の項目は推測で決めず、未決として残します。

- 生徒への損失関数（交差エントロピーの形、ラベル平滑化の有無）と勾配の仕様: 未実装。別枝（`origin/claude/ai-issue-233-nw26-1798002040`、`origin/claude/ai-issue-233-w49-1798020509`）に実装があるが、本枝には取り込んでいない（依頼の指示により最新の枝だけを取り込んだ）。統合は主担当が判断する。
- 探索結果から教師目標を作る入出力（訪問回数または候補評価値の取り出し形式）: 未決。
- 対局による採用判定（gate）の閾値と評価方法: 未決（対局評価の仕様に依存）。
- `ExItCyclePolicy` の既定値（`max_generations=3`、`min_teacher_count=1000`）と `temperature_cp`、`epsilon`: 仮の値。学習の検証で決める（Issue #233）。

## 検証

- `tests/learning_core/exit_targets_test.py`: 分布の合計、温度による平滑化、訪問回数の比率、価値の範囲と符号、Full 手の上限、低信頼時の除外、観測手なし、不正入力の拒否を検査します。
- `tests/learning_core/apprentice_guide_test.py`: 合法手への制限、合計 1 への正規化、一様分布との混合（合計 1、非合法手 0、混合比）、不正入力の拒否を検査します。
- `tests/learning_core/exit_cycle_test.py`: 観測件数と平均重みの集計、観測 0 件の平均、記録の範囲検査、循環の継続と停止（件数不足、上限）、型の拒否を検査します。
- 実行: `python3 -I tests/learning_core/exit_targets_test.py`、`python3 -I tests/learning_core/apprentice_guide_test.py`、`python3 -I tests/learning_core/exit_cycle_test.py`
