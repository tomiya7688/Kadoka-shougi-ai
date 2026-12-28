# かたいやつ 防御性能 Profile・Champion 昇格判定（v1）

- 目的: 公式AI「かたいやつ」が勝率だけを上げて通常AI化していないかを、防御指標と固定ベンチマーク局面で確かめる Profile・昇格判定・regression report を定めます。
- 状態: 一部実装（Profile・ベンチマーク局面集合の形式・指標算出・昇格判定・regression report・league evaluation との接続は実装済み。手ごとのラベル生成と局面の実行は未接続。依存: #15、#200）
- 最終確認日: 2026-12-28
- 親ページ: [かたいやつ用 Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)
- 関連: Issue #201（親 #15、採用条件の基準は #200）、[公式モデル昇格ゲート](../../specifications/CHAMPION_GATE.md)、[防御性能 Metrics](../../../tools/defense_metrics/defense_metrics.py)

> **この文書は日本語正本（canonical document）です。**

## 要約

「かたいやつ」は勝率最大化で通常AI化させないため、昇格を単一の指標で決めません。判定は次の順です。

1. 両者の対局数が Profile の `min_games` 以上か確認します。足りなければ `needs_more_games` です。
2. 安全指標（重大悪手率・catastrophic 率など）が、公式に対して許容した悪化幅（`max_worsening`）を超えていないか確認します。既定の規則は `max_worsening = 0` です。
3. 過剰防御率・千日手率が上限以下か確認します。
4. 改善指標（Elo・生存手数・安全勝ち切り率）のどれかが `min_gains` 以上に改善したか確認します。勝率は改善指標に含めません。
5. 2・3 を満たし、4 も満たせば `promote`、それ以外は `keep_champion` です。

「勝率は上がったが重大悪手が増えた」Candidate は、手順 2 で必ず止まります。

## 背景と範囲

- 解決する問題: 勝率だけを見ると、重大悪手や玉の崩壊を増やした候補が公式を置き換えてしまうことを防ぎます。
- 対象: Profile の形式と検査、固定ベンチマーク局面集合の形式と検査（SHA-256 で同一性を確認）、対局記録からの指標算出、Champion/Candidate の判定、regression report です。
- 対象外: 対局の実行、局面の合法手生成、評価値の取得（手ごとのラベル生成）、league の対局結果の永続化です。これらは依存先の Issue で扱います。

## Profile の形式

`kadoka.katai_evaluation_profile` の version 1 です。キーは次のとおりで、余分なキーは拒否します。

| キー | 内容 |
| --- | --- |
| `profile_id` / `benchmark_set_id` | Profile と固定局面集合の識別子（空不可） |
| `thresholds` | `major_cp`（重大悪手とみなす悪化量の下限）と `catastrophic_cp`。`catastrophic_cp >= major_cp` が必要 |
| `min_games` | 判定に必要な対局数の下限（1 以上） |
| `safety_rules` | `{metric, max_worsening}` の list。`major_blunder_rate` と `catastrophic_rate` は必須 |
| `ceilings` | `over_defense_rate` と `draw_rate` の上限（0 から 1） |
| `improvement.min_gains` | 改善の根拠にできる指標（`elo`・`survival_length`・`win_conversion_rate` のみ）と、必要な改善量 |

閾値・下限・上限の具体値は Profile に書きます。本文では決めません（[#200](../../../doc/ai_catalog/ISSUES_202-74.md) の「閾値は実測後に定義する」に従います）。

## 指標

すべて実装済みです。「ラベル」は後述の手ごとのラベルです。条件付き指標は分母が 0 の時に `None` です。

| 指標 | 向き | 算出 | 分母 |
| --- | --- | --- | --- |
| `loss_rate` | 小さいほど良い（安全規則） | 負け数 | 対局 |
| `major_blunder_rate` / `material_blunder_rate` | 小さいほど良い | ラベル（`defense_metrics` と真偽値） | 手 |
| `catastrophic_rate` | 小さいほど良い | catastrophic の手がある対局 | 対局 |
| `catastrophic_false_negative_rate` | 小さいほど良い | 実際の catastrophic のうち `predicted_catastrophic` が偽の手（該当手が無ければ 0） | catastrophic の手 |
| `eval_collapse_rate` / `king_safety_collapse_rate` / `forced_loss_entry_rate` | 小さいほど良い | 該当ラベルがある対局 | 対局 |
| `over_defense_rate` / `draw_rate` | 上限で判定 | ラベル / 結果 | 手 / 対局 |
| `win_conversion_rate` | 大きいほど良い（改善の根拠にできる） | 勝機があった対局の勝率 | 勝機があった対局 |
| `survival_length` | 大きいほど良い | 負けた対局の平均手数 | 負けた対局 |
| `elo` | 大きいほど良い | Rating Store の最新 rating | なし |
| `survival_p10` / `survival_min` | 参考のみ | 負けた対局の手数の下位 10%（nearest-rank）と最短 | 負けた対局 |
| `disadvantaged_collapse_rate` | 参考のみ | 劣勢になった手以降に catastrophic がある対局 | 劣勢になった対局 |
| `win_rate` / `think_ms_mean` / `peak_memory_mb` | 参考のみ（昇格の根拠にしない） | 勝ち数、ラベルの任意項目 | 対局、手 |

指標 dict に無い安全指標や上限指標は、判定時に `ValueError` で拒否します。欠けた値を 0 として扱うことはしません。改善指標が `None`（負けが無い、勝機が無い）の場合は、その指標では改善と認めません。

## league evaluation との接続

`tools/katai_profile/league_eval.py` が次の入力を読み、判定と regression report を出力します。終了コードは `promote` が 0、`keep_champion` が 1、`needs_more_games` と入力の不備が 2 です。

```text
python3 tools/katai_profile/league_eval.py --profile P.json --benchmark B.json --win-chance-cp N \
  --champion 相手層=対局フォルダ=ラベル.json --candidate 相手層=対局フォルダ=ラベル.json \
  [--rating-store ratings.txt --champion-id ID --candidate-id ID]
```

- 対局フォルダは `tools/usi_match` の出力です。評価対象の AI は a 側です。`summary.json` と `games.jsonl` の整合は [adoption_gate](../../../tools/league_learning/adoption_gate.py) の読み込みで検査します。
- Rating Store は [AIリーグRating Store v1](../LEAGUE_RATING_STORE_V1.md) の `kadoka.rating_store.v1` で、参加者の最後の対局後 rating を `elo` に使います。指定が無い場合、`elo` は指標に含めません。
- 相手層は指定した層名です。全体を判定した上で、どれか 1 つの層が安全規則か上限に不合格なら `promote` にしません。
- 対の区間は、相手層・開始局面の手順・先後が同じ公式と候補の局を対にし、敗北の差の 95% 区間（正規近似）を報告します。閾値が未定のため、判定には使いません。

### 手ごとのラベル（接続口）

`kadoka.katai_move_labels` の version 1 です。`evaluator_id` は判定元で、公式と候補の全ファイルで同じ 1 つでなければ拒否します。`games` の各要素は `game`（games.jsonl の局番号）と `moves`（開始局面を除く評価対象の手を順に並べたもの）を持ちます。手は整数の `eval_cp`（指す前の評価対象から見た評価値）と `eval_drop_cp`、真偽値の `predicted_catastrophic`・`eval_collapse`・`king_safety_collapse`・`material_blunder`・`forced_loss_entry`・`over_defense` が必須で、`think_ms`（手）と `peak_memory_mb`（局）は任意です。局の集合や手数が対局と一致しなければ拒否します。

このラベルを作る側は未接続です（依存: #15 の BadMoveEvaluator、#200 の Full Engine）。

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
- `loss_rate`: 「負けないことを最優先」に従い安全規則にできます。必須にはせず、Profile の `safety_rules` に書きます。改善指標にしない理由は、引き延ばしや千日手だけの昇格を避けるためです。
- 勝機の判定: 対局ごとに `eval_cp >= win_chance_cp` となる手があるかで決め、分母はその対局数です。値は実測後に定めるため `--win-chance-cp` で必ず指定し、既定値を置きません（#201）。同じ値の符号を反転して劣勢の判定にも使います。
- ラベルを別ファイルにする理由: 対局結果の形式を変えずに済み、判定元を差し替えられるためです。指標ごとの閾値を Profile に増やす案は、#15 の評価器の定義と二重になるため採りませんでした。
- Rating Store を Python で読む理由: 必要なのは記録済みの最新値だけで、更新値の再計算による検証は C++ 側の責務だからです。
- 上限・`min_games`・`min_gains` の具体値: Issue と #200 が実測後の定義と述べているため、本文では決めません。テストの値は検査のための値で、運用値ではありません（#201）。

## 未接続（依存）

- 手ごとのラベルの生成: #15 の BadMoveEvaluator の評価結果と #200 の Full Engine が必要です。
- 固定局面の実行と合法性の検査: #200 の Full Engine と USI 接続が必要です。
- 運用の閾値（上限・下限・改善量・勝機の評価値）: 実測後に決めます（#201、#200 の採用条件）。

## 検証

- `python3 -I tests/katai_profile_test.py` で、Profile の検査、局面集合の検査、勝率だけでは昇格しないこと、重大悪手が増えた候補を昇格させないこと、対局数不足、指標の欠落、対局記録からの指標計算、レポートを確かめます。
- `python3 -I tests/katai_league_eval_test.py` で、ラベルからの指標、rating の読み取り、対の区間、手数の不一致の拒否、CLI の判定を確かめます。
