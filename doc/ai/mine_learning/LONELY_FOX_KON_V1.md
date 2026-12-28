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

| 要素 | 実装 | 内容 |
| --- | --- | --- |
| PositionKey | `experience_store.hpp` | 上記の正準キー |
| ExperienceStore | `experience_store.hpp` | キー単位の V・Q・訪問回数を出自別に持つハッシュ表（tabular） |
| Learner I/F | `learner.hpp` | `ValueLearner` が差し替え口。`TabularReturnLearner` が標準実装 |
| ExplorationPolicy | `exploration_policy.hpp` | 探索戦略を設定で切り替える |
| Outcome/TD updater | `learner.hpp` | Monte Carlo・TD・n-step を `LearnerConfig` で切り替える |
| Checkpoint | `experience_store.hpp` | `serialize_checkpoint` と `deserialize_checkpoint` |
| Player 統合 | `fox_engine.hpp` | `FoxEngine` は Core の `Engine` を実装する |
| 自己対局 | `fox_engine.hpp` | `run_self_play` が対局し、終局から学習する |
| Registry・比較 | `fox_league.hpp` | `register_fox_participant` と `run_comparison` |
| AI Package・Player API | `fox_package.hpp` と `app/package_main.cpp` | 観測 JSON の応答、外部プロセスの行プロトコル、checkpoint ファイル |
| 世代実験 | `fox_league.hpp` と `app/experiment_main.cpp` | `run_generation_experiment` と TSV 出力 |
| 学習 runner 受け口 | `training_runner.hpp` | `run_training_via_runner` が 1 コア指定で自己対局学習し checkpoint を返す |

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

## AI Package と Player API

`decide_player_action` は、Player API の観測 JSON を受けて行動 JSON を返します。実行ファイル `kadoka_mine_fox_ai` は、Runtime の `PersistentProcessAIBackend` が使う行プロトコルで着手します。指定は `--checkpoint`、`--seed`、`--trace` です。`--trace` は固有 trace を1手1行の JSON で追記します。合法手が無い局面では投了を返し、持将棋の合意の問い合わせは断ります。対局中は学習せず、checkpoint を書き換えません。

権限と資源の宣言は `tools/mine_fox/package/manifest_permissions.json` です。権限は要求せず、資源は CPU 1 コアだけです。`--checkpoint` と `--trace` のファイル権限は、置き場所が利用者ごとに違うため manifest に固定せず、起動する側が渡すパスとして扱います。

実行の形は3案を比べました。

| 案 | 判断 |
| --- | --- |
| 外部プロセス（採用） | 既存の backend と sandbox がプロセス単位で、権限を要求せずに隔離できます |
| 動的ライブラリ（不採用） | `native_library` 権限が必要で、同じプロセスへ読み込むため隔離できません |
| 同一プロセスの登録だけ（不採用） | `NativeEngineBackend` で今も使えますが、Package として配れません |

AI Package 全体の manifest（モデル・checkpoint を含む schema）と、sandbox を使った実行は、共通側の範囲です。ここでは扱いません。

## 世代実験

`run_generation_experiment` は、1世代ぶんの自己対局学習の後、学習をせずに相手と対局させます。比較中のコンは Greedy にして、探索の乱れを除き、学習した見積りの強さを見ます。相手は `Engine` を引数で受けます。これが湯のみコウモリ（#57、#58）を繋ぐ口です。実行ファイル `kadoka_mine_fox_experiment` は、相手を未学習のコンに固定し、世代・局面数・経験数・集約率・再利用率・概算バイト数・勝敗・手数を TSV で出力します。指定は `--generations`、`--games`、`--max-plies`、`--seed`、`--checkpoint` です。

経路付きキーのコンを代わりの比較相手にする案は、採りませんでした。湯のみコウモリは「履歴入力を足しただけのコン」とは別の設計であり、代役の結果を比較実験の結果として扱えないためです。

### 小規模な実行結果

2026-12-28 に `--generations 3 --games 5`（seed 1、打ち切り 256 手）を1コアで実行しました。

| 世代 | 局面数 | 経験数 | 集約率 | 再利用率 | 概算バイト数 | コン勝ち/相手勝ち/引分 |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | 499 | 557 | 1.12 | 0.104 | 87,190 | 1/0/1 |
| 2 | 1,051 | 1,145 | 1.09 | 0.082 | 184,012 | 1/0/1 |
| 3 | 1,581 | 1,715 | 1.08 | 0.078 | 276,760 | 1/0/1 |

比較は世代ごとに2局だけなので、棋力の向上は判断できません。この規模では同一局面への集約はほとんど起きていません。

## 未実装と暫定値

- 湯のみコウモリ本体が未実装のため、履歴あり/なしの ablation と比較実験は未達です（#57、#58）。相手の `Engine` を受ける `run_comparison` と `run_generation_experiment` までを用意しています（#504）。
- 湯のみコウモリの `Engine` は、`search` で現在局面しか受け取りません。履歴を使うには、相手側が自分で局面の推移を保つか、共通の I/F を広げる必要があります（#57）。
- 棋力の世代推移・汎化性能の長時間評価は未実施です（#504）。
- 外部棋譜を取り込む入口（`ExperienceSource::External` で `PositionExperience` を作る変換）は、型だけを用意し、棋譜の読み込みは未実装です（#504）。
- 割引率・探索率・重み・確信度の半飽和回数・打ち切り手数・世代実験の世代数と対局数などの既定値は暫定 preset です（#504）。

## 確認

`mine_fox_test` は、同一局面・異経路の統合、持ち駒・手番・成りの区別、出自の分離、3つの還元方式、各探索戦略、未知局面の探索、合法手のみの選択、固有 trace、checkpoint の往復と破損拒否、seed 固定の再現性、自己対局からの学習、Registry 登録と ID の変化、同条件の対局比較、1 コア指定の学習 runner 受け口（複数コア指定の拒否と checkpoint 出力）を確認します。`mine_fox_package_test` は、Player API、行プロトコルの投了と不正な依頼の拒否、実行ファイルの外部プロセス起動、checkpoint ファイルの往復、manifest の検査、固定 seed の世代実験の再現を確認します。
