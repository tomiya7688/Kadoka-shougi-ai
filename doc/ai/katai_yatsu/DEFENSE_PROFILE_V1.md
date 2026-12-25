# かたいやつ 防御性能 Profile・Champion 昇格判定（v1）

- 目的: 公式AI「かたいやつ」が勝率だけを上げて通常AI化していないかを、防御指標と固定ベンチマーク局面で確かめる Profile・昇格判定・regression report を定めます。
- 状態: 一部実装（Profile 検査・ベンチマーク局面集合の形式・指標算出（対局記録・ラベル率・league の Rating）・昇格判定・regression report は実装済み。ラベルの定義と局面の実行は仕様不足・未実装。依存は「未実装（依存）」と「仕様不足（#201）」の節を参照）
- 最終確認日: 2026-12-25
- 親ページ: [かたいやつ用 Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)
- 関連: Issue #201（親 #15、採用条件の基準は #200）、[公式モデル昇格ゲート](../../specifications/CHAMPION_GATE.md)、[防御性能 Metrics](../../../tools/defense_metrics/defense_metrics.py)

> **この文書は日本語正本（canonical document）です。**

## 要約

「かたいやつ」は勝率最大化で通常AI化させないため、昇格を単一の指標で決めません。判定は次の順です。

1. 両者の対局数が Profile の `min_games` 以上か確認します。足りなければ `needs_more_games` です。
2. 安全指標（重大悪手率・catastrophic 率など）が、公式に対して許容した悪化幅（`max_worsening`）を超えていないか確認します。既定の規則は `max_worsening = 0` です。
3. 過剰防御率・千日手率が上限以下か確認します。
4. 改善指標（Elo・生存手数）のどれかが `min_gains` 以上に改善したか確認します。勝率は改善指標に含めません。
5. 2・3 を満たし、4 も満たせば `promote`、それ以外は `keep_champion` です。

「勝率は上がったが重大悪手が増えた」Candidate は、手順 2 で必ず止まります。

## 背景と範囲

- 解決する問題: 勝率だけを見ると、重大悪手や玉の崩壊を増やした候補が公式を置き換えてしまうことを防ぎます。
- 対象: Profile の形式と検査、固定ベンチマーク局面集合の形式と検査（SHA-256 で同一性を確認）、対局記録からの指標算出、Champion/Candidate の判定、regression report です。
- 対象外: 対局の実行、局面の合法手生成、評価値の取得、league の対局結果の永続化です。これらは依存先の Issue で扱います。

## Profile の形式

`kadoka.katai_evaluation_profile` の version 1 です。キーは次のとおりで、余分なキーは拒否します。

| キー | 内容 |
| --- | --- |
| `profile_id` / `benchmark_set_id` | Profile と固定局面集合の識別子（空不可） |
| `thresholds` | `major_cp`（重大悪手とみなす悪化量の下限）と `catastrophic_cp`。`catastrophic_cp >= major_cp` が必要 |
| `min_games` | 判定に必要な対局数の下限（1 以上） |
| `safety_rules` | `{metric, max_worsening}` の list。`major_blunder_rate` と `catastrophic_rate` は必須 |
| `ceilings` | `over_defense_rate` と `draw_rate` の上限（0 から 1） |
| `improvement.min_gains` | 改善の根拠にできる指標（`elo` と `survival_length` のみ）と、必要な改善量 |

閾値・下限・上限の具体値は Profile に書きます。本文では決めません（[#200](../../../doc/ai_catalog/ISSUES_202-74.md) の「閾値は実測後に定義する」に従います）。

## 指標

| 指標 | 向き | 算出 | 状態 |
| --- | --- | --- | --- |
| `major_blunder_rate` | 小さいほど良い | 対局記録（`defense_metrics`） | 実装済み |
| `catastrophic_rate` | 小さいほど良い | 同上 | 実装済み |
| `survival_length` | 大きいほど良い | 負けた対局の平均手数（負けが無い時は比較不可で拒否） | 実装済み |
| `draw_rate` | 上限で判定 | 同上 | 実装済み |
| `win_rate` | 参考のみ | 勝ち数 / 対局数 | 実装済み（昇格の根拠にしない） |
| `elo` | 大きいほど良い | `league_elo` が [LEAGUE_RATING_STORE_V1](../LEAGUE_RATING_STORE_V1.md) の rating store 文書から参加者の最新 Rating を取り出す | 実装済み（保存済みの更新後 Rating をそのまま使い、対局の再生による検証は行わない） |
| `catastrophic_false_negative_rate` / `eval_collapse_rate` / `king_safety_collapse_rate` / `material_blunder_rate` / `forced_loss_entry_rate` / `over_defense_rate` | 上の向きに従う | 局面ごとの真偽値ラベルから `label_rates` で率を求める | 率の計算は実装済み。ラベルの定義（閾値など）は未決で仕様不足、ラベルの生成は未実装（依存: #15 BadMoveEvaluator の評価結果、#200 の Full Engine） |

指標 dict に無い安全指標や上限指標は、判定時に `ValueError` で拒否します。欠けた値を 0 として扱うことはしません。

## ラベル由来の指標

`label_rates(records, metric_names)` は、局面ごとの真偽値ラベル（各指標について `bool` のフラグ）の list から率（真の件数 / 記録数）を求めます。欠けたフラグや `bool` 以外の値は拒否し、0 と見なしません。判定に使うには、求めた率を指標 dict に足してから `judge_candidate` に渡します。

ラベルの定義（例: 評価値の急落の閾値、偽陰性の判定条件）は本文では決めません。仕様が決まるまで、これらの指標は呼び出し側が与えるラベルに依存します。

## league の Rating との接続

`league_elo(serialized, participant_id)` は、`kadoka.rating_store.v1` の文書から参加者の最新 Rating を float で返します。返した値を指標 dict の `elo` に入れて `judge_candidate` に渡します。

- 読むのは `P` 行（参加者）と `G` 行（連番・先後の ID・結果・更新後の Rating）です。参加者が最後に関わった `G` 行の更新後 Rating を使います。`G` 行が無い参加者は初期 Rating 1500 です。
- 形式が不正（ヘッダー・LF 終端・空行・連番の飛び・未知の結果・有限でない数値・未知の行種別）な文書と、文書に無い参加者は `ValueError` で拒否します。
- 保存済みの Rating を再計算して検証はしません。再生による検証（許容差 `1e-12`）は C++ の `deserialize_rating_store` が行うため、検証済みの文書を渡してください。

## 固定ベンチマーク局面集合

`kadoka.katai_benchmark_set` の version 1 です。局面は `id`（重複不可）・`category`・`sfen` を持ちます。次の 6 カテゴリを必ず含みます。

- `king_check_sequence`: 王手が続く局面
- `defensive_single_move`: 受けの一手
- `material_gain_king_danger`: 駒得だが玉が危険な局面
- `tactical_refutation`: 一見安全だが tactical refutation がある局面
- `all_candidates_bad`: 全候補が悪い局面
- `winning_but_risky`: 勝勢だが踏み込みにリスクがある局面

局面集合の SHA-256（正規化した JSON の値）を regression report に書きます。同じ局面集合で再実行したことを、この値で確かめます。

## regression report

`regression_report` は Champion と Candidate の指標、判定項目ごとの差・限界・合否、最終判定を Markdown の表にします。判定は `judge_candidate` と同じ関数を使うため、表と判定が食い違いません。

## 決めた値と根拠

- `major_cp = 300`、`catastrophic_cp = 1000`: 既存の [防御性能 Metrics](../../../tools/defense_metrics/defense_metrics.py) の既定値をそのまま使い、同じ基準で数えるため。
- `max_worsening = 0`（重大悪手率・catastrophic 率）: Issue 本文の「catastrophic rate が Champion より悪化しない」に従うため。
- 上限・`min_games`・`min_gains` の具体値: Issue と #200 が実測後の定義と述べているため、本文では決めません。テストの値は検査のための値で、運用値ではありません。

## 未実装（依存）

- ラベルを要する安全指標と過剰防御率: #15 の BadMoveEvaluator の評価結果が必要です（ラベルの定義は下の仕様不足を参照）。
- 局面の実行で得るラベルの生成: #200 の Full Engine と USI 接続が必要です。
- 局面の実行と合法性の検査: #200 の Full Engine と USI 接続が必要です。
- 運用の閾値（上限・下限・改善量）: 実測後に決めます（#200 の採用条件）。

## 仕様不足（#201）

次の項目は、依存先の仕様が決まっていないため実装していません。推測で閾値や条件を入れていません。

- ラベルの定義（#201）: `catastrophic_false_negative_rate`・`eval_collapse_rate`・`king_safety_collapse_rate`・`material_blunder_rate`・`forced_loss_entry_rate`・`over_defense_rate` の真偽条件（評価値の急落の閾値、偽陰性の判定条件など）が未定です。#15 の評価結果の定義に従います。
- 勝機変換率と対局単位の分母（#498）: 勝機の判定元、分母、先後ペアと相手層別の CI は #498 の仕様が未確定です。
- 運用の閾値（#201、#200）: 上限・`min_games`・`min_gains`・`max_worsening` の運用値は実測後に定めます。検査用の値はテストにだけあります。
- 採用条件の数値（#428）: 安全勝ち切り率と敗率の閾値は実測後に定めます。
- `adoption_gate.py` への接続（#498）: 既存の判定 CLI との接続方法は未決です。

## 検証

- `python3 -I tests/katai_profile_test.py` で、Profile の検査、局面集合の検査、勝率だけでは昇格しないこと、重大悪手が増えた候補を昇格させないこと、対局数不足、指標の欠落、対局記録からの指標計算、ラベル由来の率の計算と判定、league の rating store からの Elo の取り出しと不正な文書の拒否、レポートを確かめます。
