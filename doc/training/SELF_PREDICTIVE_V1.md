# Self-predictive Representation v1

- 目的: 将来の状態を予測できるように表現（特徴）を自己教師ありで学ぶための、損失の純粋部分（予測の二乗誤差、目標側の指数移動平均、表現の崩壊検査）を定めます。
- 状態: 実装済み（純粋部分のみ。テスト付き、CMake に登録済み）。NN の学習・盤面からの表現抽出・Core への接続は未実装（依存: 学習基盤 / Core。[#276](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/276)）
- 最終確認日: 2026-12-24
- 関連: [Trainer v1](TRAINER_V1.md)、[Training Checkpoint v1](TRAINING_CHECKPOINT_V1.md)、[Issue カタログ](../ai_catalog/ISSUES_301-252.md)

## 要約

Self-predictive Representation v1 は、ラベルの無い対局ログから「将来の状態を予測できる表現」を学ぶ損失のうち、NN に依らない部分を C++ の純粋関数として提供します。含むのは次の5つです。

- 予測の二乗誤差: 予測ベクトルと目標ベクトルの差の二乗和です。
- 目標側の指数移動平均（EMA）: 目標ベクトルを、オンライン側の現在値へ緩やかに追わせます。目標は勾配の対象にしません。
- 表現の崩壊の検査: 表現の次元ごとの分散の平均が下限を下回れば、表現が一点に潰れたとみなします。
- 時間的一貫性の損失: 予測と目標の負のコサイン類似度です（-1 で同じ向き、1 で逆向き）。大きさを無視し、表現のスケールに依らない向きだけを比べます。
- 将来結果の交差エントロピー: 目標の結果分布に対する、予測の結果分布の交差エントロピー（自然対数）です。予測は各成分が正、両分布の総和は 1 である必要があります。
- 合法手の二値交差エントロピー: 全行動について合法かどうかの予測確率を、多ラベルの二値交差エントロピーで比べ、行動数で平均します（legal-action structure。#276）。
- マスク付きトークンの交差エントロピー: マスクされた位置ごとに、語彙上の予測分布の正解トークンの負の対数確率を、マスク位置の数で平均します（masked board/tile tokens。#276）。

NN の学習、盤面からの表現抽出、Core への接続は、この版では含みません。それらは学習基盤と Core の実装に依存するため、次の版で扱います。

マスクの選び方、語彙（盤面・駒・タイルの符号化）、合法手の符号化は、呼び出し側が決めます。本版の関数は、その確率と正解の対応だけを扱います。

## 範囲

- 対象: 二乗誤差の計算、目標の EMA 更新、表現の次元ごとの分散の平均、崩壊判定、負のコサイン類似度、交差エントロピー、不正入力の拒否。
- 対象外（未実装。依存先を明記）:
  - NN の予測器と目標エンコーダの学習: 学習基盤（[Trainer v1](TRAINER_V1.md) は統計の集計のみで、重み更新を持たない）に依存します。
  - 盤面から表現を取り出す処理: Core の盤面表現に依存します。
  - 学習の結果を Raw Model の初期化に使うこと: [Training Checkpoint v1](TRAINING_CHECKPOINT_V1.md) への保存と合わせて #276 で扱います。
  - auxiliary target の一覧のうち、次の2つは仕様不足のため未実装です（#276）。
    - next latent state: 予測の二乗誤差（`squared_prediction_error`）で表せるため、学習器の接続時に同関数を使います。
    - legal-action structure（合法手の集合）と masked board/tile tokens（マスク付きトークン）は、損失の形を既定値として純粋部分を実装しました（#276）。マスク対象の選び方・語彙・合法手の符号化は、本文に無いため未定です（盤面の入力に依存するため後続で決めます。#276）。
  - 実装済みの auxiliary 相当: future outcome distribution は `future_outcome_cross_entropy`、temporal consistency は `temporal_consistency_loss`、legal-action structure は `legal_action_bce`、masked board/tile tokens は `masked_token_cross_entropy` です。これらは学習器の接続前の純粋部分です。

## 実装の場所

| ファイル                                                                       | 役割                                                                 |
| -------------------------------------------------------------------------- | ------------------------------------------------------------------ |
| `tools/self_predictive/include/kadoka/self_predictive/self_predictive.hpp` | 既定値と、5つの関数の宣言（後半に合法手・マスクの損失）                          |
| `tools/self_predictive/src/self_predictive.cpp`                            | 二乗誤差、EMA 更新、分散の平均、崩壊判定、負のコサイン類似度、交差エントロピー、合法手・マスクの損失の実装 |
| `tests/self_predictive_test.cpp`                                           | 既知の値、境界値（decay 0 と 1）、繰り返し更新、不正入力の検査                               |
| `CMakeLists.txt`                                                           | `kadoka_shogi_self_predictive` と `kadoka_self_predictive_test` の登録 |

## 関数の仕様

- `squared_prediction_error(predicted, target)`: 長さが同じ、空でない、有限値、の3条件を満たす必要があります。違反は `invalid_argument` です。
- `ema_update(target, online, decay)`: `target = decay * target + (1 - decay) * online` を各成分へ適用します。`decay` は 0 以上 1 以下です。1 なら目標は動かず、0 ならオンライン値の複製になります。検証に失敗した時は `target` を変えません。
- `mean_dimension_variance(representations, dimension)`: 行優先の表現列を、`dimension` ごとに区切ります。行数は 2 以上が必要です。各次元の母分散（行数で割る）を平均します。
- `is_collapsed(representations, dimension, variance_floor)`: `mean_dimension_variance` が `variance_floor` 未満なら true です。
- `temporal_consistency_loss(predicted, target)`: `-cos(predicted, target)` を返します。空・長さ不一致・非有限値・ノルム 0 は `invalid_argument` です。結果は -1 以上 1 以下です。
- `legal_action_bce(predicted, legal_indices)`: 各行動の合法確率（開区間 (0,1)）と、合法な行動の添字（重複なし、範囲内）を受けます。合法な行動は `-log(p)`、非合法な行動は `-log(1-p)` を足し、行動数で割ります。合法な行動が無ければ全て非合法として扱います。違反は `invalid_argument` です。
- `masked_token_cross_entropy(probabilities, vocabulary_size, targets, masked_positions)`: 位置数 × 語彙数の確率列（各行は正の成分で総和 1）、位置ごとの正解トークン番号、マスク位置の添字（1つ以上、重複なし）を受けます。マスク位置の `-log(p[正解])` の平均を返します。違反は `invalid_argument` です。
- `future_outcome_cross_entropy(predicted, target)`: `-sum(target_i * log(predicted_i))`（target_i > 0 の成分）を返します。予測の成分は正、目標は 0 以上、両者の総和は `kOutcomeSumTolerance`（既定 1e-6）以内で 1 である必要があります。違反は `invalid_argument` です。

## 値の決め方

既存の EMA 実装は、リポジトリ内に見つかりませんでした（[#252](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/252) の EMA も未実装です）。そのため、再利用する既存値はありません。

| 値                                 | 既定値  | 理由                              | 確定に必要なこと                              | Issue |
| --------------------------------- | ---- | ------------------------------- | ------------------------------------- | ----- |
| 目標 EMA の減衰率 `kDefaultTargetDecay` | 0.99 | 自己予測系の手法で目標の EMA に用いられる一般的な桁です。 | NN で目標が予測器に追いつく速さを測り、学習の安定性で選びます。     | #276  |
| 崩壊の分散の下限 `kDefaultVarianceFloor`  | 1e-6 | 表現の値がほぼ一点に潰れた状態を示す、小さい桁です。      | NN の表現の分散の分布を測り、正常時の最小値より十分小さい値へ定めます。 | #276  |
| 合法手・マスクの損失の集約（平均） | 平均 | 総和にすると、合法手の数やマスク数に応じて損失の大きさが変わります。平均なら、局面ごとの候補数に依らず同じ桁で比べられます。退けた案は総和です。 | 補助損失の重みを決める時に、平均と総和のどちらが安定するかを NN で測ります。 | #276  |

どちらも NN での測定前の既定値です。確定するまでは、結論に使いません。

## 検査

- `tests/self_predictive_test.cpp` で、既知の二乗和、decay 0 と 1 の境界、繰り返し更新でオンライン値へ近づくこと、分散 1/3 の既知例、同一表現の崩壊判定、同向き・逆向き・直交のコサイン損失、一様分布の交差エントロピー（log 2）、自己交差エントロピーがエントロピーに一致すること、不正入力の拒否を確認します。
- 合法手の二値交差エントロピーは、全行動が 0.5 のとき log 2、合法手の予測が正しいとき小さい値になること、非合法のみの既知値を確認します。マスク付きトークンは、既知の確率と正解で平均値を確認します。どちらも範囲外・重複・総和の不正を拒否します。
- 未実施: NN での学習、表現の崩壊の実測、decay と下限の測定。

## 仕様不足（#276）

Issue #276 の本文は、目的と auxiliary targets の一覧（next latent state、legal-action structure、future outcome distribution、masked board/tile tokens、temporal consistency）だけを示します。次の項目は本文に無いため、推測で確定せず未定のまま扱います。

- 各 auxiliary target の数式、重み、入力の形式は未定です。本版の損失は、一般的な形（二乗誤差、コサイン、交差エントロピー）を既定として置いた純粋部分です。
- future outcome distribution の結果の分類（勝ち・負け・引き分けなどの区分数と定義）は未定です。`future_outcome_cross_entropy` は分布を受けますが、分類の意味は決めていません。
- temporal consistency の距離は未定です。本版は負のコサイン類似度を採用しましたが、他の距離との比較は行っていません。
- legal-action structure の合法手の符号化（行動の番号付けと語彙）は未定です。`legal_action_bce` は行動の添字だけを扱います。
- masked board/tile tokens のマスク比率、マスクの選び方、語彙（盤面・駒・タイルの符号化）は未定です。
- 目標 EMA の減衰率（既定 0.99）、崩壊の分散の下限（既定 1e-6）、補助損失の重みと集約（平均）は、NN での測定前の既定値です。確定の根拠はありません。
- 表現の保存先、Training Checkpoint への接続、Raw Model の初期化への使い方は未定です。
- 対局ログの読み取り形式（ラベルの無い対局ログの取り込み単位）は未定です。

## 未解決事項

- 予測器と目標エンコーダの NN 実装、学習の反復、表現の保存先は未定です（#276）。
- auxiliary target の重みの決め方は未定です（#276）。
- legal-action structure と masked board/tile tokens は、純粋な損失のみ実装しました。合法手の符号化、マスクの選び方、語彙は未定です（盤面の入力に依存。#217 を含む後続。#276）。
- 盤面からの表現抽出の入力形式は未定です（Core の接続。#276）。
