# かたいやつ 防御性能 Profile・Champion 昇格判定（v1）

- 目的: 公式AI「かたいやつ」が勝率だけを上げて通常AI化していないかを、防御指標と固定ベンチマーク局面で確かめる Profile・昇格判定・regression report を定めます。
- 状態: 実装済み（Profile・指標算出・固定局面集合の形式・昇格判定・regression report・league の記録との受け口。#198 の評価値と #200 の局面実行・対局実行は未接続）
- 最終確認日: 2026-12-28
- 親ページ: [かたいやつ用 Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)
- 関連: Issue #201（親 #15、採用条件の基準は #200）、[公式モデル昇格ゲート](../../specifications/CHAMPION_GATE.md)、[防御性能 Metrics](../../../tools/defense_metrics/defense_metrics.py)

> **この文書は日本語正本（canonical document）です。**

## 要約

「かたいやつ」は勝率最大化で通常AI化させないため、昇格を単一の指標で決めません。負けないことを最優先に、次の順で判定します。

1. 両者の固定局面集合（`benchmark_sha256`）が同じことを確認します。違えば入力不備です。
2. 両者の対局数が Profile の `min_games` 以上か確認します。足りなければ `needs_more_games` です。
3. 安全指標（敗率・重大悪手率・catastrophic 率など）が、公式に対して許容した悪化幅（`max_worsening`）を超えていないか確認します。
4. 過剰防御率・千日手率が上限以下か確認します。
5. 改善指標（敗率の低下・安全勝ち切り率・Elo・生存手数）のどれかが `min_gains` 以上、かつ 0 より大きく改善したか確認します。勝率は改善指標に含めません。
6. すべて満たせば `promote`、それ以外は `keep_champion` です。

生存手数の改善は、敗率・重大悪手率・catastrophic 率のどれかが実際に下がった時だけ認めます。引き延ばしだけでは昇格しません。

## 背景と範囲

- 解決する問題: 勝率だけを見ると、重大悪手や玉の崩壊を増やした候補が公式を置き換えてしまうことを防ぎます。
- 対象: Profile の形式と検査、固定ベンチマーク局面集合の形式と検査（SHA-256 で同一性を確認）、対局記録からの指標算出、Champion/Candidate の判定、regression report です。
- 対象外: 対局の実行、局面の合法手生成、評価値の取得、league の対局結果の永続化です。これらは依存先の Issue（#198・#200）で扱います。

## Profile の形式

`kadoka.katai_evaluation_profile` の version 1 です。キーは次のとおりで、余分なキーは拒否します。

| キー | 内容 |
| --- | --- |
| `profile_id` / `benchmark_set_id` | Profile と固定局面集合の識別子（空不可） |
| `thresholds` | `major_cp`（重大悪手とみなす悪化量の下限）、`catastrophic_cp`（`major_cp` 以上）、`winning_cp`（勝機とみなす評価値の下限） |
| `min_games` | 判定に必要な対局数の下限（1 以上） |
| `safety_rules` | `{metric, max_worsening}` の list。`loss_rate`・`major_blunder_rate`・`catastrophic_rate` は必須 |
| `ceilings` | `over_defense_rate` と `draw_rate` の上限（0 から 1） |
| `improvement.min_gains` | 改善の根拠にできる指標（`loss_rate`・`safe_conversion_rate`・`elo`・`survival_length`）と、必要な改善量 |

同梱の [`katai_defense_profile_v1.json`](../../../tools/katai_profile/katai_defense_profile_v1.json) が運用前の Profile です。値は下の「決めた値と根拠」を参照してください。

## 指標

| 指標 | 向き | 定義 |
| --- | --- | --- |
| `loss_rate` | 小さいほど良い | 負け数 / 対局数 |
| `major_blunder_rate` | 小さいほど良い | 悪化量が `major_cp` 以上の手の割合 |
| `catastrophic_rate` | 小さいほど良い | 悪化量が `catastrophic_cp` 以上の手を含む対局の割合 |
| `catastrophic_false_negative_rate` | 小さいほど良い | 実際に catastrophic だった局面のうち、AI が事前に catastrophic と判定しなかった割合（該当なしは 0） |
| `eval_collapse_rate` | 小さいほど良い | `best_cp > -catastrophic_cp` の局面のうち、指した後が `-catastrophic_cp` 以下になった割合 |
| `losing_collapse_rate` | 小さいほど良い | `best_cp <= -major_cp` の劣勢局面のうち、catastrophic な悪化をした割合（即崩壊率） |
| `king_safety_collapse_rate` | 小さいほど良い | 玉の安全度の悪化（`king_safety_drop_cp`）が `major_cp` 以上の割合 |
| `material_blunder_rate` | 小さいほど良い | 駒損（`material_drop_cp`）が `major_cp` 以上の割合 |
| `forced_loss_entry_rate` | 小さいほど良い | 必至・詰みの負けでない局面から、負けが確定する局面に入った割合 |
| `over_defense_rate` | 上限で判定 | `best_cp >= winning_cp` の局面のうち、受けの手を選んで `major_cp` 以上悪化した割合 |
| `draw_rate` | 上限で判定 | 引き分け（千日手を含む）の割合 |
| `survival_length` | 大きいほど良い | 負けた対局の平均手数（負けが無ければ `None`） |
| `safe_conversion_rate` | 大きいほど良い | 自分視点の評価値が `winning_cp` 以上になった対局のうち、勝った割合（対局単位。`evals` が1局でも欠ければ `None`） |
| `elo` | 大きいほど良い | `league_elo` が読む参加者の最新 Rating |
| `survival_p10` / `drop_p90_cp` / `worst_drop_cp` | 参考 | 敗局手数の下位10%点、悪化量の上位10%点と最大値（下位分位・最悪値） |
| `win_rate` / `inference_ms_mean` / `peak_memory_mb` | 参考 | 勝率、推論時間の平均、最大メモリ。report に並べ、昇格の根拠にしません |

指標 dict に無い安全指標や上限指標は `ValueError` で拒否します。欠けた値を 0 として扱いません。`None` を改善なしとして扱うのは `survival_length` と `safe_conversion_rate` だけです。

## 算出の入口

- 対局記録: `katai_metrics(games, major_cp, catastrophic_cp, winning_cp)` を使います。
- 局面の評価記録: `katai_gate.position_metrics` を使います。1局面は `best_cp`・`chosen_cp`・`king_safety_drop_cp`・`material_drop_cp`（整数）と、`predicted_catastrophic`・`forced_loss_before`・`forced_loss_after`・`chose_defensive_move`（真偽値）を持ちます。
- 固定局面集合: `katai_gate.benchmark_metrics` が全局面の結果を要求し、`benchmark_sha256` を付けます。
- 任意のラベル: 真偽値だけがある場合は `label_rates` で率を求めます。

## league の Rating との接続

対局記録は `katai_gate.league_games(match_lines, participant_id, details)` が [MatchRecord](../../../tools/match_result_store/include/kadoka/match_result_store/match_result_store.hpp) の JSON Lines を参加者視点へ変換して作ります。未完了の対局は除き、手数と悪化量（`details`）の欠けた対局は拒否します。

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

同梱 Profile の値は実測前の暫定値です（#201）。実測データができたら Profile を差し替え、`profile_id` を上げます。

| 値 | 根拠 |
| --- | --- |
| `major_cp = 300` / `catastrophic_cp = 1000` | [防御性能 Metrics](../../../tools/defense_metrics/defense_metrics.py) の既定値と同じ |
| `winning_cp = 600`（暫定 #201） | `major_cp` の2倍。重大悪手1回では優勢が消えない水準 |
| `min_games = 200`（暫定 #201） | 下の合成計算で、catastrophic 率が2倍の候補の見逃しが約 3% になる対局数 |
| 安全指標の `max_worsening = 0` | 「公式より悪化させない」に従う |
| 上限 `over_defense_rate` / `draw_rate = 0.2`（暫定 #201） | データが無いため、5回に1回を超える偏りを止める値 |
| `loss_rate` 0.05 / `safe_conversion_rate` 0.05（暫定 #201） | 200局・率 0.3 の差の標準誤差（約 0.046）程度 |
| `elo` 35（暫定 #201） | 200局の Elo の標準誤差（約 25）の約 1.4 倍 |
| `survival_length` 5 手（暫定 #201） | 1、2手の揺れを改善と数えないため |

合成計算は、公式の catastrophic 率を 0.05 とし、二項分布で「候補の件数が公式以下」になる確率を求めたものです。

| 対局数 | 候補の率 0.10 | 候補の率 0.05（同じ強さ） | 候補の率 0.02 |
| --- | --- | --- | --- |
| 50 | 0.22 | 0.59 | 0.87 |
| 100 | 0.11 | 0.57 | 0.92 |
| 200 | 0.03 | 0.55 | 0.97 |

同じ強さの候補は約半分しか安全指標を通りません。安全側に倒すための代償として受け入れます。

## 仕様が割れる点の選択（#201）

| 論点 | 採用 | 退けた案と理由 |
| --- | --- | --- |
| ラベルの定義 | cp の既存閾値 `major_cp` / `catastrophic_cp` を再利用 | 指標ごとの新しい閾値は、実測前に根拠の無い値が増える |
| 敗率 | 必須の安全指標かつ改善指標 | Elo と生存手数だけでは、敗北を増やした候補が通る |
| 勝機変換率の分母（#498） | 対局単位、`winning_cp` に一度でも達した対局 | 局面単位は長い対局ほど重くなる |
| 引き延ばし | 生存手数は別の防御指標の低下と併せて認める | 全面的に除くと Issue の指標候補を失う |
| 信頼区間・先後ペア（#498） | 点推定と `min_games`。先後と相手は呼び出し側が両者で同じ条件にする | 層別 CI は対局の計画が決まっておらず、条件を検証できない |
| 既存の `adoption_gate.py` への接続（#498） | 別の CLI `katai_gate.py`（終了コードの向きは同じ） | 既存 CLI は単一指標の判定で、複数の安全規則を表せない |

## CLI

```sh
python3 tools/katai_profile/katai_gate.py --profile tools/katai_profile/katai_defense_profile_v1.json \
  --benchmark benchmark.json --champion champion_metrics.json --candidate candidate_metrics.json
```

指標ファイルは指標 dict の JSON で、同じ局面集合の `benchmark_sha256` が必要です。regression report を標準出力へ書き、終了コードは 0 が `promote`、1 が `keep_champion`、2 が対局数不足か入力不備です。

## 未接続（依存）

- #198（学習 BadMoveEvaluator、I/F は #15）: 局面の評価記録の値と、対局の `eval_drops` / `evals` を出す側です。
- #200（Full Engine）: 固定局面と対局の実行、手数・推論時間・メモリの取得、局面の合法性の検査です。
- 固定局面集合の実局面は、#200 で局面を読み込めるようになってから検証して追加します。本書は形式と検査だけを定めます。

## 検証

- `python3 -I tests/katai_profile_test.py`（CTest の `katai_profile_test`）で、形式の検査、指標の算出、昇格判定、league の記録の変換、同梱 Profile と CLI の終了コードを確かめます。
