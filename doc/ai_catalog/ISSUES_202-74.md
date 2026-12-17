# Kadoka AI Issue カタログ（202〜74）

- 目的: この範囲の Issue が求める AI と基盤を、設計書と実装場所から追えるようにする。
- 状態: 作成中
- 最終確認日: 2026-12-17

## 要約

- 対象は 47 件（#202〜#74）です。分類は「強さ」5件、「強さ＋別の目的」5件、「強さ以外」18件、「基盤・ツール」19件、「判断不能」0件です。
- 実装場所を確認できたのは 25 件、確認できなかった（未実装または参照なし）のは 22 件です。
- #90〜#95 の文書系は対象文書の存在のみ確認し、日本語正本への移行の完了は未確認です。

## 見方

- 分類の意味:
  - 強さ: 本文が勝つこと・強さ（勝率、Elo、勝ち切り等）を直接の目的としています。
  - 強さ＋別の目的: 強さを目的に含みつつ、防御・専門性など別の目的も本文に明示されています。
  - 強さ以外: 強さに触れず、UI・文書・配布・安全対策など別の目的が中心です。
  - 基盤・ツール: 学習・データ・評価・CI・テストの共通部品や運用で、強さ自体は目的ではありません。
  - 判断不能: 本文から分類できないものです。
- 実装漏れチェックの意味:
  - [x] は、完了条件に対応する実装ファイルを確認できたものです。テストまで確認できたものは、その旨を併記します。
  - [ ] は、実装ファイルを確認できなかった、または未実装のものです。
  - 「テスト: なし」は、対応するテストを確認できなかったことを示します。
- 「未実装（コード参照なし）」は、`rg -l "#N\b" tools tests engine --glob '!doc/**'` と本文の主要語の検索で該当が見つからなかったことを示します。
- 本文に「目的」節がない Issue は「本文に記載なし」と書き、背景の引用を添えます。

______________________________________________________________________

### #202 番犬ヌーヌー: 特定定跡・局面領域へ特化するOpening Territory AIを設計する

- 分類: 強さ＋別の目的
- 目的（本文より）: 「特定の定跡・序盤形を「縄張り」として、その形から派生する局面を集中的に学習する専門AIとして設計・実装する。」
- 完了条件（本文より）:
  - `OpeningTerritory` の意味とI/Fを確定する
  - ROUTE / IN / NEAR / OUT の状態遷移を定義する
  - 相手の定跡逸脱時の継続/fallback境界を定義する
  - anchor-start学習方式を定義する
  - deviation miningをDataset Recipeへ含める
  - provenance schemaを定義する
  - specialist / familiarity / fallbackを交換可能にする
  - #74 OpeningProviderとの責務境界・再利用方法を文書化する
  - 通常学習baseline / OpeningProvider-only baselineとの比較方法を定義する
  - 将棋以外へ転用可能なゲーム非依存境界を維持する
  - `doc/ai/banken_nunu/` に日本語正本を作成する
  - 後続実装Issueへ分割する
- 設計書: 未作成（`doc/ai/banken_nunu/` は存在しません）。関連: [OPENING_PROVIDER_V1](../training/OPENING_PROVIDER_V1.md)
- 実装場所: 未実装（コード参照なし）。関連する既存部品: `tools/opening_provider/src/opening_provider.cpp`
- 実装漏れチェック:
  - [ ] OpeningTerritory の意味とI/F（未実装 / テスト: なし）
  - [ ] ROUTE / IN / NEAR / OUT の状態遷移（未実装 / テスト: なし）
  - [ ] 相手の定跡逸脱時の継続/fallback境界（未実装 / テスト: なし）
  - [ ] anchor-start学習方式（未実装 / テスト: なし）
  - [ ] deviation miningをDataset Recipeへ含める（未実装 / テスト: なし）
  - [ ] provenance schema（未実装 / テスト: なし）
  - [ ] specialist / familiarity / fallbackの交換可能化（未実装 / テスト: なし）
  - [ ] #74 OpeningProviderとの責務境界の文書化（未作成 / テスト: なし）
  - [ ] 通常学習baseline / OpeningProvider-only baselineとの比較方法（未実装 / テスト: なし）
  - [ ] ゲーム非依存境界の維持（未実装 / テスト: なし）
  - [ ] `doc/ai/banken_nunu/` の日本語正本（未作成）
  - [ ] 後続実装Issueへの分割（未確認）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/202

### #201 かたいやつ: 防御性能ベンチマークとChampion昇格Profileを定義する

- 分類: 強さ＋別の目的（危険手除外が主で、勝ち切り・Elo を含む。#428 の分類に合わせて補正）
- 目的（本文より）: 「かたいやつ」が勝率最大化だけで通常AI化することを防ぎ、防御特化AIとして改善しているかを評価する専用Profileを定義する。
- 完了条件（本文より）:
  - Katai evaluation profile schema
  - 指標算出
  - 固定benchmark setの形式
  - Champion/Candidate gate
  - regression report
  - league evaluationとの接続
  - doc
- 設計書: 未作成（`doc/ai/katai_yatsu/` は存在しません）。関連: [CHAMPION_GATE](../specifications/CHAMPION_GATE.md)
- 実装場所: 未実装（かたいやつ専用の評価Profileは見つかりません）。関連する汎用部品: `tools/kadoka_best/src/champion_gate.cpp`（`SafetyMetricRule` を含む）
- 実装漏れチェック:
  - [ ] Katai evaluation profile schema（未実装 / テスト: なし）
  - [ ] 指標算出（未実装 / テスト: なし）
  - [ ] 固定benchmark setの形式（未実装 / テスト: なし）
  - [x] Champion/Candidate gate（汎用実装のみ: `tools/kadoka_best/src/champion_gate.cpp` / テスト: `tests/champion_gate_test.cpp`。かたいやつ専用指標への接続は未確認）
  - [ ] regression report（未実装 / テスト: なし）
  - [ ] league evaluationとの接続（未確認 / テスト: なし）
  - [ ] doc（`doc/ai/katai_yatsu/` が未作成）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/201

### #200 かたいやつ: Full Engineを構成しUSI/AI Packageへ統合する

- 分類: 強さ＋別の目的（危険手除外が主で、勝ち切り・Elo を含む。#428 の分類に合わせて補正）
- 目的（本文より）: 「既存の各部品を接続し、公式AI「かたいやつ」として実際に対局できるFull Engineを構成する。」
- 完了条件（本文より）:
  - 1局通して対局可能
  - #15 evaluator接続
  - RiskSearchStrategy接続
  - Score Fusion接続
  - least-bad fallback
  - USI統合
  - AI Package化
  - league participant化
  - deterministic smoke test
  - doc
- 設計書: 未作成（`doc/ai/katai_yatsu/` は存在しません）。関連: [RISK_SEARCH_STRATEGY_V1](../training/RISK_SEARCH_STRATEGY_V1.md)、[SCORE_FUSION_V1](../training/SCORE_FUSION_V1.md)
- 実装場所: 未実装（Full Engine本体は見つかりません）。部品のみ: `tools/risk_search/src/risk_search_strategy.cpp`、`tools/score_fusion/src/score_fusion.cpp`、`tools/usi_engine/main.cpp`
- 実装漏れチェック:
  - [ ] 1局通して対局可能（未実装 / テスト: なし）
  - [ ] #15 evaluator接続（未実装 / テスト: なし）
  - [ ] RiskSearchStrategy接続（部品あり: `tools/risk_search/`。かたいやつへの接続は未確認 / テスト: `tests/risk_search_strategy_test.cpp`）
  - [ ] Score Fusion接続（部品あり: `tools/score_fusion/`。かたいやつへの接続は未確認 / テスト: `tests/score_fusion_test.cpp`）
  - [ ] least-bad fallback（未実装 / テスト: なし）
  - [ ] USI統合（未確認 / テスト: なし）
  - [ ] AI Package化（未確認 / テスト: なし）
  - [ ] league participant化（未確認 / テスト: なし）
  - [ ] deterministic smoke test（未実装 / テスト: なし）
  - [ ] doc（`doc/ai/katai_yatsu/` が未作成）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/200

### #199 かたいやつ: Badness / Risk / Collapse のScore Fusionを設計・実装する

- 分類: 強さ＋別の目的（危険手除外が主で、勝ち切り・Elo を含む。#428 の分類に合わせて補正）
- 目的（本文より）: 「BadMoveEvaluatorの複数出力を、かたいやつの最終的な「危険度」へ統合する交換可能なScore Fusionを実装する。」
- 完了条件（本文より）:
  - ScoreFusion I/F
  - weighted reference
  - catastrophe-first reference
  - confidence-aware behavior
  - missing optional headの仕様
  - deterministic tie handling
  - tests
  - doc
- 設計書: [SCORE_FUSION_V1](../training/SCORE_FUSION_V1.md)
- 実装場所: `tools/score_fusion/include/kadoka/score_fusion/score_fusion.hpp`、`tools/score_fusion/src/score_fusion.cpp`（`ScoreFusion`、`WeightedFusion`）
- 実装漏れチェック:
  - [x] ScoreFusion I/F（`score_fusion.hpp` / テスト: `tests/score_fusion_test.cpp`）
  - [x] weighted reference（`WeightedFusion` / テスト: `test_weighted_average_after_normalization`）
  - [ ] catastrophe-first reference（実装場所を確認できません / テスト: なし）
  - [x] confidence-aware behavior（`FusionInput.confidence` / テスト: `test_confidence_scales_weight`）
  - [x] missing optional headの仕様（欠損を除いて再正規化、使える成分がなければ nullopt / テスト: `test_missing_component_renormalized`、`test_no_usable_component_is_nullopt`）
  - [ ] deterministic tie handling（実装場所を確認できません / テスト: なし）
  - [x] tests（`tests/score_fusion_test.cpp`）
  - [x] doc（`doc/training/SCORE_FUSION_V1.md` が存在。内容との整合は未確認）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/199

### #198 かたいやつ: 学習BadMoveEvaluatorと悪手教師データ生成を実装する

- 分類: 強さ＋別の目的（危険手除外が主で、勝ち切り・Elo を含む。#428 の分類に合わせて補正）
- 目的（本文より）: 「ルールベース参照Evaluatorの次段として、悪手・危険手・崩壊手を学習して合法手ごとの badness / risk / collapse / confidence を返す学習型 BadMoveEvaluator を実装する。」
- 完了条件（本文より）:
  - #15 I/Fを実装する学習Evaluator
  - 教師target生成pipeline
  - blame/relabel/mistake collector接続
  - false negative hard mining
  - train/validation分離
  - model/checkpoint metadata
  - deterministic evaluation path
  - tests
  - doc/ai/katai_yatsu に学習仕様
- 設計書: 未作成（`doc/ai/katai_yatsu/` は存在しません）。関連: [BLAME_ASSIGNMENT_V1](../training/BLAME_ASSIGNMENT_V1.md)、[MISTAKE_COLLECTOR_V1](../training/MISTAKE_COLLECTOR_V1.md)、[RELABEL_BATCH_V1](../ai/RELABEL_BATCH_V1.md)
- 実装場所: 未実装（`badness` / `BadMove` を含む実装は見つかりません）。関連する基盤: `tools/blame/src/blame_assignment.cpp`、`tools/mistake_collector/src/mistake_collector.cpp`、`tools/relabeler/src/relabeler.cpp`
- 実装漏れチェック:
  - [ ] #15 I/Fを実装する学習Evaluator（未実装 / テスト: なし）
  - [ ] 教師target生成pipeline（未実装 / テスト: なし）
  - [ ] blame/relabel/mistake collector接続（基盤は存在。かたいやつ向け接続は未確認 / テスト: `tests/kadoka_blame_test.cpp`、`tests/kadoka_mistake_collector_test.cpp`、`tests/kadoka_relabeler_test.cpp`）
  - [ ] false negative hard mining（未実装 / テスト: なし）
  - [ ] train/validation分離（未確認 / テスト: なし）
  - [ ] model/checkpoint metadata（未確認 / テスト: なし）
  - [ ] deterministic evaluation path（未確認 / テスト: なし）
  - [ ] tests（未実装）
  - [ ] doc/ai/katai_yatsu に学習仕様（未作成）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/198

### #197 願いの大樹: TreeTrainingBaseModel / TunedTreeModel / Auto Tuning v1 を設計・実装する

- 分類: 強さ＋別の目的
- 目的（本文より）: 「Issue #12 の Tuned Tree 系公式モデル「願いの大樹」を、既存の Pure Tree v1 / Dataset Registry / Model Registry / Training Recipe の上に実装可能な単位へ分解する。」
- 完了条件（本文より）:
  - PureTreeModel の既存v1形式を壊さない
  - 空の TreeTrainingBaseModel から再現可能な自己対局学習ができる
  - source別統計を保持したまま異なるRecipeで同じ木を評価できる
  - UCT baseline と Tuned strategy を同条件比較できる
  - autotune がCandidateを生成し、評価ゲートで promote/reject できる
  - 願いの大樹の配布物から使用Dataset、Recipe、探索設定、optimizer、評価結果を追跡できる
  - Kadoka best ai とDataset Poolを共有しても各モデルのRecipeは独立する
- 実装順（本文の checkbox）:
  - TreeTrainingBaseModel の責務/APIを文書化
  - source別統計形式 v1
  - PureTreeModel → training base の更新器
  - UCT reference search
  - TunedTreeModel strategy interface
  - PUCT extension
  - search log → Dataset Registry連携
  - Candidate package生成
  - autotune optimizer interface + baseline
  - Champion/Candidate evaluator
  - 願いの大樹 metadata/package
  - Model Hub登録
- 設計書: [PURE_TREE_V1](../ai/tree/PURE_TREE_V1.md)（既存）。未作成: `doc/ai/tree/TREE_TRAINING_BASE_V1.md`、`TUNED_TREE_V1.md`、`NEGAI_NO_TAIJU_V1.md`、`TREE_SOURCE_STATS_V1.md`、`TREE_AUTOTUNE_V1.md`。関連: [AUTO_TUNING_STRATEGY_V1](../training/AUTO_TUNING_STRATEGY_V1.md)、[TREE_SEARCH_STRATEGY_V1](../training/TREE_SEARCH_STRATEGY_V1.md)
- 実装場所: 未実装（`TreeTrainingBaseModel` / `TunedTreeModel` / `negai_no_taiju` は見つかりません）。部品のみ: `tools/pure_tree/include/kadoka/tree/pure_tree.hpp`（`PureTree`）、`tools/tree_strategy/include/kadoka/tree_strategy/tree_search_strategy.hpp`（`UctStrategy`、`PuctStrategy`）、`tools/auto_tuning/include/kadoka/tuning/auto_tuning.hpp`（`RandomSearchStrategy`、`GridSearchStrategy`）
- 実装漏れチェック:
  - [x] PureTreeModel の既存v1形式（`PureTree` 実装あり / テスト: `tests/pure_tree_test.cpp`。形式を壊していないかは未確認）
  - [ ] 空の TreeTrainingBaseModel から再現可能な自己対局学習（未実装 / テスト: なし）
  - [ ] source別統計を保持したまま異なるRecipeで評価（未実装 / テスト: なし）
  - [ ] UCT baseline と Tuned strategy の同条件比較（UCT は部品あり。Tuned は未実装 / テスト: `tests/tree_search_strategy_test.cpp` は UCT 側のみ確認）
  - [ ] autotune がCandidateを生成し、評価ゲートで promote/reject（部品あり: `tools/auto_tuning/`。木との接続は未実装 / テスト: `tests/kadoka_auto_tuning_test.cpp`）
  - [ ] 配布物から使用Dataset・Recipe・探索設定・optimizer・評価結果を追跡（未実装 / テスト: なし）
  - [ ] Kadoka best ai とDataset Poolを共有しても各Recipeが独立（未実装 / テスト: なし）
  - [ ] 実装順: TreeTrainingBaseModel の責務/APIの文書化（未作成）
  - [ ] 実装順: source別統計形式 v1（未実装 / テスト: なし）
  - [ ] 実装順: PureTreeModel → training base の更新器（未実装 / テスト: なし）
  - [x] 実装順: UCT reference search（`UctStrategy` / テスト: `tests/tree_search_strategy_test.cpp`）
  - [ ] 実装順: TunedTreeModel strategy interface（未実装 / テスト: なし）
  - [x] 実装順: PUCT extension（`PuctStrategy` / テスト: `tests/tree_search_strategy_test.cpp`）
  - [ ] 実装順: search log → Dataset Registry連携（未実装 / テスト: なし）
  - [ ] 実装順: Candidate package生成（未実装 / テスト: なし）
  - [x] 実装順: autotune optimizer interface + baseline（`TuningStrategy`、`RandomSearchStrategy`、`GridSearchStrategy` / テスト: `tests/kadoka_auto_tuning_test.cpp`）
  - [ ] 実装順: Champion/Candidate evaluator（願いの大樹向けは未確認 / テスト: なし）
  - [ ] 実装順: 願いの大樹 metadata/package（未実装 / テスト: なし）
  - [ ] 実装順: Model Hub登録（未確認 / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/197

### #196 つめるやつ: 独立AIパッケージへの統合と通常対局検証

- 分類: 強さ
- 目的（本文より）: 「詰み・必至・寄せ専用評価を同一の攻撃目的の中で利用する独立プレイヤーを実装。かたいやつの防御評価は統合しない。」
- 完了条件（本文より）:
  - 日本語正本に設計・採否理由を記録する
  - 固定seedの通常対局、時間/ノード打切り、合法着手、独立した登録、USIまたは既存パッケージ境界での再現手順。先行の証明探索・評価器・測定仕様の完了後に着手する
  - 対象テストをCTest等に登録し再現手順を記録する
- 設計書: 未作成（`doc/ai/tsumeru_yatsu/` は存在しません）。関連: [ENGINE_RUNTIME](../specifications/ENGINE_RUNTIME.md)
- 実装場所: 未実装（コード参照なし）
- 実装漏れチェック:
  - [ ] 日本語正本に設計・採否理由（未作成）
  - [ ] 固定seedの通常対局・時間/ノード打切り・合法着手・独立登録（未実装 / テスト: なし）
  - [ ] 対象テストのCTest登録（未実装 / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/196

### #195 つめるやつ: 攻撃性能Metricsと対局ベンチマーク

- 分類: 基盤・ツール
- 目的（本文より）: 「詰み正答率・誤証明率・必至正答率・勝ち切り率・寄せ手数・探索ノード/時間・攻撃失敗率を定義。」
- 完了条件（本文より）:
  - 日本語正本に設計・採否理由を記録する
  - 固定SFEN集合、集計テスト、信頼区間、基準探索との比較、再現コマンド。合格閾値は初回測定後に決める
  - 対象テストをCTest等に登録し再現手順を記録する
- 設計書: 未作成（`doc/ai/tsumeru_yatsu/` は存在しません）。関連: [SAGE_STRENGTH_TARGET](../specifications/SAGE_STRENGTH_TARGET.md)
- 実装場所: 未実装（コード参照なし）
- 実装漏れチェック:
  - [ ] 日本語正本に設計・採否理由（未作成）
  - [ ] 固定SFEN集合・集計テスト・信頼区間・基準探索との比較（未実装 / テスト: なし）
  - [ ] 対象テストのCTest登録（未実装 / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/195

### #194 つめるやつ: 専用教師データと学習・失敗収集

- 分類: 基盤・ツール
- 目的（本文より）: 「詰み/必至証明、逃れを許す手、寄せの成功/失敗、攻撃準備を区別したラベルとDataset Recipeを設計。」
- 完了条件（本文より）:
  - 日本語正本に設計・採否理由を記録する
  - 正負unknownラベル、証明根拠、provenance、再現可能な分割、誤判定収集、専用recipeとテスト
  - 対象テストをCTest等に登録し再現手順を記録する
- 設計書: 未作成（`doc/ai/tsumeru_yatsu/` は存在しません）。関連: [DATASET_REGISTRY_V1](../training/DATASET_REGISTRY_V1.md)、[BLAME_ASSIGNMENT_V1](../training/BLAME_ASSIGNMENT_V1.md)、[MISTAKE_COLLECTOR_V1](../training/MISTAKE_COLLECTOR_V1.md)
- 実装場所: 未実装（つめるやつ専用のラベルは見つかりません）。再利用候補の基盤: `tools/dataset_registry/`、`tools/blame/src/blame_assignment.cpp`、`tools/mistake_collector/src/mistake_collector.cpp`
- 実装漏れチェック:
  - [ ] 日本語正本に設計・採否理由（未作成）
  - [ ] 正負unknownラベル・証明根拠・provenance・再現可能な分割・誤判定収集・専用recipe（未実装 / テスト: なし）
  - [ ] 対象テストのCTest登録（未実装 / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/194

### #193 つめるやつ: 寄せ専用評価器と着手選択I/F

- 分類: 強さ
- 目的（本文より）: 「候補手ごとに詰み/必至証明状態、相手玉の合法逃走先、受けの有効性、脅威の独立性、攻め駒の到達性、推定寄せ距離を評価する候補を比較。単純な王手回数や駒得を目的にしない。」
- 完了条件（本文より）:
  - 日本語正本に設計・採否理由を記録する
  - 証明済み勝ちを未証明の高得点より優先、王手の連発で逃がす例・駒捨て・非王手の寄せ・初期局面・同点・全候補unknownをテスト。評価器の重みは比較実験で決定
  - 対象テストをCTest等に登録し再現手順を記録する
- 設計書: 未作成（`doc/ai/tsumeru_yatsu/` は存在しません）。関連: [MOVE_SELECTOR_V1](../training/MOVE_SELECTOR_V1.md)
- 実装場所: 未実装（寄せ専用評価器は見つかりません）。既存の再利用候補: `tools/move_selector/src/move_selector.cpp`（適合時のみ再利用）
- 実装漏れチェック:
  - [ ] 日本語正本に設計・採否理由（未作成）
  - [ ] 証明済み勝ちの優先・王手連発の例・駒捨て・非王手の寄せ・初期局面・同点・全候補unknownのテスト（未実装 / テスト: なし）
  - [ ] 対象テストのCTest登録（未実装 / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/193

### #192 つめるやつ: 必至・詰めろ探索の定義と参照実装

- 分類: 強さ
- 目的（本文より）: 「王手以外の脅威を対象とする。詰めろの仮想手番と実際の合法遷移を区別し、必至の証明では相手の全合法応手（逆王手、自玉詰み、脅威駒捕獲、逃走、入玉等）を検査。」
- 完了条件（本文より）:
  - 日本語正本に設計・採否理由を記録する
  - 必至・詰めろだが受かる・反撃で負ける・非王手の正解・unknownのfixture、証明とヒューリスティックの分離
  - 対象テストをCTest等に登録し再現手順を記録する
- 設計書: 未作成（`doc/ai/tsumeru_yatsu/` は存在しません）。
- 実装場所: 未実装（コード参照なし）。関連（証明探索ではない）: `engine/src/impasse.cpp`（入玉宣言の判定）
- 実装漏れチェック:
  - [ ] 日本語正本に設計・採否理由（未作成）
  - [ ] 必至・詰めろのfixtureと証明とヒューリスティックの分離（未実装 / テスト: なし）
  - [ ] 対象テストのCTest登録（未実装 / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/192

### #191 つめるやつ: 詰み証明探索の参照実装とdf-pn比較

- 分類: 強さ
- 目的（本文より）: 「王手限定AND/OR探索を参照実装し、df-pnを比較候補とする。攻め側は存在、受け側は全合法応手。」
- 完了条件（本文より）:
  - 日本語正本に設計・採否理由を記録する
  - 既知の1/3/5手詰・不詰・予算切れ・循環・違法手のfixture、証明木の全応手再検証、ノード/時間比較
  - 対象テストをCTest等に登録し再現手順を記録する
- 設計書: 未作成（`doc/ai/tsumeru_yatsu/` は存在しません）。
- 実装場所: 未実装（詰み証明探索は見つかりません）。関連（証明探索ではない）: `engine/src/terminal.cpp`、`engine/src/legal.cpp`（合法手・終局判定）
- 実装漏れチェック:
  - [ ] 日本語正本に設計・採否理由（未作成）
  - [ ] 1/3/5手詰・不詰・予算切れ・循環・違法手のfixtureと証明木の再検証（未実装 / テスト: なし）
  - [ ] 対象テストのCTest登録（未実装 / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/191

### #190 つめるやつ: 独立した寄せ・必至・詰み特化AIの設計

- 分類: 強さ
- 目的（本文より）: 「公式AI「かたいやつ」(#15, #52–54, #70–72) と対になる独立AI「つめるやつ」を設計する。防御評価との加重合成や切替を目的とせず、相手の逃れを消し勝ちを確定する専用設計とする。」
- 完了条件（本文より）:
  - 日本語正本 `doc/ai/tsumeru_yatsu/` に目的、境界、探索・学習方針を記録する
  - 各子タスクの依存順・検証条件を整理する
  - 通常対局での専用AIとしての動作と再現可能な評価
- 設計書: 未作成（`doc/ai/tsumeru_yatsu/` は存在しません）。関連: [ENGINE_RUNTIME](../specifications/ENGINE_RUNTIME.md)、[SAGE_STRENGTH_TARGET](../specifications/SAGE_STRENGTH_TARGET.md)
- 実装場所: 未実装（コード参照なし）。比較対象として `tools/alpha_beta/`（詰み専用の証明探索ではない）が存在します。
- 実装漏れチェック:
  - [ ] `doc/ai/tsumeru_yatsu/` の目的・境界・探索/学習方針（未作成）
  - [ ] 子タスクの依存順・検証条件の整理（未作成 / テスト: なし）
  - [ ] 通常対局での専用AI動作と再現可能な評価（未実装 / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/190

### #169 実装をサブエージェントに任せる仕組みの追加と追跡

- 分類: 基盤・ツール
- 目的（本文より）: 「実装はサブエージェントが行う仕組みの追加と、その後の調整を追跡します。」
- 完了条件（本文より）:
  - 追加PRのCIが成功してマージされていること
  - クラウド環境の実機で、主担当の直接編集の拒否とサブエージェントの通過を確認すること（未実施）
- 設計書: 本文の参照先のみ。専用の設計書はありません。
- 実装場所: `.claude/agents/implementer.md`、`.claude/agents/implementer-sonnet.md`、`.claude/agents/implementer-opus.md`、`.claude/hooks/delegate_impl.py`
- 実装漏れチェック:
  - [x] 実装サブエージェント定義（`.claude/agents/implementer*.md`）
  - [x] 拒否フック（`.claude/hooks/delegate_impl.py`。テスト: `.claude/hooks/test_cloud_hooks.py` は別対象のため未確認）
  - [ ] 追加PRのCI成功とマージ（未確認）
  - [ ] クラウド実機での直接編集拒否・サブエージェント通過の確認（本文で未実施）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/169

### #152 全配布バイナリと成果物にコード署名・Artifact Attestationを導入する

- 分類: 強さ以外
- 目的（本文より）: 「Kadoka製ソフトウェアの配布バイナリだけでなく、配布する成果物そのものの真正性を検証可能にする。」
- 完了条件（本文より）:
  - このリポジトリが生成・公開する成果物の種類を列挙した
  - 各成果物に適した署名/attestation方式を実装した
  - 最終成果物自体のSHA-256と真正性検証が可能
  - CIで署名・attestationの検証が成功する
  - 鍵・証明書の秘密情報がリポジトリに存在しない
  - ユーザー向けの検証手順が文書化されている
  - 現行の公開成果物についても対応状況を確認した
- 共通方針・OS別の確認項目（本文の checkbox）:
  - 成果物（ZIP / TAR.GZ / wheel / installer / APK / container image 等）そのものを署名またはattestation対象にする
  - SHA-256 checksumを生成する
  - GitHub Actions の成果物は OIDC による keyless な署名または Artifact Attestation を使う
  - 秘密鍵・PFX・keystore をリポジトリへコミットしない
  - CIで署名/attestation検証を行い、検証不能な配布物はreleaseしない
  - README / Release notes に検証方法を記載する
  - Windows: Authenticode 署名、RFC 3161 timestamp、CI での検証、Publisher Unknown にならない経路、自己署名のみを最終解としない
  - macOS: Developer ID codesign、notarization、Gatekeeper 検証
  - Linux / archive: Sigstore/cosign 等の署名またはattestation、archive 自体の署名、SHA256SUMS の検証可能化
  - Android: release signing key の使用、APK/AAB の署名検証、keystore の秘密管理、Play App Signing 等の利用
  - Package / Container: native provenance/signing、container image の digest 固定と署名、SBOM/provenance の対応検証
  - 既存成果物: 最新版の調査、未署名成果物の再署名・再公開、再現不能な古い成果物の「未署名・検証不可」の明示、release pipeline での署名必須gate化
- 設計書: 未作成（署名・配布の設計書は見つかりません）。
- 実装場所: 未実装（コード参照なし）。`.github/workflows/` の5ファイル（`ci.yml`、`cpp-safety.yml`、`pr-metadata.yml`、`release-e2e.yml`、`windows-build.yml`）に attest / cosign / sigstore / codesign / signtool の記述はありません。
- 実装漏れチェック:
  - [ ] 完了条件・共通方針・OS別の確認項目（上記すべて / テスト: なし）
  - [ ] 既存成果物の調査と再署名（未確認 / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/152

### #151 Python証明書インシデント対応として pip / certifi / uv / sigstore を更新する

- 分類: 強さ以外
- 目的（本文より）: 「Python周辺の証明書信頼ストアに関するセキュリティ対応として、現行のPython実行環境・開発環境を更新する。」
- 完了条件（本文より）:
  - 利用する全Python環境でpip更新済み
  - certifi更新済み
  - 既存インストールの実CA bundle / trust storeを確認済み
  - 問題対象の証明書チェーンが実利用環境で信頼されないことを確認済み
  - uv使用箇所は更新済み、または未使用確認済み
  - sigstore使用箇所は更新済み、または未使用確認済み
  - CI / build / distributionにも反映済み
  - テストを実行し、更新による回帰がない
- 必須対応（本文の checkbox）:
  - `pip >= 26.2.2` へ更新する
  - `certifi >= 2026.10.19` へ更新する
  - 既存venv・開発環境・配布用Python環境で古いpip・certifiが残っていないか確認する
  - CI / GitHub Actions / build script / bootstrap script の古い固定を確認する
  - requirements / pyproject / lock file / constraints の古い固定を更新する
  - uv `>= 0.13.4`、sigstore `>= 4.5.1` へ更新する（使用時）
- 設計書: 未作成（対応記録の文書は見つかりません）。
- 実装場所: 未実装（コード参照なし）。リポジトリ内の requirements / pyproject / lock 等に pip・certifi・uv・sigstore の固定はありません（`rg` で確認）。
- 実装漏れチェック:
  - [ ] 利用する全Python環境でpip更新済み（未確認 / テスト: なし）
  - [ ] certifi更新済み（未確認 / テスト: なし）
  - [ ] 既存インストールの実CA bundle / trust store確認（未確認 / テスト: なし）
  - [ ] 問題対象の証明書チェーンが信頼されないことの確認（未確認 / テスト: なし）
  - [ ] uv使用箇所の更新または未使用確認（未確認 / テスト: なし）
  - [ ] sigstore使用箇所の更新または未使用確認（未確認 / テスト: なし）
  - [ ] CI / build / distributionへの反映（未確認 / テスト: なし）
  - [ ] テストの実行と回帰なし確認（未確認 / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/151

### #149 滞留しているPull Requestを最優先で処理し、PRバックログを解消する

- 分類: 基盤・ツール
- 目的（本文より）: 本文に「目的」節はありません。背景として「PRが積み上がった状態で新しい実装を増やし続けると、依存関係・マージ順の把握が困難になる」とあります。
- 完了条件（本文より）:
  - マージ可能なPRが放置されていない
  - 競合しているPRは競合解消済み、または明確なblockerが記録されている
  - 不要・重複・陳腐化したPRは理由付きでcloseされている
  - openのまま残るPRには、残っている理由と次のアクションが明記されている
  - mainへ取り込んだPRはCI/テストが成功している
  - PRバックログが全件状態管理された状態になっている
- 設計書: [PR_BACKLOG_DECISIONS](../development/PR_BACKLOG_DECISIONS.md)、[PR_WORKFLOW](../development/PR_WORKFLOW.md)
- 実装場所: 未実装（コード参照なし。運用Issueのため、コードの対象外です）
- 実装漏れチェック:
  - [ ] マージ可能なPRの放置解消（運用。未確認 / テスト: なし）
  - [ ] 競合PRの解消またはblocker記録（運用。未確認 / テスト: なし）
  - [ ] 不要・重複PRの理由付きclose（運用。未確認 / テスト: なし）
  - [ ] openのPRの残存理由と次のアクション（運用。未確認 / テスト: なし）
  - [ ] mainへ取り込んだPRのCI/テスト成功（運用。未確認 / テスト: なし）
  - [ ] PRバックログの全件状態管理（運用。未確認 / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/149

### #147 将棋AIの積み上げPRを依存順にレビュー・統合する

- 分類: 基盤・ツール
- 目的（本文より）: 本文に「目的」節はありません。問題として「実装済みの変更がmainに取り込まれず、さらに後続PRが積み重なっている」とあります。
- 完了条件（本文より）:
  - 当初の20件すべてについて、統合・クローズ・要修正・依存待ちの判断と根拠が記録されている
  - マージ可能なものを放置せず処理し、依存待ち・修正待ちを理由に無期限放置しない
  - mainのCIが確認され、新規機能を優先してPR滞留を増やす状態が解消されている
- P1でやること（本文の checkbox）:
  - 20件の全PRを「マージ可能 / 修正要 / 依存PR待ち / 不要・重複」に分類する
  - 各PRのbase/head、依存関係、差分、CI、レビュー状況、コンフリクトを確認する
  - mainを対象とするPRから優先的にレビューする
  - テスト・仕様・安全性を満たすPRは順次マージし、問題のあるPRは修正点を明示する
  - 同じ機能の重複実装、古いhead、不要になった依存ブランチを整理する
  - マージ後にmainのCIと主要テストを確認する
  - 新規PRを増やす前に既存PRの処理を優先し、残件と理由を記録する
- 設計書: [PR_WORKFLOW](../development/PR_WORKFLOW.md)、[PR_BACKLOG_DECISIONS](../development/PR_BACKLOG_DECISIONS.md)
- 実装場所: 未実装（コード参照なし。運用Issueのため、コードの対象外です）
- 実装漏れチェック:
  - [ ] 全PRの分類と根拠の記録（運用。未確認 / テスト: なし）
  - [ ] base/head・依存・CI・コンフリクトの確認（運用。未確認 / テスト: なし）
  - [ ] mainを対象とするPRの優先レビュー（運用。未確認 / テスト: なし）
  - [ ] 順次マージまたは修正点・クローズの明示（運用。未確認 / テスト: なし）
  - [ ] 重複実装・古いhead・不要な依存ブランチの整理（運用。未確認 / テスト: なし）
  - [ ] マージ後のmainのCIと主要テスト確認（運用。未確認 / テスト: なし）
  - [ ] 既存PR優先と残件の記録（運用。未確認 / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/147

### #109 AI Tools: 学習データフォルダ再帰Importを実装する

- 分類: 基盤・ツール
- 目的（本文より）: 「ユーザーが学習データの親フォルダを1つ選択するだけで、配下に分かれて保存された複数対局データをまとめてAI Toolsへimportできるようにする。」
- 完了条件（本文より）:
  - recursive importer
  - Core schema autodetect
  - multi-game import
  - partial failure handling
  - summary
  - provenance
  - tests
- 設計書: [RECURSIVE_TRAINING_IMPORT_V1](../training/RECURSIVE_TRAINING_IMPORT_V1.md)、[TRAINING_PARSER_V1](../training/TRAINING_PARSER_V1.md)
- 実装場所: `tools/training_parser/include/kadoka/training/recursive_importer.hpp`、`tools/training_parser/src/recursive_importer.cpp`（`RecursiveTrainingImporter`、`ImportSummary`）。Core 形式: `tools/training_parser/src/core_history_parser.cpp`
- 実装漏れチェック:
  - [x] recursive importer（`recursive_importer.hpp` / テスト: `tests/recursive_training_importer_test.cpp`）
  - [ ] Core schema autodetect（`CoreHistoryParser` は存在。自動判定の実装は未確認 / テスト: 要確認）
  - [x] multi-game import（`recursive_importer.cpp`。テスト: `tests/recursive_training_importer_test.cpp`）
  - [x] partial failure handling（warning・skipped・duplicate game_id の診断あり / テスト: `tests/recursive_training_importer_test.cpp`）
  - [x] summary（`ImportSummary` / テスト: `tests/recursive_training_importer_test.cpp`）
  - [x] provenance（`SourceProvenance`（`tools/training_parser/include/kadoka/training/parser.hpp`））
  - [x] tests（`tests/recursive_training_importer_test.cpp`。大容量フィクスチャの生成を含む）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/109

### #105 人手による1.0.0リリース確認手順を日本語で文書化する

- 分類: 強さ以外
- 目的（本文より）: 「自動テストだけでは確認しきれない操作感・表示・実用性を、リリース前にユーザー本人が再現可能な手順で確認できるようにする。」
- 完了条件（本文より）:
  - release manual checklist
  - step-by-step手順
  - expected result
  - evidence保存方法
  - sign-off欄
- 必須確認項目（本文より）: 人間が1局指す、AIと1局以上対戦する、違法手表示/再操作、時間表示、学習データ出力、UIからモデルを作る、作ったモデルを対局に参加させる、AI同士の仮対戦、出力BoardState/GameAuxの確認、UIの主要導線、エラー時の表示
- 設計書: [1.0.0-manual-checklist](../release/1.0.0-manual-checklist.md)、[1.0.0](../release/1.0.0.md)
- 実装場所: `doc/release/1.0.0-manual-checklist.md`（文書）
- 実装漏れチェック:
  - [x] release manual checklist（`doc/release/1.0.0-manual-checklist.md`）
  - [x] step-by-step手順・expected result（文書内に「期待結果」の記載あり）
  - [x] evidence保存方法（文書内に「証跡」の記載あり）
  - [x] sign-off欄（文書内に sign-off の記載あり）
  - [ ] 必須確認項目11件の網羅（未確認）
- ビルド成果物テスト原則: 本文の原則（配布候補artifactでの確認）は文書に反映されているかを未確認です。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/105

### #104 1.0.0 リリース前自動E2E Test Suiteを実装する

- 分類: 基盤・ツール
- 目的（本文より）: 「通常CIより広く・重い1.0.0リリース用自動テストを定義し、release candidateごとに実行する。」
- 完了条件（本文より）:
  - release workflow
  - full E2E suite
  - report
  - release blocker判定
- 実装範囲（本文の一覧）: clean install/build、人間対局基本フロー、複数AI対局、学習データ出力、実Training test、ユーザーモデル作成、作成モデルのload/play、複数局の仮対戦、GameHistory整合性、UI Analyzer full profile、Model Hub/package基本フロー、crash/error recovery、test report artifact
- 設計書: [RELEASE_E2E](../release/RELEASE_E2E.md)、[RELEASE_E2E_RUNBOOK](../release/RELEASE_E2E_RUNBOOK.md)
- 実装場所: `tools/release_e2e/run_release_e2e.sh`（報告 result.json・release blocker 判定）、`.github/workflows/release-e2e.yml`
- 実装漏れチェック:
  - [x] release workflow（`.github/workflows/release-e2e.yml`）
  - [ ] full E2E suite（実装範囲13項目の網羅は未確認。UI Analyzer は未実装 / テスト: 要確認）
  - [x] report（`run_release_e2e.sh` が result.json を書く）
  - [x] release blocker判定（`run_release_e2e.sh` の blockers・終了コード 1）
  - [ ] 実装範囲の個別項目（clean install、複数AI対局、GameHistory整合性、crash/error recovery 等。未確認 / テスト: 要確認）
- ビルド成果物テスト原則: 配布候補artifactでの実行（`run_release_e2e.sh` は stage-dir を入力にする）を確認。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/104

### #103 UI Analyzer v1を実装し主要画面を通常CIで検査する

- 分類: 基盤・ツール
- 目的（本文より）: 「UIの分かりにくさ・レイアウト破綻・必須操作欠落を機械的に検出するUI Analyzerを実装する。」
- 完了条件（本文より）:
  - analyzer CLI
  - machine-readable report
  - CI job
  - major screen fixtures
  - obvious layout/control regressionでfail
- 設計書: [UI_ANALYZER_V1](../ui/UI_ANALYZER_V1.md)
- 実装場所: 未実装（UI Analyzer のコードは見つかりません。`tools/ui_server/serve.py` は UI の配信用で、Analyzer ではありません）
- 実装漏れチェック:
  - [ ] analyzer CLI（未実装 / テスト: なし）
  - [ ] machine-readable report（未実装 / テスト: なし）
  - [ ] CI job（未実装 / テスト: なし）
  - [ ] major screen fixtures（未実装 / テスト: なし）
  - [ ] layout/control regressionでfail（未実装 / テスト: なし）
- ビルド成果物テスト原則: 本文の原則の対応は未実装です。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/103

### #102 Player JSON / GameHistory JSONL 入出力回帰テストを通常CIへ追加する

- 分類: 基盤・ツール
- 目的（本文より）: 「学習・評価の基盤となるJSON/JSONL互換性を通常CIで常時検証する。」
- 完了条件（本文より）:
  - fixture固定
  - round-trip CI
  - compatibility regression CI
- 設計書: [WIRE_COMPATIBILITY_FIXTURES](../specifications/WIRE_COMPATIBILITY_FIXTURES.md)、[PLAYER_JSON_AND_GAME_HISTORY](../specifications/PLAYER_JSON_AND_GAME_HISTORY.md)
- 実装場所: `tools/wire_compat/main.cpp`、`tests/fixtures/wire_v1/`（player_observation.json、board_state.jsonl、game_aux.jsonl 等）、`.github/workflows/ci.yml`（wire_compat を実行）
- 実装漏れチェック:
  - [x] fixture固定（`tests/fixtures/wire_v1/`）
  - [x] round-trip CI（`tools/wire_compat/main.cpp` を `ci.yml` で実行）
  - [x] compatibility regression CI（`ci.yml` の wire_compat / 未対応版 fixture を含む）
- ビルド成果物テスト原則: 本文の原則のうち、配布成果物での検証は未確認です。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/102

### #101 ユーザーモデル作成→登録→AI対戦 E2E Smoke Testを追加する

- 分類: 基盤・ツール
- 目的（本文より）: 「「ユーザーがモデルを作成し、そのモデルが実際に将棋をプレイできる」ことを通常CIで軽量確認する。」
- 完了条件（本文より）:
  - create
  - register
  - load
  - play
  - history output
  - CI green
- 設計書: [USER_MODEL_E2E_V1](../model_hub/USER_MODEL_E2E_V1.md)
- 実装場所: `tools/user_model_e2e/main.cpp`、`tools/user_model_e2e/src/pipeline.cpp`、`tools/user_model_e2e/src/linear_model_engine.cpp`（`load_registered_engine`、`PlayerAction`、history 出力を含む）。`.github/workflows/ci.yml` で `user_model_e2e` を実行
- 実装漏れチェック:
  - [x] create（`pipeline.cpp` の created 処理）
  - [ ] register（`tools/model_registry/` への登録処理は本ファイルでは未確認 / テスト: 要確認）
  - [x] load（`load_registered_engine`）
  - [x] play（`PlayerAction` を返す経路）
  - [x] history output（history 出力の参照あり）
  - [ ] CI green（CI 実行結果は未確認）
- ビルド成果物テスト原則: 本文の原則の対応は未確認です。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/101

### #100 軽量Training Smoke Testを通常CIへ追加する

- 分類: 基盤・ツール
- 目的（本文より）: 「学習コードが「import/buildは通るが実際には1stepも学習できない」状態を防ぐため、CI Runner上で完走する小規模Training Smoke Testを毎回実行する。」
- 完了条件（本文より）:
  - CI上でtiny training完走
  - checkpoint再読込
  - inference成功
  - failure時artifact/log取得
- 設計書: [REFERENCE_TRAINER_V1](../training/REFERENCE_TRAINER_V1.md)、[CHECKPOINT_MANAGER_V1](../training/CHECKPOINT_MANAGER_V1.md)
- 実装場所: `tools/reference_trainer/smoke/main.cpp`、`.github/workflows/ci.yml`（training_smoke を実行）
- 実装漏れチェック:
  - [x] CI上でtiny training完走（`ci.yml` に training_smoke あり）
  - [ ] checkpoint再読込（`smoke/main.cpp` 内の確認は未確認 / テスト: 要確認）
  - [ ] inference成功（未確認 / テスト: 要確認）
  - [ ] failure時artifact/log取得（未確認）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/100

### #99 学習・評価UI: 学習用出力生成とAI仮対戦を実行できる画面を実装する

- 分類: 強さ以外
- 目的（本文より）: 「ユーザーが学習データ生成とAI同士の仮対戦 / 評価対戦をUIから実行できるようにする。」
- 完了条件（本文より）:
  - 仮対戦実行
  - 履歴出力
  - 結果確認
  - UI tests
  - UI Analyzer対象化
- 設計書: [UI_ANALYZER_V1](../ui/UI_ANALYZER_V1.md)、[HEADLESS_MATCH_RUNTIME](../specifications/HEADLESS_MATCH_RUNTIME.md)
- 実装場所: 未実装（学習・評価UIのコードは見つかりません）。関連: `tools/usi_match/`（非UIの対局実行）
- 実装漏れチェック:
  - [ ] 仮対戦実行（UI未実装 / テスト: なし）
  - [ ] 履歴出力（UI未実装 / テスト: なし）
  - [ ] 結果確認（UI未実装 / テスト: なし）
  - [ ] UI tests（未実装 / テスト: なし）
  - [ ] UI Analyzer対象化（未実装）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/99

### #98 AI作成UI: データ選択からモデル生成までの基本フローを実装する

- 分類: 強さ以外
- 目的（本文より）: 「ユーザーが内部Pipeline詳細を理解していなくても、基本設定から学習済みモデルを作成できるUIを実装する。」
- 完了条件（本文より）:
  - フォルダ選択import
  - 基本フローでモデル作成可能
  - 推奨プリセットあり
  - 失敗理由表示
  - 作成モデルをModel Registryへ登録
  - UI tests
  - UI Analyzer対象化
- 設計書: [PRESET_CONTRACT_V1](../ai/PRESET_CONTRACT_V1.md)、[MODEL_REGISTRY_V1](../model_hub/MODEL_REGISTRY_V1.md)
- 実装場所: 未実装（AI作成UIのコードは見つかりません）。関連の取り込み処理: `tools/training_parser/src/recursive_importer.cpp`（#109）、`tools/preset_checkpoint/`、`tools/model_registry/`
- 実装漏れチェック:
  - [ ] フォルダ選択import（UI未実装 / テスト: なし）
  - [ ] 基本フローでモデル作成（UI未実装 / テスト: なし）
  - [ ] 推奨プリセット（未確認 / テスト: なし）
  - [ ] 失敗理由表示（UI未実装 / テスト: なし）
  - [ ] Model Registryへ登録（未確認 / テスト: なし）
  - [ ] UI tests（未実装）
  - [ ] UI Analyzer対象化（未実装）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/98

### #97 Game UI: 人間が将棋を1局完了できる基本対局画面を実装する

- 分類: 強さ以外
- 目的（本文より）: 「1.0.0で、人間が通常の将棋ソフトとして1局を開始・操作・終了できる基本Game UIを実装する。」
- 完了条件（本文より）:
  - 人間が1局完了可能
  - 主要状態が視認可能
  - UI tests
  - UI Analyzer対象化
- 実装範囲（本文の一覧）: 盤面表示、持ち駒表示、手番表示、時間情報、駒操作、成り選択、投了、違法手表示、終局結果表示、新規対局/再対局
- 設計書: [ENGINE_RUNTIME](../specifications/ENGINE_RUNTIME.md)、[LEGAL_MOVE_GENERATION](../specifications/LEGAL_MOVE_GENERATION.md)
- 実装場所: 未実装（Game UI のコードは見つかりません）。ゲームロジックは `engine/src/legal.cpp`、`engine/src/position.cpp` にあります。
- 実装漏れチェック:
  - [ ] 人間が1局完了可能（UI未実装 / テスト: なし）
  - [ ] 主要状態が視認可能（UI未実装 / テスト: なし）
  - [ ] UI tests（未実装）
  - [ ] UI Analyzer対象化（未実装）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/97

### #96 リリース到達条件を日本語正本として定義する

- 分類: 強さ以外
- 目的（本文より）: 「Kadoka Shougi AI 1.0.0 の完成条件を日本語正本のリリース仕様として固定する。」
- 完了条件（本文より）:
  - 日本語正本の1.0.0 criteria
  - Issue対応表
  - test対応表
  - release blocker判定方法
- 設計書: [1.0.0](../release/1.0.0.md)
- 実装場所: `doc/release/1.0.0.md`（文書。`#番号` の記載は11行あり）
- 実装漏れチェック:
  - [x] 日本語正本の1.0.0 criteria（`doc/release/1.0.0.md`）
  - [ ] Issue対応表（対応表の形式は未確認）
  - [ ] test対応表（未確認 / テスト: なし）
  - [ ] release blocker判定方法（未確認。`tools/release_e2e/run_release_e2e.sh` に判定あり）
- ビルド成果物テスト原則: 本文の原則は文書に反映されているかを未確認です。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/96

### #95 doc内README・索引・図表説明を日本語正本へ移行する

- 分類: 強さ以外
- 目的（本文より）: 「本文以外に残る英語のREADME、索引、図表説明、ディレクトリ案内を日本語正本へ移行し、doc全体で言語方針を統一する。」
- 完了条件（本文より）:
  - README/索引の日本語化
  - 図表説明の日本語化
  - doc navigation整合
  - dead linkなし
- 設計書: [README](../README.md)（目次）
- 実装場所: `doc/README.md`、`doc/diagrams/`（文書。対象の存在のみ確認。日本語化の完了は未確認）
- 実装漏れチェック:
  - [ ] README/索引の日本語化（未確認 / テスト: なし）
  - [ ] 図表説明の日本語化（未確認 / テスト: なし）
  - [ ] doc navigation整合（未確認。`tools/check_links.py` で検査）
  - [ ] dead linkなし（`python3 tools/check_links.py` で確認）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/95

### #94 Model Hub・AI Package・Security文書を日本語正本へ移行する

- 分類: 強さ以外
- 目的（本文より）: 「Model Hub、AI Package、AI Runner、Security関連の既存文書を日本語正本へ移行する。」
- 完了条件（本文より）:
  - 対象文書の日本語化
  - Core / Model Hub / Runner責務境界の整合確認
  - Security Profile / trust / permission用語統一
  - リンク切れなし
- 設計書: [MODEL_REGISTRY_V1](../model_hub/MODEL_REGISTRY_V1.md)、[AI_PACKAGE_SANDBOX_BACKEND](../specifications/AI_PACKAGE_SANDBOX_BACKEND.md)、[MODEL_HUB_SECURITY_PROFILE](../specifications/MODEL_HUB_SECURITY_PROFILE.md)、[MODEL_HUB_TRUST_STORE](../specifications/MODEL_HUB_TRUST_STORE.md)
- 実装場所: `doc/model_hub/`、`doc/specifications/`（`AI_PACKAGE_*`、`MODEL_HUB_*`、`ENGINE_INSTALLER_V1.md` 等）。`doc/security/` は存在しません。
- 実装漏れチェック:
  - [ ] 対象文書の日本語化（未確認 / テスト: なし）
  - [ ] 責務境界の整合確認（未確認 / テスト: なし）
  - [ ] 用語統一（未確認 / テスト: なし）
  - [ ] リンク切れなし（`python3 tools/check_links.py` で確認）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/94

### #93 AIモデル・各AIファミリー文書を日本語正本へ移行する

- 分類: 強さ以外
- 目的（本文より）: 「各AIファミリーおよびモデル構成に関する既存文書を日本語正本へ移行する。」
- 完了条件（本文より）:
  - 対象文書の日本語化
  - AIごとの役割・学習方針とIssue整合
  - 最新Player API方針と整合
  - リンク切れなし
- 設計書: [PURE_TREE_V1](../ai/tree/PURE_TREE_V1.md)、[ALPHA_BETA_SEARCH_V1](../ai/tree/ALPHA_BETA_SEARCH_V1.md)、[PATH_HISTORY_V1](../ai/mine_learning/PATH_HISTORY_V1.md)、[CONFIDENCE_SCORER_V1](../ai/CONFIDENCE_SCORER_V1.md)
- 実装場所: `doc/ai/`（`tree/`、`mine_learning/`、`integration/` 等）。対象の存在のみ確認。`doc/ai/katai_yatsu/`、`doc/ai/tsumeru_yatsu/`、`doc/ai/banken_nunu/` は未作成です。
- 実装漏れチェック:
  - [ ] 対象文書の日本語化（未確認 / テスト: なし）
  - [ ] AIごとの役割・学習方針とIssue整合（未確認 / テスト: なし）
  - [ ] 最新Player API方針との整合（未確認 / テスト: なし）
  - [ ] リンク切れなし（`python3 tools/check_links.py` で確認）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/93

### #92 学習・Dataset・AI作成ツールドキュメントを日本語正本へ移行する

- 分類: 強さ以外
- 目的（本文より）: 「学習基盤、Dataset Pool、AI作成ツールに関する既存ドキュメントを日本語正本へ移行する。」
- 完了条件（本文より）:
  - 対象文書の日本語化
  - 用語統一
  - GameHistory/Data系仕様との整合確認
  - リンク切れなし
- 設計書: [DATASET_REGISTRY_V1](../training/DATASET_REGISTRY_V1.md)、[TRAINING_RECIPE_V1](../training/TRAINING_RECIPE_V1.md)、[TRAINER_V1](../training/TRAINER_V1.md)
- 実装場所: `doc/training/`、`doc/ai/`（学習・Dataset関連）。対象の存在のみ確認。
- 実装漏れチェック:
  - [ ] 対象文書の日本語化（未確認 / テスト: なし）
  - [ ] 用語統一（未確認 / テスト: なし）
  - [ ] GameHistory/Data系仕様との整合確認（未確認 / テスト: なし）
  - [ ] リンク切れなし（`python3 tools/check_links.py` で確認）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/92

### #91 開発・Codex向けドキュメントを日本語正本へ移行する

- 分類: 強さ以外
- 目的（本文より）: 「開発者向け・Codex向けの既存ドキュメントを日本語正本へ移行する。」
- 完了条件（本文より）:
  - 対象文書の日本語化
  - 日本語正本表記
  - リンク切れなし
  - 開発手順の内容整合確認
- 設計書: [CODEX_WORKFLOW](../development/CODEX_WORKFLOW.md)、[DELIVERY_WORKFLOW](../development/DELIVERY_WORKFLOW.md)、[coding-guidelines.ja](../development/coding-guidelines.ja.md)
- 実装場所: `doc/development/`（文書）。`AI_CONTEXT.md` はリポジトリ直下にあります（`/home/user/Kadoka-shougi-ai/AI_CONTEXT.md`）。
- 実装漏れチェック:
  - [ ] 対象文書の日本語化（未確認 / テスト: なし）
  - [ ] 日本語正本表記（未確認 / テスト: なし）
  - [ ] リンク切れなし（`python3 tools/check_links.py` で確認）
  - [ ] 開発手順の内容整合確認（未確認）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/91

### #90 主要設計・仕様ドキュメントを日本語正本へ移行する

- 分類: 強さ以外
- 目的（本文より）: 「現在英語中心になっている主要設計・仕様書を、日本語で読める正本へ移行する。」
- 完了条件（本文より）:
  - 上記主要docの日本語化
  - 日本語版を正本として明記
  - READMEのリンク更新
  - 内容整合確認
- 対象（本文の一覧）: ARCHITECTURE.md、ENGINE_RUNTIME.md、HEADLESS_MATCH_RUNTIME.md、PLAYER_JSON_AND_GAME_HISTORY.md、LEGAL_MOVE_GENERATION.md、MOVE_GENERATION.md、SIBLING_PROJECT_ALIGNMENT.md
- 設計書: [ARCHITECTURE](../architecture/ARCHITECTURE.md)、[ENGINE_RUNTIME](../specifications/ENGINE_RUNTIME.md)、[HEADLESS_MATCH_RUNTIME](../specifications/HEADLESS_MATCH_RUNTIME.md)、[PLAYER_JSON_AND_GAME_HISTORY](../specifications/PLAYER_JSON_AND_GAME_HISTORY.md)、[LEGAL_MOVE_GENERATION](../specifications/LEGAL_MOVE_GENERATION.md)、[MOVE_GENERATION](../specifications/MOVE_GENERATION.md)、[SIBLING_PROJECT_ALIGNMENT](../architecture/SIBLING_PROJECT_ALIGNMENT.md)
- 実装場所: 上記7文書はすべて存在します（文書。日本語版の正本化は未確認）。
- 実装漏れチェック:
  - [x] 対象7文書の存在（上記パス）
  - [ ] 上記主要docの日本語化（未確認 / テスト: なし）
  - [ ] 日本語版を正本として明記（未確認）
  - [ ] READMEのリンク更新（未確認。`python3 tools/check_links.py` で確認）
  - [ ] 内容整合確認（未確認）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/90

### #88 AI Package: JSON PlayerObservation parser reference実装を追加する

- 分類: 基盤・ツール
- 目的（本文より）: 「Kadoka Game APIのJSON PlayerObservationをAI Package内部盤面へ変換するreference parserを用意し、AIへ内蔵・配布できるようにする。」
- 完了条件（本文より）:
  - reference JSON parser
  - version validation
  - internal board conversion
  - tests
- 設計書: [PLAYER_OBSERVATION_PARSER](../ai/integration/PLAYER_OBSERVATION_PARSER.md)、[PLAYER_JSON_AND_GAME_HISTORY](../specifications/PLAYER_JSON_AND_GAME_HISTORY.md)
- 実装場所: `ai_package/include/kadoka/ai_package/json_player_observation_parser.hpp`、`ai_package/src/json_player_observation_parser.cpp`
- 実装漏れチェック:
  - [x] reference JSON parser（上記ファイル / テスト: `tests/ai_package_json_observation_parser_test.cpp`）
  - [x] version validation（未対応版の fixture: `tests/fixtures/wire_v1/player_observation_unsupported_version.json`）
  - [x] internal board conversion（上記ファイル / テスト: `tests/ai_package_json_observation_parser_test.cpp`）
  - [x] tests（`tests/ai_package_json_observation_parser_test.cpp`）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/88

### #87 Game UI: 違法手を表示し盤面を変更せず再操作可能にする

- 分類: 強さ以外
- 目的（本文より）: 「Human/AIが違法な指し手を返した場合、ゲーム画面上でその事実を明示し、盤面を変更せず同じ手番のまま再操作できるようにする。」
- 完了条件（本文より）:
  - illegal表示
  - board/turn不変
  - retry可能
  - tests
- 設計書: [PLAYER_JSON_AND_GAME_HISTORY](../specifications/PLAYER_JSON_AND_GAME_HISTORY.md)
- 実装場所: 画面表示は未実装（Game UI のコードは見つかりません）。API 側の `Illegal` 応答は `runtime/include/kadoka/runtime/player_api.hpp`、`runtime/src/player_api.cpp` にあります。
- 実装漏れチェック:
  - [ ] illegal表示（UI未実装 / テスト: なし）
  - [ ] board/turn不変（API側の実装は確認。テストの有無は未確認）
  - [ ] retry可能（UI未実装 / テスト: なし）
  - [ ] tests（UI のテストなし。API 側は `tests/player_api_test.cpp`）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/87

### #86 AI Package: 画面認識入力Adapter共通I/Fを定義する

- 分類: 基盤・ツール
- 目的（本文より）: 「AI PackageをKadoka Shougi以外の将棋ソフトでも利用しやすくするため、画面認識等の外部観測をAI内部盤面へ変換する入力Adapter境界を定義する。」
- 完了条件（本文より）:
  - adapter interface
  - recognition result type
  - API observationと同一internal boardへ接続可能
  - failure handling
  - doc/ai/integration
- 設計書: [BOARD_RECOGNITION_ADAPTER](../ai/integration/BOARD_RECOGNITION_ADAPTER.md)
- 実装場所: `ai_package/include/kadoka/ai_package/board_recognition.hpp`、`ai_package/src/board_recognition.cpp`
- 実装漏れチェック:
  - [x] adapter interface（`board_recognition.hpp` / テスト: `tests/board_recognition_adapter_test.cpp`）
  - [x] recognition result type（`board_recognition.hpp`。confidence・failure を含む）
  - [x] API observationと同一internal boardへ接続可能（テスト: `tests/board_recognition_adapter_test.cpp` が `player_api.hpp` を使用）
  - [x] failure handling（`board_recognition.hpp` の failure 型 / テスト: `tests/board_recognition_adapter_test.cpp`）
  - [x] doc/ai/integration（`doc/ai/integration/BOARD_RECOGNITION_ADAPTER.md`）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/86

### #85 Game Core: 対局履歴Record v1を生成する

- 分類: 基盤・ツール
- 目的（本文より）: 「ゲームCoreが対局中の実際の進行を記録し、終局時に2種類のJSON出力として保存する。」
- 完了条件（本文より）:
  - BoardState JSONL schema v1
  - GameAux JSONL schema v1
  - ULID game_id
  - join contract
  - writer/reader
  - tests
  - doc/specifications
- 設計書: [GAME_HISTORY_RECORD](../specifications/GAME_HISTORY_RECORD.md)、[PLAYER_JSON_AND_GAME_HISTORY](../specifications/PLAYER_JSON_AND_GAME_HISTORY.md)
- 実装場所: `runtime/include/kadoka/runtime/game_history.hpp`、`runtime/src/game_history.cpp`（`board_state_jsonl`、`game_aux_jsonl`）。Reader: `tools/training_parser/src/core_history_parser.cpp`
- 実装漏れチェック:
  - [x] BoardState JSONL schema v1（`game_history.hpp`。テスト: `tests/game_history_test.cpp`）
  - [x] GameAux JSONL schema v1（`game_history.hpp`。テスト: `tests/game_history_test.cpp`）
  - [x] ULID game_id（`tests/game_history_test.cpp` と `tools/user_model_e2e/main.cpp` で ULID を参照）
  - [x] join contract（`game_id` と `ply` の参照あり。`tests/game_history_test.cpp`）
  - [x] writer/reader（`game_history.cpp`、`core_history_parser.cpp`）
  - [x] tests（`tests/game_history_test.cpp`）
  - [x] doc/specifications（`doc/specifications/GAME_HISTORY_RECORD.md`）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/85

### #84 Game-facing Player API v1: visible observation / action / action-result契約を実装する

- 分類: 基盤・ツール
- 目的（本文より）: 「将棋CoreとHuman/Native/External/Script Playerの共通境界を、人間プレイヤーが実際に見たり知ったりできる情報だけに限定してJSONで実装する。」
- 完了条件（本文より）:
  - schema v1
  - serialization/deserialization
  - version validation
  - native adapter
  - tests
  - doc/specifications
- 設計書: [PLAYER_JSON_AND_GAME_HISTORY](../specifications/PLAYER_JSON_AND_GAME_HISTORY.md)
- 実装場所: `runtime/include/kadoka/runtime/player_api.hpp`、`runtime/src/player_api.cpp`（`NativeActionApplication` 等）
- 実装漏れチェック:
  - [x] schema v1（`player_api.hpp` / テスト: `tests/player_api_test.cpp`）
  - [x] serialization/deserialization（`player_api.hpp` / テスト: `tests/player_api_test.cpp`）
  - [x] version validation（未対応版の fixture: `tests/fixtures/wire_v1/player_observation_unsupported_version.json`）
  - [x] native adapter（`NativeActionApplication`）
  - [x] tests（`tests/player_api_test.cpp`）
  - [x] doc/specifications（`doc/specifications/PLAYER_JSON_AND_GAME_HISTORY.md`）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/84

### #81 Model Hub: package詳細へ権限・署名・resource情報を表示する

- 分類: 強さ以外
- 目的（本文より）: 「インストール/起動前にpackageのsecurity情報を確認できるModel Hub表示を実装する。」
- 完了条件（本文より）:
  - detail view data model
  - security section
  - denied state display
  - UI tests or view-model tests
- 設計書: [MODEL_HUB_PACKAGE_DETAIL](../specifications/MODEL_HUB_PACKAGE_DETAIL.md)、[MODEL_HUB_SECURITY_VIEW](../specifications/MODEL_HUB_SECURITY_VIEW.md)
- 実装場所: `tools/model_registry/include/kadoka/model_registry/model_hub_package_detail.hpp`、`tools/model_registry/src/model_hub_package_detail.cpp`、`tools/model_registry/include/kadoka/model_registry/security_view.hpp`、`tools/model_registry/src/security_view.cpp`
- 実装漏れチェック:
  - [x] detail view data model（`model_hub_package_detail.hpp` / テスト: `tests/model_hub_package_detail_test.cpp`）
  - [x] security section（`SignatureStatus`、`ResourceRequirements` 等 / テスト: `tests/model_hub_security_view_test.cpp`）
  - [ ] denied state display（`denied` の表示の実装は未確認 / テスト: 要確認）
  - [x] UI tests or view-model tests（`tests/model_hub_package_detail_test.cpp`、view-model）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/81

### #80 Model Hub: Security Profile設定保存APIを実装する

- 分類: 強さ以外
- 目的（本文より）: 「strict/standard/permissive/customのユーザー設定を保存・再読込する。」
- 完了条件（本文より）:
  - settings store
  - package override
  - round-trip tests
- 設計書: [MODEL_HUB_SECURITY_PROFILE](../specifications/MODEL_HUB_SECURITY_PROFILE.md)
- 実装場所: `tools/model_registry/include/kadoka/model_registry/model_hub_security_profile.hpp`、`tools/model_registry/src/model_hub_security_profile.cpp`
- 実装漏れチェック:
  - [x] settings store（`model_hub_security_profile.cpp` / テスト: `tests/model_hub_security_profile_test.cpp`）
  - [x] package override（テスト内の `override_json`、`overrides_plus_new` の参照あり）
  - [x] round-trip tests（テスト: `test_round_trip` in `tests/model_hub_security_profile_test.cpp`）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/80

### #79 AI Runner: OS Sandbox Backend共通I/Fを実装する

- 分類: 強さ以外
- 目的（本文より）: 「filesystem/network/process/resource制限をOS別実装へ委譲するbackend境界を作る。」
- 完了条件（本文より）:
  - interface
  - no-op/test backend
  - capability tests
- 設計書: [AI_PACKAGE_SANDBOX_BACKEND](../specifications/AI_PACKAGE_SANDBOX_BACKEND.md)、[AI_PACKAGE_SANDBOXED_RUNNER](../specifications/AI_PACKAGE_SANDBOXED_RUNNER.md)
- 実装場所: `ai_package/include/kadoka/ai_package/sandbox_backend.hpp`、`ai_package/src/sandbox_backend.cpp`（`NullSandboxBackend`、`CapabilityReport`）、`ai_package/include/kadoka/ai_package/sandbox_policy.hpp`、`ai_package/include/kadoka/ai_package/sandboxed_runner.hpp`
- 実装漏れチェック:
  - [x] interface（`sandbox_backend.hpp`）
  - [x] no-op/test backend（`NullSandboxBackend`。テスト: `tests/ai_package_sandbox_backend_test.cpp`）
  - [x] capability tests（`CapabilityReport`、`unsupported_features`。テスト: `tests/ai_package_sandbox_backend_test.cpp`）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/79

### #78 Model Hub: AI Package Trust Level Storeを実装する

- 分類: 強さ以外
- 目的（本文より）: 「official / verified / unverified / blocked をpackage version単位で保持する。」
- 完了条件（本文より）:
  - store
  - persistence
  - blocked handling tests
- 設計書: [MODEL_HUB_TRUST_STORE](../specifications/MODEL_HUB_TRUST_STORE.md)
- 実装場所: `tools/model_registry/include/kadoka/model_registry/model_hub_trust_store.hpp`、`tools/model_registry/src/model_hub_trust_store.cpp`
- 実装漏れチェック:
  - [x] store（`model_hub_trust_store.hpp`。`lookup`、`updated_at` 等）
  - [x] persistence（round-trip テスト: `tests/model_hub_trust_store_test.cpp` の `test_round_trip`。保存形式の詳細は未確認）
  - [x] blocked handling tests（`blocked` の参照あり / テスト: `tests/model_hub_trust_store_test.cpp`）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/78

### #77 兄弟プロジェクト: 新規AI手法の横展開Review記録テンプレートを追加する

- 分類: 基盤・ツール
- 目的（本文より）: 「新規汎用AI手法をOthello/Tetrisへ展開可能か確認するReview単位を標準化する。」
- 完了条件（本文より）:
  - review template
  - doc location
  - example
- 設計書: [SIBLING_PROJECT_ALIGNMENT](../architecture/SIBLING_PROJECT_ALIGNMENT.md)、[METHOD_PORTING_PROVENANCE](../architecture/METHOD_PORTING_PROVENANCE.md)
- 実装場所: 未実装（横展開 Review のテンプレートファイルは見つかりません）。関連文書: `doc/architecture/SIBLING_PROJECT_ALIGNMENT.md`
- 実装漏れチェック:
  - [ ] review template（未実装 / テスト: なし）
  - [ ] doc location（未確認）
  - [ ] example（未実装 / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/77

### #75 湯のみコウモリ: 経路付きsampleから統計更新するTrainer v1を実装する

- 分類: 基盤・ツール
- 目的（本文より）: 「Path-aware sampleを読み、最小モデル/統計へ更新できるTrainer v1を実装する。」
- 完了条件（本文より）:
  - trainer v1
  - path differentiation test
  - checkpoint integration
- 設計書: [TRAINER_V1](../training/TRAINER_V1.md)、[PATH_HISTORY_V1](../ai/mine_learning/PATH_HISTORY_V1.md)
- 実装場所: `tools/trainer_v1/include/kadoka/trainer_v1/trainer_v1.hpp`、`tools/trainer_v1/src/trainer_v1.cpp`、`tools/training_sample/src/training_sample.cpp`
- 実装漏れチェック:
  - [x] trainer v1（`trainer_v1.hpp` / テスト: `tests/trainer_v1_test.cpp`）
  - [x] path differentiation test（`test_path_differentiation`、`tests/trainer_v1_test.cpp`）
  - [x] checkpoint integration（`CheckpointManager` 参照、`test_checkpoint_round_trip`）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/75

### #74 賢者メリースライム: Opening Providerを候補生成へ接続する

- 分類: 強さ（対局で手を選ぶ目的。#428 の分類に合わせて補正）
- 目的（本文より）: 「定跡データを候補手供給源として賢者メリースライムへ接続する。」
- 完了条件（本文より）:
  - provider I/F
  - integration
  - tests
- 設計書: [OPENING_PROVIDER_V1](../training/OPENING_PROVIDER_V1.md)、[MOVE_SELECTOR_V1](../training/MOVE_SELECTOR_V1.md)
- 実装場所: `tools/opening_provider/include/kadoka/opening/opening_provider.hpp`、`tools/opening_provider/src/opening_provider.cpp`。関連: `tools/move_selector/src/move_selector.cpp`
- 実装漏れチェック:
  - [x] provider I/F（`opening_provider.hpp`。定跡なしの fallback を含む）
  - [ ] integration（賢者メリースライムへの接続は未確認 / テスト: 要確認）
  - [x] tests（`tests/opening_provider_test.cpp`。`test_opening_preferred`、`test_engine_fallback_when_no_opening`）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/74
