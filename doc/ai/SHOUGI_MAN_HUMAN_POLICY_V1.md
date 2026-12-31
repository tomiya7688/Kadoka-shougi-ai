# Shougi man Lv1〜Lv4 Human Policy v1

- 目的: 棋力帯別の人間棋譜から「人間が打ちやすい手」を学ぶ Shougi man Lv1〜Lv4 の、実データなしに作れる部分（棋力帯の割り当て、低負荷取得、抽出、Lv別データセット、学習と評価、登録）を定めます。
- 状態: v1 実装中（合成データで通しの経路を検証済み。実データ源の接続と実測は未実施）
- 最終確認日: 2026-12-28
- 関連: [Issue #361](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/361)、[シーソー v1](SEESAW_V1.md)、[鳴 v1](MEI_PROMOTION_V1.md)

## 要約

Shougi man は、棋力帯ごとに人間同士の棋譜だけを分け、その帯の人が実際に指した手を教師として Policy を学習する AI です。この文書は、学習や取得に依存せずに作れる部分を定めます。具体的には、Rating から棋力帯の添字を決める規則、人間の手が方策の何位だったかを測る指標、温度付きの着手選択、同じプレイヤーが訓練と検証に混ざらないことを確かめる検査です。

部品は `tools/human_policy` にあります。棋譜の取得元への接続、実データでの境界決定と学習、League GUI とリーグの Rating への接続は未実装です。

## 目的と非目標

- 目的: 棋力帯の境界を取得後に決めても使える割り当て関数、人間の手との一致を帯別に測る指標、研究用の着手選択（argmax・温度・top-k）の入口を用意する。
- 非目標: 超人棋力への最適化、自己対局データの混入、人間らしいミスの人工生成。
- 教師は人間が実際に指した手だけです。エンジンの最善手ラベルや自己対局の棋譜を混ぜる経路は、この部品には作りません。

## 構成

| ファイル                                                              | 役割                           | 依存                                 |
| ----------------------------------------------------------------- | ---------------------------- | ---------------------------------- |
| `tools/human_policy/include/kadoka/human_policy/human_policy.hpp` | 棋力帯・方策指標・温度選択・漏洩検査の公開宣言      | `move_selector`、`dataset_splitter` |
| `tools/human_policy/src/human_policy.cpp`                         | 上の宣言の実装                      | 標準ライブラリ                            |
| `tests/human_policy_test.cpp`                                     | 境界・順位・同点・確率0・seed再現性・漏洩検出の検証 | `kadoka_shogi_human_policy`        |

CMake の登録は `kadoka_shogi_human_policy`（ライブラリ）と `kadoka_human_policy_test`（テスト）です。

## 棋力帯の割り当て

- 棋力帯は `kLevelCount = 4`（Lv1〜Lv4）です。境界は3個で、狭義の昇順だけを許します。
- `assign_strength_level` は、Rating 以下の境界の個数を添字にします。Rating が境界 b0 未満なら Lv1（添字0）、b2 以上なら Lv4（添字3）です。境界値そのものは上の帯に入ります。
- 有限でない Rating は割り当てずに除外します（nullopt）。棋力を推測で埋めません。
- `assign_mover_level` は、着手者本人の対局時点の Rating だけで帯を決めます。相手の Rating は使いません。一局の中で先手と後手が別の帯に入ることがあり、各手は着手者の帯のデータセットへ入ります。
- Rating は情報源ごとに尺度が違います。異なる情報源の Rating を同じ境界値へ通してはなりません。境界は情報源ごとに与えます。

### 境界の数値の扱い

境界の具体的な数値は、取得後の Rating 分布と各帯の棋譜数を見てから決めます（Issue #361「Rating境界はdataset取得前に固定しない」）。この v1 は数値を持ちません。テストは、検証の入力として固定値を渡すだけです。

## 方策の指標

- 入力は `PolicyObservation`（合法手ごとの確率と、人間が指した手の添字）です。合法手の列挙と人間の手の添字への対応付けは Core 側の責務で、この部品は値だけを受け取ります。
- 確率は有限かつ0以上で、合計が1から `kProbabilitySumTolerance`（1e-9。既存の正規化検査と同じ）以内であることを求めます。外れる入力は拒否します。
- 人間の手の順位は、確率が人間の手以上の他の手の個数に1を足して決めます。同点は人間の手より上位として数えます。一致を甘く数えないためです。
- `compute_policy_metrics` は Top-1 一致率、Top-3 と Top-5 の recall、負の対数確率の平均（交差エントロピー）を返します。確率0の人間の手は平滑化せず、平均を +inf にします。
- Top-3 と Top-5 は Issue #361 の評価項目に合わせています。

## 温度付きの着手選択

- `TemperatureSelector` は、スコアを logit とみなし、最大値を引いてから `exp(score / temperature)` の重みで抽選します。`MoveSelector` の派生なので、既存の `argmax`・`top_k`・`fallback` と同じ経路で使えます。
- 温度は0より大きく有限であることを求めます。既定値は持ちません。研究用プリセットで決めます。
- 乱数は seed から決定的に作ります。標準ライブラリの分布は実装依存なので使わず、`mt19937_64` の出力を 2^53 で割って \[0, 1) の値にします。
- これは一様乱数ではありません。人間棋譜から学習した分布を再現するための抽選です（Random Family #352 とは別物）。

## プレイヤー単位の漏洩検査

- `dataset::split_by_game` は棋譜（対局）単位の分割です。同じ人が別の対局で訓練と検証に入る漏洩は防げないため、`validate_player_isolation` で併用します。
- 入力は `PlayerSplitEntry`（プレイヤーのハッシュ値と分割）です。生のプレイヤー ID は学習 dataset に残さない方針なので、ハッシュ値だけを渡します。
- 空のキーは拒否し、同じプレイヤーが別の分割に現れたら runtime_error にします。

## 取得・データ・学習の構成

| ファイル（`tools/human_policy`） | 役割 |
| --- | --- |
| `fetcher.hpp` / `fetcher.cpp` | 低負荷取得、再開、重複排除、キルスイッチ |
| `games.hpp` / `games.cpp` | 棋譜の形式、human-vs-human 抽出、分布と境界案、Lv別データセット |
| `policy.hpp` / `policy.cpp` | 学習、checkpoint、帯間評価、表示データ、Pure 登録 |
| `engine.hpp` / `engine.cpp` | 対局用 Engine と競技個体の作成 |

上の4組は `kadoka_shogi_human_policy_pipeline`（Core、Preset catalog、Participant registry に依存）、試験は `kadoka_human_policy_pipeline_test` です。

## 低負荷取得

- 要求は直列で1件ずつです。毎回、最小間隔と jitter を待ちます。429・5xx は指数 backoff と Retry-After の長い方を追加で待ちます。
- 利用条件の確認済みフラグが false の場合は要求しません。応答の利用条件・APIの版が確認時と違えば、保存せずに止めます。
- 棋譜はローカルに保存し、カーソルと取得済み ID を checkpoint にします。止まった後は同じ位置から再開し、追加取得でも重複を保存しません。
- 通信は `FetchTransport` の実装に任せます。実装はデータ源と利用条件の確定後に追加します。
- 間隔などの既定値は仮の値です（Issue #361）。

## データと分割の判断

| 案 | 判断 | 理由 |
| --- | --- | --- |
| 対戦相手をたどった連結成分ごとに分割 | 不採用 | 実サービスの対戦関係はほぼ1成分になり、全体が1分割へ偏ります |
| 手ごとに着手者の分割へ入れる | 不採用 | 同じ対局の局面が訓練と検証の両方に現れます |
| プレイヤーのハッシュで分割し、両者の分割が違う対局を除く | 採用 | 漏洩が無く、追加取得しても割り当てが変わりません。捨てる対局数は結果に記録します |

- 抽出は許可リストにある取得元だけを通します。初期状態は空です。`selfplay`・`engine`・`floodgate` は指定されても拒否します。
- 指し手は平手初期局面から Core の合法手で再生します。駒落ちは v1 の対象外です。
- 境界の案は四分位です。帯ごとの最小観測数を満たさない場合は案を出しません。確定は実データの分布を見て行います。

## 学習と評価

- 学習器は、合法手上の線形 softmax（ハッシュ化した駒・移動・取り・成りの特徴と、局面と手の組）です。GPU や外部ライブラリなしで帯ごとに独立して学習でき、序盤の知識も保持できるためです。ニューラル網は、実データでの一致率を基準に比べてから差し替えを検討します。
- 合法手が無い局面は空の候補になります。
- 帯間評価は、同じ帯の held-out 局面へ4方策を掛け、Top-1・Top-3・Top-5・交差エントロピー・対角方策との分布距離を出します。指し手分布と序盤分布は、人間の頻度との全変動距離です。
- 自己評価は `SelfEvaluationLog` に蓄えます。教師の型（`HumanDataset`）は抽出を通った人間棋譜からしか作れず、自己評価を変換する経路はありません。

## 対局参加

- `HumanPolicyEngine` は共通の `Engine` を実装します。探索せず、推論1回で指します。合法手が無い局面は投了です。
- 方式は argmax・温度・top-k です。既定は温度1（学習した分布のまま）です。人間の打ちやすい手の分布を再現するためで、argmax は比較用です。
- top-k は次の2案から後者を選びました。上位k手を一様に選ぶ案（既存の `TopKSelector`）は、学習した人間の比率が失われます。上位k手に絞って温度付きで抽選する案は、比率を保ちます。
- `Engine` に取消の口は無く、時間・ノードの制限は使いません（推論1回のためです）。
- `make_human_policy_participant` は、checkpoint と着手設定を含む ID の競技個体を作ります。共通の Participant registry へ登録し、`run_headless_match` で対局できます。
- League の対局予定と Rating への接続は #323 側の接続です。

## 表示と登録

- `make_view_json` が #323 向けの1局面分（Lv、データ版、選んだ手の確率、上位手、held-out 指標）を作ります。対局 Rating はリーグ接続まで null です。
- `pure_human_move_policy_lv1_v1`〜`lv4_v1` と `pure_human_policy_sampling_v1` を Preset catalog へ登録できます。

## Issue #361 完了条件の状態

| 完了条件 | 状態 | 残り |
| --- | --- | --- |
| human game source確定 | 残り | 第一候補は Lishogi。実データと条件を確認して確定します |
| 利用条件確認 | 残り | 作業環境から lishogi.org へ接続できず（HTTP 403）、未確認です |
| gentle fetcher | 仕組みは実装済み | `FetchTransport` の実装と、取得元の形式から `HumanGame` への変換 |
| human-vs-human filter | 実装済み | bot 判定を `human_verified` へ入れるのは取得元アダプタです |
| rating distribution調査 | 集計のみ実装 | 実データでの調査 |
| Lv1〜Lv4境界決定 | 案の生成のみ実装 | 実データでの決定 |
| Lv別dataset生成 | 実装済み | 実データでの生成 |
| Lv別Human Policy学習 | 実装済み | 実データでの学習 |
| held-out human move benchmark | 実装済み | 実データでの測定。対局の強さは固定条件の対局まで実行でき、Rating はリーグ接続（#323）が必要です |
| self-evaluationとの学習境界 | 実装済み | なし |
| #323 visualization | データ出力のみ実装 | #323 の画面 |
| Pure/Reference登録 | 実装済み | 実データで学習した checkpoint の登録 |

## 検証

- `ctest -R kadoka_human_policy_pipeline_test` で、偽の取得元と合成棋譜を使い、取得から帯間評価、登録、先後を入れ替えた固定条件の対局までを確かめます。合成データなので、人間らしさの実測ではありません。
- `ctest -R kadoka_human_policy_test` で、境界の割り当て（境界値・欠損・不正な境界）、着手者の棋力の使い分け、順位・同点・確率0・不正入力、温度選択の seed 再現性と低温での argmax、プレイヤー単位の漏洩検出を確かめます。
- 完了時は `python3 tools/check_json_comments.py origin/main HEAD` と `python3 tools/check_shortcuts.py --base origin/main --head HEAD` を通します。
