# Shougi man Lv1〜Lv4 Human Policy v1

- 目的: 棋力帯別の人間棋譜から「人間が打ちやすい手」を学ぶ Shougi man Lv1〜Lv4 の、依存なしに作れる純粋部分（棋力帯の割り当て、合法手上の方策指標、温度付き着手選択、プレイヤー単位の漏洩検査）を定めます。
- 状態: v1 実装中（純粋部分の第1単位。探索・学習・Core・対局評価への接続は未実装）
- 最終確認日: 2026-12-26
- 関連: [Issue #361](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/361)、[シーソー v1](SEESAW_V1.md)、[鳴 v1](MEI_PROMOTION_V1.md)

## 要約

Shougi man は、棋力帯ごとに人間同士の棋譜だけを分け、その帯の人が実際に指した手を教師として Policy を学習する AI です。この文書は、学習や取得に依存せずに作れる部分を定めます。具体的には、Rating から棋力帯の添字を決める規則、人間の手が方策の何位だったかを測る指標、温度付きの着手選択、同じプレイヤーが訓練と検証に混ざらないことを確かめる検査です。加えて、人間同士の棋譜だけを教師に使う判定（human-vs-human filter）と、Gentle Fetcher の待機・再試行の判定を定めます。

純粋部分は `tools/human_policy`（標準ライブラリと既存の `move_selector` と `dataset_splitter` だけに依存）にあります。棋譜の取得、Lv別データセットの生成、Policy の学習、Core の合法手との接続、対局評価は後続単位です。

## 目的と非目標

- 目的: 棋力帯の境界を取得後に決めても使える割り当て関数、人間の手との一致を帯別に測る指標、研究用の着手選択（argmax・温度・top-k）の入口を用意する。
- 非目標: 人間棋譜の取得と利用条件の確認、棋力境界の決定、Policy の学習、自己対局データの混入、人間らしいミスの人工生成。
- 教師は人間が実際に指した手だけです。エンジンの最善手ラベルや自己対局の棋譜を混ぜる経路は、この部品には作りません。

## 構成

| ファイル                                                              | 役割                           | 依存                                 |
| ----------------------------------------------------------------- | ---------------------------- | ---------------------------------- |
| `tools/human_policy/include/kadoka/human_policy/human_policy.hpp` | 棋力帯・方策指標・温度選択・漏洩検査の公開宣言      | `move_selector`、`dataset_splitter` |
| `tools/human_policy/src/human_policy.cpp`                         | 上の宣言の実装                      | 標準ライブラリ                            |
| `tools/human_policy/include/kadoka/human_policy/human_game.hpp`   | 棋譜のデータ型・由来・human-vs-human 判定 | 標準ライブラリ                            |
| `tools/human_policy/include/kadoka/human_policy/gentle_fetch.hpp` | Gentle Fetcher の待機・再試行の判定（通信なし） | 標準ライブラリ                            |
| `tools/human_policy/src/human_game.cpp`, `tools/human_policy/src/gentle_fetch.cpp` | 上の2つの実装                      | 標準ライブラリ                            |
| `tests/human_policy_test.cpp`                                     | 境界・順位・同点・確率0・seed再現性・漏洩検出・human-vs-human 判定・待機判定の検証 | `kadoka_shogi_human_policy`        |

CMake の登録は `kadoka_shogi_human_policy`（ライブラリ）と `kadoka_human_policy_test`（テスト）です。

## 棋力帯の割り当て

- 棋力帯は `kLevelCount = 4`（Lv1〜Lv4）です。境界は3個で、狭義の昇順だけを許します。
- `assign_strength_level` は、Rating 以下の境界の個数を添字にします。Rating が境界 b0 未満なら Lv1（添字0）、b2 以上なら Lv4（添字3）です。境界値そのものは上の帯に入ります。
- 有限でない Rating は割り当てずに除外します（nullopt）。棋力を推測で埋めません。
- `assign_mover_level` は、着手者本人の対局時点の Rating だけで帯を決めます。相手の Rating は使いません。一局の中で先手と後手が別の帯に入ることがあり、各手は着手者の帯のデータセットへ入ります。
- Rating は情報源ごとに尺度が違います。異なる情報源の Rating を同じ境界値へ通してはなりません。境界は情報源ごとに与えます。

#### Lv別の件数の集計

- `count_level_dataset` は、人間同士の教師棋譜（`policy_teacher`）だけを対象に、各手の着手者本人の Rating で帯へ割り当て、帯ごとの棋譜数（`games`）と手の数（`moves`）を数えます。自己対局・エンジン対局・AI 棋譜は数えません。
- 手の着手者は、0始まりの偶数番目を先手、奇数番目を後手とします（将棋は先手から始まる）。相手の Rating は使いません。
- 着手者の Rating が欠損・非有限の手は、どの帯にも入れず `unassigned_moves` に数えます。
- これは境界の決定（Issue #361「Rating分布の調査と境界決定」）の材料と、Lv別 dataset の件数の確認に使います。学習用 dataset 本体の生成と保存は後続単位です。
- 境界の検査は `assign_strength_level` と同じ規則です。境界の数値は持ちません。

## 境界の数値の扱い

境界の具体的な数値は、取得後の Rating 分布と各帯の棋譜数を見てから決めます（Issue #361「Rating境界はdataset取得前に固定しない」）。この v1 は数値を持ちません。テストは、検証の入力として固定値を渡すだけです。

## 方策の指標

- 入力は `PolicyObservation`（合法手ごとの確率と、人間が指した手の添字）です。合法手の列挙と人間の手の添字への対応付けは Core 側の責務で、この部品は値だけを受け取ります。
- 確率は有限かつ0以上で、合計が1から `kProbabilitySumTolerance`（1e-9。既存の正規化検査と同じ）以内であることを求めます。外れる入力は拒否します。
- 人間の手の順位は、確率が人間の手以上の他の手の個数に1を足して決めます。同点は人間の手より上位として数えます。一致を甘く数えないためです。
- `compute_policy_metrics` は Top-1 一致率、Top-3 と Top-5 の recall、負の対数確率の平均（交差エントロピー）を返します。確率0の人間の手は平滑化せず、平均を +inf にします。
- Top-3 と Top-5 は Issue #361 の評価項目に合わせています。
- `compute_level_cross_evaluation` は、モデルの棋力帯（行）と held-out 局面の棋力帯（列）の組ごとに上の指標を計算します。同じ局面の帯の列では、モデルごとの件数が揃っていることを検査します（条件の違う比較を防ぐため）。各局面の帯で、同じ帯のモデルの Top-1 一致率が他の全帯より厳密に大きいかを `diagonal_strictly_best` に記録します。同点は「最もよい」と数えません。Issue #361 の「Lv1 の手を Lv1 が最もよく予測できるか」の判定に使います。人間の手の並びを揃えることは呼び出し側の責務です。

## 温度付きの着手選択

- `TemperatureSelector` は、スコアを logit とみなし、最大値を引いてから `exp(score / temperature)` の重みで抽選します。`MoveSelector` の派生なので、既存の `argmax`・`top_k`・`fallback` と同じ経路で使えます。
- 温度は0より大きく有限であることを求めます。既定値は持ちません。研究用プリセットで決めます。
- 乱数は seed から決定的に作ります。標準ライブラリの分布は実装依存なので使わず、`mt19937_64` の出力を 2^53 で割って \[0, 1) の値にします。
- これは一様乱数ではありません。人間棋譜から学習した分布を再現するための抽選です（Random Family #352 とは別物）。

## プレイヤー単位の漏洩検査

- `dataset::split_by_game` は棋譜（対局）単位の分割です。同じ人が別の対局で訓練と検証に入る漏洩は防げないため、`validate_player_isolation` で併用します。
- 入力は `PlayerSplitEntry`（プレイヤーのハッシュ値と分割）です。生のプレイヤー ID は学習 dataset に残さない方針なので、ハッシュ値だけを渡します。
- 空のキーは拒否し、同じプレイヤーが別の分割に現れたら runtime_error にします。

## 人間同士の棋譜の判定


- `HumanGame` は Issue #361 の Dataset schema に沿った1局のレコードです。プレイヤーの生 ID は持たず、対局 ID はハッシュ値だけを持ちます。棋力は先手・後手ごとに `std::optional<double>` で持ち、不明な値を推測で埋めません。
- 由来は `GameOrigin`（human_vs_human・self_play・engine_game・ai_record・unknown）で表します。
- `is_human_vs_human` は、由来が human_vs_human で、取得元で人間同士と確認でき（human_verified）、指し手が1手以上ある棋譜だけを true にします。自己対局・エンジン対局・AI 棋譜は教師に入りません。由来が不明な棋譜も安全側で除外します。
- 取得元の棋譜形式（bot 判定の項目）は未確定なので、human_verified の具体的な判定は取得器の実装側で行います。

### 学習用途の境界（教師と自己評価）

- `classify_training_use` は1局の用途を `TrainingUse` で返します。`policy_teacher` は `is_human_vs_human` が真の棋譜だけです。
- 由来が `self_play` で指し手が1手以上ある棋譜は `self_evaluation_only` です。自己評価（自分の対局と結果）にだけ使い、Human Policy の教師には入れません（Issue #361「自己対局でHuman Policy教師を置き換えない」）。
- それ以外（エンジン対局、AI 棋譜、由来不明、人間同士と確認できない棋譜、指し手なし）は `excluded` です。
- 既定値の理由: 自己評価に回す対象を自己対局だけに限りました。エンジン対局と AI 棋譜は、Issue #361 が自己評価の入力として挙げる「own games / outcomes」に当たらず、他者の強さを混ぜるおそれがあるため除外します。
- 退けた案: 「由来が不明なものは自己評価に回す」案は、取得元の由来が確定するまで不確かな棋譜を評価に混ぜるため退けました。

### 合法手上の人間の手の添字

- `find_human_move_index` は、Core が列挙した合法手の文字列の列から、人間が指した手の添字を返します。一致が無い（合法手にない手）、または空の手は `nullopt` で、その棋譜は教師から除外します。
- 合法手の重複は添字が一意に決まらないため `invalid_argument` にします。
- 表記の揺れ（USI 形式と別表記など）は吸収しません。取得元と Core の表記を揃えるのは呼び出し側の責務です。
- 退けた案: 文字列の正規化（先後や成りの表記の変換）を入れる案は、表記の仕様が取得元と Core で確定するまで推測になるため入れません。

## Gentle Fetcher の待機判定

- `decide_next_fetch` は、HTTP 応答・試行番号・Retry-After・キルスイッチから、次の動作（proceed・retry・stop）と待機秒数を返します。通信とスリープは行いません。
- 2xx は基本間隔に jitter を加えた秒数を待って次へ進みます。
- 429 と 5xx は、試行回数に余裕がある時だけ retry にします。待機は指数バックオフを上限（backoff_max）で抑えたものに jitter を加え、Retry-After があればそれ以上にします。試行回数の上限に達したら stop です。
- 401・403・404 などは取得元の方針が変わった可能性があるため stop にします。キルスイッチが入っていれば状態によらず stop です。
- `FetchPolicy` の数値は既定値を持ちません。利用条件と負荷方針が決まるまで、取得器を呼ぶ側が明示的に与えます。jitter は乱数を使わず、呼び出し側が [0, 1) の値として与えます（再現性のため）。
- 並列数は1固定の方針で、この判定は扱いません。

## 未実装（依存つき）

| 項目                                    | 状態        | 依存                                                            |
| ------------------------------------- | --------- | ------------------------------------------------------------- |
| 人間棋譜の取得（通信、resume、cursor、local cache、重複排除） | 判定部分のみ実装 | データ源の確定と利用条件の確認（Issue #361 完了条件「human game source確定」「利用条件確認」） |
| human-vs-human の抽出（取得元の bot 判定）    | 判定関数のみ実装 | 取得元の棋譜形式（bot 判定の項目）の確定                                        |
| Rating 分布の調査と Lv1〜Lv4 境界の決定           | 帯別の件数を数える関数のみ実装（`count_level_dataset`） | 取得後の Rating 分布                                                |
| Lv別データセットの生成                          | 件数の集計のみ実装（`count_level_dataset`）。dataset 本体は未実装 | 上の3項目                                                         |
| Lv別 Human Policy の学習                  | 未実装       | 学習基盤とデータセット                                                   |
| 合法手の列挙と人間の手の添字への対応付け                  | 添字の一致を求める関数のみ実装 | Core（合法手生成、#217）の列挙と表記の統一                                  |
| held-out 評価の実行（帯別の Top-1 など）          | 指標と帯の組の判定関数のみ実装 | 同一条件の held-out データ、対局評価への接続                                   |
| 自己評価との学習境界の実装                         | 用途の分類（教師・自己評価・除外）のみ実装 | 対局評価と学習サイクル（自己評価の具体的な処理）                                   |
| #323 の表示（League GUI）                  | 未実装       | #323                                                          |
| Pure / Reference への登録                 | 未実装       | Registry（participant registry）と着手選択の接続                        |

## 検証

- `ctest -R kadoka_human_policy_test` で、学習用途の分類（教師・自己評価・除外）と合法手の添字の一致（不一致・空・重複）を確かめるほか、境界の割り当て（境界値・欠損・不正な境界）、着手者の棋力の使い分け、順位・同点・確率0・不正入力、温度選択の seed 再現性と低温での argmax、プレイヤー単位の漏洩検出、human-vs-human の判定、待機判定（成功・バックオフ・Retry-After・上限・停止・不正入力）、帯の組ごとの厳密な最良判定（同点・件数不一致・空の列）、Lv別の件数集計（教師の条件・着手者の棋力・欠損・境界の不正）を確かめます。
- 完了時は `python3 tools/check_json_comments.py origin/main HEAD` と `python3 tools/check_shortcuts.py --base origin/main --head HEAD` を通します。
