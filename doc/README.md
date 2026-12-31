# 設計書の目次

- 目的: 設計書・仕様書・開発文書の入口として、読みたい内容から該当文書へ辿れるようにします。
- 状態: 現行
- 最終確認日: 2026-12-20
- 関連: [文書言語方針](architecture/DOCUMENTATION_POLICY.md)、[ARCHITECTURE](architecture/ARCHITECTURE.md)、[設計書ルール](../.claude/cloud-rules/DESIGN_DOCS_RULES.md)

## このページの使い方

- まず読む: [全体設計（ARCHITECTURE）](architecture/ARCHITECTURE.md)
- 機能を変更する: 下の「機能別設計」の表から該当行を選ぶ。
- 対局ルールを確認する: 「対局とルール」の表から選ぶ。
- 判断の理由を知る: 「判断記録」の節を見る。
- 設計書の書き方と検査: [設計書ルール](../.claude/cloud-rules/DESIGN_DOCS_RULES.md)

## 正本と更新ルール

- 設計の正本は `doc/` 配下の日本語の文書です。英語の文書は補助翻訳で、食い違う場合は日本語が優先します（[文書言語方針](architecture/DOCUMENTATION_POLICY.md)）。
- 設計を変えたら、同じ作業でこの目次と該当文書を更新し、最終確認日を直します。
- 目次の表は、文書の冒頭（目的・状態・最終確認日）と一致させます。

## 全体設計

| 文書                                                                              | 何が分かるか                                             |
| --------------------------------------------------------------------------------- | -------------------------------------------------------- |
| [ARCHITECTURE](architecture/ARCHITECTURE.md)                                      | 責務境界、依存方向、プレイヤー契約、直近のマイルストーン |
| [Runtime / Core / Adapter依存境界](architecture/RUNTIME_CORE_ADAPTER_BOUNDARY.md) | 層ごとの依存許可と、Core・Runtime・Adapter の責務        |
| [AI Runtime バックエンド境界](ai-runtime-backend.md)                              | AI実装が対局Runtimeに入る単一の提案境界                  |
| [コンテキストルーティング](architecture/CONTEXT_ROUTING.md)                       | 作業内容ごとに、見るべきソース・テスト・文書             |
| [兄弟プロジェクトの整合](architecture/SIBLING_PROJECT_ALIGNMENT.md)               | 兄弟プロジェクトと共有する不変条件と手法                 |
| [手法移植の出典・ライセンス記録](architecture/METHOD_PORTING_PROVENANCE.md)       | 外部・兄弟プロジェクトからの手法移植の記録形式           |
| [C++安全性CI](architecture/CPP_SAFETY_CI.md)                                      | プルリクエストごとに実行する C++ の安全性検査            |
| [図表](diagrams/README.md)                                                        | 設計図の置き場所と図の形式の方針                         |

## 対局とルール

| 文書                                                                                   | 何が分かるか                                                     |
| -------------------------------------------------------------------------------------- | ---------------------------------------------------------------- |
| [エンジン実行時の契約（Engine Runtime Contract）](specifications/ENGINE_RUNTIME.ja.md) | player・runtime・Shogi core の間の1手API と契約                  |
| [探索要求 Search Request v1](specifications/SEARCH_REQUEST_V1.md)                      | 履歴を読み取り専用で渡す探索要求と互換アダプタ                   |
| [指し手生成の仕様](specifications/MOVE_GENERATION.md)                                  | 擬似合法手生成の責務と打ちの制限                                 |
| [合法手生成](specifications/LEGAL_MOVE_GENERATION.md)                                  | 玉の安全性を扱う合法手生成層と打ち歩詰め                         |
| [千日手の裁定](specifications/REPETITION_ADJUDICATION.md)                              | 同一局面の定義と連続王手による千日手の判定                       |
| [局面の評価項目コマンド](specifications/POSITION_METRICS_V1.md)                        | SFEN 1行から駒損・玉の安全度を整数で出す外部コマンド             |
| [持将棋と入玉宣言の裁定](specifications/IMPASSE_ADJUDICATION.md)                       | 入玉宣言、点数による裁定、500手の持将棋                          |
| [対局結果契約](specifications/GAME_OUTCOME.md)                                         | 結果（result）と理由（reason）を分けた `GameOutcome` の値        |
| [対局時計と時間切れ負け](specifications/MATCH_CLOCK.md)                                | 公式の対局時計と時間切れの扱い                                   |
| [ヘッドレス対局 Runtime](specifications/HEADLESS_MATCH_RUNTIME.ja.md)                  | GUIなしで2つのエンジンを対戦させる仕様                           |
| [USI 対局ランナー](specifications/USI_MATCH_RUNNER.md)                                 | 外部 USI エンジン同士の勝率と信頼区間を測る仕様                  |
| [賢者メリースライムの合格条件](specifications/SAGE_STRENGTH_TARGET.md)                 | 水匠5 相手の 100 局で、勝率の下限が 0.80 以上を合格とする条件    |
| [ユーザー登録 AI とユーザーのリーグ](specifications/USER_REGISTERED_LEAGUE_V1.md)      | ユーザーが AI を登録し、リーグを作って対局と Rating を見る流れ   |
| [賢者メリースライムの構成と部品の評価](specifications/SAGE_COMPOSITION_V1.md)          | 多様な手法の組み合わせと、役割ごとの評価方法                     |
| [Kadoka USI エンジン](specifications/KADOKA_USI_ENGINE.md)                             | 合法手を USI で返す `kadoka_usi_engine` の入出力と未対応範囲     |
| [エンジン取得インストーラ v1](specifications/ENGINE_INSTALLER_V1.md)                   | 評価関数を含むエンジンを利用者の環境へ取得・検証・配置する仕組み |
| [外部エンジン総当たり v1](specifications/EXTERNAL_ENGINE_ROUND_ROBIN_V1.md)            | 取得済みの外部 USI エンジン 4 種の同条件総当たりの強さ比較       |
| [Player JSON と対局履歴 v1](specifications/PLAYER_JSON_AND_GAME_HISTORY.md)            | プレイヤー向けJSONと対局履歴の形式                               |
| [対局履歴 Record v1](specifications/GAME_HISTORY_RECORD.md)                            | 対局履歴の記録形式                                               |
| [TrainingRecord schema v1](specifications/TRAINING_RECORD.md)                          | 学習・評価用レコード（BoardState/GameAux の参照）                |
| [Wire Compatibility Fixtures](specifications/WIRE_COMPATIBILITY_FIXTURES.md)           | 互換性を確認する固定データ                                       |

## AI パッケージとモデル管理

| 文書                                                                                                                       | 何が分かるか                                                          |
| -------------------------------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------- |
| [AI Package manifest の権限・資源](specifications/AI_PACKAGE_MANIFEST_PERMISSIONS.md)                                      | AI Package が要求する権限と計算資源の schema                          |
| [AI Package 整合性検査](specifications/AI_PACKAGE_INTEGRITY_CHECKER.md)                                                    | アーカイブとマニフェストの照合                                        |
| [AI Package サンドボックス backend](specifications/AI_PACKAGE_SANDBOX_BACKEND.md)                                          | 隔離ポリシーと、OS別 backend の共通インターフェース                   |
| [AI Package サンドボックス実行 runner](specifications/AI_PACKAGE_SANDBOXED_RUNNER.md)                                      | 子プロセスの起動・監視・終了報告                                      |
| [AI Package 推論停止方針](specifications/AI_PACKAGE_INFERENCE_STOP_POLICY.md)                                              | 推論ループを止める条件                                                |
| [共通JSONコア](specifications/COMMON_JSON_DOCUMENT.md)                                                                     | 各モジュールが共有するJSON構文解析の規則                              |
| [PlayerObservation Parser](ai/integration/PLAYER_OBSERVATION_PARSER.md)                                                    | 公開された対局観測を AI Package の状態へ解析する仕様                  |
| [Board Recognition Adapter](ai/integration/BOARD_RECOGNITION_ADAPTER.md)                                                   | 画像認識など別の観測入力を内部状態へ変換する境界                      |
| [Model Registry v1](model_hub/MODEL_REGISTRY_V1.md)                                                                        | モデルの登録API、manifest、互換性判定                                 |
| [ユーザーモデルの通し検査 v1](model_hub/USER_MODEL_E2E_V1.md)                                                              | 学習・登録・読込・対局・履歴を通しで確かめる検査                      |
| [Model Hub のパッケージ詳細](specifications/MODEL_HUB_PACKAGE_DETAIL.md)                                                   | インストール前に見せるパッケージの情報                                |
| [Model Hub Security Profile](specifications/MODEL_HUB_SECURITY_PROFILE.md)                                                 | 利用者が選ぶ権限プロファイル                                          |
| [Model Hub の拒否理由と要求権限の表示 API](specifications/MODEL_HUB_SECURITY_VIEW.md)                                      | 拒否理由と要求権限の表示                                              |
| [Model Hub の信頼状態ストア](specifications/MODEL_HUB_TRUST_STORE.md)                                                      | パッケージ版ごとの信頼状態と監査情報                                  |
| [AIモデルメタデータ（要約）](specifications/AI_MODEL_METADATA.md)                                                          | 共通メタデータ `kadoka.ai_metadata.v1` の要約と姉妹プロジェクトの対応 |
| [AIモデルメタデータ（正本）](specifications/AI%E3%83%A2%E3%83%87%E3%83%AB%E3%83%A1%E3%82%BF%E3%83%87%E3%83%BC%E3%82%BF.md) | 共通メタデータの正本                                                  |
| [Preset と公式 AI の契約（設計案）](ai/PRESET_CONTRACT_V1.md)                                                              | 一般的な手法を Preset として組み合わせ、学習、保存する契約            |

## AI リーグと評価

| 文書                                                                              | 何が分かるか                                                                                 |
| --------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------- |
| [公式モデル昇格ゲート](specifications/CHAMPION_GATE.md)                           | 候補モデルを公式モデルと比べて昇格・据え置きを決める規則                                     |
| [リーグ多様性メトリクス](specifications/LEAGUE_DIVERSITY_METRICS.md)              | データセットプールの偏りを測る指標                                                           |
| [競技個体 Registry v1](ai/PARTICIPANT_REGISTRY_V1.md)                             | リーグに参加する個体の登録                                                                   |
| [AIリーグ対局 Scheduler v1](ai/LEAGUE_MATCH_SCHEDULER_V1.md)                      | リーグの対局の組み方と実行順                                                                 |
| [AIリーグ Rating Store v1](ai/LEAGUE_RATING_STORE_V1.md)                          | Rating と不確実性の更新方式                                                                  |
| [Confidence / Uncertainty Scorer v1](ai/CONFIDENCE_SCORER_V1.md)                  | 確信度と不確実性の算出                                                                       |
| [Kadoka Best 構成 manifest v1](ai/KADOKA_BEST_MANIFEST_V1.md)                     | Kadoka Best の構成の記録形式                                                                 |
| [再評価バッチ実行 v1](ai/RELABEL_BATCH_V1.md)                                     | 再評価の queue、予算付き実行、再開 cursor                                                    |
| [再評価 Priority Sampler v1](ai/RELABEL_PRIORITY_SAMPLER_V1.md)                   | 再評価する局面の優先順位付け                                                                 |
| [Multi-engine Relabeling v1](ai/MULTI_ENGINE_RELABELING_V1.md)                    | 複数のAI backend による再評価と RelabelRecord                                                |
| [経路履歴 v1](ai/mine_learning/PATH_HISTORY_V1.md)                                | 探索の経路履歴の形式                                                                         |
| [Pure Tree v1 永続形式](ai/tree/PURE_TREE_V1.md)                                  | 探索木の保存と再読込の形式                                                                   |
| [αβ探索 v1](ai/tree/ALPHA_BETA_SEARCH_V1.md)                                      | 交換可能な評価関数を使う、反復深化つきαβ探索                                                 |
| [ノットマイナス v1](ai/tree/NOT_MINUS_V1.md)                                      | seed付き候補順で、評価値0以上の最初の手を即採用する選択器                                    |
| [ダイナミックマシン v1](ai/tree/DYNAMIC_MACHINE_V1.md)                            | 着手前後の盤面変化量（BoardDelta）を最大化する1手選択の仕様と実装状況                        |
| [番犬ヌーヌー Opening Territory v1](ai/banken_nunu/BANKEN_NUNU_TERRITORY_V1.md)   | 縄張り（OpeningTerritory）と状態遷移（TerritoryTracker）の仕様                               |
| 文書                                                                              | 何が分かるか                                                                                 |
| ---------------------------------------------------------------------             | ----------------------------------------------------                                         |
| [公式モデル昇格ゲート](specifications/CHAMPION_GATE.md)                           | 候補モデルを公式モデルと比べて昇格・据え置きを決める規則                                     |
| [リーグ多様性メトリクス](specifications/LEAGUE_DIVERSITY_METRICS.md)              | データセットプールの偏りを測る指標                                                           |
| [競技個体 Registry v1](ai/PARTICIPANT_REGISTRY_V1.md)                             | リーグに参加する個体の登録                                                                   |
| [シーソー v1](ai/SEESAW_V1.md)                                                    | 盤面の左右対称性を追求する公式AI（Issue #369）                                               |
| [鳴（Promotion 特化 AI）v1](ai/MEI_PROMOTION_V1.md)                               | 成りと敵陣侵入の評価、成り/不成の決定、固定条件の着手決定                                    |
| [運命の案内人 Fate Graph v1](ai/FATE_GRAPH_V1.md)                                 | 相手の未来の前提を依存グラフで表し、前提破壊の得点で着手を選ぶ。純粋層と Core 接続層（#387） |
| [AIリーグ対局 Scheduler v1](ai/LEAGUE_MATCH_SCHEDULER_V1.md)                      | リーグの対局の組み方と実行順                                                                 |
| [AIリーグ Rating Store v1](ai/LEAGUE_RATING_STORE_V1.md)                          | Rating と不確実性の更新方式                                                                  |
| [Confidence / Uncertainty Scorer v1](ai/CONFIDENCE_SCORER_V1.md)                  | 確信度と不確実性の算出                                                                       |
| [Kadoka Best 構成 manifest v1](ai/KADOKA_BEST_MANIFEST_V1.md)                     | Kadoka Best の構成の記録形式                                                                 |
| [メタルスライムのロム v0](ai/ROM_DISENGAGEMENT_V0.md)                             | 接触回避・一方的利益の特徴量と選択規則（#395 の一部）                                        |
| [再評価バッチ実行 v1](ai/RELABEL_BATCH_V1.md)                                     | 再評価の queue、予算付き実行、再開 cursor                                                    |
| [再評価 Priority Sampler v1](ai/RELABEL_PRIORITY_SAMPLER_V1.md)                   | 再評価する局面の優先順位付け                                                                 |
| [Multi-engine Relabeling v1](ai/MULTI_ENGINE_RELABELING_V1.md)                    | 複数のAI backend による再評価と RelabelRecord                                                |
| [経路履歴 v1](ai/mine_learning/PATH_HISTORY_V1.md)                                | 探索の経路履歴の形式                                                                         |
| [Pure Tree v1 永続形式](ai/tree/PURE_TREE_V1.md)                                  | 探索木の保存と再読込の形式                                                                   |
| [αβ探索 v1](ai/tree/ALPHA_BETA_SEARCH_V1.md)                                      | 交換可能な評価関数を使う、反復深化つきαβ探索                                                 |
| [逃げ恥 Courage ablation・Pure/Reference・ベンチマーク v1](ai/FEAR_LAB_V1.md)     | 恐れの強さ別の着手差・参照実装・評価指標の集計                                               |
| [公式モデル 1世代の自動更新 Runner](specifications/OFFICIAL_GENERATION_RUNNER.md) | selfplay・train・evaluate・promote を1世代分つなぎ、失敗後に再開する仕組み                   |
| [ノットマイナス v1](ai/tree/NOT_MINUS_V1.md)                                      | seed付き候補順で、評価値0以上の最初の手を即採用する選択器                                    |
| [ダイナミックマシン v1](ai/tree/DYNAMIC_MACHINE_V1.md)                            | 着手前後の盤面変化量（BoardDelta）を最大化する1手選択の仕様と実装状況                        |
| [酒酔いアメーバ v1](ai/SAKEYOI_AMEBA_V1.md)                                       | 駒の個体数を主目的にする公式AIの評価・分析・失敗分類（部分実装）                             |

## 画面（UI）

| 文書                                                     | 何が分かるか                                                            |
| -------------------------------------------------------- | ----------------------------------------------------------------------- |
| [αβ探索プリセット画面 v1](ui/ALPHA_BETA_PRESET_UI_V1.md) | 評価項目と重みを選び、EvalTerms の USI コマンドを作る画面と配信サーバー |

## 学習とデータセット

| 文書                                                                                          | 何が分かるか                                                                                                              |
| --------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------- |
| [Training Parser v1](training/TRAINING_PARSER_V1.md)                                          | 学習入力の形式の解析                                                                                                      |
| [公式学習レシピ v1](training/TRAINING_RECIPE_V1.md)                                           | 公式モデルの学習に使った入力と設定の記録形式                                                                              |
| [持ち時間と探索時間の要件（v1）](development/TIME_CONTROL_V1.md)                              | 1手10秒・持ち時間5分の対局で遅いAIが合法手を返す要件                                                                      |
| [対局結果ストア v1](specifications/MATCH_RESULT_STORE_V1.md)                                  | 対局結果を1行1局で保存し、GameRecord へ参照をつなぐ                                                                       |
| [かたいやつ用 Dataset Recipe v1](training/KATAI_DATASET_RECIPE_V1.md)                         | かたいやつ用の区分と既定重み                                                                                              |
| [教師データの出所と過学習の防止 v1](training/TRAINING_DATA_SOURCES_V1.md)                     | リーグ対局・生成対局・外部棋譜の扱いと、外部棋譜を正解にしない規則                                                        |
| [悪手ラベル生成器 v1](training/BAD_MOVE_LABEL_GENERATOR_V1.md)                                | 評価急落・駒損・玉の安全度低下から悪手の教師候補を作る                                                                    |
| [かたいやつ用 Badness / Risk 評価I/F v1](ai/katai_yatsu/BAD_MOVE_EVALUATOR_V1.md)             | 合法手ごとの badness / risk / collapse と安全手選択（least-bad）の共通I/F                                                 |
| [Training Checkpoint v1](training/TRAINING_CHECKPOINT_V1.md)                                  | 学習を再開するためのチェックポイントの形式                                                                                |
| [学習器の共通I/Fと reference trainer（v1）](training/REFERENCE_TRAINER_V1.md)                 | 学習器の共通インターフェースと線形モデルの基準学習器                                                                      |
| [着手選択器（Move Selector）の共通I/Fと2方式（v1）](training/MOVE_SELECTOR_V1.md)             | 学習出力から着手を選ぶ差し替え可能なSelector（argmax・top-k・fallback）                                                   |
| [探索戦略の交換可能な境界（UCT・PUCT）（v1）](training/TREE_SEARCH_STRATEGY_V1.md)            | 探索木の子選択を差し替える UCT・PUCT の境界と訪問・価値の更新                                                             |
| [定跡の候補供給（Opening Provider）と探索候補への戻し（v1）](training/OPENING_PROVIDER_V1.md) | 定跡を候補手の供給源とし、無い局面は探索候補へ戻す接続                                                                    |
| [評価の統合（Score Fusion）の共通I/Fと加重平均（v1）](training/SCORE_FUSION_V1.md)            | ML評価と手書き評価を候補手スコアへ統合する交換可能なFusion                                                                |
| [危険度を重視する探索戦略（最悪ケース・CVaR）（v1）](training/RISK_SEARCH_STRATEGY_V1.md)     | 応手評価の平均より厳しい側を重視する交換可能な危険度戦略                                                                  |
| [Training Checkpoint Manager v1](training/CHECKPOINT_MANAGER_V1.md)                           | latest・periodic・best の参照管理                                                                                         |
| [Dataset Registry v1](training/DATASET_REGISTRY_V1.md)                                        | データセットの登録と参照                                                                                                  |
| [League Dataset Export v1](training/LEAGUE_DATASET_EXPORT_V1.md)                              | games.jsonl から学習用対局データとマニフェストを書き出す                                                                  |
| [League Learning Adoption Gate v1](training/LEAGUE_LEARNING_ADOPTION_V1.md)                   | 学習前後の対局結果から更新を採用するか戻すかを判定する                                                                    |
| [Danger Flags Adapter v1](training/DANGER_FLAGS_ADAPTER_V1.md)                                | 局ごとの解析記録から危険手の判定ファイル（採用判定の入力）を作る                                                          |
| [解析記録の作成 v1](training/ANALYSIS_RECORD_V1.md)                                           | games.jsonl から危険手判定用の解析記録を、外部コマンドの数値で作る                                                        |
| [USI 評価コマンド v1](training/USI_EVAL_COMMAND_V1.md)                                        | USI エンジンで局面を評価し、手番側から見た cp を1つ返す（--eval-cmd 用）                                                  |
| [Learning Cycle Record v1](training/LEARNING_CYCLE_RECORD_V1.md)                              | 1回の学習サイクルの記録（データセット・チェックポイント・採用判定）を作る                                                 |
| [League Learning Trigger v1](training/LEAGUE_LEARNING_TRIGGER_V1.md)                          | 対局数の累計から学習サイクルを起動すべきかを判定する（学習は起動しない）                                                  |
| [Learning Profile v1](training/LEARNING_PROFILE_V1.md)                                        | AI ごとの学習プロファイルの必須項目と検査（学習器が未選定の AI は学習対象にしない）                                       |
| [Training Sample v1](training/TRAINING_SAMPLE_V1.md)                                          | 経路履歴つき学習sampleの形式・検証・JSON Lines書き出し                                                                    |
| [Trainer v1](training/TRAINER_V1.md)                                                          | path-aware sampleのkey別統計と checkpoint 保存・読込                                                                      |
| [Recursive Training Data Import v1](training/RECURSIVE_TRAINING_IMPORT_V1.md)                 | 学習データの再帰的な取り込み                                                                                              |
| [Dataset Splitter v1](training/DATASET_SPLITTER_V1.md)                                        | ゲーム単位の学習・検証・テスト分割                                                                                        |
| [Blame Assignment v1](training/BLAME_ASSIGNMENT_V1.md)                                        | 大崩壊の直前n手への責任配分（距離で減衰）                                                                                 |
| [Mistake Collector v1](training/MISTAKE_COLLECTOR_V1.md)                                      | 安全判定と後続評価の不一致の収集と優先度                                                                                  |
| [Auto Tuning Strategy v1](training/AUTO_TUNING_STRATEGY_V1.md)                                | 候補生成（格子・乱数）と最良候補選択の交換可能な戦略                                                                      |
| [Dataset Recipe Resolver v1](specifications/DATASET_RECIPE_RESOLVER.md)                       | 学習・検証で使うデータセット混合の解決                                                                                    |
| [派生Dataset変換器（Transformer）契約](specifications/DATASET_TRANSFORMER.md)                 | 派生データセットを作る共通境界                                                                                            |
| [学習テンプレートRegistry](specifications/TRAINING_TEMPLATE_REGISTRY.md)                      | 学習方式の宣言的なテンプレート登録                                                                                        |
| 文書                                                                                          | 何が分かるか                                                                                                              |
| -----------------------------------------------------------------------------                 | -----------------------------------------------------------------                                                         |
| [Training Parser v1](training/TRAINING_PARSER_V1.md)                                          | 学習入力の形式の解析                                                                                                      |
| [公式学習レシピ v1](training/TRAINING_RECIPE_V1.md)                                           | 公式モデルの学習に使った入力と設定の記録形式                                                                              |
| [持ち時間と探索時間の要件（v1）](development/TIME_CONTROL_V1.md)                              | 1手10秒・持ち時間5分の対局で遅いAIが合法手を返す要件                                                                      |
| [対局結果ストア v1](specifications/MATCH_RESULT_STORE_V1.md)                                  | 対局結果を1行1局で保存し、GameRecord へ参照をつなぐ                                                                       |
| [かたいやつ用 Dataset Recipe v1](training/KATAI_DATASET_RECIPE_V1.md)                         | かたいやつ用の区分と既定重み                                                                                              |
| [教師データの出所と過学習の防止 v1](training/TRAINING_DATA_SOURCES_V1.md)                     | リーグ対局・生成対局・外部棋譜の扱いと、外部棋譜を正解にしない規則                                                        |
| [悪手ラベル生成器 v1](training/BAD_MOVE_LABEL_GENERATOR_V1.md)                                | 評価急落・駒損・玉の安全度低下から悪手の教師候補を作る                                                                    |
| [Training Checkpoint v1](training/TRAINING_CHECKPOINT_V1.md)                                  | 学習を再開するためのチェックポイントの形式                                                                                |
| [学習器の共通I/Fと reference trainer（v1）](training/REFERENCE_TRAINER_V1.md)                 | 学習器の共通インターフェースと線形モデルの基準学習器                                                                      |
| [着手選択器（Move Selector）の共通I/Fと2方式（v1）](training/MOVE_SELECTOR_V1.md)             | 学習出力から着手を選ぶ差し替え可能なSelector（argmax・top-k・fallback）                                                   |
| [探索戦略の交換可能な境界（UCT・PUCT）（v1）](training/TREE_SEARCH_STRATEGY_V1.md)            | 探索木の子選択を差し替える UCT・PUCT の境界と訪問・価値の更新                                                             |
| [定跡の候補供給（Opening Provider）と探索候補への戻し（v1）](training/OPENING_PROVIDER_V1.md) | 定跡を候補手の供給源とし、無い局面は探索候補へ戻す接続                                                                    |
| [評価の統合（Score Fusion）の共通I/Fと加重平均（v1）](training/SCORE_FUSION_V1.md)            | ML評価と手書き評価を候補手スコアへ統合する交換可能なFusion                                                                |
| [危険度を重視する探索戦略（最悪ケース・CVaR）（v1）](training/RISK_SEARCH_STRATEGY_V1.md)     | 応手評価の平均より厳しい側を重視する交換可能な危険度戦略                                                                  |
| [後悔を最小化する選択（Minimax Regret）（v1）](training/MINIMAX_REGRET_V1.md)                 | 場合ごとの後知恵最善との差を行列にし、最大後悔を最小化する候補手を選ぶ（Core接続・学習の入口・登録まで実装。#323 は後続） |
| [Training Checkpoint Manager v1](training/CHECKPOINT_MANAGER_V1.md)                           | latest・periodic・best の参照管理                                                                                         |
| [Dataset Registry v1](training/DATASET_REGISTRY_V1.md)                                        | データセットの登録と参照                                                                                                  |
| [League Dataset Export v1](training/LEAGUE_DATASET_EXPORT_V1.md)                              | games.jsonl から学習用対局データとマニフェストを書き出す                                                                  |
| [League Learning Adoption Gate v1](training/LEAGUE_LEARNING_ADOPTION_V1.md)                   | 学習前後の対局結果から更新を採用するか戻すかを判定する                                                                    |
| [Danger Flags Adapter v1](training/DANGER_FLAGS_ADAPTER_V1.md)                                | 局ごとの解析記録から危険手の判定ファイル（採用判定の入力）を作る                                                          |
| [解析記録の作成 v1](training/ANALYSIS_RECORD_V1.md)                                           | games.jsonl から危険手判定用の解析記録を、外部コマンドの数値で作る                                                        |
| [USI 評価コマンド v1](training/USI_EVAL_COMMAND_V1.md)                                        | USI エンジンで局面を評価し、手番側から見た cp を1つ返す（--eval-cmd 用）                                                  |
| [Learning Cycle Record v1](training/LEARNING_CYCLE_RECORD_V1.md)                              | 1回の学習サイクルの記録（データセット・チェックポイント・採用判定）を作る                                                 |
| [League Learning Trigger v1](training/LEAGUE_LEARNING_TRIGGER_V1.md)                          | 対局数の累計から学習サイクルを起動すべきかを判定する（学習は起動しない）                                                  |
| [Learning Profile v1](training/LEARNING_PROFILE_V1.md)                                        | AI ごとの学習プロファイルの必須項目と検査（学習器が未選定の AI は学習対象にしない）                                       |
| [Training Sample v1](training/TRAINING_SAMPLE_V1.md)                                          | 経路履歴つき学習sampleの形式・検証・JSON Lines書き出し                                                                    |
| [Trainer v1](training/TRAINER_V1.md)                                                          | path-aware sampleのkey別統計と checkpoint 保存・読込                                                                      |
| [Recursive Training Data Import v1](training/RECURSIVE_TRAINING_IMPORT_V1.md)                 | 学習データの再帰的な取り込み                                                                                              |
| [Dataset Splitter v1](training/DATASET_SPLITTER_V1.md)                                        | ゲーム単位の学習・検証・テスト分割                                                                                        |
| [Blame Assignment v1](training/BLAME_ASSIGNMENT_V1.md)                                        | 大崩壊の直前n手への責任配分（距離で減衰）                                                                                 |
| [Mistake Collector v1](training/MISTAKE_COLLECTOR_V1.md)                                      | 安全判定と後続評価の不一致の収集と優先度                                                                                  |
| [Auto Tuning Strategy v1](training/AUTO_TUNING_STRATEGY_V1.md)                                | 候補生成（格子・乱数）と最良候補選択の交換可能な戦略                                                                      |
| [Dataset Recipe Resolver v1](specifications/DATASET_RECIPE_RESOLVER.md)                       | 学習・検証で使うデータセット混合の解決                                                                                    |
| [派生Dataset変換器（Transformer）契約](specifications/DATASET_TRANSFORMER.md)                 | 派生データセットを作る共通境界                                                                                            |
| [学習テンプレートRegistry](specifications/TRAINING_TEMPLATE_REGISTRY.md)                      | 学習方式の宣言的なテンプレート登録                                                                                        |

## 開発・リリース

| 文書                                                                                           | 何が分かるか                                                |
| ---------------------------------------------------------------------------------------------- | ----------------------------------------------------------- |
| [実装からPRマージまで](development/PR_WORKFLOW.md)                                             | 実装からPRマージまでの手順と完了条件                        |
| [作業単位の一括実行（設計から評価まで）](development/DELIVERY_WORKFLOW.md)                     | 「次」で設計・実装・評価を一括で行う手順と評価ゲート        |
| [AI 構築キューと並列担当の手順](development/AI_BUILD_QUEUE.md)                                 | キューの AI を担当ごとに並列で作る手順と完了の定義          |
| [欠落リストの一覧（先頭10体）](development/GAP_LISTS.md)                                       | AI 構築キューの先頭10体の欠落リスト（未承認）               |
| [全公式AIの実装接続仕様と設計欠落レビュー](development/AI_IMPLEMENTATION_CONNECTION_REVIEW.md) | 全公式AIの接続の共通仕様と設計欠落一覧（未承認）            |
| [手法単体AI（Tomiya pure）の構築キュー](development/PURE_TECHNIQUE_AI_QUEUE.md)                | 名前なしの手法単体AI 59件の一覧と判断保留 8件               |
| [名前なしReference AIの個別設計（#474〜#489）](development/PURE_REFERENCE_AI_DESIGN.md)        | 16件の目的・設計・完了条件の転記と欠落リスト                |
| [第1次 Tomiya AI リーグ 参加者名簿](development/FIRST_LEAGUE_ROSTER.md)                        | 名前付き103体と名前なし手法単体59体（未実装）の名簿         |
| [Codex ワークフロー](development/CODEX_WORKFLOW.md)                                            | Codex に実装を任せる場面とタスクの形                        |
| [オープンPRの判断記録](development/PR_BACKLOG_DECISIONS.md)                                    | PRバックログの判断と理由                                    |
| [Python証明書インシデントの確認記録](development/PYTHON_CERT_INCIDENT_CHECK.md)                | 証明書関連の更新に対する確認結果                            |
| [ユーザー指示の記録](development/USER_DIRECTIVES.md)                                           | 作業の進め方、モデル配分、リーグと強さの順序の指示          |
| [コーディング規約（日本語）](development/coding-guidelines.ja.md)                              | 実装規約の正本                                              |
| [Coding Guidelines（英語・補助）](development/coding-guidelines.md)                            | 実装規約の英語版（補助翻訳）                                |
| [常駐AI通信の状況](development/persistent-ai-transport-status.md)                              | 常駐型AIバックエンドの通信の確認結果                        |
| [1.0.0 リリース到達条件](release/1.0.0.md)                                                     | 1.0.0 の判定基準                                            |
| [1.0.0 手動リリース確認チェックリスト](release/1.0.0-manual-checklist.md)                      | RC成果物を手動で確認する手順                                |
| [リリース前E2E検査](release/RELEASE_E2E.md)                                                    | 配布成果物を検査し release blocker を判定する               |
| [リリース前E2E検査の実行手順](release/RELEASE_E2E_RUNBOOK.md)                                  | 配布成果物の検査を実行し報告を保存する手順                  |
| 文書                                                                                           | 何が分かるか                                                |
| ---------------------------------------------------------------------------                    | ----------------------------------                          |
| [実装からPRマージまで](development/PR_WORKFLOW.md)                                             | 実装からPRマージまでの手順と完了条件                        |
| [作業単位の一括実行（設計から評価まで）](development/DELIVERY_WORKFLOW.md)                     | 「次」で設計・実装・評価を一括で行う手順と評価ゲート        |
| [AI 構築キューと並列担当の手順](development/AI_BUILD_QUEUE.md)                                 | キューの AI を担当ごとに並列で作る手順と完了の定義          |
| [欠落リストの一覧（先頭10体）](development/GAP_LISTS.md)                                       | AI 構築キューの先頭10体の欠落リスト（未承認）               |
| [手法単体AI（Tomiya pure）の構築キュー](development/PURE_TECHNIQUE_AI_QUEUE.md)                | 名前なしの手法単体AI 86件の一覧と判断保留 8件               |
| [名前なしReference AIの個別設計（#474〜#489）](development/PURE_REFERENCE_AI_DESIGN.md)        | 16件の目的・設計・完了条件の転記と欠落リスト                |
| [名前なし43候補の実装着手仕様と共通契約（#493）](development/PURE_43_CANDIDATE_SPEC.md)        | 第6次・第7次43候補の共通契約と候補ごとの着手仕様・対象Issue |
| [第1次 Tomiya AI リーグ 参加者名簿](development/FIRST_LEAGUE_ROSTER.md)                        | 名前付き101体と名前なし手法単体59体（未実装）の名簿         |
| [Codex ワークフロー](development/CODEX_WORKFLOW.md)                                            | Codex に実装を任せる場面とタスクの形                        |
| [オープンPRの判断記録](development/PR_BACKLOG_DECISIONS.md)                                    | PRバックログの判断と理由                                    |
| [Python証明書インシデントの確認記録](development/PYTHON_CERT_INCIDENT_CHECK.md)                | 証明書関連の更新に対する確認結果                            |
| [ユーザー指示の記録](development/USER_DIRECTIVES.md)                                           | 作業の進め方、モデル配分、リーグと強さの順序の指示          |
| [コーディング規約（日本語）](development/coding-guidelines.ja.md)                              | 実装規約の正本                                              |
| [Coding Guidelines（英語・補助）](development/coding-guidelines.md)                            | 実装規約の英語版（補助翻訳）                                |
| [常駐AI通信の状況](development/persistent-ai-transport-status.md)                              | 常駐型AIバックエンドの通信の確認結果                        |
| [1.0.0 リリース到達条件](release/1.0.0.md)                                                     | 1.0.0 の判定基準                                            |
| [1.0.0 手動リリース確認チェックリスト](release/1.0.0-manual-checklist.md)                      | RC成果物を手動で確認する手順                                |
| [リリース前E2E検査](release/RELEASE_E2E.md)                                                    | 配布成果物を検査し release blocker を判定する               |
| [リリース前E2E検査の実行手順](release/RELEASE_E2E_RUNBOOK.md)                                  | 配布成果物の検査を実行し報告を保存する手順                  |

## Issue カタログ（全 Issue の設計と実装漏れ）

| ファイル                                       | 対象 Issue | 内容                                                     |
| ---------------------------------------------- | ---------- | -------------------------------------------------------- |
| [ISSUES_428-357](ai_catalog/ISSUES_428-357.md) | #428〜#357 | 分類・目的・完了条件・設計書・実装場所・実装漏れチェック |
| [ISSUES_356-302](ai_catalog/ISSUES_356-302.md) | #356〜#302 | 同上                                                     |
| [ISSUES_301-252](ai_catalog/ISSUES_301-252.md) | #301〜#252 | 同上                                                     |
| [ISSUES_251-203](ai_catalog/ISSUES_251-203.md) | #251〜#203 | 同上                                                     |
| [ISSUES_202-74](ai_catalog/ISSUES_202-74.md)   | #202〜#74  | 同上                                                     |
| [ISSUES_73-6](ai_catalog/ISSUES_73-6.md)       | #73〜#6    | 同上                                                     |

運用手順は [OPERATION.md](ai_catalog/OPERATION.md)

## 判断記録

- 判断記録（ADR）は、重要な判断ごとに1ファイルで残します。形式は [ADR_TEMPLATE](../.claude/cloud-rules/ADR_TEMPLATE.md) を使います。
- 作業単位の判断の記録は、[オープンPRの判断記録](development/PR_BACKLOG_DECISIONS.md)と[Python証明書インシデントの確認記録](development/PYTHON_CERT_INCIDENT_CHECK.md)にあります。

## 検証

- 目次と設計書の検査: `python3 tools/check_docs.py doc`
- 変更した文書のリンク検査: `python3 tools/check_links.py <変更した文書>`
- 整形の検査: `BASE_SHA=$(git rev-parse origin/main) HEAD_SHA=HEAD python3 tools/check_markdown_format.py`

## 判断記録（ADR）

- [ADR-0001: リリース前E2E検査は既存の検査を束ねる実行器にする](adr/0001-release-e2e-runner.md)
- [ADR-0002: 永続化はファイル（JSON・JSONL）を正とし、DB は導入しない](adr/0002-storage-format.md)
- [ADR-0003: GUI はブラウザで動く静的な画面にする](adr/0003-gui-technology.md)
