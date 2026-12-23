# 酒酔いアメーバ v1

- 目的: 自軍の利用可能な駒の個体数（盤上の自駒と持ち駒）を主目的とする公式AI「酒酔いアメーバ」の v1 の仕様と実装範囲を定めます。
- 状態: 実装中（Issue #325）。学習版と #323 GUI 連携は未実装です。暫定値は #325 の注記つき
- 最終確認日: 2026-12-23

## 要約

盤上の自駒と持ち駒を同じ個体として数え、差分（自軍 - 相手軍）に大きな重みを掛けて評価します。駒価値は小さな補正として加えます。探索は既存の αβ 探索を使い、捕獲する根手には1手の延長を与えます。合法手・終局は Core に従い、詰みは個体数より上位に置きます。千日手の引分けは、履歴つきの要求で根手を比べる時に0点として扱います。公式 manifest、League 登録、Pure 版・参照版の登録、失敗類型の自動判定、詳細 telemetry を実装しています。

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
- 履歴つきの要求では、選んだ根手が連続王手の千日手で自軍の負けになる時、他の合法手へ置き換えます。
- 千日手の引分け（Core の `Draw`）は、履歴つきの要求で `score_repetition_draw`（既定 true、暫定値 #325）が真の時に評価へ入れます。引分けになる根手が1つでもある局面では、負けになる根手を除いた各根手を1手先の評価で比べ、引分けの根手は0点とします。自軍が個体数で負けていれば引分けを選び、勝っていれば避けます。この局面では αβ の深さは使いません（暫定 #325。深い探索での引分け評価は未実装）。
- 時間切れ・ノード上限でも、探索が終わらなければ合法手の先頭を返します。

## 捕獲分析

- 手番側の合法な捕獲手を列挙します。
- 捕獲後に相手の合法手で同じ升へ行けるなら取り返される（recapturable）とみなします。取り返しは1手先だけを見ます。

## 対局記録の分析（失敗類型と詳細 telemetry）

- 対局の受理された指し手を開始局面から再生し、各側の手番ごとに `MoveRecord` を作ります（`replay_side`）。記録は手の前後の個体数・応手の後の個体数・捕獲の有無・王手の危険・駒価値の差を持ちます。
- `judge_failures` は8種類の失敗類型を自動判定します。判定の閾値は `FailureThresholds` にまとめ、既定値はすべて暫定値 #325 です。
  - `DRUNK_CAPTURE`: 捕獲後に自軍の個体数が捕獲前より少ない。
  - `POPULATION_COLLAPSE`: 1手で3個体以上減る。
  - `BAD_TRADE`: 2手以上の連続捕獲の後、個体数の差が連続前より悪い。
  - `KING_NEGLECT`: 負けた局で玉が王手された手番がある。
  - `HOARDING`: 持ち駒が4以上で、持ち駒が個体数の過半を占める手番が5手番以上あり、それが全手番の過半を占める。
  - `FALSE_GROWTH`: 個体数が増えた手から2手番以内に増える前の水準へ戻る。
  - `VALUE_BLINDNESS`: 個体数で勝る手番で、駒価値が800点（角1枚相当）以上負けている。
  - `GROWTH_STAGNATION`: 40手以上指して捕獲が1回も無い。
- `summarize_side` は詳細 telemetry（`SideTelemetry`）を作ります。捕獲数・捕獲の保持率（捕獲後も個体数が増えたまま）・最長の捕獲連鎖・個体数の最大と最後・100手あたりの増減・持ち駒の割合の平均・持ち駒の偏りの手数・犠牲の回収率・個体数リードの取りこぼし（個体数で勝っていて負けた局）を含みます。

## League 登録

- `make_sakeyoi_amoeba_family` は次の3個体を返します。
  - 公式版 `sakeyoi_amoeba_v1`（既定の `AmoebaOptions`）
  - Pure 版 `pure_piece_population_maximizer_v1`（`pure_population_options`）
  - 参照版 `pure_capture_growth_search_v1`（`pure_capture_growth_options`、深さ2・捕獲延長1・駒価値0。#317 の候補。数値は暫定 #325）
- `register_sakeyoi_amoeba_family` は3個体を `ParticipantRegistry` へ登録します。ID は設定 hash を含むので、設定が変われば別の個体になります。
- `run_sakeyoi_amoeba_league` は `ai_league` の `create_schedule` で先後入替えの総当たりを作り、`run_headless_match` で対局させます。各局の記録に、両側の詳細 telemetry と失敗類型を付けます。Thompson 等の League と同じ作り方です。

## 公式 manifest

- `make_sakeyoi_amoeba_manifest` は `kadoka.best_manifest.v1` の raw 層の manifest を作ります。モデル参照は `sakeyoi_amoeba_v1` の `v1`、`package_version` は `1.0.0`（暫定 #325）、設定は探索・評価の値を含み、`config_hash` は `refresh_config_hash` で計算します。
- 検証（`validate_manifest`）と直列化・復元で `config_hash` が変わらないことをテストで確かめます。
- 公式 manifest を保存する場所（公式 AI の一覧）は、このリポジトリにはまだありません。manifest は API で作って検証する段階です。

## 公開する API

| 名前 | 役割 |
| --- | --- |
| `count_population` | 1局面の個体数の内訳 |
| `PopulationEvaluator` | 個体数を主目的とする評価関数 |
| `analyze_captures` | 捕獲手と取り返しの分析 |
| `SakeyoiAmoebaEngine` | 根手選択の Engine（名前 `sakeyoi_amoeba_v1`） |
| `pure_population_options` | Pure 版（`pure_piece_population_maximizer_v1`）の設定 |
| `pure_capture_growth_options` | 参照版（`pure_capture_growth_search_v1`）の設定 |
| `make_sakeyoi_amoeba_participant` | Registry 用の競技個体と設定 hash |
| `make_sakeyoi_amoeba_manifest` | 公式 manifest（kadoka.best_manifest.v1） |
| `FailureKind` | 失敗類型（8種）の識別子と固定名 |
| `replay_side` | 対局の指し手から、側ごとの手番記録を作る |
| `judge_failures` | 手番記録から失敗類型を自動判定する |
| `summarize_side` | 手番記録から詳細 telemetry を求める |
| `make_sakeyoi_amoeba_family` / `register_sakeyoi_amoeba_family` | 3個体の作成と Registry 登録 |
| `run_sakeyoi_amoeba_league` | 総当たりの headless 対局と記録の集計 |
| `ab_comparison_variants` | A/B 比較のうち既存設定で作れる3方式（pure_count_greedy・count_shallow_reply・population_alpha_beta） |

ソース: `tools/sakeyoi_amoeba/`、テスト: `tests/sakeyoi_amoeba_test.cpp`（CMake の `kadoka_sakeyoi_amoeba_test`、League 部分も同じテストに含む）。

## 未実装（Issue #325 の残り）

- 学習版の Population Forecast と learned evaluator。依存先（学習データの形式、学習器の入出力、モデルの保存形式）が #325 本文と現在のリポジトリに定義されていないため、推測で作らず未実装です。
- #323 GUI 連携（League GUI / Ranking Dashboard への参加者設定の表示と比較）。#323 の GUI の入口と参加者 identity の受け口が本作業の範囲で確認できないため、未実装です。
- A/B 比較の7方式のうち、次の3方式は `ab_comparison_variants` で作れます（pure count greedy、count + shallow reply、Population Alpha-Beta。深さ・捕獲延長は Issue #325 の既存値の桁に合わせた）。残りは未実装です。
  - 公式版（population + 駒価値の補正）は比較の4つ目として既存の `sakeyoi_amoeba_v1` を使います。
  - 学習版（Population Forecast）: 依存先は学習器（上の学習版の項）。未実装（依存: 学習データ・学習器）。
  - 適応リスク: 仕様（リスクの入力と更新則）が #325 に無いため未実装（依存: 仕様の確定）。
  - 駒得の対照（駒価値だけの Engine）: 個体数の重みは正が必要なため、既存の MaterialEvaluator を Engine として登録する作業が必要。未実装（依存: Material 対照の Engine 化）。
- 時間管理の専用設計、失敗収集（対局からの自動収集）。
- 深い探索で千日手の引分けを評価する方式（現状は1手先の評価で比べます）。
