# 探索式（Formula Search）v1

- 目的: 探索の子選択式を型付きASTで表し、検証・有限値評価・正規形ハッシュ・初期集団の作成・変異・重複除去・固定局面のscreening・paired集計・Championの昇格とrollbackを、対局を実行しない純粋な部品として提供します。
- 状態: 一部実装（純粋関数・データ構造と試験は実装済み。エンジン接続・対局実行・学習は未実装）
- 最終確認日: 2026-12-25
- 親ページ: [設計書の目次](../README.md)
- 関連: Issue #433（本体）、#45（UCT/PUCT）、#237（Algorithm Discovery）、#428（目的別評価）、#217（Core履歴・合法手）、#498（Engine/SearchRequest/ParticipantRegistryへの接続）、[木探索戦略](../../tools/tree_strategy/include/kadoka/tree_strategy/tree_search_strategy.hpp)

## 要約

子選択式（PUCTなど）を固定せず、有限個の演算子・特徴量・定数だけからなる型付き木として表します。式は必ず検証を通してから使い、無効な値が出た時は基準のPUCTへ戻して失敗を記録します。式の候補は乱数・変異で作り、正規形で重複を除きます。候補の良さは固定局面のscreeningとpaired対局の集計で測り、昇格は holdout の証拠だけで判定します。対局の実行とエンジンへの接続は、runner と #498 の接続が入るまで行いません。

## 範囲と対象外

- 対象: 式の表現・検証・評価（`formula_spec`）、初期集団・変異・archive（`formula_generator`）、paired集計・holdout分離・Champion（`paired_league`・`champion_registry`）、successive halvingの計画と選抜（`screening`）。
- 対象外（未実装）: 対局の実行、Engine/SearchRequest/ParticipantRegistryへの接続、USI/AI Packageへの統合、学習、ablation、他AI向けexport。これらは「依存先」に書いた条件が揃うまで着手しません。

## 実装の現状

| 領域                        | 実装            | 試験                              | 関数・型の場所                                |
| ------------------------- | ------------- | ------------------------------- | -------------------------------------- |
| 型付きAST・保護演算・有限値評価・正規形ハッシュ | 実装済み          | `kadoka_formula_spec_test`      | `formula_spec.hpp`・`formula_spec.cpp`  |
| UCT/PUCTの参照式（同値試験の対象）     | 実装済み          | `kadoka_formula_spec_test`      | `make_uct_formula`・`make_puct_formula` |
| 式による子選択（無効時のPUCTへの戻し）     | 実装済み          | `kadoka_formula_spec_test`      | `FormulaStrategy`                      |
| 乱数生成・木の変異・系譜つきarchive     | 実装済み          | `kadoka_formula_generator_test` | `formula_generator.hpp`・`.cpp`         |
| 初期集団（UCT・PUCT・定数変異・乱数式）   | 実装済み（本作業で追加）  | `kadoka_formula_generator_test` | `build_initial_population`             |
| paired集計・holdout分離        | 実装済み          | `kadoka_formula_league_test`    | `paired_league.hpp`・`.cpp`             |
| Championの昇格・rollback      | 実装済み（閾値は仮、後述） | `kadoka_formula_league_test`    | `champion_registry.hpp`・`.cpp`         |
| successive halvingの計画・選抜  | 実装済み          | `kadoka_formula_screening_test` | `screening.hpp`・`.cpp`                 |
| 対局実行・エンジン接続・ablation      | 未実装           | なし                              | 下の「依存先」を参照                             |

CMakeの登録は `CMakeLists.txt` の `kadoka_shogi_formula_spec`・`kadoka_shogi_formula_league` に書いてあり、CTestで実行します。

## 式の表現（版1）

- 実数の演算: 定数・特徴量（Q・P・NParent・NChild）・Add・Sub・Mul・ProtectedDiv・Min・Max・Abs・Log1p・SafeSqrt・Clip・Conditional。真偽の演算: Less。
- 制限: 深さは `kMaxDepth`（8）以下、ノード数は `kMaxNodes`（32）以下、定数は絶対値 `kMaxConstantAbs` 以下です。ノード数の上限は、評価の実行時間を有界にするための上限でもあります（#433）。
- 保護演算: 分母の絶対値が `kDivisionEpsilon`（1.0e-12）未満なら結果を1.0とします。この規則は `kSemanticsVersion`（1）で版管理します（#433）。
- 無効値: 途中または結果が非有限（NaN・無限大）なら評価を無効にし、`FormulaStrategy` は基準のPUCTで選び `fallback_used` を記録します（#433）。
- 未訪問の子: 式の外の固定規則（`unvisited_first`）で扱います。式の中に未観測情報を入れません（#433）。
- 特徴量: Q（手番視点、未訪問は0）・P（事前確率）・NParent（子の訪問数の合計、最低1）・NChild（子の訪問回数）。分散や不確実性は、観測できる環境が揃うまで含めません（#433）。

## 生成・変異・重複除去

- `random_formula` は検証に通る式を最大 `kGenerationAttempts`（200）回まで作ります。試行回数は、無効な式を捨てる回数の上限として置いた値です（#433）。
- `mutate_candidate` は木の1ノードに変異を1つ加えます。定数の変化幅 `kConstantStep`（0.5）は、探索の係数の範囲に対して小さい値として置いた既定値です（#433）。変異の結果は必ず検証を通します。
- `build_initial_population` は、UCT・PUCT(c)・PUCT(c/2)・PUCT(2c)（2cが上限を超える時は作らない）の種と、乱数式 `random_count` 個（上限 `kMaxInitialRandom` = 1000）を作ります。係数の半分と2倍は、定数変異の固定規則として置いた値で、調整済みの値ではありません（#433）。
- `LineageArchive` は正規形の文字列で重複を除きます。ハッシュは速さのために使い、判定はハッシュに頼りません（#433）。系譜（seed・generator_version・親のハッシュ・変異の記録）は候補と一緒に保存します。

## 評価・選抜・昇格

- 固定局面のscreening: `plan_successive_halving` は候補数を `eta` で割りながら、1候補あたりのノード数を `eta` 倍にする段階を作ります。段階1（固定局面の短予算探索）は `is_promotion_evidence` が偽を返し、昇格の根拠にしません（#433）。
- paired集計: `summarize_paired` は1組（先後2局）の得点の平均と標準誤差から、呼び出し側が渡した臨界値 z で信頼区間を作ります。z の値は本モジュールでは決めません（#433）。
- holdout: 生成用・選抜用・最終評価用の集合を分けます。最終評価の対象は `final_evaluation_ids` で、選抜に使った相手・seed を除きます（#433）。
- 昇格: `ChampionRegistry::promote` は holdout 由来の証拠だけを受け付け、対局数と信頼区間の下限が `PromotionGate` を超えた時だけ昇格します。rollback は直前のChampionへ戻します（#433）。
- 失敗時: 証拠が足りない・holdout 由来でない場合は昇格せず、現在のChampionを維持します（#433）。

### 仕様不足（未決定）

- `PromotionGate` の既定値（`min_pairs` = 0、`min_ci_low` = 0.0）は仮の値です。実際の閾値は、Issueの記述どおり pilot で決めて評価前に固定する必要があります。未決定のため、既定値のまま本番の昇格に使うことを禁じます（#433）。
- 信頼水準（z）、改善幅、速度と安全性の制約、複数比較の補正方法は未決定です（#433）。
- screeningの `eta`・段階数・基準予算の既定値は、呼び出し側が決めます。本モジュールは既定値を持ちません（#433）。
- 実時間の計測（式の計算費用を含む）と nodes/sec の記録方法は未決定です（#433）。

## 依存先（main に無いもの）

次の項目は、本モジュールの純粋な部品に含めず、後続で接続します。仕様が読み取れない点は推測で実装しません。

1. Core の履歴・合法手・終局判定（#217）を使う探索要求の adapter。入力は局面・予算・seed・version、出力は着手・停止理由・固有 trace です。
2. Engine/SearchRequest/ParticipantRegistry への接続（#498）。Championは対局中に固定し、式の評価時間は予算に計上します。
3. 固定条件の paired 対局の実行。runner が未着のため、対局・学習は実行していません。
4. 探索の飢餓（未訪問手）の診断と、共通の未訪問手処理を明示した別実験（#433）。

## 失敗時・運用

- 式が無効: 基準のPUCTへ戻し、`fallback_used` を記録します。
- 範囲外の引数: `std::invalid_argument` を送出します。呼び出し側は値を直して再実行します。
- 再現: 乱数は呼び出し側が渡す `std::mt19937_64` だけを使い、同じ seed と入力なら同じ結果になります。
- ロールバック: `ChampionRegistry::rollback` で直前のChampionへ戻します。

## 検証

- 試験コマンド（CPU 0 に固定して低優先度で実行）: `taskset -c 0 nice -n 19 ctest -R 'kadoka_formula_' --output-on-failure`
- 正常系: UCT/PUCT参照式の評価一致、初期集団の先頭4件、重複のない正規形、同じ seed で同じ結果、paired集計の手計算一致、successive halvingの段階計画、Championの昇格とrollback。
- 異常系: 範囲外の定数・深さ・ノード数の拒否、NaN・無限大の係数の拒否、保護演算の境界、無効値の基準式への戻り、holdout 由来でない証拠の拒否、段階1を昇格根拠にしない判定。
- 完了条件（Issue #433 の実装順序）: 式の表現と同値試験は完了。数値安全性・決定論は完了。生成器・重複除去・系譜archiveは完了。screening・paired league・holdout管理は純粋部品として完了。Champion昇格・rollbackは完了。エンジン接続・ablation・exportは未完了。

## 関連資料

- 実装: `tools/formula_search/`、ヘッダは `tools/formula_search/include/kadoka/formula_search/`
- 試験: `tests/formula_spec_test.cpp`・`tests/formula_generator_test.cpp`・`tests/formula_league_test.cpp`・`tests/formula_screening_test.cpp`
- 木探索の基準: `tools/tree_strategy/`
