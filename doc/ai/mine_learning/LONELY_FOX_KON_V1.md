# 一人ぼっちのキツネ コン v1

- 状態: v1 仕様（Issue #504）
- 最終確認日: 2026-12-28

## 目的

履歴・経路表現に頼らない純粋な局面学習の有効性を測る基準を作ります。湯のみコウモリとの比較で、履歴を持つことが棋力と学習効率に寄与するかを調べます。

## 要約

「一人ぼっちのキツネ コン」は、途中経路を使わず、現在局面のキーだけから V(s)・Q(s,a)・訪問回数を引いて指す Position Mine Learning の将棋AIです。経路付きの湯のみコウモリ（[経路履歴 v1](PATH_HISTORY_V1.md)）と対になる基本系で、実装は `tools/mine_fox/` にあります。Registry 上の識別名は `lonely_fox_kon` です。

## 局面キー

`make_position_key()` は SFEN から盤面（成り状態・先後の駒を含む）、手番、持ち駒の3項目だけを残した文字列です。手数（ply）は経路に依存するため捨てます。ハッシュではなく内容そのものなので、衝突しません。異なる棋譜から同一局面へ来ても同じキーになり、持ち駒・手番・成りの違いは別キーになります。直前の着手列、戦型へ至った順序、駒の移動履歴は、学習入力にも特徴量にも入れません。千日手・連続王手の判定に履歴が必要な場合は、対局側（`run_self_play` や共通審判）が履歴を持ち、学習特徴とは分離します。

## 構成

| 要素                  | 実装                       | 内容                                                                                                                                           |
| ------------------- | ------------------------ | -------------------------------------------------------------------------------------------------------------------------------------------- |
| PositionKey         | `experience_store.hpp`   | 上記の正準キー                                                                                                                                      |
| ExperienceStore     | `experience_store.hpp`   | キー単位の V・Q・訪問回数を出自別に持つハッシュ表（tabular）                                                                                                          |
| Learner I/F         | `learner.hpp`            | `ValueLearner` が差し替え口。`TabularReturnLearner` が標準実装                                                                                           |
| ExplorationPolicy   | `exploration_policy.hpp` | 探索戦略を設定で切り替える                                                                                                                                |
| Outcome/TD updater  | `learner.hpp`            | Monte Carlo・TD・n-step を `LearnerConfig` で切り替える                                                                                               |
| Checkpoint          | `experience_store.hpp`   | `serialize_checkpoint` と `deserialize_checkpoint`                                                                                            |
| Player 統合           | `fox_engine.hpp`         | `FoxEngine` は Core の `Engine` を実装する                                                                                                          |
| 自己対局                | `fox_engine.hpp`         | `run_self_play` が対局し、終局から学習する                                                                                                                |
| Registry・比較         | `fox_league.hpp`         | `register_fox_participant` と `run_comparison`                                                                                                |
| 外部棋譜の取り込み           | `kifu_import.hpp`        | 出自 External として学習する                                                                                                                          |
| 比較実験                | `experiment.hpp`         | 世代ごとの指標と履歴あり/なしの集約比較                                                                                                                         |
| コマンド                | `app/main.cpp`           | `kadoka_mine_fox` の train・import・play・experiment                                                                                             |
| 学習 runner 受け口       | `training_runner.hpp`    | `run_training_via_runner` が 1 コア指定で自己対局学習し checkpoint を返す                                                                                    |
| AI Package manifest | `fox_league.hpp`         | `make_fox_manifest` が `kadoka.best_manifest.v1` の raw 層 manifest を作る。model は `lonely_fox_kon`、config_hash は個体の search_config_hash と同じ値（#504） |

## 学習単位

`PositionExperience` は、局面キー・合法手・選んだ手・次局面キー・終局か・結果・value と action の教師値・確信度・訪問回数・出自・モデル版を持ちます。結果は「その手を指した側から見た」値で、勝ち 1、引分 0.5、負け 0 です。

ExperienceStore は局面ごとに V(s) を、着手ごとに Q(s,a) を、出自（自己生成・外部棋譜）別の平均と回数で持ちます。更新は重み付きの逐次平均で、学習率は `max(重み/累積回数, 下限)` に確信度を掛けた値です。読み出しは出自の重み（`SourceWeights`）で合成し、確信度は `n/(n+k)`、不確実性は `1 - 確信度` です。外部棋譜の重みを 0 にすれば、自己生成だけの見積りに分離できます。外部棋譜の着手は正解として固定せず、重みで扱います。

## 終局からの学習

教師値は 0.5 を中立として、終局までの手数だけ割引して寄せます。

- Monte Carlo は、終局結果を全手へ割引して返します。
- Td は、1手先の局面価値を手番の反転を考慮して使います。
- NStep は、n 手以内に終局へ届けば結果を、届かなければ n 手先の局面価値を使います。

教師値は更新前の表から先に全部計算し、更新順の影響を受けません。

## 行動選択

`ExplorationKind` は Greedy、EpsilonGreedy、Ucb、UncertaintyBonus、Softmax、Mixed です。Mixed は `epsilon×(1-局面の確信度)` の確率で不確実性が最大の候補を選び、それ以外は Q に不確実性の bonus を足した最大を選びます。未知局面では全候補の確信度が 0 なので、探索できます。選ぶ手は常に Core の合法手のなかからだけです。乱数は seed 固定の `std::mt19937_64` で、処理系依存の分布は使いません。

## 固有 trace

`FoxEngine::last_trace()` は、局面キー、V(s) と N(s)、候補ごとの Q・訪問回数・不確実性・確信度・探索 bonus、選んだ手、選択理由（exploit か explore）、モデル版、世代を返します。`trace_to_json()` で1行の JSON にできます。

## Checkpoint

保存形式は UTF-8 のタブ区切りテキスト `kadoka.mine_fox_checkpoint.v1` です。モデル版・世代・経験総数・再利用数のあとに、局面を P 行、着手を A 行として並べます。実数は最短表現で書き、復元で同じ値になります。キー順で出力するため、同じ状態は同じバイト列です。未知のヘッダ、列数の不一致、不正な数値、P 行より前の A 行、重複、末尾の LF 欠落は `std::invalid_argument` で拒否します。

## 自己対局と Registry

`run_self_play` は、同じ ExperienceStore を共有する先後2つの `FoxEngine` で対局し、終局・千日手を Core の判定で扱い、終局後に学習します。全対局のあとに世代を 1 進めます。打ち切り手数は引分として扱います。`register_fox_participant` は種別 `experimental`・層 `raw` で共通 ParticipantRegistry へ登録し、探索戦略・重み・確信度・モデル版が変わると ID が変わります。

## 比較実験

`run_comparison` は、コンと任意の `Engine` を同じ開始局面・同じ上限で先後交互に対局させ、勝敗・不正出力・手数を返します。`StoreMetrics` は、局面数・経験の集約率（経験数/局面数）・既知局面への再利用率・概算バイト数を返し、記憶量のトレードオフの測定に使います。

## 学習 runner の受け口

`run_training_via_runner` は、学習を runner 経由で依頼する受け口です。`TrainingRunnerRequest::cores` は 1 だけを受け付け、2 以上は `std::invalid_argument` で拒否します（#504。並列化は未対応のため、学習は 1 コアに限ります）。受理した依頼は `run_self_play` で学習し、学習後の store を checkpoint テキストにして `TrainingRunnerResult` で返します。学習の長時間実行や、runner の起動・資源管理はこの受け口の外側です。

## 公式AIとしての登録

`register_fox_official` は、`PresetCatalog` へ Technique Preset `position_mine_learning`（学習可能、`legal_moves` が必要）を登録し、`OfficialAiCatalog` へ公式AI `official-lonely-fox-kon`（表示名「一人ぼっちのキツネ コン」）をその部品だけで登録します。競技個体は従来どおり `register_fox_participant` で ParticipantRegistry へ登録します（#504）。#205 の共有カタログは登録の条件にしません。現行の `OfficialAiCatalog` で登録でき、#205 ができた時は部品 ID を対応付けます。

## 外部プロセスとしての実行

`kadoka_mine_fox play --checkpoint <file> [--seed N] [--trace <file>]` は、`PersistentProcessAIBackend` の行プロトコル（`request`／`sfen`／`end` を読み、`result`／`move`／`end` を返す）で指します。対局中は学習せず、`--trace` があれば固有 trace を1手1行で追記します。

| 案                           | 判断  | 理由                                           |
| --------------------------- | --- | -------------------------------------------- |
| 既存の process backend の行プロトコル | 採用  | Player API 側の変換口が実装済みで、新しい形式を増やさないためです       |
| USI                         | 不採用 | Player API 側の backend ではなく、外部ソフト向けの変換が別に必要です |
| 独自の JSON 形式                 | 不採用 | 読み手の backend を新しく作る必要があります                   |

OS 固有の隔離 backend と資源上限の実強制は、[AI Package サンドボックス runner](../../specifications/AI_PACKAGE_SANDBOXED_RUNNER.md) 全体の未実装項目です。コン固有の作業ではないため、この設計では扱いません（#504）。

## 学習と checkpoint のコマンド

- `kadoka_mine_fox train --checkpoint <file> [--games N] [--seed S] [--max-plies P] [--cores 1]` は、checkpoint があれば復元して自己対局し、保存します。
- `kadoka_mine_fox import --checkpoint <file> --kifu <file>` は、外部棋譜を取り込んで保存します。

保存は一時ファイルへ書いてから改名するため、途中で失敗しても元のファイルは残ります。

## 外部棋譜の取り込み

1行を1局とし、`startpos [moves ...] result black|white|draw`、または `sfen <4項目> [moves ...] result ...` を読みます。全行の着手を Core の合法手で検証してから学習するため、不正な行があれば何も変わりません。出自は External で、重みは `SourceWeights::external`（仮の値 0.25、#504）です。CSA や KIF は、USI 形式へ変換してから渡す方針にします。理由は、棋譜形式の解析を局面学習から分離するためです。

## 比較実験（湯のみコウモリとの ablation）

`run_experiment` と `kadoka_mine_fox experiment [--generations N] [--games N] [--eval-games N] [--max-plies P] [--seed S]` は、世代ごとに次を出力します。

- 局面数、経験の集約率、再利用率、概算バイト数
- 同じ自己対局の着手列を「局面キー」と「経路+局面キー」で数えた種類数（履歴なし/ありの経験集約の比較）
- 相手との勝敗と、評価対局で未学習だった局面の割合

相手は `Engine` I/F なら何でも渡せます。コマンドの相手は学習しない一様ランダム（`uniform_legal`）です。評価中のコンは Greedy で指し、学習しません。経路キーの種類数は、履歴を持つ学習器が別々に覚える状態の数にあたります。湯のみコウモリ本体の棋力との比較は、本体（#57、#58）を相手に差し込む接続だけが残っています。

### 実測（仮の条件、#504）

条件は `--generations 5 --games 20 --eval-games 20 --max-plies 160 --seed 1`（2026-12-28、Release、1 コア）です。

| 世代  | 局面数（履歴なし） | 経路+局面の種類数 | 再利用率  | 概算バイト数  | 勝-敗-分  | 未学習局面の割合 |
| --- | --------- | --------- | ----- | ------- | ------ | -------- |
| 1   | 2441      | 2561      | 0.056 | 427517  | 0-2-18 | 0.989    |
| 2   | 5241      | 5399      | 0.038 | 918232  | 0-1-19 | 0.987    |
| 3   | 6788      | 7161      | 0.064 | 1193522 | 0-1-19 | 0.986    |
| 4   | 7795      | 8323      | 0.078 | 1375168 | 0-1-19 | 0.984    |
| 5   | 9162      | 9817      | 0.083 | 1618878 | 0-2-18 | 0.981    |

5 世代では、履歴なしの状態数は経路ありより約 7% 少なく、再利用率も上がります。一方で評価局面の 98% 以上が未学習で、基準相手に勝ち越せていません。この規模では棋力の向上は確認できていません。

## 未実装と暫定値

- 湯のみコウモリ本体との実機比較は未実装（依存: #57、#58）です。相手の `Engine` を `run_experiment` か `run_comparison` へ渡す接続だけが残っています（#504）。
- OS 固有の隔離 backend は、runner 共通の未実装項目です（#504）。
- 棋力の世代推移・汎化性能の長時間評価は未実施です（#504）。
- 割引率・探索率・重み・確信度の半飽和回数・打ち切り手数などの既定値は仮の値（#504）です。根拠となる実験結果がまだ無く、確定していません。

## 確認

`mine_fox_test` は、同一局面・異経路の統合、持ち駒・手番・成りの区別、出自の分離、3つの還元方式、各探索戦略、未知局面の探索、合法手のみの選択、固有 trace、checkpoint の往復と破損拒否、seed 固定の再現性、自己対局からの学習、Registry 登録と ID の変化、AI Package manifest の検証と往復、同条件の対局比較、1 コア指定の学習 runner 受け口（複数コア指定の拒否と checkpoint 出力）、`NativeEngineBackend` 経由で合法手を返すこと（Player 側の AIBackend 呼び出し）、公式AI登録と二重登録の拒否、外部棋譜の取り込みと不正入力の拒否、比較実験の seed 固定の再現性、checkpoint ファイルの往復、`kadoka_mine_fox play` を process backend 経由で呼んで合法手が返ることを確認します。
