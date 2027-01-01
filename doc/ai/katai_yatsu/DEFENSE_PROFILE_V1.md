# かたいやつ 防御性能 Profile・Champion 昇格判定（v1）

- 目的: 公式AI「かたいやつ」が勝率だけを上げて通常AI化していないかを、防御指標と固定ベンチマーク局面で確かめる Profile・昇格判定・regression report を定めます。
- 状態: 一部実装（Profile 検査・ベンチマーク局面集合の形式・指標算出（対局記録とラベルから計算できるもの）・昇格判定・regression report は実装済み。ラベルの定義、局面の実行、league 接続は未実装。依存は要約の表を参照）
- 最終確認日: 2026-12-24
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
| `elo` | 大きいほど良い | league の rating（入力で受け取る） | 未実装（依存: league 接続。[LEAGUE_RATING_STORE_V1](../LEAGUE_RATING_STORE_V1.md) の結果を入力に使う） |
| `catastrophic_false_negative_rate` / `eval_collapse_rate` / `king_safety_collapse_rate` / `material_blunder_rate` / `forced_loss_entry_rate` / `over_defense_rate` | 上の向きに従う | 局面ごとの真偽値ラベルから `label_rates` で率を求める | 率の計算は実装済み。ラベルの定義（閾値など）は未決で仕様不足、ラベルの生成は未実装（依存: #15 BadMoveEvaluator の評価結果、#200 の Full Engine） |

指標 dict に無い安全指標や上限指標は、判定時に `ValueError` で拒否します。欠けた値を 0 として扱うことはしません。

## ラベル由来の指標

`label_rates(records, metric_names)` は、局面ごとの真偽値ラベル（各指標について `bool` のフラグ）の list から率（真の件数 / 記録数）を求めます。欠けたフラグや `bool` 以外の値は拒否し、0 と見なしません。判定に使うには、求めた率を指標 dict に足してから `judge_candidate` に渡します。

ラベルの定義（例: 評価値の急落の閾値、偽陰性の判定条件）は本文では決めません。仕様が決まるまで、これらの指標は呼び出し側が与えるラベルに依存します。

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

- ラベルを要する安全指標と過剰防御率: #15 の BadMoveEvaluator の評価結果が必要です。
- Elo と league 接続: league の対局結果と rating の接続が必要です（#200 の Full Engine と league participant 化の後）。
- 局面の実行と合法性の検査: #200 の Full Engine と USI 接続が必要です。
- 運用の閾値（上限・下限・改善量）: 実測後に決めます（#200 の採用条件）。

## 仕様不足（#201）

次の項目は Issue 本文と既存設計書だけでは決まらないため、推測で実装せず未決のままにします。

1. ラベルの定義: `catastrophic_false_negative_rate` / `eval_collapse_rate` / `king_safety_collapse_rate` / `material_blunder_rate` / `forced_loss_entry_rate` / `over_defense_rate` の各ラベルを、評価値・閾値・判定条件のどれで立てるかが未定です。定義は #15 の BadMoveEvaluator の出力と、#200 の Full Engine の評価に依存します。
2. 局面の実行: 固定ベンチマーク局面に対して、Champion と Candidate が指す手と評価値を取得する手順が未定です（#200 の USI 接続に依存）。
3. Elo の入力元: `elo` を league の rating から取る際の期間・対局数の条件が未定です（[LEAGUE_RATING_STORE_V1](../LEAGUE_RATING_STORE_V1.md) の結果を入力に使う前提）。
4. 運用の閾値: `min_games`・上限（`over_defense_rate` / `draw_rate`）・`min_gains` の具体値は、実測後に決めます（#200 の採用条件）。
5. 勝機の判定元と分母: #498 の本文にある「勝機変換率」の判定元（どの局面を勝機とみなすか）と分母（対局単位か局面単位か）が未定です。
6. 先後ペアと相手層別の CI: 信頼区間の算出方法と、先後・相手層の分け方が未定です。

## 検証

- `python3 -I tests/katai_profile_test.py` で、Profile の検査、局面集合の検査、勝率だけでは昇格しないこと、重大悪手が増えた候補を昇格させないこと、対局数不足、指標の欠落、対局記録からの指標計算、ラベル由来の率の計算と判定、レポートを確かめます。
