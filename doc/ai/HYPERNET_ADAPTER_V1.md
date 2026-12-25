# Hypernetwork / Adapter 生成 v1

- 状態: 一部実装（生成・更新・比較の部品、得点率を比べる純粋関数、テキストによる保存・読込は実装済み。基盤モデルの学習、対局を行って強さを測る部分、Model Registry への登録は未実装。依存は後述）
- 最終確認日: 2026-12-24
- 関連: Issue #273（親 #205、関連 #272）、[MODEL_REGISTRY_V1](../model_hub/MODEL_REGISTRY_V1.md)、[TRAINING_TEMPLATE_REGISTRY](../specifications/TRAINING_TEMPLATE_REGISTRY.md)、[LEAGUE_RATING_STORE_V1](LEAGUE_RATING_STORE_V1.md)

## 要約

大量の完全な別モデルを保存せず、基盤モデルと小型の adapter で専門家の振る舞いを作る部品です。adapter は、局面段階・相手埋め込み・定跡系統・リスク選好・計算予算の条件から、線形の hypernetwork で生成します。結果（目標値）との誤差から、生成行列を正規化LMSで更新します。完全モデル routing との比較のため、メモリ量と1回のスコア計算時間を測る仕組みも持ちます。強さ（対局の勝率）は、対局結果の件数から得点率を比べる純粋関数までを実装しました。対局を実際に行うことと、結果を集計することは、対局結果を集計する仕組みに依存するため未実装です。

## 目的

Issue #273 の目的は、base model と小型の adapter または hypernetwork で specialist behavior を生成することです。条件として、opponent embedding、game phase、opening family、risk profile、compute budget を与えます。完全なモデルを条件ごとに持つ方式（routing）と、メモリ、速度、強さを比べます。

## Issue の完了条件と実装状況

| 完了条件（Issue 本文）                                                   | 状態                    | 実装場所                                                                                         |
| ------------------------------------------------------------------ | --------------------- | -------------------------------------------------------------------------------------------- |
| opponent embedding、game phase、opening family、risk profile、compute budget を条件として与える | 実装済み                  | `HypernetAdapter::encode`、`ConditionVector`                                                   |
| 条件ごとに異なる behavior が生成される                                           | 実装済み（テスト済み）           | `HypernetAdapter::generate`、`HypernetAdapter::update`、テスト `test_conditions_learn_distinct_behaviour` |
| full model routing とのメモリ・速度を比較する                                      | 実装済み（強さを除く）           | `FullModelRouter`、`compare_memory_and_speed`                                                  |
| full model routing とのメモリ・速度・強さを比較する（強さ）                             | 一部実装（得点率の比較まで。対局の実行と集計は未実装。依存: 対局結果の集計、LEAGUE_RATING_STORE_V1） | `StrengthTally`、`compare_strength`                                                          |
| 基盤モデルの学習（条件つきの教師データで adapter を育てる）                                  | 未実装（依存: 基盤モデルと学習基盤 #272 の成果、TRAINER_V1）  | —                                                                                            |
| adapter の保存・読込                                                    | 実装済み（テキスト形式。16進表記で値が完全に一致）   | `serialize_adapter`、`deserialize_adapter`、`HypernetAdapter::load_parameters`                   |
| adapter の Model Registry への登録                                     | 未実装（仕様不足: artifact_format・保存先・runtime_id が Issue 本文にない。登録口は MODEL_REGISTRY_V1 にある） | —                                                                                            |

## 条件と特徴量

`ConditionVector` は次の5つを持ちます。特徴量は、この順に並べて末尾に定数1を足します。

| 条件               | 範囲                              | 特徴量の並び                |
| ---------------- | ------------------------------- | --------------------- |
| opponent_embedding | 有限値。長さは `opponent_dim`           | 先頭に、そのまま並べる          |
| game_phase       | 0以上1以下                          | 1個                    |
| opening_family   | 0以上 `opening_family_count` 未満     | one-hot（系統の数だけ）       |
| risk_profile     | 0以上1以下                          | 1個                    |
| compute_budget   | 0以上1以下                          | 1個                    |
| 定数              | 1                               | 末尾に1個（切片の役割）          |

特徴量の長さは `opponent_dim + 1 + opening_family_count + 1 + 1 + 1` です。範囲外、長さ違い、NaN や無限大は `std::invalid_argument` で拒否します。数値の意味（序盤・終盤、安全・攻撃）は利用側が決め、本クラスは数値をそのまま使います。

## 生成と更新

- adapter は、生成行列 `H`（`target_dim` 行 × 特徴量の長さの列）と特徴量の積で作ります。`target_dim` は基盤モデルの重みの長さと同じです。
- スコアは、(基盤の重み + adapter) と候補手の特徴量の内積です。
- 生成行列の初期値は0です。最初の adapter は0なので、基盤モデルと同じ挙動になります。乱数の初期値は使いません。
- 更新は正規化LMSです。目標値と現在のスコアの誤差を `err` とし、`H[i][j] -= 学習率 × err × x[i] × c[j] / (|x|² × |c|²)` で1歩進めます。`x` は候補手の特徴量、`c` は条件の特徴量です。

### 学習率の既定値

既定値は 0.5 です。根拠は次のとおりです。

- 1回の更新で、同じ局面の誤差は (1 − 学習率) 倍になります。0.5 なら誤差は半分になります。
- 正規化LMSは、学習率が0より大きく2未満の範囲で誤差を減らします。0.5 はその範囲の中央寄りで、1歩の大きさが大きすぎず、収束も遅すぎません。
- 2以上では、同じ局面でも誤差が増えます。

目標値は呼び出し側が決めます。対局の結果、教師の評価などが候補ですが、どれを使うかは本クラスでは決めません。学習の目標値を結果から決める方式（強化学習、経験からの調整）は、このクラスの外側の責務です。

## 完全モデル routing（比較基準）

`FullModelRouter` は、代表条件ごとに完全な重みを1つ登録します。条件の特徴量と最も近い代表条件のモデルを使います。距離が同じなら登録順で先のモデルを使います。メモリ量は、全モデルの合計です。

## 比較の出力

`compare_memory_and_speed` は、同じ条件の列で adapter と routing のメモリ量と、1回のスコア計算の平均時間（ナノ秒）を返します。強さは含みません。時間は実行環境に依存するため、比較は同じ環境で行います。

## テスト

`tests/hypernet_adapter_test.cpp`（CTest 名 `kadoka_hypernet_adapter_test`）が次を確かめます。

- 特徴量の並びと長さ
- 初期の adapter が0で、スコアが基盤の内積と一致すること
- 不正な条件・次元・学習率の拒否
- 1回の更新で同じ局面の誤差が半分になること
- 4条件 × 2候補手を巡回して学習し、全組の誤差が1e-6以内に入り、条件ごとに adapter が異なること
- メモリ量が要素数 × double のサイズと一致すること
- routing が最も近いモデルを選び、距離が同じなら先のモデルを選ぶこと
- 比較の報告が出ること
- 得点率の計算、差の符号、対局数0の拒否（`test_strength_comparison`）
- 保存と読込で次元・生成行列・スコアが一致し、再保存のテキストが同じになること。ヘッダー・次元・要素数・末尾データ・NaN・無限大・空白つきの値・行末のLF欠落・切れたテキストを拒否すること（`test_serialization_round_trip`）

## 保存形式

`serialize_adapter` は次の行を並べたテキストを出力します（LF区切り）。

1. `kadoka.hypernet_adapter.v1`（ヘッダー）
2. `opponent_dim=`、`opening_family_count=`、`target_dim=`（10進の次元）
3. `parameter_count=`（target_dim × feature_dim）
4. 生成行列の要素を、1行に1個ずつ `%a` の16進表記で書く

`deserialize_adapter` は、ヘッダー・キーの順序・要素数・末尾の余分な行・値の有限性を確かめ、すべて通った時だけ adapter を返します。失敗時は `std::invalid_argument` で拒否します。保存先のファイル名は本版では決めません。

## 強さの比較（得点率）

`StrengthTally` は、1つの方式の勝ち・引き分け・負けの件数です。`compare_strength` は、adapter と routing の件数から得点率を求めます。得点率は（勝ち + 0.5 × 引き分け）÷ 対局数で、差は adapter から routing を引いた値です。対局数が0の方式があれば `std::invalid_argument` で拒否します。

統計的な有意性（信頼区間、Elo 差）は扱いません。仕様不足: 有意水準と判定基準が Issue 本文にないため、本版では得点率の差だけを報告します。

## 仕様不足（#273）

Issue 本文に次の情報がないため、本版では推測で決めず、既定の安全な動作（例外で拒否、未実装として残す）にしています。

- Model Registry の artifact_format の名前、保存先、runtime_id、必要な資源量。
- 強さの判定基準（有意水準、信頼区間、Elo 差の扱い）。本版は得点率の差だけを報告します。
- 失敗時の扱い。本版は不正入力を `std::invalid_argument` で拒否するだけです。
- 学習の目標値の決め方（対局の結果、教師の評価など）。本クラスは目標値を受け取るだけです。
- 条件の数値の意味（序盤・終盤、安全・攻撃の尺度）。利用側が決めます。

## 未実装（依存先）

- 基盤モデルの学習: 条件つきの教師データと、学習基盤（TRAINER_V1、#272 の成果）が必要です。
- 強さの比較の実行: 対局結果の集計（リーグの対局結果）と LEAGUE_RATING_STORE_V1 が必要です。得点率の比較そのものは実装済みです。
- 保存・読込と登録: MODEL_REGISTRY_V1 の登録口が必要です。
- 失敗時の扱いは Issue 本文に記載がありません。本版では、不正入力を例外で拒否するだけにします。
- Model Registry への登録: 仕様不足のため未実装です。artifact_format の名前、保存先、必要な runtime_id と資源量が Issue 本文にありません。保存テキストは `serialize_adapter` で作れるので、登録時はそのハッシュを manifest に入れます。
