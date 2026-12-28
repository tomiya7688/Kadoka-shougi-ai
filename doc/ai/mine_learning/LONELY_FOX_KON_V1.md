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

## AI Package と Player API の接続

`answer_player_observation` は `kadoka.player_observation` の JSON を受け、`kadoka.player_action` の JSON を返します。合法手があれば `move`、終局または合法手が無ければ `resign` です。実行ファイル `kadoka_mine_fox play --observation FILE [--checkpoint FILE] [--seed N]` は、行動 JSON を標準出力へ、固有 trace を標準エラーへ出し、失敗は終了コード 2 です。探索戦略は Greedy に固定します。権限と資源は `make_fox_package_manifest` が宣言します（観測と checkpoint の読み取り、1 コアだけです）。

接続方式は次の案を比べて選びました。

| 案 | 判断 |
| --- | --- |
| 観測をファイルで渡し、1手ごとに起動する | 採用。`PosixProcessLauncher` は標準入力を `/dev/null` にするため、この形だけが SandboxedRunner で動きます。経路を持たない設計なので、手の間に状態を保つ必要もありません |
| 標準入力で常駐して指す | 不採用。現行の launcher では入力を渡せず、launcher の変更が必要です |
| 対局側のプロセス内で `Engine` を呼ぶだけにする | 不採用。AI Package としての起動と権限宣言を確認できません |

## 世代評価

`run_generation_experiment` は、学習前と各世代の学習後に、Greedy のコンを同じ相手と先後交互に対局させ、局面数・経験数・集約率・再利用率・概算バイト数・勝敗を記録します。学習は 1 コアの `run_training_via_runner` を使います。`kadoka_mine_fox experiment` は、相手を一様ランダム（未学習・探索率 1）にして TSV を出します。`kadoka_mine_fox train --out FILE` は学習した checkpoint を書きます。相手は `Engine` なら何でもよいため、湯のみコウモリは実装後に相手として渡します（#57、#58）。

## 基準相手との測定結果

2026-12-28 に `kadoka_mine_fox experiment --generations 4 --games 100 --eval-games 40 --max-plies 256 --seed 1` を 1 コアで実行しました。相手は一様ランダムです。

| 世代 | 局面数 | 経験数 | 集約率 | 再利用率 | 概算バイト | 勝 | 敗 | 引分 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 0 | 0 | 0 | 0.000 | 0.000 | 0 | 0 | 5 | 35 |
| 1 | 9373 | 10256 | 1.094 | 0.086 | 1651744 | 0 | 9 | 31 |
| 2 | 16671 | 18582 | 1.115 | 0.103 | 2948888 | 0 | 6 | 34 |
| 3 | 28935 | 31914 | 1.103 | 0.093 | 5104485 | 0 | 7 | 33 |
| 4 | 38109 | 42281 | 1.109 | 0.099 | 6733320 | 0 | 5 | 35 |

この規模（累計 400 局）では、棋力の向上は確認できませんでした。勝ちは全世代で 0 です。集約率は約 1.1 で、ほとんどの局面を一度しか経験していません。Greedy の評価は、未知局面で同点の先頭の手を選ぶため、表が薄い間は一様ランダムにも負けます。これは湯のみコウモリとの比較ではありません。

## 未実装と暫定値

- 湯のみコウモリ本体が未実装のため、履歴あり/なしの ablation と実機比較は未達です（#57、#58）。比較口の `run_comparison` と、同じ条件で動く `Engine` I/F までを用意しています（#504）。
- 隔離を実際に強制する sandbox backend はこの基本系の外です。試験では `NullSandboxBackend` と未隔離の明示許可で起動経路を確認しています（#504）。
- 世代評価の既定の世代数・対局数は暫定 preset です（#504）。
- 世代推移は上の小規模な測定だけです。大規模な学習と汎化性能の長時間評価は未実施です（#504）。
- 外部棋譜を取り込む入口（`ExperienceSource::External` で `PositionExperience` を作る変換）は、型だけを用意し、棋譜の読み込みは未実装です（#504）。
- 割引率・探索率・重み・確信度の半飽和回数・打ち切り手数などの既定値は暫定 preset です（#504）。

## 確認

`mine_fox_test` は、同一局面・異経路の統合、持ち駒・手番・成りの区別、出自の分離、3つの還元方式、各探索戦略、未知局面の探索、合法手のみの選択、固有 trace、checkpoint の往復と破損拒否、seed 固定の再現性、自己対局からの学習、Registry 登録と ID の変化、同条件の対局比較、1 コア指定の学習 runner 受け口（複数コア指定の拒否と checkpoint 出力）を確認します。`mine_fox_package_test` は、Player API の合法手と投了、世代評価の行と経験の蓄積、権限宣言の検査、SandboxedRunner 経由の実行ファイル起動を確認します。
