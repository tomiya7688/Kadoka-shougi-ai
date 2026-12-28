# Kadoka AI Issue カタログ（202〜74）

- 状態: 作成中
- 最終確認日: 2026-12-17

## 見方

- 分類の意味: 「強さ」は勝つことや強さを直接の目的とする Issue です。「強さ＋別の目的」は強さに加えて防御や専門性などの目的を本文が併記するものです。「強さ以外」は安全・UI・文書・配布などが中心のものです。「基盤・ツール」は学習・データ・CI・テストなどの共通部品や運用です。
- [x] と [ ] の意味: [x] は、その完了条件に対応する実装ファイルとシンボルを確認できたものです。確認できないものは [ ] とし、「未実装」または「未確認のため未実装扱い」と書きます。
- 「実装場所」の探し方: 各 Issue で、(1) `#番号` を rg で検索、(2) タイトルの主要語を `rg -l -i`、(3) 本文のクラス名・関数名を rg で検索します。検索範囲は tools・tests・engine に加え、実装が置かれている runtime・ai_package です。

## 要約

- 対象は 47 件（#202〜#74）です。見出し数も 47 件です。
- 分類の内訳は、強さ 8 件、強さ＋別の目的 1 件、強さ以外 20 件、基盤・ツール 18 件です。
- 実装ありは 20 件です。実装ありとは、完了条件のうち1件以上が [x] の Issue です。
- 未実装は 27 件です。未実装とは、完了条件がすべて [ ] の Issue です。
- 「目的」見出しがない Issue（#197、#169、#151、#149、#147）は、「本文に記載なし」と書き、近い記述を引用します。

______________________________________________________________________

### #202 番犬ヌーヌー: 特定定跡・局面領域へ特化するOpening Territory AIを設計する

- 確認日: 2026-12-17
- 分類: 強さ＋別の目的（根拠: 「専門AI」「評価指標」「勝率」。強さの指標を含みつつ、縄張りの設計が中心です）
- 目的（本文より）: 「特定の定跡・序盤形を「縄張り」として、その形から派生する局面を集中的に学習する専門AIとして設計・実装する。」
- 完了条件（状態つき）:
  - [ ] `OpeningTerritory` の意味とI/Fを確定（未実装 / テスト: なし）
  - [ ] ROUTE / IN_TERRITORY / NEAR_TERRITORY / OUT_OF_TERRITORY の状態遷移を定義（未実装 / テスト: なし）
  - [ ] 相手の定跡逸脱時の継続・fallback境界を定義（未実装 / テスト: なし）
  - [ ] anchor-start学習方式を定義（未実装 / テスト: なし）
  - [ ] deviation miningをDataset Recipeへ含める（未実装 / テスト: なし）
  - [ ] provenance schemaを定義（未実装 / テスト: なし）
  - [ ] specialist / familiarity / fallbackを交換可能にする（未実装 / テスト: なし）
  - [ ] #74 OpeningProviderとの責務境界・再利用方法を文書化（未作成 / テスト: なし）
  - [ ] 通常学習baseline / OpeningProvider-only baselineとの比較方法を定義（未実装 / テスト: なし）
  - [ ] 将棋以外へ転用可能なゲーム非依存境界を維持（未実装 / テスト: なし）
  - [ ] `doc/ai/banken_nunu/` に日本語正本を作成（未作成 / テスト: なし）
  - [ ] 後続実装Issueへ分割（未実装 / テスト: なし）
- 仕様（要約）:
  - 状態は ROUTE、IN_TERRITORY、NEAR_TERRITORY、OUT_OF_TERRITORY の4つに分ける。単純な bool の `in_book` にしない。
  - 逸脱後は familiarity が high なら専門モデルを継続し、medium なら専門モデルと fallback 候補を比較し、low なら OUT_OF_TERRITORY の fallback を使う。
  - 「定跡へ無理やり戻る」を原則禁止する。v1 では learned OOD detector を必須にしない。
  - 推奨 machine id は `kadoka.shogi.banken_nunu`。
- テスト観点:
  - exact route match、exact position match、transposition、near-territory を区別できること。
  - 相手が canonical route から1手外れただけで崩れないこと。
  - benchmark に fallback 使用率が記録されること。
  - 通常学習、OpeningProvider-only、番犬ヌーヌー、territory の異なる番犬ヌーヌー同士を比較できること。
- 設計書: 未作成（`doc/ai/banken_nunu/` は存在しません）。関連: [OPENING_PROVIDER_V1](../training/OPENING_PROVIDER_V1.md)
- 実装場所の探し方:
  - (1) `rg -l "#202\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "territory|banken|nunu"`: 該当なし
  - (3) `rg -l "OpeningTerritory|TerritoryTracker|BankenNunu"`: 該当なし。関連する既存部品は tools/opening_provider/src/opening_provider.cpp:OpeningProvider
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/202

### #201 かたいやつ: 防御性能ベンチマークとChampion昇格Profileを定義する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「防御特化AIとして改善」「重大悪手」「勝率最大化だけで通常AI化することを防ぐ」）
- 目的（本文より）: 「「かたいやつ」が勝率最大化だけで通常AI化することを防ぎ、防御特化AIとして改善しているかを評価する専用Profileを定義する。」
- 完了条件（状態つき）:
  - [ ] Katai evaluation profile schema（未実装 / テスト: なし）
  - [ ] 指標算出（未実装 / テスト: なし）
  - [ ] 固定benchmark setの形式（未実装 / テスト: なし）
  - [ ] Champion/Candidate gate（未実装 / テスト: なし。汎用の tools/kadoka_best/include/kadoka/best/champion_gate.hpp はあるが、防御指標の昇格gateではありません）
  - [ ] regression report（未実装 / テスト: なし）
  - [ ] league evaluationとの接続（未実装 / テスト: なし）
  - [ ] doc（未作成 / テスト: なし）
- 仕様（要約）:
  - 指標候補は major blunder rate、catastrophic move rate、catastrophic false-negative rate、eval collapse frequency、king safety collapse rate、forced-loss entry rate、survival score、draw / repetition rate、over-defense rate、Elo / win rate など。
  - 昇格は単一指標の最大化にしない。catastrophic rate が Champion より悪化しないこと、過剰防御率と千日手率が上限内であることを満たした上で、Elo や生存性能が改善したものを昇格させる。
  - 「勝率は上がったが重大悪手が増えた」Candidate は昇格させない。
  - 固定のベンチマーク局面は、王手が続く局面、受けの一手、駒得だが玉が危険な局面、tactical refutation がある局面、全候補が悪い局面、勝勢だが踏み込みにリスクがある局面を持つ。
- テスト観点:
  - 重大悪手が増えた Candidate が勝率向上を理由に昇格しないこと。
  - 固定 benchmark set を同じ条件で再実行できること。
  - 全候補が悪い局面を含むこと。
- 設計書: 未作成。関連: [CHAMPION_GATE](../specifications/CHAMPION_GATE.md)、[LEAGUE_DIVERSITY_METRICS](../specifications/LEAGUE_DIVERSITY_METRICS.md)
- 実装場所の探し方:
  - (1) `rg -l "#201\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "katai|collapse|catastroph|evaluation_profile"`: tools/specialty/include/kadoka/specialty/fear_state.hpp などが一致しますが、かたいやつ用の profile ではありません
  - (3) `rg -l "KataiEvaluationProfile|CatastrophicRate|catastroph"`: 該当なし
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/201

### #200 かたいやつ: Full Engineを構成しUSI/AI Packageへ統合する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「危険手除外が主目的」「最善手最大化ではなく危険手除外が主目的」）
- 目的（本文より）: 「既存の各部品を接続し、公式AI「かたいやつ」として実際に対局できるFull Engineを構成する。」
- 完了条件（状態つき）:
  - [ ] 1局通して対局可能（未実装 / テスト: なし）
  - [ ] #15 evaluator接続（未実装 / テスト: なし）
  - [ ] RiskSearchStrategy接続（未接続。部品は tools/risk_search/include/kadoka/risk_search/risk_search_strategy.hpp:RiskSearchStrategy / テスト: なし）
  - [ ] Score Fusion接続（未接続。部品は tools/score_fusion/include/kadoka/score_fusion/score_fusion.hpp:ScoreFusion / テスト: なし）
  - [ ] least-bad fallback（未実装 / テスト: なし）
  - [ ] USI統合（未実装 / テスト: なし）
  - [ ] AI Package化（未実装 / テスト: なし）
  - [ ] league participant化（未実装 / テスト: なし）
  - [ ] deterministic smoke test（未実装 / テスト: なし）
  - [ ] doc（未作成 / テスト: なし）
- 仕様（要約）:
  - 基本パイプラインは Position、合法手生成、BadMoveEvaluator、任意の Risk Search（worst-case / CVaR）、Katai Score Fusion、unsafe filtering、safest / least-bad selection、任意の normal-value tie break、move の順。
  - 全手が危険でも投了せず least-bad を選ぶ。normal value は安全候補同士の tie-break などの補助に限る。
  - deterministic profile を必ず用意する。randomizer を使う場合は seed を manifest へ保存する。
- テスト観点:
  - 全手が危険な局面で投了せず least-bad を返すこと。
  - 同じ入力と同じ seed で同じ手を返すこと。
  - 時間制限と打ち切りが動くこと。
- 設計書: 未作成。関連: [RISK_SEARCH_STRATEGY_V1](../training/RISK_SEARCH_STRATEGY_V1.md)、[SCORE_FUSION_V1](../training/SCORE_FUSION_V1.md)
- 実装場所の探し方:
  - (1) `rg -l "#200\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "katai|full_engine"`: 該当なし
  - (3) `rg -l "KataiEngine|FullEngine|BadMoveEvaluator"`: 該当なし
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/200

### #199 かたいやつ: Badness / Risk / Collapse のScore Fusionを設計・実装する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「危険度」「重大崩壊の兆候」「catastrophe」。安全側の統合が中心です）
- 目的（本文より）: 「BadMoveEvaluatorの複数出力を、かたいやつの最終的な「危険度」へ統合する交換可能なScore Fusionを実装する。」
- 完了条件（状態つき）:
  - [x] ScoreFusion I/F（実装場所: tools/score_fusion/include/kadoka/score_fusion/score_fusion.hpp:ScoreFusion / テスト: tests/score_fusion_test.cpp）
  - [x] weighted reference（実装場所: tools/score_fusion/src/score_fusion.cpp:WeightedFusion / テスト: tests/score_fusion_test.cpp）
  - [ ] catastrophe-first reference（未実装 / テスト: なし）
  - [x] confidence-aware behavior（実装場所: tools/score_fusion/src/score_fusion.cpp:WeightedFusion::fuse の effective = weight × confidence / テスト: tests/score_fusion_test.cpp）
  - [ ] missing optional headの仕様（未確認のため未実装扱い / テスト: なし）
  - [ ] deterministic tie handling（未確認のため未実装扱い / テスト: なし）
  - [ ] tests（かたいやつ向けのテストは未実装 / テスト: なし。参照実装の範囲は tests/score_fusion_test.cpp）
  - [x] doc（実装場所: doc/training/SCORE_FUSION_V1.md。汎用の設計書であり、かたいやつ向けの節はありません）
- 仕様（要約）:
  - 入力は badness、任意の risk、任意の collapse、confidence。
  - 固定の加重和を唯一の方式にしない。weighted fusion、max-risk / catastrophe-first、confidence-aware fusion を差し替え可能にする。
  - optional head が欠けた場合の扱いを明示し、暗黙に 0 として「安全」と誤認しない。
  - catastrophic gate を置き、崩壊の兆候が閾値を超えた候補を除外してから残りを fused badness で順位付けする。
  - 重み・閾値は Auto Tuning の対象にできるが、専門指標の昇格ゲートを後続 Issue で設ける。
- テスト観点:
  - confidence が [0, 1] 外のとき例外になること（tools/score_fusion/src/score_fusion.cpp で確認済み）。
  - catastrophic gate で崩壊候補が平均点で復活しないこと。
  - optional head 欠落が「安全」扱いにならないこと。
- 設計書: [SCORE_FUSION_V1](../training/SCORE_FUSION_V1.md)
- 実装場所の探し方:
  - (1) `rg -l "#199\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "score_fusion|ScoreFusion"`: tools/score_fusion/、tools/specialty/src/score_fusion_adapter.cpp、tests/score_fusion_test.cpp
  - (3) `rg -l "ScoreFusion|WeightedFusion"`: tools/score_fusion/include/kadoka/score_fusion/score_fusion.hpp
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/199

### #198 かたいやつ: 学習BadMoveEvaluatorと悪手教師データ生成を実装する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「危険手」「崩壊手」「false positiveも一定割合を残し、過剰防御を抑える」）
- 目的（本文より）: 「ルールベース参照Evaluatorの次段として、悪手・危険手・崩壊手を学習して合法手ごとの badness / risk / collapse / confidence を返す学習型 BadMoveEvaluator を実装する。」
- 完了条件（状態つき）:
  - [ ] #15 I/Fを実装する学習Evaluator（未実装 / テスト: なし）
  - [ ] 教師target生成pipeline（未実装 / テスト: なし。部品は tools/relabeler、tools/blame、tools/mistake_collector がありますが未接続）
  - [ ] blame/relabel/mistake collector接続（未接続 / テスト: なし）
  - [ ] false negative hard mining（未実装 / テスト: なし）
  - [ ] train/validation分離（未接続 / テスト: なし。tools/dataset_split は既存）
  - [ ] model/checkpoint metadata（未実装 / テスト: なし）
  - [ ] deterministic evaluation path（未実装 / テスト: なし）
  - [ ] tests（未実装 / テスト: なし）
  - [ ] doc/ai/katai_yatsu に学習仕様（未実装: 未作成 / テスト: なし）
- 仕様（要約）:
  - 教師は「負けた側の手 = 悪手」にしない。後続の再評価と咎められ方を教師にする。
  - v1 の target は badness が必須、risk と collapse は optional head、confidence は calibration の対象。
  - 重点サンプルは false negative を最優先し、false positive も一定割合を残す。
  - 評価は training loss だけで採用しない。badness ranking accuracy、catastrophic false-negative rate、calibration、false-positive rate、held-out generator performance、unseen-position performance を見る。
- テスト観点:
  - 後続の高 confidence 評価で危険・崩壊と判定された局面を false negative として収集できること。
  - train と validation が局面ランダム分割ではなく、game 単位などで分離されること。
  - 同じ入力と seed で評価結果が一致すること。
- 設計書: 未作成（doc/ai/katai_yatsu は存在しません）。関連: [BLAME_ASSIGNMENT_V1](../training/BLAME_ASSIGNMENT_V1.md)、[MISTAKE_COLLECTOR_V1](../training/MISTAKE_COLLECTOR_V1.md)、[MULTI_ENGINE_RELABELING_V1](../ai/MULTI_ENGINE_RELABELING_V1.md)
- 実装場所の探し方:
  - (1) `rg -l "#198\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "bad_?move|badness"`: 該当なし
  - (3) `rg -l "BadMoveEvaluator|BadnessHead"`: 該当なし
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/198

### #197 願いの大樹: TreeTrainingBaseModel / TunedTreeModel / Auto Tuning v1 を設計・実装する

- 確認日: 2026-12-17
- 分類: 強さ（根拠: 「Champion昇格」「Elo/Glicko差 + 信頼区間」「強いAI」。ただし本文は「「強いAI」ではなくデータ生成器」とも書いています）
- 目的（本文に記載なし。見出し「目的」はありません。見出し「背景」の記述: 「Issue #12 の Tuned Tree 系公式モデル **「願いの大樹」** を、既存の Pure Tree v1 / Dataset Registry / Model Registry / Training Recipe の上に実装可能な単位へ分解する。」）
- 完了条件（状態つき）:
  - [ ] PureTreeModel の既存v1形式を壊さない（未確認のため未実装扱い / テスト: tests/pure_tree_test.cpp は既存だが、本条件の確認は未実施）
  - [ ] 空の TreeTrainingBaseModel から再現可能な自己対局学習（未実装 / テスト: なし）
  - [ ] source別統計を保持したまま異なるRecipeで同じ木を評価（未実装 / テスト: なし）
  - [ ] UCT baseline と Tuned strategy を同条件比較（未確認のため未実装扱い / テスト: なし。UctStrategy と PuctStrategy は実装済み）
  - [ ] autotune がCandidateを生成し評価ゲートで promote/reject（未接続 / テスト: なし。RandomSearchStrategy は実装済み）
  - [ ] 願いの大樹の配布物から使用Dataset、Recipe、探索設定、optimizer、評価結果を追跡（未実装 / テスト: なし）
  - [ ] Kadoka best ai とDataset Poolを共有しても各モデルのRecipeは独立（未実装 / テスト: なし）
- 実装順（本文のチェックボックス）:
  - [ ] TreeTrainingBaseModel の責務/APIを文書化（未作成 / テスト: なし）
  - [ ] source別統計形式 v1（未実装 / テスト: なし）
  - [ ] PureTreeModel → training base の更新器（未実装 / テスト: なし）
  - [x] UCT reference search（実装場所: tools/tree_strategy/include/kadoka/tree_strategy/tree_search_strategy.hpp:UctStrategy / テスト: tests/tree_search_strategy_test.cpp）
  - [x] TunedTreeModel strategy interface（実装場所: tools/tree_strategy/include/kadoka/tree_strategy/tree_search_strategy.hpp:TreeSearchStrategy / テスト: tests/tree_search_strategy_test.cpp）
  - [x] PUCT extension（実装場所: tools/tree_strategy/include/kadoka/tree_strategy/tree_search_strategy.hpp:PuctStrategy / テスト: tests/tree_search_strategy_test.cpp）
  - [ ] search log → Dataset Registry連携（未実装 / テスト: なし）
  - [ ] Candidate package生成（未実装 / テスト: なし）
  - [x] autotune optimizer interface + baseline（実装場所: tools/auto_tuning/include/kadoka/tuning/auto_tuning.hpp:TuningStrategy、RandomSearchStrategy、GridSearchStrategy / テスト: tests/kadoka_auto_tuning_test.cpp）
  - [ ] Champion/Candidate evaluator（未接続 / テスト: なし。汎用の champion_gate はあるが、願いの大樹の評価セットには接続していません）
  - [ ] 願いの大樹 metadata/package（未実装 / テスト: なし）
  - [ ] Model Hub登録（未実装 / テスト: なし）
- 仕様（要約）:
  - 名称は PureTreeModel、TreeTrainingBaseModel（データ生成器であり公式モデルではない）、TunedTreeModel、表示名「願いの大樹」、推奨 model_id `kadoka.shogi.negai_no_taiju`。
  - 配布パッケージは metadata.json、tree.dat、source_stats.dat、search_config.json、tuning_state.json、training_recipe.json、evaluation.json、任意の policy / value。
  - データ源は self、league、external、human_kifu、imported_model に分けて統計を持つ。二重加算を防ぐため game_id と dataset_id を使う。
  - チューニング対象は UCT/PUCT の定数、source weights、simulation budget、expansion threshold など。optimizer 名、seed、探索空間、試行履歴を tuning_state.json に保存する。
- テスト観点:
  - PureTree の既存形式が読み書きできること。
  - UCT と Tuned strategy を同じ条件で比較できること。
  - 単一相手の勝率だけで昇格しないこと。
- 設計書: 未作成（`doc/ai/tree/TREE_TRAINING_BASE_V1.md` などは存在しません）。関連: [PURE_TREE_V1](../ai/tree/PURE_TREE_V1.md)、[TREE_SEARCH_STRATEGY_V1](../training/TREE_SEARCH_STRATEGY_V1.md)、[AUTO_TUNING_STRATEGY_V1](../training/AUTO_TUNING_STRATEGY_V1.md)
- 実装場所の探し方:
  - (1) `rg -l "#197\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "negai|tuned_tree|tree_training|autotune|auto_tuning"`: tools/auto_tuning/src/auto_tuning.cpp、tests/kadoka_auto_tuning_test.cpp、tools/training_recipe/ など
  - (3) `rg -l "TreeTrainingBaseModel|TunedTreeModel|PureTreeModel|UctStrategy|PuctStrategy|TuningStrategy"`: tools/tree_strategy/、tools/auto_tuning/、tools/pure_tree/
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/197

### #196 つめるやつ: 独立AIパッケージへの統合と通常対局検証

- 確認日: 2026-12-17
- 分類: 強さ（根拠: 「攻撃目的」「詰み」「寄せ」。独立プレイヤーとして通常対局で攻めることが目的です）
- 目的（本文より）: 「詰み・必至・寄せ専用評価を同一の攻撃目的の中で利用する独立プレイヤーを実装。かたいやつの防御評価は統合しない。」
- 完了条件（状態つき）:
  - [ ] 日本語正本に設計・採否理由を記録（未作成 / テスト: なし）
  - [ ] 固定seedの通常対局、時間/ノード打切り、合法着手、独立した登録、USIまたは既存パッケージ境界での再現手順。先行の証明探索・評価器・測定仕様の完了後に着手（未実装 / テスト: なし）
  - [ ] 対象テストをCTest等に登録し再現手順を記録（未実装 / テスト: なし）
- 仕様（要約）:
  - Player API から合法手リストを要求せず、観測から盤面を復元する。合法手は AI 側で生成し、core / runtime が行動を検証する。
  - 時間制限、詰みなし、初期局面、王手を受けた局面の合法 fallback、モデルメタデータを扱う。
  - 防御特化AIとは統合しない。
- テスト観点:
  - 固定 seed で通常対局が再現すること。
  - 時間・ノードの打切りで止まること。
  - 王手を受けた局面で合法な fallback を返すこと。
- 設計書: 未作成（`doc/ai/tsumeru_yatsu/` は存在しません）。関連: [ENGINE_RUNTIME](../specifications/ENGINE_RUNTIME.md)
- 実装場所の探し方:
  - (1) `rg -l "#196\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "tsume|mate_search|df_?pn"`: 該当なし
  - (3) `rg -l "TsumeruYatsu|MateSearch"`: 該当なし
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/196

### #195 つめるやつ: 攻撃性能Metricsと対局ベンチマーク

- 確認日: 2026-12-17
- 分類: 強さ（根拠: 「勝ち切り率」「寄せ手数」「通常対局勝率も別記録」）
- 目的（本文より）: 「詰み正答率・誤証明率・必至正答率・勝ち切り率・寄せ手数・探索ノード/時間・攻撃失敗率を定義。」
- 完了条件（状態つき）:
  - [ ] 日本語正本に設計・採否理由を記録（未作成 / テスト: なし）
  - [ ] 固定SFEN集合、集計テスト、信頼区間、基準探索との比較、再現コマンド。合格閾値は初回測定後に決める（未実装 / テスト: なし）
  - [ ] 対象テストをCTest等に登録し再現手順を記録（未実装 / テスト: なし）
- 仕様（要約）:
  - 勝ち切り率の分母は、独立に勝ちが確認された局面集合とする。unknown は別集計する。
  - かたいやつとの対戦は実装後、先後交換、固定 seed と予算、同一局面で行う。
  - 通常対局の勝率は別に記録する。
  - 合格閾値は初回測定後に決める。
- テスト観点:
  - unknown が勝ち切り率の分母に混ざらないこと。
  - 先後交換をして集計されること。
  - 信頼区間が出力されること。
- 設計書: 未作成。関連: [SAGE_STRENGTH_TARGET](../specifications/SAGE_STRENGTH_TARGET.md)
- 実装場所の探し方:
  - (1) `rg -l "#195\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "tsume|mate_metric|mate_bench"`: 該当なし
  - (3) `rg -l "MateMetrics|MateBenchmark"`: 該当なし
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/195

### #194 つめるやつ: 専用教師データと学習・失敗収集

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「教師データ」「Dataset Recipe」「失敗収集」）
- 目的（本文より）: 「詰み/必至証明、逃れを許す手、寄せの成功/失敗、攻撃準備を区別したラベルとDataset Recipeを設計。」
- 完了条件（状態つき）:
  - [ ] 日本語正本に設計・採否理由を記録（未作成 / テスト: なし）
  - [ ] 正負unknownラベル、証明根拠、provenance、再現可能な分割、誤判定収集、専用recipeとテスト（未実装 / テスト: なし。既存部品は tools/dataset_registry、tools/blame、tools/mistake_collector）
  - [ ] 対象テストをCTest等に登録し再現手順を記録（未実装 / テスト: なし）
- 仕様（要約）:
  - 未証明を負例にしない。
  - 勝ちを逃した原因手への n-step 帰属を検討する。
  - 棋譜・詰将棋の権利と出典、局面重複、対局単位の分割を管理する。
  - 既存の dataset_registry、blame、mistake_collector を再利用できるかを調査する。
- テスト観点:
  - 未証明が負例に入らないこと。
  - 対局単位で分割され、同じ局面が train と test に跨らないこと。
- 設計書: 未作成。関連: [DATASET_REGISTRY_V1](../training/DATASET_REGISTRY_V1.md)、[BLAME_ASSIGNMENT_V1](../training/BLAME_ASSIGNMENT_V1.md)、[MISTAKE_COLLECTOR_V1](../training/MISTAKE_COLLECTOR_V1.md)
- 実装場所の探し方:
  - (1) `rg -l "#194\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "proof_label|tsume"`: 該当なし
  - (3) `rg -l "ProofLabel|MateLabel"`: 該当なし
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/194

### #193 つめるやつ: 寄せ専用評価器と着手選択I/F

- 確認日: 2026-12-17
- 分類: 強さ（根拠: 「証明済み勝ちを未証明の高得点より優先」「単純な王手回数や駒得を目的にしない」）
- 目的（本文より）: 「候補手ごとに詰み/必至証明状態、相手玉の合法逃走先、受けの有効性、脅威の独立性、攻め駒の到達性、推定寄せ距離を評価する候補を比較。」
- 完了条件（状態つき）:
  - [ ] 日本語正本に設計・採否理由を記録（未作成 / テスト: なし）
  - [ ] 証明済み勝ちを未証明の高得点より優先、王手の連発で逃がす例、駒捨て、非王手の寄せ、初期局面、同点、全候補unknownをテスト（未実装 / テスト: なし。tools/move_selector は既存で、適合時のみ再利用）
  - [ ] 対象テストをCTest等に登録し再現手順を記録（未実装 / テスト: なし）
- 仕様（要約）:
  - 評価対象は、詰み・必至の証明状態、相手玉の合法な逃走先、受けの有効性、脅威の独立性、攻め駒の到達性、推定寄せ距離。
  - 単純な王手回数や駒得を目的にしない。
  - 詰みがない序中盤の攻撃準備も検討する。
  - 評価器の重みは比較実験で決める。
- テスト観点:
  - 証明済みの勝ちが、未証明の高得点より必ず優先されること。
  - 全候補が unknown の局面で、確定しない手を勝ちとして返さないこと。
- 設計書: [MOVE_SELECTOR_V1](../training/MOVE_SELECTOR_V1.md)。関連: #15 は本文に記載あり。
- 実装場所の探し方:
  - (1) `rg -l "#193\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "move_selector|MoveSelector"`: tools/move_selector/、tests/move_selector_test.cpp（防御側の既存部品）
  - (3) `rg -l "MateSelector|FinishEvaluator"`: 該当なし
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/193

### #192 つめるやつ: 必至・詰めろ探索の定義と参照実装

- 確認日: 2026-12-17
- 分類: 強さ（根拠: 「必至」「詰めろ」「勝ち」。王手以外の脅威を対象とする攻撃用の探索です）
- 目的（本文より）: 「王手以外の脅威を対象とする。詰めろの仮想手番と実際の合法遷移を区別し、必至の証明では相手の全合法応手（逆王手、自玉詰み、脅威駒捕獲、逃走、入玉等）を検査。」
- 完了条件（状態つき）:
  - [ ] 日本語正本に設計・採否理由を記録（未作成 / テスト: なし）
  - [ ] 必至・詰めろだが受かる・反撃で負ける・非王手の正解・unknownのfixture、証明とヒューリスティックの分離（未実装 / テスト: なし）
  - [ ] 対象テストをCTest等に登録し再現手順を記録（未実装 / テスト: なし）
- 仕様（要約）:
  - まず有限深さの全幅参照探索を設計する。脅威列、SPH、TDSS は調査対象。
  - 詰めろの仮想手番と実際の合法遷移を区別する。
  - 必至の証明では相手の全合法応手を検査する。
- テスト観点:
  - 必至・詰めろだが受かる局面、反撃で負ける局面、非王手の正解、unknown の fixture を持つこと。
  - 証明とヒューリスティックが別の結果として出ること。
- 設計書: 未作成。関連: 外部文献（本文に記載の URL 参照）。
- 実装場所の探し方:
  - (1) `rg -l "#192\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "hissi|jume|threat"`: 該当なし
  - (3) `rg -l "HissiSearch|ThreatSearch"`: 該当なし
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/192

### #191 つめるやつ: 詰み証明探索の参照実装とdf-pn比較

- 確認日: 2026-12-17
- 分類: 強さ（根拠: 「詰み証明」「不詰証明」「ノード/時間比較」。勝ちを証明する探索が目的です）
- 目的（本文より）: 「王手限定AND/OR探索を参照実装し、df-pnを比較候補とする。」
- 完了条件（状態つき）:
  - [ ] 日本語正本に設計・採否理由を記録（未作成 / テスト: なし）
  - [ ] 既知の1/3/5手詰・不詰・予算切れ・循環・違法手のfixture、証明木の全応手再検証、ノード/時間比較（未実装 / テスト: なし。tools/alpha_beta は詰み専用の証明探索ではありません）
  - [ ] 対象テストをCTest等に登録し再現手順を記録（未実装 / テスト: なし）
- 仕様（要約）:
  - 攻め側は存在、受け側は全合法応手を見る。
  - 詰み証明、不詰証明、予算切れの unknown を区別する。深さ制限内の不詰と無制限の不詰を混同しない。
  - 千日手、連続王手、打ち歩詰め、合駒、逆王手を扱う。coreの合法手を再利用する。
  - 置換表の履歴依存と循環を検討する。
- テスト観点:
  - 1手詰・3手詰・5手詰を正しく証明すること。
  - 深さ制限内の不詰を無制限の不詰として報告しないこと。
  - 違法手を含む入力を拒否すること。
- 設計書: 未作成。関連: 外部文献（本文に記載の DOI・URL 参照）。
- 実装場所の探し方:
  - (1) `rg -l "#191\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "df_?pn|mate_search|proof"`: 該当なし
  - (3) `rg -l "AndOrSearch|ProofSearch|DfPn"`: 該当なし
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/191

### #190 つめるやつ: 独立した寄せ・必至・詰み特化AIの設計

- 確認日: 2026-12-17
- 分類: 強さ（根拠: 「相手の逃れを消し勝ちを確定する専用設計」「勝ちを確定」）
- 目的（本文より）: 「公式AI「かたいやつ」(#15, #52–54, #70–72) と対になる独立AI「つめるやつ」を設計する。防御評価との加重合成や切替を目的とせず、相手の逃れを消し勝ちを確定する専用設計とする。」
- 完了条件（状態つき）:
  - [ ] 日本語正本 `doc/ai/tsumeru_yatsu/` に目的、境界、探索・学習方針を記録（未作成 / テスト: なし）
  - [ ] 各子タスクの依存順・検証条件を整理（未作成 / テスト: なし。子 Issue は #191〜#196）
  - [ ] 通常対局での専用AIとしての動作と再現可能な評価（未実装 / テスト: なし）
- 仕様（要約）:
  - 詰み証明、必至・詰めろ、寄せ評価、通常対局での攻撃準備、専用教師・性能測定を分割する。
  - Player API の観測境界を守り、合法手は AI 側で生成し、core / runtime が最終検証する。
  - 防御特化評価を混ぜない。
  - かたいやつとの統合、既存AIの評価変更、強さの数値目標の無根拠な確定は非対象。
- テスト観点:
  - 通常対局で専用AIとして動作し、評価が再現できること。
  - 防御評価が混ざっていないこと。
- 設計書: 未作成（`doc/ai/tsumeru_yatsu/` は存在しません）。関連: [ENGINE_RUNTIME](../specifications/ENGINE_RUNTIME.md)
- 実装場所の探し方:
  - (1) `rg -l "#190\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "tsume|hissi"`: 該当なし
  - (3) `rg -l "TsumeruYatsu|tsumeru"`: 該当なし
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/190

### #169 実装をサブエージェントに任せる仕組みの追加と追跡

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「実装はサブエージェントが行う仕組み」「追跡します」。開発運用の仕組みです）
- 目的（本文に記載なし。見出し「目的」はありません。冒頭の記述: 「実装はサブエージェントが行う仕組み（`.claude/agents/implementer*.md`、`.claude/hooks/delegate_impl.py`、PreToolUse 登録）の追加と、その後の調整を追跡します。」）
- 完了条件（状態つき）:
  - [x] 追加PRがmainへマージされている（実装場所: .claude/hooks/delegate_impl.py。マージ: git log の `9a4fd23 Merge pull request #168`。テスト: なし）
  - [ ] 追加PRのCIが成功している（未確認のため未実装扱い / テスト: なし）
  - [ ] クラウド環境の実機で、主担当の直接編集の拒否とサブエージェントの通過を確認（未実施 / テスト: なし）
- 仕様（要約）:
  - 実装は `.claude/agents/implementer*.md` のサブエージェントが行う。
  - `.claude/hooks/delegate_impl.py` が PreToolUse で主担当の直接編集を拒否する。
- テスト観点:
  - 主担当の直接編集が拒否されること（実機確認は未実施）。
  - サブエージェントの編集が通ること（実機確認は未実施）。
- 設計書: 関連は [CODEX_WORKFLOW](../development/CODEX_WORKFLOW.md) です。仕組みの定義は `.claude/agents/implementer.md` にあります。
- 実装場所の探し方:
  - (1) `rg -l "#169\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "implementer|delegate_impl"` を tools・tests・engine で実行: 該当なし。仕組みは `.claude/` にあるため、`.claude/agents/implementer.md` と `.claude/hooks/delegate_impl.py` を直接確認
  - (3) `rg -l "delegate_impl|implementer"` を `.claude/` で実行: .claude/hooks/delegate_impl.py ほか
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/169

### #152 全配布バイナリと成果物にコード署名・Artifact Attestationを導入する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「配布バイナリ」「真正性」「署名」。配布の安全対策が中心です）
- 目的（本文より）: 「Kadoka製ソフトウェアの**配布バイナリだけでなく、配布する成果物そのものの真正性を検証可能にする。**」
- 完了条件（状態つき）:
  - [ ] 共通方針: 実行ファイル以外も含め、ユーザーへ渡る最終成果物そのものを署名または attestation の対象にする（未実装 / テスト: なし）
  - [ ] 共通方針: SHA-256 checksum を生成する（未実装 / テスト: なし）
  - [ ] 共通方針: checksum だけで終わらせず、署名または provenance/attestation で生成元を検証可能にする（未実装 / テスト: なし）
  - [ ] 共通方針: GitHub Actions の成果物は、可能な限り OIDC の keyless な Artifact Attestation / Sigstore 系を使う（未実装 / テスト: なし）
  - [ ] 共通方針: 秘密鍵、PFX、keystore 等をリポジトリへコミットしない（未確認のため未実装扱い / テスト: なし）
  - [ ] 共通方針: CI で署名・attestation の検証を行い、検証不能な配布物は release しない（未実装 / テスト: なし）
  - [ ] 共通方針: README / Release notes にユーザー向け検証方法を記載（未実装 / テスト: なし）
  - [ ] Windows: 公開配布用は信頼された Code Signing Certificate で Authenticode 署名する（未実装 / テスト: なし）
  - [ ] Windows: RFC 3161 timestamp を付与する（未実装 / テスト: なし）
  - [ ] Windows: CI または release gate で署名を検証する（未実装 / テスト: なし）
  - [ ] Windows: Publisher が Unknown にならない配布経路を構築する（未実装 / テスト: なし）
  - [ ] Windows: 自己署名証明書だけを一般公開配布の最終解としない（未確認のため未実装扱い / テスト: なし）
  - [ ] macOS: Developer ID で codesign する（未実装 / テスト: なし）
  - [ ] macOS: 必要な配布物を notarization する（未実装 / テスト: なし）
  - [ ] macOS: .app / .pkg / .dmg 等について配布形態に応じた検証を行う（未実装 / テスト: なし）
  - [ ] macOS: Gatekeeper で正常に検証できることを確認する（未実装 / テスト: なし）
  - [ ] Linux / 汎用 CLI / Archive: Sigstore/cosign の keyless 署名、または GitHub Artifact Attestation を付与する（未実装 / テスト: なし）
  - [ ] Linux / 汎用 CLI / Archive: archive ファイル自体も署名または attestation の対象にする（未実装 / テスト: なし）
  - [ ] Linux / 汎用 CLI / Archive: SHA256SUMS 等の manifest も真正性を検証可能にする（未実装 / テスト: なし）
  - [ ] Android: debug key ではなく release signing key を使う（未実装 / テスト: なし）
  - [ ] Android: APK/AAB の署名検証を CI で行う（未実装 / テスト: なし）
  - [ ] Android: keystore を安全な秘密管理へ置き、リポジトリへ保存しない（未確認のため未実装扱い / テスト: なし）
  - [ ] Android: 配布チャネルに応じて Play App Signing 等を利用する（未実装 / テスト: なし）
  - [ ] Package / Container: Python package、NuGet、npm、crate 等は native provenance / signing と Artifact Attestation を適用する（未実装 / テスト: なし）
  - [ ] Package / Container: container image は digest を固定し、Sigstore/cosign 等で署名する（未実装 / テスト: なし）
  - [ ] Package / Container: SBOM や provenance を成果物との対応で検証できるようにする（未実装 / テスト: なし）
  - [ ] 既存成果物: 現在サポート中の最新版 release / 配布物を調査する（未実装 / テスト: なし）
  - [ ] 既存成果物: 未署名の現行成果物は再 build または再署名・再公開する（未実装 / テスト: なし）
  - [ ] 既存成果物: 再現不能な古い成果物は「未署名・検証不可」と明示する（未実装 / テスト: なし）
  - [ ] 既存成果物: 今後の release pipeline で署名を必須 gate にする（未実装 / テスト: なし）
  - [ ] 完了条件: このリポジトリが生成・公開する成果物の種類を列挙する（未実装 / テスト: なし）
  - [ ] 完了条件: 各成果物に適した署名・attestation 方式を実装する（未実装 / テスト: なし）
  - [ ] 完了条件: 最終成果物自体の SHA-256 と真正性検証が可能（未実装 / テスト: なし）
  - [ ] 完了条件: CI で署名・attestation の検証が成功する（未実装 / テスト: なし）
  - [ ] 完了条件: 鍵・証明書の秘密情報がリポジトリに存在しない（未確認のため未実装扱い / テスト: なし）
  - [ ] 完了条件: ユーザー向けの検証手順が文書化されている（未実装 / テスト: なし）
  - [ ] 完了条件: 現行の公開成果物について対応状況を確認した（未実装 / テスト: なし）
- 仕様（要約）:
  - 対象はバイナリ、ZIP / TAR.GZ / wheel、installer、APK / AAB、container image、GitHub Release asset など、ユーザーへ渡る最終成果物。
  - 署名できない・検証できない配布物は release しない。
  - 秘密鍵・keystore はリポジトリに置かない。
  - 本文は P0 / Stop the line とし、機能開発より優先する。
- テスト観点:
  - CI が署名・attestation を検証し、検証失敗で release を止めること。
  - 成果物と SHA-256 の対応が取れること。
- 設計書: 未作成。関連: [RELEASE_E2E](../release/RELEASE_E2E.md)
- 実装場所の探し方:
  - (1) `rg -l "#152\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "codesign|attestation|sigstore|authenticode"`: 該当なし
  - (3) `rg -l "cosign|Authenticode|attestation"`: 該当なし。`.github/workflows/` にも該当なし
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/152

### #151 Python証明書インシデント対応として pip / certifi / uv / sigstore を更新する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「証明書信頼ストア」「pip」「certifi」「uv」「sigstore」。Python 環境の更新と確認です）
- 目的（本文に記載なし。見出し「目的」はありません。見出し「背景」の記述: 「Python周辺の証明書信頼ストアに関するセキュリティ対応として、現行のPython実行環境・開発環境を更新する。」）
- 完了条件（状態つき）:
  - [ ] 利用する全Python環境でpip更新済み（未実装 / テスト: なし。`pip >= 26.2.2` への固定は tools/requirements-format.txt に無し）
  - [ ] certifi更新済み（未実装 / テスト: なし）
  - [ ] 既存インストールの実CA bundle / trust storeを確認済み（未実施 / テスト: なし。確認記録は doc/development/PYTHON_CERT_INCIDENT_CHECK.md の手順を利用）
  - [ ] 問題対象の証明書チェーンが実利用環境で信頼されないことを確認済み（未実施 / テスト: なし）
  - [ ] uv使用箇所は更新済み、または未使用確認済み（未確認のため未実装扱い / テスト: なし）
  - [ ] sigstore使用箇所は更新済み、または未使用確認済み（未確認のため未実装扱い / テスト: なし）
  - [ ] CI / build / distributionにも反映済み（未実装 / テスト: なし）
  - [ ] テストを実行し、更新による回帰がない（未実施 / テスト: なし）
- 必須対応（本文のチェックボックス）:
  - [ ] `pip >= 26.2.2` へ更新する（未実装 / テスト: なし）
  - [ ] `certifi >= 2026.10.19` へ更新する（未実装 / テスト: なし）
  - [ ] 既存 venv / 開発環境 / 配布用 Python 環境で古い pip・certifi が残っていないか確認する（未実施 / テスト: なし）
  - [ ] CI / GitHub Actions / build script / bootstrap script が古い pip や certifi を固定していないか確認する（未実施 / テスト: なし。`.github/workflows/ci.yml` は pip を未固定で install）
  - [ ] requirements / pyproject / lock file / constraints の古い固定を更新する（未実装 / テスト: なし）
- 既存インストールの確認（本文のチェックボックス）:
  - [ ] 各既存 venv / Python runtime で `certifi.where()` が指す実ファイルを確認する（未実施 / テスト: なし）
  - [ ] 実際の CA bundle で eMudhra / emSign 系の対象証明書チェーンが信頼されない状態になっていることを確認する（未実施 / テスト: なし）
  - [ ] OS の system trust store を使う Python/TLS クライアントがある場合は OS 側の更新状況を確認する（未実施 / テスト: なし）
  - [ ] pip が実際に `pip >= 26.2.2` で使われていることを確認する（未実施 / テスト: なし）
  - [ ] 配布物・組み込み Python・Docker image 等がある場合は、その成果物の中でも同じ確認を行う（未実施 / テスト: なし）
  - [ ] uv / sigstore を使う場合は、実際の trust source / CA bundle / version を確認する（未実施 / テスト: なし）
  - [ ] 古い CA bundle や問題の trust 経路が残っていた環境は、更新・再構築後に再検証する（未実施 / テスト: なし）
- 仕様（要約）:
  - 確認結果には、確認した Python / venv / 成果物、参照している CA bundle または trust store、確認時の version を残す。
  - `python --version`、`python -m pip --version`、`python -c "import certifi; ..."` の結果を記録する。
  - Docker や配布用 runtime は依存ファイルの書き換えだけでなく再 build して確認する。
- テスト観点:
  - 更新後の pip と certifi の version が記録されていること。
  - 更新後も既存テストに回帰がないこと。
- 設計書: [PYTHON_CERT_INCIDENT_CHECK](../development/PYTHON_CERT_INCIDENT_CHECK.md)
- 実装場所の探し方:
  - (1) `rg -l "#151\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "certifi|sigstore"`: 該当なし（pip の一般的な利用箇所のみ）
  - (3) `rg -l "certifi|sigstore|uv "`: 該当なし
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/151

### #149 滞留しているPull Requestを最優先で処理し、PRバックログを解消する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「PRバックログ」「PR件数」「マージ可能」。開発運用の整理です）
- 目的（本文に記載なし。見出し「目的」はありません。近い記述: 「このIssueをP1とし、新規機能開発より先にPRバックログを処理する。」）
- 完了条件（状態つき）:
  - [ ] 全PRのbase/head、Draft/Ready、変更内容、依存関係、重複、既存レビュー・CI・競合を確認する（未実施 / テスト: なし）
  - [ ] 各PRを「マージ可能／要修正／依存待ち／重複・不要／保留」に分類し、次の処理と根拠を残す（未実施 / テスト: なし）
  - [ ] マージ可能なものは必要なテストとレビューを経て統合（未実施 / テスト: なし）
  - [ ] 未完成PRは具体的 blocker と次の行動を記録（未実施 / テスト: なし）
  - [ ] マージ可能なPRが放置されていない（未実施 / テスト: なし）
  - [ ] 競合しているPRは競合解消済み、または明確な blocker が記録されている（未実施 / テスト: なし）
  - [ ] 不要・重複・陳腐化したPRは理由付きで close されている（未実施 / テスト: なし）
  - [ ] open のまま残るPRには、残っている理由と次のアクションが明記されている（未実施 / テスト: なし）
  - [ ] main へ取り込んだPRは CI / テストが成功している（未実施 / テスト: なし）
  - [ ] PRバックログが全件状態管理された状態になっている（未実施 / テスト: なし）
- 仕様（要約）:
  - 処理は PR 番号順ではなく依存関係とマージ順で行う。
  - CI 失敗を無視してマージしない。差分を確認せずに機械的に close しない。
  - 1件マージするたびに残りの競合・CI・前提条件を再確認する。
  - 調査時点の open PR は 10 件。件数は作業開始時に再取得する。
- テスト観点:
  - 各 PR が 5 分類のどれかに状態管理されていること。
  - マージ後の main の CI が成功していること。
- 設計書: [PR_BACKLOG_DECISIONS](../development/PR_BACKLOG_DECISIONS.md)、[PR_WORKFLOW](../development/PR_WORKFLOW.md)
- 実装場所の探し方:
  - (1) `rg -l "#149\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "pr_backlog|backlog"`: 該当なし（tools/pr_metadata_check.py は PR 本文の検査で、バックログ整理ではありません）
  - (3) `rg -l "PullRequest|backlog"`: 該当なし。運用作業のため、コード参照は想定されません
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/149

### #147 将棋AIの積み上げPRを依存順にレビュー・統合する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「PR」「依存関係」「マージ順」。PR 統合の運用です）
- 目的（本文に記載なし。見出し「目的」はありません。近い記述: 「未処理のPull Requestが**20件**ある。実装済みの変更がmainに取り込まれず、さらに後続PRが積み重なっている。」）
- 完了条件（状態つき）:
  - [ ] 当初の20件すべてについて、統合・クローズ・要修正・依存待ちの判断と根拠が記録されている（未実施 / テスト: なし）
  - [ ] マージ可能なものを放置せず処理し、依存待ち・修正待ちを理由に無期限放置しない（未実施 / テスト: なし）
  - [ ] main の CI が確認され、PR 滞留を増やす状態が解消されている（未実施 / テスト: なし）
- P1でやること（本文のチェックボックス）:
  - [ ] 20件の全PRを確認し、マージ可能／修正要／依存PR待ち／不要・重複に分類する（未実施 / テスト: なし）
  - [ ] 各 PR の base/head、依存関係、差分、CI、レビュー状況、コンフリクトを確認する（未実施 / テスト: なし）
  - [ ] main を対象とする PR から優先的にレビューする（未実施 / テスト: なし）
  - [ ] テスト・仕様・安全性を満たす PR は順次マージし、問題のある PR は修正点を明示する（未実施 / テスト: なし）
  - [ ] 同じ機能の重複実装、古い head、不要になった依存ブランチを整理する（未実施 / テスト: なし）
  - [ ] マージ後に main の CI と主要テストを確認する（未実施 / テスト: なし）
  - [ ] 新規 PR を増やす前に既存 PR の処理を優先し、残件と理由を記録する（未実施 / テスト: なし）
- 仕様（要約）:
  - 依存関係の例は #136 → #137 → #139/#138 → #140 → #141 → #144 → #145 など。無検証の一括マージは許可しない。
  - 全体の進捗は #149 へ集約する。
- テスト観点:
  - 依存 PR を親 PR の統合後に base を更新して再検証すること。
- 設計書: [PR_BACKLOG_DECISIONS](../development/PR_BACKLOG_DECISIONS.md)
- 実装場所の探し方:
  - (1) `rg -l "#147\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "pr_backlog|backlog|積み上げ"`: 該当なし
  - (3) `rg -l "PullRequest|backlog"`: 該当なし。運用作業のため、コード参照は想定されません
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/147

### #109 AI Tools: 学習データフォルダ再帰Importを実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「学習データフォルダ再帰Import」「配下」「import summary」）
- 目的（本文より）: 「ユーザーが学習データの親フォルダを1つ選択するだけで、配下に分かれて保存された複数対局データをまとめてAI Toolsへimportできるようにする。」
- 完了条件（状態つき）:
  - [x] recursive importer（実装場所: tools/training_parser/include/kadoka/training/recursive_importer.hpp:import_folder / テスト: tests/recursive_training_importer_test.cpp）
  - [x] Core schema autodetect（実装場所: tools/training_parser/src/recursive_importer.cpp の "kadoka.board_state" / "kadoka.game_aux" 判定 / テスト: tests/recursive_training_importer_test.cpp）
  - [x] multi-game import（実装場所: tools/training_parser/include/kadoka/training/recursive_importer.hpp:import_folder / テスト: tests/recursive_training_importer_test.cpp）
  - [ ] partial failure handling（未確認のため未実装扱い / テスト: なし）
  - [x] summary（実装場所: tools/training_parser/include/kadoka/training/recursive_importer.hpp:ImportSummary / テスト: tests/recursive_training_importer_test.cpp）
  - [ ] provenance（source path 保持は未確認のため未実装扱い / テスト: なし）
  - [x] tests（実装場所: tests/recursive_training_importer_test.cpp）
- 仕様（要約）:
  - 入力は親フォルダ。配下を再帰的に探索し、JSON / JSONL を発見する。
  - 重複 game_id は検出する。壊れた対局や欠けたペアは warning にし、他の正常な対局は可能な範囲で import する。
  - サポート外のファイルは skip する。
  - 全ファイルをメモリへ載せず stream 処理する。Parser 本体は #11 を利用する。
  - archive（zip 等）import と GUI は非対象。
- テスト観点:
  - 1 game folder、nested multiple games、mixed unrelated files、missing pair、duplicate game_id、malformed one game + valid other games、deterministic ordering、large fixture の streaming。
- 設計書: [RECURSIVE_TRAINING_IMPORT_V1](../training/RECURSIVE_TRAINING_IMPORT_V1.md)
- 実装場所の探し方:
  - (1) `rg -l "#109\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "recursive|recursive_import"`: tools/training_parser/src/recursive_importer.cpp、tests/recursive_training_importer_test.cpp
  - (3) `rg -l "RecursiveImporter|import_folder|ImportSummary"`: tools/training_parser/include/kadoka/training/recursive_importer.hpp
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/109

### #105 人手による1.0.0リリース確認手順を日本語で文書化する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「リリース確認手順」「証跡」「sign-off」。リリース検証の運用です）
- 目的（本文より）: 「自動テストだけでは確認しきれない操作感・表示・実用性を、リリース前にユーザー本人が再現可能な手順で確認できるようにする。」
- 完了条件（状態つき）:
  - [x] release manual checklist（実装場所: doc/release/1.0.0-manual-checklist.md）
  - [x] step-by-step手順（実装場所: doc/release/1.0.0-manual-checklist.md の「確認項目」1〜11）
  - [x] expected result（実装場所: doc/release/1.0.0-manual-checklist.md の各項目の期待結果）
  - [x] evidence保存方法（実装場所: doc/release/1.0.0-manual-checklist.md の「証跡の保存先」）
  - [x] sign-off欄（実装場所: doc/release/1.0.0-manual-checklist.md の「記録と sign-off」）
- 仕様（要約）:
  - 必須確認は、1局指す、AIと対戦、違法手、時間表示、学習データ出力、UIからモデル作成、作成モデルの対局参加、AI同士の仮対戦、BoardState / GameAux の確認、UI の導線、エラー表示の11項目。
  - 各項目に前提条件、操作手順、期待結果、保存すべき証跡、Pass/Fail 記録欄を置く。
  - リリースごとに同じ手順を再実行できるようにする。
- テスト観点:
  - 文書の 11 項目すべてに Pass/Fail 欄と証跡の欄があること。
  - 文書の内容が doc/release/1.0.0.md の判定方法と矛盾しないこと。
- 設計書: [1.0.0-manual-checklist](../release/1.0.0-manual-checklist.md)、[1.0.0](../release/1.0.0.md)
- 実装場所の探し方:
  - (1) `rg -l "#105\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "manual_checklist|release"`: tools/release_e2e/run_release_e2e.sh（自動部分）
  - (3) `rg -l "ManualChecklist|manual_checklist"`: 該当なし（文書のみ）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/105

### #104 1.0.0 リリース前自動E2E Test Suiteを実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「自動テスト」「E2E」「test report artifact」「release blocker」）
- 目的（本文より）: 「通常CIより広く・重い1.0.0リリース用自動テストを定義し、release candidateごとに実行する。」
- 完了条件（状態つき）:
  - [x] release workflow（実装場所: .github/workflows/release-e2e.yml）
  - [ ] full E2E suite（未確認のため未実装扱い。実装範囲の13項目を網羅したことは未確認です。実装場所: tools/release_e2e/run_release_e2e.sh）
  - [ ] report（未実装 / テスト: なし）
  - [ ] release blocker判定（未実装 / テスト: なし。doc/release/1.0.0.md の「リリース停止条件」は文書のみ）
- 仕様（要約）:
  - 範囲は clean install/build、人間対局基本フロー、複数AI対局、学習データ出力、実 Training test、ユーザーモデル作成、load/play、複数局の仮対戦、GameHistory 整合性、UI Analyzer full profile、Model Hub の基本フロー、crash/error recovery、test report artifact。
  - 通常 CI に向かない時間のかかる検証をここに置く。
  - release blocker となる失敗を明確にする。
- テスト観点:
  - release candidate artifact そのものに対して実行されること。
  - 失敗時に release blocker と判定されること。
- 設計書: [RELEASE_E2E](../release/RELEASE_E2E.md)、[RELEASE_E2E_RUNBOOK](../release/RELEASE_E2E_RUNBOOK.md)、[ADR 0001](../adr/0001-release-e2e-runner.md)
- 実装場所の探し方:
  - (1) `rg -l "#104\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "e2e|release_e2e"`: tools/release_e2e/run_release_e2e.sh、tools/user_model_e2e/
  - (3) `rg -l "ReleaseE2E|release_e2e"`: tools/release_e2e/run_release_e2e.sh
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/104

### #103 UI Analyzer v1を実装し主要画面を通常CIで検査する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「UI Analyzer」「通常CI接続」「analyzer report artifact」）
- 目的（本文より）: 「UIの分かりにくさ・レイアウト破綻・必須操作欠落を機械的に検出するUI Analyzerを実装する。」
- 完了条件（状態つき）:
  - [ ] analyzer CLI（未実装 / テスト: なし）
  - [ ] machine-readable report（未実装 / テスト: なし）
  - [ ] CI job（未実装 / テスト: なし）
  - [ ] major screen fixtures（未実装 / テスト: なし）
  - [ ] obvious layout/control regression で fail（未実装 / テスト: なし）
- 仕様（要約）:
  - 検査は主要画面の起動とキャプチャ、control の存在、label、画面外 overflow・overlap、disabled の主要操作、エラー表示領域、複数の代表 window size。
  - 対象は Game UI、AI作成UI、学習/仮対戦UI、Model Hub 主要画面。
  - 人間の使いやすさを完全自動判定することは非対象。
- テスト観点:
  - 明らかな layout 破綻や control の欠落で fail すること。
  - 同じ入力で report が再現すること。
- 設計書: [UI_ANALYZER_V1](../ui/UI_ANALYZER_V1.md)
- 実装場所の探し方:
  - (1) `rg -l "#103\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "ui_analyzer|analyzer"`: 該当なし（設計書 doc/ui/UI_ANALYZER_V1.md のみ）
  - (3) `rg -l "UiAnalyzer|AnalyzerReport"`: 該当なし
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/103

### #102 Player JSON / GameHistory JSONL 入出力回帰テストを通常CIへ追加する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「JSON/JSONL互換性」「通常CIで常時検証」「回帰テスト」）
- 目的（本文より）: 「学習・評価の基盤となるJSON/JSONL互換性を通常CIで常時検証する。」
- 完了条件（状態つき）:
  - [x] fixture固定（実装場所: tests/fixtures/wire_v1/ の player_observation\*.json、board_state.jsonl、game_aux.jsonl / テスト: tests/fixtures/wire_v1/）
  - [x] round-trip CI（実装場所: tools/wire_compat/main.cpp:validate_player_fixtures / CI: .github/workflows/ci.yml の kadoka_wire_compat）
  - [x] compatibility regression CI（実装場所: tools/wire_compat/main.cpp / CI: .github/workflows/ci.yml の kadoka_wire_compat、.github/workflows/windows-build.yml）
- 仕様（要約）:
  - 対象は PlayerObservation / Action / ActionResult の fixture、BoardState / GameAux の JSONL fixture。
  - encode/decode の round-trip、schema / version の検証、未知の optional field の許容、game_id + ply の join、illegal action で ply が変わらないこと、clock の round-trip を見る。
- テスト観点:
  - unknown optional field を含む fixture が読めること。
  - unsupported version が拒否されること。
- 設計書: [WIRE_COMPATIBILITY_FIXTURES](../specifications/WIRE_COMPATIBILITY_FIXTURES.md)
- 実装場所の探し方:
  - (1) `rg -l "#102\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "round_trip|roundtrip|jsonl"`: tests/game_history_test.cpp、tests/training_parser_test.cpp など
  - (3) `rg -l "validate_player_fixtures|wire_compat"`: tools/wire_compat/main.cpp
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/102

### #101 ユーザーモデル作成→登録→AI対戦 E2E Smoke Testを追加する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「E2E Smoke Test」「軽量確認」「CI」）
- 目的（本文より）: 「「ユーザーがモデルを作成し、そのモデルが実際に将棋をプレイできる」ことを通常CIで軽量確認する。」
- 完了条件（状態つき）:
  - [x] create（実装場所: tools/user_model_e2e/src/pipeline.cpp:train_and_register / テスト: tools/user_model_e2e/main.cpp）
  - [x] register（実装場所: tools/user_model_e2e/main.cpp の registry 登録 / テスト: tools/user_model_e2e/main.cpp）
  - [x] load（実装場所: tools/user_model_e2e/src/pipeline.cpp:load_registered_engine / テスト: tools/user_model_e2e/main.cpp）
  - [x] play（実装場所: tools/user_model_e2e/main.cpp の Player API 経由の対局 / テスト: tools/user_model_e2e/main.cpp）
  - [ ] history output（未確認のため未実装扱い / テスト: なし）
  - [ ] CI green（CI の step は .github/workflows/ci.yml に存在しますが、緑の確認は未実施 / テスト: なし）
- 仕様（要約）:
  - tiny dataset、reference training pipeline、model package / registry 登録、作成モデルを Player / AI として起動、reference opponent と短い対戦、少なくとも 1 回 PlayerAction を返す、illegal でも API semantics に従って継続する、対局結果と履歴の出力。
- テスト観点:
  - 作成モデルが 1 手以上の action を返すこと。
  - 作成モデルが illegal を返さないこと（main.cpp で確認）。
- 設計書: [USER_MODEL_E2E_V1](../model_hub/USER_MODEL_E2E_V1.md)
- 実装場所の探し方:
  - (1) `rg -l "#101\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "user_model_e2e|e2e"`: tools/user_model_e2e/、tests/kadoka_best_manifest_test.cpp など
  - (3) `rg -l "train_and_register|load_registered_engine"`: tools/user_model_e2e/src/pipeline.cpp
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/101

### #100 軽量Training Smoke Testを通常CIへ追加する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「Training Smoke Test」「通常CI」「checkpoint save/load」）
- 目的（本文より）: 「学習コードが「import/buildは通るが実際には1stepも学習できない」状態を防ぐため、CI Runner上で完走する小規模Training Smoke Testを毎回実行する。」
- 完了条件（状態つき）:
  - [x] CI上でtiny training完走（実装場所: .github/workflows/ci.yml の "Installed training smoke" / テスト: tools/reference_trainer/smoke/main.cpp）
  - [ ] checkpoint再読込（未確認のため未実装扱い / テスト: なし。保存は tools/trainer_v1/src/trainer_v1.cpp:save_trainer_checkpoint）
  - [ ] inference成功（未確認のため未実装扱い / テスト: なし）
  - [x] failure時artifact/log取得（実装場所: .github/workflows/ci.yml の "Upload training smoke output on failure" / テスト: なし）
- 仕様（要約）:
  - tiny fixture dataset、CPU 前提の小モデル、数 step のみ train、loss / metric が finite であること、checkpoint の save / load、inference を 1 回以上、deterministic seed。
  - GPU 必須にしない。大規模学習をしない。CI 時間を過度に増やさない。
- テスト観点:
  - loss と metric が finite であること。
  - checkpoint 再読込後に inference が成功すること。
- 設計書: [REFERENCE_TRAINER_V1](../training/REFERENCE_TRAINER_V1.md)、[TRAINER_V1](../training/TRAINER_V1.md)
- 実装場所の探し方:
  - (1) `rg -l "#100\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "trainer_v1|smoke"`: tools/trainer_v1/、tools/reference_trainer/smoke/main.cpp、tests/trainer_v1_test.cpp
  - (3) `rg -l "training_smoke|TrainerSmoke"`: tools/reference_trainer/smoke/main.cpp、tools/release_e2e/run_release_e2e.sh
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/100

### #99 学習・評価UI: 学習用出力生成とAI仮対戦を実行できる画面を実装する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「UIから実行」「画面」「progress」。UI の実装が中心です）
- 目的（本文より）: 「ユーザーが学習データ生成とAI同士の仮対戦 / 評価対戦をUIから実行できるようにする。」
- 完了条件（状態つき）:
  - [ ] 仮対戦実行（未実装 / テスト: なし）
  - [ ] 履歴出力（未実装 / テスト: なし）
  - [ ] 結果確認（未実装 / テスト: なし）
  - [ ] UI tests（未実装 / テスト: なし。tests/ui_alpha_beta_preset_test.py は別の画面です）
  - [ ] UI Analyzer対象化（未実装 / テスト: なし）
- 仕様（要約）:
  - 対局参加モデルの選択、対局数・seed・時間設定、学習用 BoardState / GameAux 出力の ON/OFF、仮対戦の開始と停止、progress、勝敗・中断・エラーの概要、出力先の表示、完了後に Dataset / 学習工程へ進む導線。
  - 高度なリーグ管理 UI と全 Rating の可視化は非対象。
- テスト観点:
  - 停止操作で安全に中断できること。
  - 出力先が表示されること。
- 設計書: 未作成。関連: [ALPHA_BETA_PRESET_UI_V1](../ui/ALPHA_BETA_PRESET_UI_V1.md)（別画面の設計）
- 実装場所の探し方:
  - (1) `rg -l "#99\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "training_ui|league_ui|ui_server"`: tools/ui_server/serve.py（alpha beta preset の画面のみ）
  - (3) `rg -l "GameUI|TrainingUi|AiCreationUi"`: 該当なし
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/99

### #98 AI作成UI: データ選択からモデル生成までの基本フローを実装する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「フォルダ選択」「学習開始」「UI」「誤操作防止」。UI の基本フローです）
- 目的（本文より）: 「ユーザーが内部Pipeline詳細を理解していなくても、基本設定から学習済みモデルを作成できるUIを実装する。」
- 完了条件（状態つき）:
  - [ ] フォルダ選択import（未実装 / テスト: なし。取り込み処理は tools/training_parser/src/recursive_importer.cpp にあるが UI 導線は未実装）
  - [ ] 基本フローでモデル作成可能（未実装 / テスト: なし）
  - [ ] 推奨プリセットあり（未実装 / テスト: なし）
  - [ ] 失敗理由表示（未実装 / テスト: なし）
  - [ ] 作成モデルをModel Registryへ登録（未実装 / テスト: なし。登録機能は tools/model_registry にあるが UI 導線は未実装）
  - [ ] UI tests（未実装 / テスト: なし）
  - [ ] UI Analyzer対象化（未実装 / テスト: なし）
- 仕様（要約）:
  - 入力データの親フォルダを選ぶ操作から始められること。配下の対局サブフォルダをまとめて読むこと。
  - Core の BoardState / GameAux 形式を最優先で自動認識すること。
  - 高度な Parser 設定を必須にしない。全パラメータの GUI 化は非対象。
- テスト観点:
  - 親フォルダ選択だけでモデルが作成できること。
  - 失敗理由が画面に表示されること。
- 設計書: 未作成。関連: [TRAINING_TEMPLATE_REGISTRY](../specifications/TRAINING_TEMPLATE_REGISTRY.md)
- 実装場所の探し方:
  - (1) `rg -l "#98\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "ai_creation|create_model|ui_server"`: tools/ui_server/serve.py（画面は alpha beta preset のみ）
  - (3) `rg -l "AiCreationUi"`: 該当なし
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/98

### #97 Game UI: 人間が将棋を1局完了できる基本対局画面を実装する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「基本対局画面」「盤面表示」「成り選択」。UI の実装が中心です）
- 目的（本文より）: 「1.0.0で、人間が通常の将棋ソフトとして1局を開始・操作・終了できる基本Game UIを実装する。」
- 完了条件（状態つき）:
  - [ ] 人間が1局完了可能（未実装 / テスト: なし）
  - [ ] 主要状態が視認可能（未実装 / テスト: なし）
  - [ ] UI tests（未実装 / テスト: なし）
  - [ ] UI Analyzer対象化（未実装 / テスト: なし）
- 仕様（要約）:
  - 盤面、持ち駒、手番、見える時間情報、駒選択・移動・持ち駒打ち、成り選択、投了、違法手表示（#87）、終局結果、新規対局・再対局の導線。
  - AI作成UI、Model Hub 詳細 UI、演出は非対象。
- テスト観点:
  - 開始から複数手、終局までの操作が通ること。
  - 持ち駒、成り、違法手、投了、keyboard / mouse の基本操作。
- 設計書: 未作成。関連: [ENGINE_RUNTIME](../specifications/ENGINE_RUNTIME.md)
- 実装場所の探し方:
  - (1) `rg -l "#97\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "game_ui|GameUI|ui_server"`: tools/ui_server/serve.py（alpha beta preset の画面のみ）
  - (3) `rg -l "GameUI"`: 該当なし
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/97

### #96 リリース到達条件を日本語正本として定義する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「1.0.0 必須到達条件」「リリース仕様」「release blocker」。仕様文書の作成が中心です）
- 目的（本文より）: 「Kadoka Shougi AI 1.0.0 の完成条件を日本語正本のリリース仕様として固定する。」
- 完了条件（状態つき）:
  - [x] 日本語正本の1.0.0 criteria（実装場所: doc/release/1.0.0.md）
  - [x] Issue対応表（実装場所: doc/release/1.0.0.md の「必須到達条件とIssue・テスト対応表」）
  - [x] test対応表（実装場所: doc/release/1.0.0.md の「必須到達条件とIssue・テスト対応表」）
  - [x] release blocker判定方法（実装場所: doc/release/1.0.0.md の「リリース停止条件」）
- 仕様（要約）:
  - 必須到達条件は、人間が将棋をプレイできること、AI が将棋をプレイできること、学習機能、モデル作成、作成モデルの対局参加、初心者向けの導線、学習用出力、仮対戦、UI の分かりやすさ、CI・リリーステスト・手動確認の責務。
  - 対応表と判定用のチェックリストを用意する。
  - 各機能の実装は非対象。
- テスト観点:
  - 各到達条件に Issue とテストの対応があること。
- 設計書: [1.0.0](../release/1.0.0.md)
- 実装場所の探し方:
  - (1) `rg -l "#96\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "release_criteria|1\.0\.0"`: doc/release/1.0.0.md（コード参照は tests/kadoka_model_registry_test.cpp など）
  - (3) `rg -l "ReleaseCriteria"`: 該当なし（文書のみ）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/96

### #95 doc内README・索引・図表説明を日本語正本へ移行する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「README」「索引」「図表説明」「日本語正本」。文書の作業です）
- 目的（本文より）: 「本文以外に残る英語のREADME、索引、図表説明、ディレクトリ案内を日本語正本へ移行し、doc全体で言語方針を統一する。」
- 完了条件（状態つき）:
  - [ ] README/索引の日本語化（未完了の可能性があるため未実装扱い。doc/diagrams/README.md は日本語の行が少ない状態です / テスト: なし）
  - [ ] 図表説明の日本語化（未確認のため未実装扱い / テスト: なし）
  - [ ] doc navigation整合（未確認のため未実装扱い / テスト: なし）
  - [ ] dead linkなし（tools/check_links.py の実行結果は未確認のため未実装扱い / テスト: なし）
- 仕様（要約）:
  - 対象は doc 配下の README、doc/diagrams/ の説明文、索引、ディレクトリ用途説明、英語のみの短い補助 Markdown。
  - 日本語版を正本とする。ファイル名や技術用語は英語のまま可。
  - 主要本文（#90）と開発文書、AI・Training・Model Hub 本文は非対象。
- テスト観点:
  - 日本語化後も dead link がないこと（tools/check_links.py）。
- 設計書: 対象は [doc/diagrams/README.md](../diagrams/README.md) と [doc/README.md](../README.md)
- 実装場所の探し方:
  - (1) `rg -l "#95\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "readme|diagram"`: 該当なし（文書の作業です）
  - (3) `rg -l "README|索引"`: 該当なし（コードの参照は想定されません）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/95

### #94 Model Hub・AI Package・Security文書を日本語正本へ移行する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「日本語正本」「Security Profile」「trust」。文書の移行と用語統一が中心です）
- 目的（本文より）: 「Model Hub、AI Package、AI Runner、Security関連の既存文書を日本語正本へ移行する。」
- 完了条件（状態つき）:
  - [ ] 対象文書の日本語化（未完了のため未実装扱い。doc/security/ は存在しません / テスト: なし）
  - [ ] Core / Model Hub / Runner責務境界の整合確認（未実施 / テスト: なし）
  - [ ] Security Profile / trust / permission用語統一（未実施 / テスト: なし）
  - [ ] リンク切れなし（tools/check_links.py の実行結果は未確認のため未実装扱い / テスト: なし）
- 仕様（要約）:
  - 対象は doc/model_hub/、doc/security/、AI Package の manifest / permissions / resource / trust、AI Runner / sandbox / external process / script transport 関連文書。
  - permission 名、schema field、API 名は英語のまま可。英語版は補助。
  - 「ゲーム本体は AI Package をロードしない」という責務境界を維持する。
- テスト観点:
  - 日本語化後も責務境界の記述が矛盾しないこと。
- 設計書: [MODEL_REGISTRY_V1](../model_hub/MODEL_REGISTRY_V1.md)、[AI_PACKAGE_MANIFEST_PERMISSIONS](../specifications/AI_PACKAGE_MANIFEST_PERMISSIONS.md)、[AI_PACKAGE_SANDBOX_BACKEND](../specifications/AI_PACKAGE_SANDBOX_BACKEND.md)
- 実装場所の探し方:
  - (1) `rg -l "#94\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "model_hub|security|trust"`: tools/model_registry/ など（実装）
  - (3) `rg -l "TrustStore|SecurityProfile"`: tools/model_registry/include/kadoka/model_registry/model_hub_trust_store.hpp など（文書の移行とは別）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/94

### #93 AIモデル・各AIファミリー文書を日本語正本へ移行する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「日本語正本」「キャラクター名・正式名称は既存決定を維持」。文書の移行です）
- 目的（本文より）: 「各AIファミリーおよびモデル構成に関する既存文書を日本語正本へ移行する。」
- 完了条件（状態つき）:
  - [ ] 対象文書の日本語化（未完了のため未実装扱い / テスト: なし）
  - [ ] AIごとの役割・学習方針とIssue整合（未実施 / テスト: なし）
  - [ ] 最新Player API方針と整合（未実施 / テスト: なし）
  - [ ] リンク切れなし（未確認のため未実装扱い / テスト: なし）
- 仕様（要約）:
  - 対象は Evaluate、Hyper Fast、Mine Learning / 湯のみコウモリ、Tree AI / 願いの大樹、かたいやつ、賢者メリースライム、Super Star、Kadoka Best AI、かどか / まる、doc/ai/ 配下の英語文書。
  - キャラクター名と正式名称は既存決定を維持する。algorithm、class、schema 名は英語のままでよい。
  - Player API から合法手や履歴を受け取る前提を持ち込まない。
- テスト観点:
  - 名称が既存決定と一致していること。
  - Player API の記述が最新方針と一致していること。
- 設計書: [PATH_HISTORY_V1](../ai/mine_learning/PATH_HISTORY_V1.md)、[PURE_TREE_V1](../ai/tree/PURE_TREE_V1.md)
- 実装場所の探し方:
  - (1) `rg -l "#93\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "family|mine_learning|tree"`: 実装の tools/pure_tree/ など（文書の移行とは別）
  - (3) `rg -l "AiFamily"`: 該当なし（文書のみ）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/93

### #92 学習・Dataset・AI作成ツールドキュメントを日本語正本へ移行する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「日本語正本」「用語統一」「ドキュメント」。文書の移行です）
- 目的（本文より）: 「学習基盤、Dataset Pool、AI作成ツールに関する既存ドキュメントを日本語正本へ移行する。」
- 完了条件（状態つき）:
  - [ ] 対象文書の日本語化（未完了のため未実装扱い / テスト: なし。doc/training/TRAINER_V1.md は日本語の行が一部のみです）
  - [ ] 用語統一（未実施 / テスト: なし）
  - [ ] GameHistory/Data系仕様との整合確認（未実施 / テスト: なし）
  - [ ] リンク切れなし（未確認のため未実装扱い / テスト: なし）
- 仕様（要約）:
  - 対象は doc/training/ 配下、Dataset / provenance / recipe / checkpoint 関連、AI作成ツールの Parser / Preprocess / Split / Trainer / Selector / Pipeline 関連、学習データ生成・relabel・confidence 関連。
  - schema 名、field 名、API 名は英語のままでよい。
  - 実装変更は非対象。
- テスト観点:
  - GameHistory、BoardState、GameAux の記述が最新仕様と一致すること。
- 設計書: [DATASET_REGISTRY_V1](../training/DATASET_REGISTRY_V1.md)、[TRAINING_RECIPE_V1](../training/TRAINING_RECIPE_V1.md)
- 実装場所の探し方:
  - (1) `rg -l "#92\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "dataset_registry|training_recipe"`: tools/dataset_registry/ など（実装）
  - (3) `rg -l "DatasetRegistry"`: 文書の移行は対象外のため、コード参照の確認は不要
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/92

### #91 開発・Codex向けドキュメントを日本語正本へ移行する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「日本語正本」「開発者向け」「Codex向け」。文書の移行です）
- 目的（本文より）: 「開発者向け・Codex向けの既存ドキュメントを日本語正本へ移行する。」
- 完了条件（状態つき）:
  - [ ] 対象文書の日本語化（未完了のため未実装扱い / テスト: なし。doc/development/coding-guidelines.md は日本語の行が少ない状態です）
  - [ ] 日本語正本表記（未実施 / テスト: なし）
  - [ ] リンク切れなし（未確認のため未実装扱い / テスト: なし）
  - [ ] 開発手順の内容整合確認（未実施 / テスト: なし）
- 仕様（要約）:
  - 対象は doc/development/ 配下、AI_CONTEXT.md、Context Routing、Codex workflow、coding conventions。
  - 内容が一致しないときは日本語版を正とする。
  - コードコメントの全面翻訳と外部標準の翻訳は非対象。
- テスト観点:
  - 開発手順の記述が現在の運用と一致すること。
- 設計書: [CODEX_WORKFLOW](../development/CODEX_WORKFLOW.md)、[coding-guidelines](../development/coding-guidelines.md)、[CONTEXT_ROUTING](../architecture/CONTEXT_ROUTING.md)
- 実装場所の探し方:
  - (1) `rg -l "#91\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "codex|coding|context_route"`: tools/context_route.py（文書の参照）
  - (3) `rg -l "ContextRouting"`: 該当なし（文書のみ）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/91

### #90 主要設計・仕様ドキュメントを日本語正本へ移行する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「日本語正本」「英語中心」「意味を変えない」。文書の移行です）
- 目的（本文より）: 「現在英語中心になっている主要設計・仕様書を、日本語で読める正本へ移行する。」
- 完了条件（状態つき）:
  - [x] 上記主要docの日本語化（実装場所: doc/architecture/ARCHITECTURE.md、doc/specifications/ENGINE_RUNTIME.ja.md、HEADLESS_MATCH_RUNTIME.ja.md、PLAYER_JSON_AND_GAME_HISTORY.md、LEGAL_MOVE_GENERATION.md、MOVE_GENERATION.md、doc/architecture/SIBLING_PROJECT_ALIGNMENT.md / テスト: python3 -I tools/check_docs.py doc、check_links、check_shortcuts）
  - [x] 日本語版を正本として明記（実装場所: 上記7文書の冒頭または本文の「正本」注記。旧名 ENGINE_RUNTIME.md・HEADLESS_MATCH_RUNTIME.md は日本語正本への案内ページ / テスト: check_docs）
  - [x] READMEのリンク更新（実装場所: doc/README.md、AI_CONTEXT.md、README.md、RUNTIME_CORE_ADAPTER_BOUNDARY.md、ENGINE_RUNTIME.md の参照を .ja.md へ / テスト: check_links）
  - [x] 内容整合確認（実装場所: 文書内容の突合。ARCHITECTURE・PLAYER_JSON・LEGAL・MOVE_GENERATION は全文、ENGINE_RUNTIME.ja.md・HEADLESS_MATCH_RUNTIME.ja.md・SIBLING は全文を読み、Player API / 違法手 / 履歴 / Core 責務と結果語彙（GameEndReason・MatchResult）の用語が一致することを確認。コードとの突合は完了条件の外 / テスト: python3 tools/check_docs.py doc、check_links（全文書）、check_shortcuts）
- 仕様（要約）:
  - 対象は doc/architecture/ARCHITECTURE.md、doc/specifications/ENGINE_RUNTIME.md、HEADLESS_MATCH_RUNTIME.md、PLAYER_JSON_AND_GAME_HISTORY.md、LEGAL_MOVE_GENERATION.md、MOVE_GENERATION.md、doc/architecture/SIBLING_PROJECT_ALIGNMENT.md。
  - 意味を変えない。技術用語と API 名は英語のままでよい。
  - 全 doc の一括翻訳とコードコメントの全面翻訳は非対象。
- テスト観点:
  - リンク切れがないこと。
  - Player API、違法手、履歴出力、Core 責務の記述が最新方針と一致すること。
- 設計書: [ARCHITECTURE](../architecture/ARCHITECTURE.md)、[ENGINE_RUNTIME](../specifications/ENGINE_RUNTIME.md)、[PLAYER_JSON_AND_GAME_HISTORY](../specifications/PLAYER_JSON_AND_GAME_HISTORY.md)
- 実装場所の探し方:
  - (1) `rg -l "#90\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "document language|日本語正本"`: 該当なし（文書の作業です）
  - (3) `rg -l "ARCHITECTURE|ENGINE_RUNTIME"`: 該当なし（文書の参照のみ）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/90

### #88 AI Package: JSON PlayerObservation parser reference実装を追加する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「reference parser」「AI Package へ同梱」「internal board」）
- 目的（本文より）: 「Kadoka Game APIのJSON PlayerObservationをAI Package内部盤面へ変換するreference parserを用意し、AIへ内蔵・配布できるようにする。」
- 完了条件（状態つき）:
  - [x] reference JSON parser（実装場所: ai_package/include/kadoka/ai_package/json_player_observation_parser.hpp:JsonPlayerObservationParser / テスト: tests/ai_package_json_observation_parser_test.cpp）
  - [x] version validation（実装場所: ai_package/src/json_player_observation_parser.cpp / テスト: tests/ai_package_json_observation_parser_test.cpp。unsupported version の fixture あり）
  - [x] internal board conversion（実装場所: ai_package/include/kadoka/ai_package/json_player_observation_parser.hpp:JsonPlayerObservationParser / テスト: tests/ai_package_json_observation_parser_test.cpp）
  - [x] tests（実装場所: tests/ai_package_json_observation_parser_test.cpp）
- 仕様（要約）:
  - JSON schema version を判定する。board、hands、side_to_move を parse する。visible time information を parse する。
  - invalid / incomplete JSON はエラーにする。
  - JSON を探索内部の表現として強制しない。画面認識の入力も同じ internal board state へ合流できる。
  - legal move list、check flag、repetition history を入力として要求しない。
- テスト観点:
  - invalid / incomplete JSON がエラーになること。
  - 未知の version が拒否されること。
- 設計書: [PLAYER_OBSERVATION_PARSER](../ai/integration/PLAYER_OBSERVATION_PARSER.md)
- 実装場所の探し方:
  - (1) `rg -l "#88\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "PlayerObservation|player_observation"`: ai_package/src/json_player_observation_parser.cpp、tests/ai_package_json_observation_parser_test.cpp
  - (3) `rg -l "JsonPlayerObservationParser"`: ai_package/include/kadoka/ai_package/json_player_observation_parser.hpp
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/88

### #87 Game UI: 違法手を表示し盤面を変更せず再操作可能にする

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「違法手を表示」「再操作」「表示/発話フック」。UI の挙動が中心です）
- 目的（本文より）: 「Human/AIが違法な指し手を返した場合、ゲーム画面上でその事実を明示し、盤面を変更せず同じ手番のまま再操作できるようにする。」
- 完了条件（状態つき）:
  - [ ] illegal表示（未実装 / テスト: なし。API 側の応答は runtime/src/player_api.cpp:ActionResultStatus::Illegal）
  - [ ] board/turn不変（未確認のため未実装扱い / テスト: なし）
  - [ ] retry可能（未実装 / テスト: なし）
  - [ ] tests（未実装 / テスト: なし）
- 仕様（要約）:
  - ActionResult が illegal のとき、UI に表示する。
  - 盤面と手番は変えない。terminal result を生成しない。違法手を理由に自動敗北させない。
  - API、GUI、CLI で同じ ActionResult の意味を使う。
  - キャラクターの発話フックは接続可能にする。セリフ本文と AI 再学習は非対象。
- テスト観点:
  - illegal 表示があること。
  - 盤面と手番が変わらないこと。
  - 合法手を返すと通常進行になること。
- 設計書: [PLAYER_JSON_AND_GAME_HISTORY](../specifications/PLAYER_JSON_AND_GAME_HISTORY.md)
- 実装場所の探し方:
  - (1) `rg -l "#87\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "illegal"`: runtime/src/player_api.cpp、tests/player_api_test.cpp など
  - (3) `rg -l "ActionResultStatus::Illegal|illegal_move"`: runtime/src/player_api.cpp（GUI 表示は該当なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/87

### #86 AI Package: 画面認識入力Adapter共通I/Fを定義する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「ObservationSource / BoardRecognitionAdapter interface」「入力Adapter境界」）
- 目的（本文より）: 「AI PackageをKadoka Shougi以外の将棋ソフトでも利用しやすくするため、画面認識等の外部観測をAI内部盤面へ変換する入力Adapter境界を定義する。」
- 完了条件（状態つき）:
  - [x] adapter interface（実装場所: ai_package/include/kadoka/ai_package/board_recognition.hpp:ObservationSource / テスト: tests/board_recognition_adapter_test.cpp）
  - [x] recognition result type（実装場所: ai_package/include/kadoka/ai_package/board_recognition.hpp:BoardRecognitionResult / テスト: tests/board_recognition_adapter_test.cpp）
  - [ ] API observationと同一internal boardへ接続可能（未確認のため未実装扱い / テスト: なし）
  - [x] failure handling（実装場所: ai_package/include/kadoka/ai_package/board_recognition.hpp:BoardRecognitionFailure / テスト: tests/board_recognition_adapter_test.cpp）
  - [x] doc/ai/integration（実装場所: doc/ai/integration/BOARD_RECOGNITION_ADAPTER.md）
- 仕様（要約）:
  - 画面や画像の観測から AI 内部盤面への変換結果を返す。confidence と recognition failure を持つ。
  - side-to-move、hands、visible clock などの認識拡張点を持つ。
  - ゲーム Core には画面認識を入れない。hidden や internal のゲームデータを前提にしない。
  - OCR や画像認識モデル本体、OS 画面キャプチャは非対象。
- テスト観点:
  - 認識失敗が BoardRecognitionFailure として返ること。
  - API observation と画面認識が同じ internal board へ合流できること。
- 設計書: [BOARD_RECOGNITION_ADAPTER](../ai/integration/BOARD_RECOGNITION_ADAPTER.md)
- 実装場所の探し方:
  - (1) `rg -l "#86\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "board_recognition|BoardRecognition"`: ai_package/src/board_recognition.cpp、tests/board_recognition_adapter_test.cpp
  - (3) `rg -l "ObservationSource|BoardRecognitionResult"`: ai_package/include/kadoka/ai_package/board_recognition.hpp
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/86

### #85 Game Core: 対局履歴Record v1を生成する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「BoardState JSONL」「GameAux JSONL」「game_id + ply」「writer/reader」）
- 目的（本文より）: 「ゲームCoreが対局中の実際の進行を記録し、終局時に**2種類のJSON出力**として保存する。」
- 完了条件（状態つき）:
  - [x] BoardState JSONL schema v1（実装場所: runtime/include/kadoka/runtime/game_history.hpp:BoardStateRecord / テスト: tests/game_history_test.cpp）
  - [x] GameAux JSONL schema v1（実装場所: runtime/include/kadoka/runtime/game_history.hpp:GameAuxRecord / テスト: tests/game_history_test.cpp）
  - [x] ULID game_id（実装場所: runtime/include/kadoka/runtime/game_history.hpp:make_ulid / テスト: tests/game_history_test.cpp）
  - [ ] join contract（未確認のため未実装扱い / テスト: なし）
  - [x] writer/reader（実装場所: runtime/include/kadoka/runtime/game_history.hpp:GameHistoryRecorder / テスト: tests/game_history_test.cpp）
  - [x] tests（実装場所: tests/game_history_test.cpp）
  - [x] doc/specifications（実装場所: doc/specifications/GAME_HISTORY_RECORD.md）
- 仕様（要約）:
  - BoardState は盤面の記録で、ply ごとに1行。GameAux は操作、時間、結果、終局の補助情報。
  - game_id は ULID。ply は合法着手数で、初期局面は 0。違法手では ply が増えない。
  - event_index は実際に発生したイベントの通番。同じ ply に複数の違法イベントがあっても event_index で一意化する。
  - 違法手は GameAux に status illegal として残す。盤面と手番は変えず、終局にもしない。
  - 圧縮形式、AI 探索ログ、rating、relabel、GUI viewer は非対象。
- テスト観点:
  - JSONL の round-trip。
  - game_id + ply の join。
  - illegal event で ply が変わらないこと。
  - event_index が単調増加すること。
  - unknown field を許容すること。
- 設計書: [GAME_HISTORY_RECORD](../specifications/GAME_HISTORY_RECORD.md)
- 実装場所の探し方:
  - (1) `rg -l "#85\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "board_state|game_aux"`: runtime/src/game_history.cpp、tests/game_history_test.cpp
  - (3) `rg -l "BoardStateRecord|GameAuxRecord|make_ulid"`: runtime/include/kadoka/runtime/game_history.hpp
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/85

### #84 Game-facing Player API v1: visible observation / action / action-result契約を実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「JSON schema v1」「PlayerObservation」「PlayerAction」「ActionResult」「観測境界」）
- 目的（本文より）: 「将棋CoreとHuman/Native/External/Script Playerの共通境界を、**人間プレイヤーが実際に見たり知ったりできる情報だけ**に限定してJSONで実装する。」
- 完了条件（状態つき）:
  - [x] schema v1（実装場所: runtime/include/kadoka/runtime/player_api.hpp:PlayerObservation、PlayerAction、ActionResult / テスト: tests/player_api_test.cpp）
  - [x] serialization/deserialization（実装場所: runtime/src/player_api.cpp / テスト: tests/player_api_test.cpp）
  - [x] version validation（実装場所: ai_package/src/json_player_observation_parser.cpp / テスト: tests/ai_package_json_observation_parser_test.cpp）
  - [x] native adapter（実装場所: runtime/include/kadoka/runtime/player_api.hpp:NativeActionApplication / テスト: tests/player_api_test.cpp）
  - [x] tests（実装場所: tests/player_api_test.cpp）
  - [x] doc/specifications（実装場所: doc/specifications/PLAYER_JSON_AND_GAME_HISTORY.md）
- 仕様（要約）:
  - PlayerObservation は board の SFEN、side_to_move、clock を持つ。
  - PlayerAction は move（USI）または resign。ActionResult は accepted、または illegal と理由を返す。
  - 渡さない情報は、legal move list、check flag、repetition history、candidate moves、評価値、search depth、game id、dataset metadata、hidden な内部状態。
  - 違法操作では illegal を返し、盤面と手番は変えず、終局しない。
- テスト観点:
  - JSON の round-trip、SFEN と USI の round-trip、未知 field の許容。
  - 違法手で盤面と手番が変わらないこと。
  - 投了を処理できること。
- 設計書: [PLAYER_JSON_AND_GAME_HISTORY](../specifications/PLAYER_JSON_AND_GAME_HISTORY.md)
- 実装場所の探し方:
  - (1) `rg -l "#84\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "player_api|PlayerObservation|PlayerAction"`: runtime/src/player_api.cpp、tests/player_api_test.cpp など
  - (3) `rg -l "PlayerObservation|PlayerAction"`: runtime/include/kadoka/runtime/player_api.hpp
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/84

### #81 Model Hub: package詳細へ権限・署名・resource情報を表示する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「security情報」「権限」「署名」「denied state」。安全確認の表示です）
- 目的（本文より）: 「インストール/起動前にpackageのsecurity情報を確認できるModel Hub表示を実装する。」
- 完了条件（状態つき）:
  - [x] detail view data model（実装場所: tools/model_registry/include/kadoka/model_registry/model_hub_package_detail.hpp:PackageRecord / テスト: tests/model_hub_package_detail_test.cpp）
  - [x] security section（実装場所: tools/model_registry/include/kadoka/model_registry/model_hub_package_detail.hpp:DetailSignature / テスト: tests/model_hub_package_detail_test.cpp）
  - [ ] denied state display（未確認のため未実装扱い / テスト: なし）
  - [x] UI tests or view-model tests（実装場所: tests/model_hub_package_detail_test.cpp）
- 仕様（要約）:
  - 表示する内容は trust、signature / hash の状態、要求された権限と理由、resource 要件、推奨 profile。
- テスト観点:
  - 署名や hash の状態が表示データに入ること。
  - denied の状態が表示データとして扱われること（未確認）。
- 設計書: [MODEL_HUB_PACKAGE_DETAIL](../specifications/MODEL_HUB_PACKAGE_DETAIL.md)、[MODEL_HUB_SECURITY_VIEW](../specifications/MODEL_HUB_SECURITY_VIEW.md)
- 実装場所の探し方:
  - (1) `rg -l "#81\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "package_detail|PackageDetail"`: tools/model_registry/src/model_hub_package_detail.cpp、tests/model_hub_package_detail_test.cpp
  - (3) `rg -l "PackageRecord|DetailSignature"`: tools/model_registry/include/kadoka/model_registry/model_hub_package_detail.hpp
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/81

### #80 Model Hub: Security Profile設定保存APIを実装する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「strict/standard/permissive/custom」「権限」「resource limits」。安全設定の保存です）
- 目的（本文より）: 「strict/standard/permissive/customのユーザー設定を保存・再読込する。」
- 完了条件（状態つき）:
  - [x] settings store（実装場所: tools/model_registry/include/kadoka/model_registry/model_hub_security_profile.hpp:SecurityProfileStore / テスト: tests/model_hub_security_profile_test.cpp）
  - [ ] package override（未確認のため未実装扱い / テスト: なし）
  - [x] round-trip tests（実装場所: tests/model_hub_security_profile_test.cpp の JSON round-trip / テスト: tests/model_hub_security_profile_test.cpp）
- 仕様（要約）:
  - global profile、package override、custom permissions と resource limits、migration と version を扱う。
- テスト観点:
  - 保存して再読込すると同じ設定になること。
  - package override が global profile より優先されること（未確認）。
- 設計書: [MODEL_HUB_SECURITY_PROFILE](../specifications/MODEL_HUB_SECURITY_PROFILE.md)
- 実装場所の探し方:
  - (1) `rg -l "#80\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "security_profile|SecurityProfile"`: tools/model_registry/src/model_hub_security_profile.cpp、tests/model_hub_security_profile_test.cpp
  - (3) `rg -l "SecurityProfileStore"`: tools/model_registry/include/kadoka/model_registry/model_hub_security_profile.hpp
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/80

### #79 AI Runner: OS Sandbox Backend共通I/Fを実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「backend 境界」「共通I/F」「capability report」）
- 目的（本文より）: 「filesystem/network/process/resource制限をOS別実装へ委譲するbackend境界を作る。」
- 完了条件（状態つき）:
  - [x] interface（実装場所: ai_package/include/kadoka/ai_package/sandbox_backend.hpp:SandboxBackend / テスト: tests/ai_package_sandbox_backend_test.cpp）
  - [x] no-op/test backend（実装場所: ai_package/include/kadoka/ai_package/sandbox_backend.hpp:NullSandboxBackend / テスト: tests/ai_package_sandbox_backend_test.cpp）
  - [x] capability tests（実装場所: ai_package/include/kadoka/ai_package/sandbox_backend.hpp:SandboxCapabilityReport / テスト: tests/ai_package_sandbox_backend_test.cpp）
- 仕様（要約）:
  - SandboxPolicy を入力にする。launch config、capability report、unsupported feature result を返す。
  - OS 固有 backend の実装は非対象。
- テスト観点:
  - 未対応機能が unsupported feature として返ること。
  - no-op backend が launch config を返すこと。
- 設計書: [AI_PACKAGE_SANDBOX_BACKEND](../specifications/AI_PACKAGE_SANDBOX_BACKEND.md)
- 実装場所の探し方:
  - (1) `rg -l "#79\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "sandbox_backend|SandboxBackend"`: ai_package/src/sandbox_backend.cpp、tests/ai_package_sandbox_backend_test.cpp
  - (3) `rg -l "SandboxBackend"`: ai_package/include/kadoka/ai_package/sandbox_backend.hpp
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/79

### #78 Model Hub: AI Package Trust Level Storeを実装する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「official / verified / unverified / blocked」「blocked」。信頼状態の管理です）
- 目的（本文より）: 「official / verified / unverified / blocked をpackage version単位で保持する。」
- 完了条件（状態つき）:
  - [x] store（実装場所: tools/model_registry/include/kadoka/model_registry/model_hub_trust_store.hpp:ModelHubTrustStore / テスト: tests/model_hub_trust_store_test.cpp）
  - [x] persistence（実装場所: tools/model_registry/include/kadoka/model_registry/model_hub_trust_store.hpp の JSON schema `kadoka.model_hub_trust_store` / テスト: tests/model_hub_trust_store_test.cpp）
  - [x] blocked handling tests（実装場所: tests/model_hub_trust_store_test.cpp の blocked の検査 / テスト: tests/model_hub_trust_store_test.cpp）
- 仕様（要約）:
  - trust state、publisher と signature の reference、reason、updated_at、lookup と update。
  - 4 段階は official / verified / unverified / blocked。
- テスト観点:
  - blocked の package が一覧と検索で扱われること。
  - revoke で blocked になること。
- 設計書: [MODEL_HUB_TRUST_STORE](../specifications/MODEL_HUB_TRUST_STORE.md)
- 実装場所の探し方:
  - (1) `rg -l "#78\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "trust_store|TrustStore|trust_level"`: tools/model_registry/src/model_hub_trust_store.cpp、tests/model_hub_trust_store_test.cpp
  - (3) `rg -l "ModelHubTrustStore"`: tools/model_registry/include/kadoka/model_registry/model_hub_trust_store.hpp
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/78

### #77 兄弟プロジェクト: 新規AI手法の横展開Review記録テンプレートを追加する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「横展開」「Review記録テンプレート」「adopt/reject reason」。文書テンプレートです）
- 目的（本文より）: 「新規汎用AI手法をOthello/Tetrisへ展開可能か確認するReview単位を標準化する。」
- 完了条件（状態つき）:
  - [ ] review template（未作成 / テスト: なし）
  - [ ] doc location（未作成 / テスト: なし）
  - [ ] example（未作成 / テスト: なし）
- 仕様（要約）:
  - 記録項目は applicability、expected benefit、cost、game-specific constraints、license、adopt / reject reason。
- テスト観点:
  - 記録項目がすべて揃っているかをテンプレートで確認できること。
- 設計書: 未作成。関連: [SIBLING_PROJECT_ALIGNMENT](../architecture/SIBLING_PROJECT_ALIGNMENT.md)
- 実装場所の探し方:
  - (1) `rg -l "#77\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "review_template|applicability"`: 該当なし
  - (3) `rg -l "review_template"`: 該当なし
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/77

### #75 湯のみコウモリ: 経路付きsampleから統計更新するTrainer v1を実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「sample reader」「checkpoint hook」「trainer v1」。学習基盤の部品です）
- 目的（本文より）: 「Path-aware sampleを読み、最小モデル/統計へ更新できるTrainer v1を実装する。」
- 完了条件（状態つき）:
  - [x] trainer v1（実装場所: tools/trainer_v1/include/kadoka/trainer_v1/trainer_v1.hpp:TrainerV1 / テスト: tests/trainer_v1_test.cpp）
  - [x] path differentiation test（実装場所: tests/trainer_v1_test.cpp:test_path_differentiation）
  - [x] checkpoint integration（実装場所: tools/trainer_v1/src/trainer_v1.cpp:save_trainer_checkpoint / テスト: tests/trainer_v1_test.cpp）
- 仕様（要約）:
  - sample reader、history-aware key、update、checkpoint hook。
  - 同じ局面でも履歴が違えば別の key になる。position-only では同じ key になる。
- テスト観点:
  - 履歴が違う同一局面が別 key になること。
  - checkpoint が保存されること。
- 設計書: [TRAINER_V1](../training/TRAINER_V1.md)、[PATH_HISTORY_V1](../ai/mine_learning/PATH_HISTORY_V1.md)
- 実装場所の探し方:
  - (1) `rg -l "#75\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "trainer_v1|path_history"`: tools/trainer_v1/、tests/path_history_test.cpp など
  - (3) `rg -l "TrainerV1|save_trainer_checkpoint"`: tools/trainer_v1/src/trainer_v1.cpp
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/75

### #74 賢者メリースライム: Opening Providerを候補生成へ接続する

- 確認日: 2026-12-17
- 分類: 強さ（根拠: 「候補手供給源」「賢者メリースライムへ接続」。強い AI の候補生成に定跡を供給する目的です）
- 目的（本文より）: 「定跡データを候補手供給源として賢者メリースライムへ接続する。」
- 完了条件（状態つき）:
  - [x] provider I/F（実装場所: tools/opening_provider/include/kadoka/opening/opening_provider.hpp:OpeningProvider / テスト: tests/opening_provider_test.cpp）
  - [ ] integration（未接続のため未実装扱い / テスト: なし。choose_with_opening はテストからのみ呼ばれ、賢者メリースライムの実装からは呼ばれていません）
  - [x] tests（実装場所: tests/opening_provider_test.cpp）
- 仕様（要約）:
  - OpeningProvider I/F、複数候補、confidence と weight、定跡がない場合の fallback。
  - confidence は 0 以上 1 以下の有限値、weight は 0 以上の有限値。
- テスト観点:
  - 定跡がない局面で engine_fallback を返すこと。
  - 複数候補の confidence と weight が扱われること。
- 設計書: [OPENING_PROVIDER_V1](../training/OPENING_PROVIDER_V1.md)
- 実装場所の探し方:
  - (1) `rg -l "#74\b" tools tests engine --glob '!doc/**'`: 該当なし
  - (2) `rg -l -i "opening_provider|OpeningProvider"`: tools/opening_provider/、tests/opening_provider_test.cpp
  - (3) `rg -l "OpeningProvider|choose_with_opening"`: tools/opening_provider/include/kadoka/opening/opening_provider.hpp
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/74
