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
| AI Package・Player API | `package_adapter.hpp`、`tools/mine_fox/main.cpp` | 外部プロセス `kadoka_mine_fox_ai` と `decide_player_action` |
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

## AI Package と Player API の統合

接続は2つです。

- Player API: `decide_player_action` が `PlayerObservation` の SFEN から `PlayerAction`（着手か投了）を返します。
- AI Package の外部プロセス: `kadoka_mine_fox_ai [--checkpoint PATH] [--seed N] [--trace]` が、標準入出力で `runtime::PersistentProcessAIBackend` の行プロトコルに応答します。backend が付ける `--kadoka-session` は受け付けて無視します。合法手が無い局面は `action resign`、相入玉の合意要求は `agreement decline` を返します。checkpoint が無ければ空の経験表で指し、読めなければ終了コード 1 で終わります。`--trace` を付けると `info` に固有 trace の JSON が入ります。

権限 manifest は `tools/mine_fox/package/manifest_permissions.json` です。要求は CPU 1 コアだけです。

次の案を比べて決めました（#504）。

- 接続方式: プロセス内の `Engine` だけにする案は、AI Package（別プロセス）として動かせないため退けました。新しいプロトコルを作る案は、runtime に既にある行プロトコルと重複するため退けました。
- 探索の設定: 対局用に greedy へ固定する案は、Registry の個体 ID（探索戦略を含む）と実際の指し方がずれるため退けました。`FoxEngineConfig` の既定値をそのまま使います。
- checkpoint の権限: manifest の filesystem 権限は絶対パスが必須ですが、checkpoint の場所は起動する側が引数で決めるため、配布する manifest には固定しません。
- 合意要求: 経験表に合意の価値が無いため、常に断ります。

## 未実装と暫定値

- 湯のみコウモリ本体が未実装のため、履歴あり/なしの ablation と実機比較は未達です（#57、#58）。比較口の `run_comparison` と、同じ条件で動く `Engine` I/F までを用意しています（#504）。
- OS のサンドボックス（`SandboxedRunner`）内での実行確認は未実施です（#504）。外部プロセス backend からの起動は試験で確認します。
- 棋力の世代推移・汎化性能の長時間評価は未実施です（#504）。
- 外部棋譜を取り込む入口（`ExperienceSource::External` で `PositionExperience` を作る変換）は、型だけを用意し、棋譜の読み込みは未実装です（#504）。
- 割引率・探索率・重み・確信度の半飽和回数・打ち切り手数などの既定値は暫定 preset です（#504）。

## 確認

`mine_fox_package_test` は、Player API の合法手と投了、行プロトコルの着手・打ち駒・合意・投了・不正入力拒否、実行ファイルを起動して checkpoint を読む往復、権限 manifest の検査を確認します。

`mine_fox_test` は、同一局面・異経路の統合、持ち駒・手番・成りの区別、出自の分離、3つの還元方式、各探索戦略、未知局面の探索、合法手のみの選択、固有 trace、checkpoint の往復と破損拒否、seed 固定の再現性、自己対局からの学習、Registry 登録と ID の変化、同条件の対局比較、1 コア指定の学習 runner 受け口（複数コア指定の拒否と checkpoint 出力）を確認します。
