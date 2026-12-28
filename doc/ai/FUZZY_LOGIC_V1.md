# ファジィ推論 v1（長老ピヨル）

- 目的: 長老ピヨル（Issue #440）のファジィ推論、将棋の特徴抽出、探索、対局外の学習、知恵袋archiveの仕様を定めます。
- 状態: v1 実装（Issue #440）。推論核から学習・Champion管理までを実装済みです。実戦の対局検証と古典研究の出典照合は未実施です（後述の状態表）。
- 最終確認日: 2026-12-28

## 要約

ファジィ推論核は、三角・台形のmembershipで所属度を求め、前件の min（AND）で発火度を決め、規則の後件を min で切り取り、max で集約して重心を求めます。所属度は確率や勝率ではなく、同じ入力が複数の概念に重なって所属できます。

入力の欠損（nullopt または非有限）と所属度0は区別します。欠損の規則は `MissingInput` として trace に残り、発火しません。発火なし・重心の分母0・不正な規則や入力は、呼び出し側が指定した基準値へ fallback し、理由（`FallbackReason`）を結果に残します。競合する規則は恣意的に上書きせず、両方を trace に残して集約します。

実装は `tools/fuzzy_logic/`（ライブラリ `kadoka_shogi_fuzzy_logic`）と `tests/fuzzy_logic_test.cpp`（`kadoka_fuzzy_logic_test`）です。特徴仕様は `feature_spec.hpp` と `tests/fuzzy_feature_spec_test.cpp`（`kadoka_fuzzy_feature_spec_test`）に置きます。推論核は局面、Core、Registry に依存しません。将棋への接続は別ライブラリ `kadoka_shogi_fuzzy_engine` に置きます。

## 対象読者と使い方

長老ピヨルの規則を組み立てる開発者向けです。

- `Membership::triangle` / `Membership::trapezoid`: 所属度関数を作ります。不正なパラメータは `std::nullopt` を返します。
- `Membership::degree`: 値の所属度を返します。欠損は `std::nullopt` です。
- `validate_rules`: 規則の ID（空でなく一意）、前件（1件以上、番号が範囲内）、重み（0以上1以下）、後件の番号を検査します。
- `infer_mamdani`: AND=min、含意=min、集約=max、重心法で出力を求めます。`MamdaniConfig` の標本点数と基準値を使います。
- `infer_sugeno`: 発火度による重み付き平均で出力を求める高速版です。

## 境界

| 境界              | 役割                                              | v1 の実装                                                                   |
| --------------- | ----------------------------------------------- | ------------------------------------------------------------------------ |
| `Membership`    | 1つの概念の所属度                                       | 三角・台形（区分線形）                                                              |
| `Rule`          | 前件・後件・重み                                        | ID、前件、Mamdani後件番号、Sugeno定数、重み                                            |
| `infer_mamdani` | 基準の推論（reference）                                | min含意、max集約、標本点による重心                                                     |
| `infer_sugeno`  | 高速版の比較対象                                        | 発火度の加重平均                                                                 |
| `FeatureSpec`   | 特徴の名前・単位・範囲・先後差の区分・版                            | 実装済み（`make_feature_spec`）                                                |
| 特徴の正規化・視点変換     | 範囲 [min,max] の線形正規化、後手番での先後差反転                  | 実装済み（`normalize_feature`、`view_for_mover`）                               |
| 発火ログ            | 推論結果から発火規則・欠損・fallback理由を決定的な1行に整形する            | 実装済み（`firing_log.hpp`、`fired_rules`・`format_firing_log`・`fallback_name`） |
| 規則の監査           | 複数局面の trace から未被覆・fallback の割合、規則ごとの件数、低支持を集計する | 実装済み（`rule_audit.hpp`、`audit_rules`・`uncovered_ratio`・`fallback_ratio`）  |
| 将棋の特徴抽出         | 局面から観測量を得る                                      | 実装済み（`shogi_features.hpp`）                                               |

## 推論結果の記録

`InferenceResult` は値、`FallbackReason`、規則ごとの `RuleTrace` を持ちます。`RuleStatus` は `Fired`、`NotFired`、`MissingInput` のいずれかです。Mamdani型の重心は標本点による離散化の近似であり、固定局面の参照値として扱います。

`format_firing_log` は trace から1行の決定的な文字列を作ります。形式は `{"value":..,"fallback":..,"fired":[{"id":..,"degree":..}],"missing_input":[..],"not_fired":[..]}` で、規則IDは JSON の文字列としてエスケープします。説明は、この発火ログから生成し、後付けしません。実装は `tools/fuzzy_logic/src/firing_log.cpp`、試験は `tests/fuzzy_firing_log_test.cpp`（`kadoka_fuzzy_firing_log_test`）です。

## 状態

| 完了条件（Issue #440）                        | 状態                                                             |
| --------------------------------------- | -------------------------------------------------------------- |
| ファジィ集合・推論器・数値境界テスト                      | 実装済み（`fuzzy_logic_test`）                                       |
| 将棋特徴抽出と初期規則集、発火ログ                       | 実装済み（`fuzzy_engine_test`、`fuzzy_firing_log_test`）              |
| 1-plyとAlpha-Beta統合、同特徴baseline          | 実装済み（`FuzzySearchEngine`、`LinearFeatureEvaluator`）。棋力の比較対局は未実施 |
| membership/規則重み学習、知恵袋archive            | 実装済み（`fuzzy_learning_test`）                                    |
| 規則構造改善、独立評価、Champion管理                  | 実装済み（同上）。対局結果は呼び出し側から受け取る接続口（#440）                             |
| USI/AI Package・リーグ登録、古典研究の出典確認          | USI・AI Package・Registry 登録は実装済み。出典の照合は未実施（#440）                |
| MembershipSpec / FuzzyRule の内部契約型（#498） | 未実装（Issue 本文が承認前の実装を禁じているため）                                   |

## 将棋の特徴

`extract_shogi_features` は手番側の視点の特徴を `[0, 1]` にして返します。手番は視点の統一で表し、独立した特徴にはしません。180度回して先後を入れ替えた局面は、同じ特徴になります。玉が無い側の玉周りの特徴は欠損で、0とは区別します。

| 番号  | 特徴                | 定義                  | 範囲          |
| --- | ----------------- | ------------------- | ----------- |
| 0   | own_king_threat   | 自玉と隣接升のうち敵の利きがある升   | 0..9        |
| 1   | enemy_king_threat | 敵玉と隣接升のうち自分の利きがある升  | 0..9        |
| 2   | own_king_escape   | 隣接升のうち味方の駒も敵の利きも無い升 | 0..8        |
| 3   | material_balance  | 盤上と持ち駒の価値の差         | -3000..3000 |
| 4   | activity_balance  | 利きのある升の数の差          | -40..40     |
| 5   | hand_balance      | 持ち駒の枚数の差            | -10..10     |
| 6   | attack_reach      | 利きが届く敵の駒（玉以外）       | 0..10       |
| 7   | defense_link      | 味方の利きがある自分の駒の割合     | 0..1        |
| 8   | progress          | 手数                  | 0..200      |

利きは現在の盤上で判定します。玉が動いた後の利きの変化は近似しません。合法性と詰みは Core と探索の厳密な判定が優先します。

## 知識と推論

各特徴の集合は区切り `p0 < p1 < p2` の3値（低・中・高）です。区切りを3値にした理由は、学習で順序の制約を保ちやすいためです。台形の4点を独立に学習する案は、自由度が多く退けました。

出力は局面評価、攻撃優先度、防御優先度の3つを独立に推論します。探索の評価値は局面評価だけで、`(出力 - 0.5) * 2 * 3000` です。攻撃と防御の優先度は記録用です。優先度を評価値に混ぜる案は、恣意的な係数が必要になるため退けました。発火がなければ中立の0.5です。

初期知識 `piyoru-hand-v1` は12規則です。規則数、区切り、重み、倍率、範囲は暫定値です（#440）。「玉が危険かつ相手の攻撃力が高い」の相手の攻撃力は、利きの数の差が低いことで表します。

保存形式は `kadoka.fuzzy_knowledge.v1`（タブ区切り）です。階層推論（中間概念の依存 DAG）は候補のままで、この版は1層です。循環は作れません。

## 探索

`FuzzySearchEngine` は既存の `AlphaBetaSearch` に評価器を渡します。深さ1が 1-ply、深さ2以上が反復深化 Alpha-Beta です。`FuzzyEngineConfig::quiescence_depth` を1以上にすると、葉から駒を取る手（王手中は全ての応手）を読む静止探索を加えます。既定は0（なし）です。対局で効果と速度を確認していないためで、探索なし版と別に比較します（#440）。評価器の内側で取り合いを読む案は、ノード・時間の上限が効かないため退け、`AlphaBetaSearch` に既定0の設定として追加しました。取らない成りと王手をかける手は読みません。USI からの指定は未接続です（#440）。ノード・時間の上限で深さ1が終わらなければ、合法手の先頭を返します。`info` には着手直後の局面（相手視点）の発火ログを入れます。読み筋の末端の評価ではないため、着手理由の断定には使いません。

`LinearFeatureEvaluator` は同じ特徴の線形和で、比較用の基準です。

## 学習と知恵袋archive

学習は対局外で行います。`collect_samples` は局面列と勝敗を受け取ります。失敗局面を選ぶ収集器からの入力もこの口を使います（#440）。目標は勝敗で、出力や所属度を勝率とは解釈しません。`split_by_game` は対局単位で学習、選抜、最終評価を分けます。

- `learn_parameters`（学習版）: 評価規則の重みと区切りを座標降下で調整します。乱数は使いません。勾配法の案は、min/max が微分しにくいため退けました。
- `improve_structure`（構造学習版）: 削除、追加、前件の追加を候補にし、選抜標本で改善するものだけを採ります。保護した規則は削除しません。規則数と前件数に上限があります。
- `find_rule_pairs`: 前件が同じ組を、重複か矛盾として列挙します。推論では上書きしません。
- `evaluate_knowledge`: 独立標本の誤差、未被覆率、fallback 率、規則数、矛盾数を返します。
- `KnowledgeArchive`: 全候補の知識、採否、理由、対局ID、世代を保存します。`rollback` で直前の Champion に戻せます。
- `judge_promotion`: 対局数、得点率、独立標本の誤差、規則数、矛盾数、評価時間の全てを満たす時だけ昇格します。閾値の既定値は昇格しない値で、pilot 後に固定します（#440）。

公式モデルの昇格ゲート（`CHAMPION_GATE.md`）は公式モデルの成果物の版を対象にします。知識の規則数や矛盾数を扱えないため、この版では別の判定にしました。対局数と得点率は対局実行側から受け取ります。

## USI・AI Package・リーグ登録

- USI: `kadoka_usi_engine` で `setoption name EvalTerms value fuzzy` を使います。`fuzzy_sugeno` と `fuzzy_linear` も使えます。探索の深さは `Depth` です。
- AI Package: `models/fuzzy_piyoru/` に model manifest、family metadata、知識ファイルを置きます。`kadoka_fuzzy_package_test` が SHA-256 を照合します。
- リーグ登録: `make_fuzzy_participant` が共通 `ParticipantRegistry` の個体を作ります。知識の本文が変われば ID も変わります。

人格と台詞は未確定のため、この版にはありません（#440）。

## 古典研究の出典

次の書誌は記憶に基づく候補で、一次資料との照合は未実施です（#440）。作業環境から書誌データベースへ接続できませんでした。

- L. A. Zadeh, "Fuzzy sets", Information and Control 8(3), 1965, pp. 338-353.
- E. H. Mamdani and S. Assilian, "An experiment in linguistic synthesis with a fuzzy logic controller", International Journal of Man-Machine Studies 7(1), 1975, pp. 1-13.
- T. Takagi and M. Sugeno, "Fuzzy identification of systems and its applications to modeling and control", IEEE Transactions on Systems, Man, and Cybernetics SMC-15(1), 1985, pp. 116-132.

## 規則の監査

`audit_rules` は推論結果の列を集計します。局面数、どの規則も発火しなかった未被覆局面数、fallback した局面数、規則ごとの発火・欠損・非発火の件数を求めます。低支持は発火局面数が呼び出し側の `min_support` 未満の規則です。`min_support` の既定値は持たず、閾値は呼び出し側が事前に固定します。局面数が0の時、未被覆・fallback の割合は 0 と区別するため `std::nullopt` を返します。実装は `tools/fuzzy_logic/src/rule_audit.cpp`、試験は `tests/fuzzy_rule_audit_test.cpp`（`kadoka_fuzzy_rule_audit_test`）です。矛盾と重複は `find_rule_pairs` で調べます。依存の DAG 検査は、階層推論を入れる時に追加します（#440）。

## 特徴仕様（FeatureSpec）

`make_feature_spec` は名前が空でない・版が1以上・`min < max` で有限の仕様だけを作ります。`normalize_feature` は観測値を `[min, max]` から `[0, 1]` へ線形に写し、範囲外は切り詰めます。欠損（nullopt）と非有限は nullopt のまま返し、値0は欠損とは別の値として扱います。

`view_for_mover` は先手視点の観測値を手番視点へ変換します。後手番かつ `balance` が真の特徴（先後対称な差、例: 駒得 -M..M）だけ `min + max - x` で反転し、それ以外は値を変えません。持駒数のような数え上げは `balance` を偽にします。

## 補足

- 標本点数、基準値、重みの既定値は暫定で、Issue の確定値ではありません（#440）。
- 先後反転の検査のうち、特徴の値に対する反転は `view_for_mover` で試験済みです。局面の先後反転は `fuzzy_engine_test` で試験します。単調性制約と規則の依存グラフは未実装です（#440）。
- 将棋の特徴は抽出の時点で手番側の視点にするため、`view_for_mover` は使いません。
