# Student of Games 型の実験部品（v1）

- 目的: Issue #219 の実験のうち、Game Adapter（#208）と Benchmark（#214）に依存せず作れる部品を定めます。完全情報の差分（AlphaZero 系との比較）と、不完全情報の派生、同一予算の比較、Meta-selector 候補は、依存先が揃うまで未実装です。
- 状態: 一部実装（テスト付き、CMake に登録済み）。未実装部分は依存先を明記します。
- 最終確認日: 2026-12-23
- 親ページ: [探索戦略の交換可能な境界（UCT・PUCT）（v1）](TREE_SEARCH_STRATEGY_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

Student of Games（Schmid et al., 2021, arXiv:2112.03178）は、guided search、self-play による学習、ゲーム理論的な推論を統合し、完全情報と不完全情報の両方を扱います。Kadoka では、この統合の思想を共通 Strategy 契約の上で検証します。論文の完全再現は必須にせず、構成を部品に分けて段階的に入れます。

このページで実装したのは、ゲーム非依存の 4 部品です。レグレット・マッチング（不完全情報のゲーム理論）、ベイズ更新による信念（public state の派生の土台）、対局結果の経験による候補選択（結果による調整）、同一予算の検査（比較の前提）です。盤面や合法手には依存しません。

## 範囲

- 対象（実装済み）: `RegretMatcher`、`update_belief`、`ResultSelector`、`has_equal_budget`。
- 対象（未実装）: 下の「未実装と依存先」の項目。
- 対象外: 論文の完全な再現、盤面表現、合法手生成、探索木の展開。

## 元の要求（Issue #219 からの書き移し）

| 要求 | 状態 | 扱い |
| --- | --- | --- |
| perfect-information 側で AlphaZero 系との差分を見る | 未実装（依存: #208 Game Adapter、#214 Benchmark） | 完全情報の盤面と AlphaZero 系の実装が必要です。 |
| imperfect-information 側で belief / public state を含む派生を作る | 部品のみ実装（`update_belief`）。派生本体は未実装（依存: #208） | 隠れ状態の列挙と public state の定義は、ゲーム側の Adapter が持ちます。 |
| compute budget を揃えた比較 | 検査部品のみ実装（`has_equal_budget`）。比較の実行は未実装（依存: #214） | 予算の単位と比較の実行は Benchmark の仕事です。 |
| Full Engine の Meta-selector 候補として利用する | 未実装（依存: #304 系の Full Engine、#205 の AI Pool） | 選択器の部品（`ResultSelector`）は実装済みです。 |

## インターフェース

| 名前 | 役割 |
| --- | --- |
| `RegretMatcher(n)` | 行動 n 個のレグレット・マッチング。`accumulate(utilities, weight)` で累積し、`current_strategy()` と `average_strategy()` を返します。 |
| `update_belief(prior, likelihood)` | 事前の信念を尤度でベイズ更新し、正規化した事後を返します。 |
| `ResultSelector(n, c)` | 候補 n 個の UCB1 型選択器。`select()` で候補を選び、`record(arm, result)` で結果（0 から 1）を記録します。 |
| `has_equal_budget(units)` | 候補ごとの計算量が全て同じなら真を返します。 |

実装は `tools/student_of_games/`、テストは `tests/student_of_games_test.cpp` です。CMake のターゲットは `kadoka_shogi_student_of_games` と `kadoka_student_of_games_test` です。

## 規則

- レグレット・マッチングは、正の累積レグレットに比例して行動を選びます。全てが非正なら一様に選びます。
- 平均戦略は、戦略の累積和を正規化して返します。じゃんけんの自己対戦では、平均戦略が各 1/3 に近づくことを検査します。
- `update_belief` は、全状態で尤度が 0 のとき（観測と信念が矛盾するとき）拒否します。
- `ResultSelector` は、未対局の候補を添字の小さい順に先に選びます。その後は平均結果と `c * sqrt(ln N / n)` の和で選びます。
- 対局結果は 0 から 1 の値で記録します（勝ち 1、引き分け 0.5、負け 0）。範囲外は拒否します。
- 不正な入力は例外で拒否し、状態は変えません。
- 計算は標準ライブラリだけを使い、乱数を使いません。同じ入力なら同じ結果になります。

## 未実装と依存先

- 完全情報側の AlphaZero 系との差分: 依存は #208（Strategy 契約の Game Adapter）と #214（ゲーム横断ベンチマーク）です。
- belief / public state を含む不完全情報の派生: 依存は #208 です。`update_belief` を使い、隠れ状態の列挙と public state の定義は Adapter 側で作ります。
- compute budget を揃えた比較の実行: 依存は #214 です。予算の単位（探索回数など）は Benchmark で決めます。
- Meta-selector 候補としての利用: 依存は Full Engine（#304 系）と AI Pool（#205 系）です。

## 仕様不足（#219）

次の点は Issue #219 の本文に定義がなく、推測で決めていません。依存先（#208、#214、Full Engine）の設計が出るまで保留します。

- 完全情報側の比較対象: AlphaZero 系のどの実装・どの設定を基準にするかが未指定です（#219）。
- 不完全情報の public state: 公開情報の切り出し方（どの観測を public とみなすか）が未指定です（#219）。`update_belief` は隠れた状態の尤度だけを扱います。
- 同一予算の単位: 探索回数、時間、ノード数のどれで揃えるかが未指定です（#219）。`has_equal_budget` は単位を持たず、呼び出し側が同じ単位の値を渡す前提です。
- Meta-selector の入出力: `ResultSelector` の候補と結果（0 から 1）を、Full Engine のどの値に対応させるかが未指定です（#219）。
- 別枝の部品: `origin/claude/ai-issue-219-nw27-1798002173` は、信念の更新と期待値を別の型（`Belief`）で実装しています（#219）。本枝の `update_belief` と役割が重なるため、取り込みは保留しました。どちらを正とするかを決める必要があります（#219）。

## 検査

`kadoka_student_of_games_test`（CTest 登録）で次を確かめます。

- 初期戦略が一様であり、正の後悔の行動へ寄ること。
- じゃんけんの自己対戦で、平均戦略が各 1/3 に近づくこと。
- 行動数 0、長さ違い、非有限の効用、負の重みを拒否し、拒否後に反復回数が変わらないこと。
- 信念の更新が尤度に比例して正規化されること。矛盾する観測と長さ違いを拒否すること。
- 結果による選択が、勝率の高い候補へ集まること。候補数 0、負の係数、範囲外の添字と結果を拒否すること。
- 同一予算の検査が、全て同じ時だけ真を返すこと。
