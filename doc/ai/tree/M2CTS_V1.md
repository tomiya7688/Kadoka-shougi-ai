# 龍門の三姉妹 M2CTS v1

- 目的: 探索木の各 leaf で Router が専門家（長女・次女・三女）を選び、校正済みの value と policy を混合する公式AI「龍門の三姉妹」の基盤（M2CTS）の仕様と実装状況を定めます。
- 状態: v1 基盤実装（Issue #435）。専門家は学習済みモデルではなく固定評価器の代替です。完了条件の一部が達成、残りは未実装です（後述の状況表）。
- 最終確認日: 2026-12-28
- 関連: [Issue #435](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/435)、[αβ探索 v1](ALPHA_BETA_SEARCH_V1.md)、[Participant Registry v1](../PARTICIPANT_REGISTRY_V1.md)、[探索要求 Search Request v1](../../specifications/SEARCH_REQUEST_V1.md)

## 要約

M2CTS は、共通の PUCT 探索の各 leaf で「どの専門家に評価させるか」を Router が決める方式です。専門家は3体で、長女は序盤、次女は中盤、三女は終盤を初期カリキュラムとして担当しますが、専門領域は手数で固定せず、各専門家は全局面に有効な出力を返します。専門家の出力は同じ根視点の勝敗尺度 `[-1, 1]` へ校正し、合法手マスク後に正規化した policy とともに混合します。

原論文（M2CTS）の書誌・アルゴリズム・ライセンスは未確認のため、本書は Kadoka 向けの設計提案であり、原論文の再現仕様ではありません。原論文の成果を将棋で保証しません。個人名・性格は未確定のため、Registry ID は暫定の `ryumon_m2cts` です（#435）。

## 対象読者と使い方

探索方式を比べる開発者向けです。ヘッダは `tools/m2cts/include/kadoka/m2cts/` にあり、次の4つに分かれます。

- `m2cts.hpp`: 専門家・Router・探索（`run_m2cts`）・Engine（`M2ctsEngine`）。
- `m2cts_training.hpp`: 反事実の router 教師、バケット Router の学習、regret、崩壊と同質化の診断。
- `m2cts_participant.hpp`: ParticipantRegistry への登録。
- `m2cts_runner.hpp`: Router の学習 runner と、先後交換の ablation 対局。

最小の使い方は、`M2ctsEngine` を既定のまま作り、既存の `Engine::search`（履歴つきの `SearchRequest` を含む）から呼ぶことです。bundle と Router は構築時に固定し、対局の途中では差し替えません。

## 探索の契約

| 項目               | 契約                                                              |
| ---------------- | --------------------------------------------------------------- |
| 探索               | 共通の PUCT。leaf ごとに Router が専門家を選び、node へ版と出力を固定する                |
| 専門家の出力           | 根視点へ校正済みの value、合法手マスク後に合計 1 へ正規化した policy、計算費用                 |
| Router の重み       | 欠損した専門家をマスクし、合計 1 に正規化する。全欠損は探索を開始しない                           |
| 選択方式             | `Top1`（初期の既定）、`AdaptiveTopK`、`AllExperts`                       |
| 追加推論             | 次点以降の重みの比・最小重み・期待改善（重み×尺度）と費用の比較で決める                            |
| 同一 node の評価      | 一度だけ。展開後に value・policy を上書きしない。探索中の専門家変更や再評価は認めない               |
| 版の固定             | bundle 版・Router 版を探索開始時に固定する。専門家・Router・出力の版が違えば開始または評価を拒否する    |
| バッチ推論            | `batch_size` 個の leaf を予約訪問（virtual loss）で選び、専門家別にまとめて評価する       |
| 期限               | 専門家の各評価の前に中断旗と時間上限を確かめ、超過なら推論待ちを破棄する。根が未評価なら合法な最初の手を返す          |
| 終局・詰み            | Core の終端判定と履歴つきの千日手判定を専門家の推定より優先する。勝ちの証明は親へ伝え、根の勝ちが証明されたら早期に止める |
| 出力が不正な専門家        | 形式の不正（長さ・非有限・合計）な出力は欠損として扱う。版の取り違えは拒否する                         |
| 全専門家が出力できない node | 固定の駒価値評価と一様 policy へ戻し、node の記録に `fallback` を付ける                |

## 専門家・Router・baseline

専門家の標準実装 `HeuristicExpert` は、固定の評価器（`MaterialEvaluator` または `KingSafetyEvaluator`）の評価を専門家ごとの尺度で校正し、1手先の評価の softmax を policy にします。学習済みモデルがないための代替であり、校正尺度・温度は初期値です（#435）。

| 比較対象      | 実装                                            |
| --------- | --------------------------------------------- |
| 単一専門家     | `SingleExpertRouter`                          |
| 固定序中終盤切替  | `FixedPhaseRouter`（境界は初期カリキュラムの設定）            |
| 三者平均      | `UniformRouter` と `SelectionMode::AllExperts` |
| 学習 Router | `BucketRouter`（局面バケットごとの重み。教師が無いバケットは固定位相へ戻る） |

## 学習・診断

`make_counterfactual_sample` は、同一局面・同一予算で各専門家を単独探索し、全専門家混合の基準探索との value 一致と最善手一致から品質を、根の訪問分布の JS divergence から不確実性を作ります。実際に選ばれた専門家だけでなく全員の結果を教師にします。`train_bucket_router` は効用（品質 - 費用 - 不確実性）の softmax をバケットごとに平均します。`router_regret` は選ばなかった専門家との効用差を測ります。

`diagnose_usage` は、専門家の利用割合が偏っていても棋力が基準から落ちていなければ「合理的な集中」とし、集中と棋力の劣化が重なった時だけ「崩壊」と判定します。専門家間の policy の平均 JS divergence が小さければ「同質化」とします。三者の利用率が均等かどうかは目的にしません。

## 検証

`ctest -R m2cts` で次の5つを実行します。USI からの選択は `usi_engine_protocol_test` で確かめます。

| 試験                           | 内容                                                                                           |
| ---------------------------- | -------------------------------------------------------------------------------------------- |
| `kadoka_m2cts_test`          | 校正・出力の契約・重みのマスク・Router・特徴・探索の再現・単一評価・欠損・版固定・選択方式・詰みの優先・期限と中断・Engine 境界                       |
| `kadoka_m2cts_training_test` | JS divergence・反事実教師・バケット学習・regret・崩壊と同質化の診断                                                  |
| `kadoka_m2cts_runner_test`   | 学習 runner の分割・再現・採否の規則、固定ノード数と固定実時間の先後交換の集計、不正入力                                             |
| `kadoka_m2cts_match_test`    | Registry 登録と ID の安定、先後交換の対局、同じ評価回数での比較軸                                                      |
| `kadoka_m2cts_release_test`  | Wilson 下限・Dataset Recipe の件数配分・昇格判定・Champion 組の昇格と rollback・予測校正 ECE・グループ単位と局面単位の holdout 分割 |

## 実装状況（Issue #435 の項目）

| 項目                                                    | 状況  | 備考                                                                                                                                                                                                     |
| ----------------------------------------------------- | --- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| 原論文 M2CTS の書誌・アルゴリズム・ライセンス確認、#293 へ登録                 | 未実装 | 外部文献の確認が必要（依存: #293。この環境は外部へ接続しないため未確認）。本書は提案（#435、#293）                                                                                                                                               |
| 三専門家の共通 I/F、Value 校正、固定 router baseline               | 達成  | 専門家は固定評価器の代替（#435）                                                                                                                                                                                     |
| ノード単位 router と専門家別バッチ推論                               | 達成  | virtual loss によるバッチ選択と専門家別の評価                                                                                                                                                                          |
| 探索中の専門家変更の契約（新規展開・明示的再評価）                             | 達成  | 展開時のみ変更可能。明示的再評価は認めないため作らない（#435。「再評価の決定」を参照）                                                                                                                                                          |
| 詰み証明・終局判定の優先                                          | 達成  | Core の終端判定・千日手判定。詰み専用探索は含まない                                                                                                                                                                           |
| top-1 と曖昧時の top-2/3、追加推論の期待改善と費用の比較                   | 達成  | `AdaptiveTopK`。期待改善は重み×尺度の簡易式（#435）                                                                                                                                                                    |
| 専門 Dataset Recipe、router 教師生成、学習 runner               | 部分  | router 教師生成、バケット学習、学習 runner（`run_router_learning`）は達成。Dataset Recipe は型・検査・件数配分まで達成し、実データへの接続は未実装（依存: #547）（#435）                                                                                     |
| 共通初期モデルからの分岐と独立初期化の比較、共有 trunk との同メモリ比較               | 未実装 | 学習対象のモデルが無い（依存: #512）（#435）                                                                                                                                                                            |
| 専門家別の自己生成データ・他者データ比率、改善 policy の専門家別帰属、固定一般能力セット      | 部分  | 比率と一般能力セットの比率を `DatasetRecipe` で保持・配分する。改善 policy の帰属と実データは未実装（依存: #547、#428）（#435）                                                                                                                    |
| 負荷偏り・専門家崩壊・同質化の監視                                     | 達成  | `diagnose_usage`。負荷正則化と多様性制約の比較は未実装（関連: #262。#435）                                                                                                                                                     |
| 同予算ablation（固定ノード数・固定実時間・先後交換）                        | 部分  | 固定ノード数・固定実時間の先後交換対局（`run_ablation`）、Wilson 下限、予測校正の ECE、専門領域別の集計は達成。同総パラメータ比較は学習モデルが無いため未実装（依存: #512。#435）                                                                                             |
| router regret・専門家利用分布・推論遅延・メモリ・探索ノード数の記録              | 達成  | `M2ctsOutcome` と `router_regret`                                                                                                                                                                       |
| 学習・選抜・最終 holdout の分離、未見相手での検証                         | 部分  | `split_holdout_positions` と学習 runner で分離。未見の外部相手との対局は未実装（依存: #514。#435）                                                                                                                                |
| 旧 router × 新 expert の交差評価、校正ずれの検出、一体ずつ更新と同時更新の比較      | 未実装 | 複数世代の専門家が必要（依存: #428）（#435）                                                                                                                                                                            |
| Champion 昇格・rollback、checkpoint 組の原子的な昇格（bundle 単位）   | 部分  | `ChampionSlot` が bundle と Router 版の組を検査してから差し替え、1段階の rollback を行う。対局結果から昇格へ流す処理は `promote_from_match` で達成し、対局の実行と学習は `run_ablation` と `run_router_learning` で達成し、両者を昇格まで自動で流す常設の処理は未実装（依存: #428）（#435） |
| USI / AI Package 統合                                   | 部分  | USI は `kadoka_usi_engine` の `setoption name Search value m2cts` で達成。AI Package への統合は、組み込み Engine を載せる manifest の仕様が無いため未実装（Issue 番号は未確認、#435）                                                          |
| 既存の Engine / SearchRequest / ParticipantRegistry への接続 | 達成  | 履歴つき探索と登録を実装                                                                                                                                                                                           |

## 昇格と配合（#435）

`decide_promotion` は候補の勝ち・引き分け・負けから得点率（引き分けは 0.5）を求め、その Wilson 片側下限が `0.5 + margin` を超えた時だけ昇格とします。対局数が `min_games` に満たない時は保留します。`ChampionSlot` は bundle と Router 版を組として持ち、昇格の判定が Promoted で、かつ候補の組が完全で版が現行と異なる時だけ差し替えます。差し替えは検査の後に行い、失敗時は状態を変えません。`DatasetRecipe` は専門家ごとの自己生成・他者データ・一般能力セットの比率を持ち、合計が 1 であることを検査してから件数を配分します。

## 再評価の決定（#435）

探索中に同一 node の専門家を変えて評価し直すこと（明示的再評価）は認めず、実装も作りません。契約表のとおり、同一 node の評価は一度だけで、展開後に value・policy を上書きしません。

- 理由: 過去の backup を無断で書き換えると、探索の結果が再現できなくなり、版の固定（bundle 版・Router 版）とも衝突します。
- 退けた案1: 明示的再評価を作り、専門家を途中で差し替えて過去の backup を更新する。過去の backup の上書きになるため退けました。
- 退けた案2: 再評価を専用の契約として作る。新しく展開する node で評価し直せば足りるため、追加の契約は作りません。

## 学習 runner と ablation（#435）

`run_router_learning` は、局面をグループ単位で学習・選抜・holdout に分け、学習集合だけから反事実教師を使って表を作ります。採否（`adopted`）は、選抜集合の regret が固定位相 Router より真に小さい時だけ true です。holdout は報告だけに使い、採否には使いません。

`run_ablation` は、候補と各比較方式に同じ上限（固定ノード数か固定実時間）を与え、開始局面ごとに先後を入れ替えて対局します。千日手と引き分けは 0.5、手数上限などの未決着は勝敗の集計から除いて別に数えます。固定実時間では `config.playouts` も上限になるため、十分大きくします。利用分布は `diagnose_usage` へ渡して崩壊を診断します。

- 選んだ理由: 採否を選抜集合だけで決めると、最終 holdout が選抜に漏れません。
- 退けた案1: holdout の regret で採否を決める案は、holdout が最終評価でなくなるため退けました。
- 退けた案2: 手数上限の局を引き分けに数える案は、短い対局ほど得点率が 0.5 に寄るため退けました。
- 退けた案3: USI の M2CTS を別の実行ファイルにする案は、`position` と `go` の解析が重複するため、`kadoka_usi_engine` の `Search` 設定にしました。

原論文の候補は「Checkmating One, by Using Many: Combining Mixture of Experts with MCTS to Improve in Chess」（arXiv 2401.16852）ですが、記憶に基づく未確認の情報です。この環境は arXiv へ接続できないため（403）、書誌・アルゴリズム・ライセンスは確認していません（#435、#293）。

## 暫定値

次の値は初期設定で、比較の結果を見て見直します（#435）。`ValueCalibration`（専門家ごとの尺度）、`FixedPhaseRouter` の境界（0.25・0.6）、`M2ctsConfig` の既定（`playouts=400`、`c_puct=1.5`、`batch_size=8`、`ambiguity_ratio=0.8` など）、`PromotionOptions` の `min_games=400` と `margin=0.0`、`HoldoutRatios`（0.7・0.15・0.15。仮の値、#435）。いずれも `search_config_hash` へ入り、変えると個体 ID が変わります。
