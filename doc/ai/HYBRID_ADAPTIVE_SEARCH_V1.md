# Hybrid Evaluator と Adaptive Search v1

- 目的: Issue #204 の評価融合と time / con / inf の停止契約を定め、完了条件ごとの状況を示します。
- 状態: v1 部分実装（Engine への組み込みは未実装）
- 最終確認日: 2026-12-28

## 要約

手書き評価と学習評価を既存の Score Fusion で融合する Evaluator と、反復ごとの観測から停止を判定する制御を実装しました。実装は `tools/hybrid_search`（`kadoka_shogi_hybrid`）です。confidence の式は [Confidence Scorer v1](CONFIDENCE_SCORER_V1.md) をそのまま使います。反復深化を回して指し手を返す AI 本体は、探索側の契約（#210）が必要なため未実装です。

## Hybrid Evaluator

- 手書き評価は `alpha_beta::Evaluator`、学習評価は `LearnedEvaluator`、融合は `ScoreFusion` です。`HybridEvaluator` は `alpha_beta::Evaluator` でもあり、αβ探索へそのまま渡せます。
- 両評価は手番側の視点の cp に揃えてから融合します（scale は 1）。winrate などの変換は学習側 adapter が行います。
- 有効重みは「重み × confidence」です。手書き評価の confidence は 1 です。
- 学習評価が無い、重み 0、confidence が 0 か下限未満の場合は、手書き評価だけになります。
- 非有限値や範囲外の学習出力は例外にせず破棄し、`learned_rejected` に記録します。
- 融合値は詰み点の半分以内に丸めます。
- 不一致度は `|h - l| / (|h - l| + 基準差)` です。学習評価を融合に使った時だけ求めます。
- 学習評価の checkpoint は探索開始時に固定して `LearnedEvaluator` を作ります。

既定値（重み 1.0 と 1.0、confidence 下限 0.0、基準差 200 cp）は仮の値です。実測で調整します（#204）。

## confidence への adapter と収束判定

| 観測               | confidence 入力       |
| ---------------- | ------------------- |
| 完了深さ、累計 nodes    | search_depth、nodes  |
| 最善手と次善手の差（負は 0）  | candidate_gap_cp    |
| 手書きと学習の不一致度      | engine_disagreement |
| 学習器の entropy（任意） | policy_entropy      |
| 経過時間             | 渡さない（診断にだけ残す）       |

収束は confidence と別に判定します。直前の反復と比べて「最善手が同じ」「評価差が閾値以下」「confidence が閾値以上」の全てを満たすと 1 回数え、どれかを欠くと 0 に戻します。必要回数に達すると収束です。既定値（confidence 0.6、差 30 cp、3 回）は仮の値です（#204）。

## 停止モード

| 条件             | time    | con       | inf  |
| -------------- | ------- | --------- | ---- |
| 収束で停止          | する      | する        | しない  |
| 時間で停止          | する      | しない       | しない  |
| 外部の時間制限        | 小さい方を使う | 拒否        | 拒否   |
| node・depth の上限 | 使う      | 安全上限として使う | 拒否   |
| 読み切り、外部 cancel | 停止する    | 停止する      | 停止する |

- 既定は inf です。
- 理由の優先順は、読み切り、収束、depth、node、時間です。cancel はその時点で記録します。
- time は上限から余裕（仮の値 50 ms、#204）を引いた時点で停止を要求します。ただし上限の半分は探索に使います。
- `MatchClock::effective_search_limits` の結果を `resolve_limits` に渡します。MatchClock の意味は変えません。持ち時間のある対局では time を選びます。

## 探索側との契約

探索側は次を守ります。

1. 反復の途中で `poll` を呼び、理由が返ればその反復を捨てます。
2. 完了した反復だけを `on_iteration` に渡します。深さは増えていく必要があります。
3. 次善手の評価は上界ではなく正確な値を渡します。取れない場合は空にします。
4. `tree_exhausted` は、対象範囲を読み切ったと確定した時だけ真にします。詰みの発見だけでは真にしません。
5. inf では探索側の既定の `max_depth` と `node_limit` を上限として使いません。現在の `AlphaBetaSearch` は既定値（深さ 3、100 万 node）を持つため、そのままでは inf になりません。

`to_info_string` の1行は `SearchResult.info` に載せます。内訳の `evaluation` は根局面の評価です。

## 比べた案

| 論点                 | 採用          | 退けた案と理由                                                   |
| ------------------ | ----------- | --------------------------------------------------------- |
| 融合の単位              | cp に揃えて融合   | 成分ごとの scale で正規化する案は、αβ探索へ返す cp に戻す規則が別に要ります              |
| 壊れた学習出力            | 破棄して記録      | 例外で探索を止める案は、静的評価へ fallback する要求に合いません                     |
| 不一致度               | 差の飽和比       | 線形に切る案は上限より先の差を区別できません。符号の違いだけを見る案は大きさを失います               |
| 経過時間を confidence に | 使わない        | 使う案は、同じ局面と設定でも con の停止が実行速度で変わります                         |
| time の早期終了         | con と同じ収束判定 | confidence だけで止める案は、最善手が揺れている反復でも止まります                    |
| con・inf への時間制限     | 明示的に拒否      | 黙って無視する案は時間切れ負けになります。inf を切り詰める案は inf の意味を変えます            |
| 停止判定の場所            | 本モジュール      | `InferenceStopPolicy`（推論回数の予算）への追加は、収束と読み切りを表せず、層の依存も増えます |

## 完了条件の状況

| 完了条件                                  | 状況                                      |
| ------------------------------------- | --------------------------------------- |
| Hybrid Evaluator 境界、ScoreFusion 接続    | 実装済み                                    |
| ConfidenceScorer adapter              | 実装済み。共通部品化は #212                        |
| convergence detector、停止 policy、既定 inf | 実装済み                                    |
| inf と con の試験                         | 実装済み                                    |
| time と SearchLimits / MatchClock の整合  | 判定と制限の結合まで実装済み。Engine への組み込みは未実装        |
| diagnostics                           | 実装済み。`SearchResult.info` への設定は Engine 側 |
| unit / integration tests              | 単体と αβ探索への接続まで。Engine 通しの試験は未実装         |
| CMake / CTest、仕様書                     | 実装済み                                    |

## 残り

- Engine 実装: 根の全候補の正確な評価、反復ごとの通知、途中の打ち切り、読み切りの通知が必要です。探索ファミリの契約（#210）に合わせます。
- 学習評価の実体と manifest 接続: AI Technique Manifest（#209）と学習基盤（#212）に合わせます。
- 仮の値の調整と、未学習評価との同一条件比較（#204）。

## 検証

`ctest -R "kadoka_hybrid_evaluator_test|kadoka_adaptive_stop_test"` を実行します。
