# 酒酔いアメーバ v1

- 目的: 自軍の利用可能な駒の個体数（盤上の自駒と持ち駒）を主目的とする公式AI「酒酔いアメーバ」の v1 の仕様と実装範囲を定めます。
- 状態: 実装中（Issue #325）。暫定値は #325 の注記つき
- 最終確認日: 2026-12-20

## 要約

盤上の自駒と持ち駒を同じ個体として数え、差分（自軍 - 相手軍）に大きな重みを掛けて評価します。駒価値は小さな補正として加えます。探索は既存の αβ 探索を使い、捕獲する根手には1手の延長を与えます。合法手・終局・千日手は Core に従い、詰みは個体数より上位に置きます。

## 個体数の定義

- 数えるのは玉以外の駒です。成駒も1個体です。
- 盤上の駒と持ち駒を別々に集計し、合計を個体数とします。持ち駒を盤へ打っても個体数は変わりません。
- 盤上と持ち駒の二重計上はしません。

## 評価

`score = population × (自軍の個体数 - 相手の個体数) + material_percent / 100 × 駒価値の差`

- 評価値は手番側の視点です。
- `population` と `material_percent` は暫定値 #325 です。Pure 版は `material_percent = 0` です。

## 探索と Core の使い方

- 合法手、詰み、手番の終局は Core の `generate_legal_moves` と探索の合法手生成に従います。
- 捕獲する根手には `capture_extension_plies`（暫定値 #325、既定 1）だけ探索を延長します。
- 履歴つきの要求では、選んだ根手が連続王手の千日手で自軍の負けになる時、他の合法手へ置き換えます。千日手の引分けは評価に入れません。
- 時間切れ・ノード上限でも、探索が終わらなければ合法手の先頭を返します。

## 捕獲分析

- 手番側の合法な捕獲手を列挙します。
- 捕獲後に相手の合法手で同じ升へ行けるなら取り返される（recapturable）とみなします。取り返しは1手先だけを見ます。

## 公開する API

| 名前 | 役割 |
| --- | --- |
| `count_population` | 1局面の個体数の内訳 |
| `PopulationEvaluator` | 個体数を主目的とする評価関数 |
| `analyze_captures` | 捕獲手と取り返しの分析 |
| `SakeyoiAmoebaEngine` | 根手選択の Engine（名前 `sakeyoi_amoeba_v1`） |
| `pure_population_options` | Pure 版（`pure_piece_population_maximizer_v1`）の設定 |
| `make_sakeyoi_amoeba_participant` | Registry 用の競技個体と設定 hash |
| `FailureKind` | 失敗類型（8種）の識別子と固定名 |

ソース: `tools/sakeyoi_amoeba/`、テスト: `tests/sakeyoi_amoeba_test.cpp`（CMake の `kadoka_sakeyoi_amoeba_test`）。

## 未実装（Issue #325 の残り）

- 学習版の Population Forecast と learned evaluator
- 失敗類型の自動判定（列挙と名前のみ実装）
- 捕獲連鎖・Hoarding 等の詳細 telemetry、League への参加登録と #323 GUI 連携
- A/B 比較、時間管理の専用設計、失敗収集

これらは #325 の完了条件に残っており、未完了です。
