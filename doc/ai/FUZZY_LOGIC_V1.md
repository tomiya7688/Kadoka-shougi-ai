# ファジィ推論 v1（長老ピヨルの推論核）

- 目的: 長老ピヨル（Issue #440）の推論核と局面接続として、ファジィ集合・min/max演算・Mamdani型とSugeno型の推論を局面に依存しない純粋関数で定めます。
- 状態: v1 実装（Issue #440）。推論核、特徴抽出、初期規則集、探索統合、学習、知恵袋archive、Champion管理、USIとリーグ登録を実装済みです。対局による棋力検証、AI Package登録、出典の原典照合は未達です（後述の状態表）。
- 最終確認日: 2026-12-28

## 要約

ファジィ推論核は、三角・台形のmembershipで所属度を求め、前件の min（AND）で発火度を決め、規則の後件を min で切り取り、max で集約して重心を求めます。所属度は確率や勝率ではなく、同じ入力が複数の概念に重なって所属できます。

入力の欠損（nullopt または非有限）と所属度0は区別します。欠損の規則は `MissingInput` として trace に残り、発火しません。発火なし・重心の分母0・不正な規則や入力は、呼び出し側が指定した基準値へ fallback し、理由（`FallbackReason`）を結果に残します。競合する規則は恣意的に上書きせず、両方を trace に残して集約します。

実装は `tools/fuzzy_logic/`（ライブラリ `kadoka_shogi_fuzzy_logic`）と `tests/fuzzy_logic_test.cpp`（`kadoka_fuzzy_logic_test`）です。特徴仕様は `feature_spec.hpp` と `tests/fuzzy_feature_spec_test.cpp`（`kadoka_fuzzy_feature_spec_test`）に置きます。推論核のライブラリは局面、Core、Registry に依存しません。局面への接続は別ライブラリ `kadoka_shogi_elder_piyoru` です（後述）。

## 対象読者と使い方

長老ピヨルの規則を組み立てる開発者向けです。

- `Membership::triangle` / `Membership::trapezoid`: 所属度関数を作ります。不正なパラメータは `std::nullopt` を返します。
- `Membership::degree`: 値の所属度を返します。欠損は `std::nullopt` です。
- `validate_rules`: 規則の ID（空でなく一意）、前件（1件以上、番号が範囲内）、重み（0以上1以下）、後件の番号を検査します。
- `infer_mamdani`: AND=min、含意=min、集約=max、重心法で出力を求めます。`MamdaniConfig` の標本点数と基準値を使います。
- `infer_sugeno`: 発火度による重み付き平均で出力を求める高速版です。

## 境界

| 境界 | 役割 | v1 の実装 |
| --- | --- | --- |
| `Membership` | 1つの概念の所属度 | 三角・台形（区分線形） |
| `Rule` | 前件・後件・重み | ID、前件、Mamdani後件番号、Sugeno定数、重み |
| `infer_mamdani` | 基準の推論（reference） | min含意、max集約、標本点による重心 |
| `infer_sugeno` | 高速版の比較対象 | 発火度の加重平均 |
| `FeatureSpec` | 特徴の名前・単位・範囲・先後差の区分・版 | 実装済み（`make_feature_spec`） |
| 特徴の正規化・視点変換 | 範囲 [min,max] の線形正規化、後手番での先後差反転 | 実装済み（`normalize_feature`、`view_for_mover`） |
| 発火ログ | 推論結果から発火規則・欠損・fallback理由を決定的な1行に整形する | 実装済み（`firing_log.hpp`、`fired_rules`・`format_firing_log`・`fallback_name`） |
| 規則の監査 | 複数局面の trace から未被覆・fallback の割合、規則ごとの件数、低支持を集計する | 実装済み（`rule_audit.hpp`、`audit_rules`・`uncovered_ratio`・`fallback_ratio`） |
| 将棋の特徴抽出 | 局面から観測量を得る | 実装済み（`piyoru.hpp`、`extract_features`） |

## 推論結果の記録

`InferenceResult` は値、`FallbackReason`、規則ごとの `RuleTrace` を持ちます。`RuleStatus` は `Fired`、`NotFired`、`MissingInput` のいずれかです。Mamdani型の重心は標本点による離散化の近似であり、固定局面の参照値として扱います。

`format_firing_log` は trace から1行の決定的な文字列を作ります。形式は `{"value":..,"fallback":..,"fired":[{"id":..,"degree":..}],"missing_input":[..],"not_fired":[..]}` で、規則IDは JSON の文字列としてエスケープします。説明は、この発火ログから生成し、後付けしません。実装は `tools/fuzzy_logic/src/firing_log.cpp`、試験は `tests/fuzzy_firing_log_test.cpp`（`kadoka_fuzzy_firing_log_test`）です。

## 状態

| 完了条件（Issue #440） | 状態 |
| --- | --- |
| ファジィ集合・推論器・数値境界テスト | 実装済み（`fuzzy_logic_test`） |
| 将棋特徴抽出と初期規則集、発火ログ | 実装済み（`kadoka_fuzzy_piyoru_test`） |
| 1-plyとAlpha-Beta統合、同特徴baseline | 実装済み（`PiyoruEngine`、`linear_score`）。静止探索は未実装（#440） |
| membership/規則重み学習、知恵袋archive | 実装済み（`kadoka_fuzzy_piyoru_knowledge_test`）。実棋譜での学習は未実施（#440） |
| 規則構造改善、独立評価、Champion管理 | 実装済み（候補生成、対局単位の分割、`ChampionLine`）。test組による最終評価と昇格閾値の固定は pilot 後（#440） |
| USI/AI Package・リーグ登録、古典研究の出典確認 | 一部実装（`kadoka_piyoru_usi`、`make_piyoru_participant`）。AI Package登録と出典の原典照合は未達（#440） |
| MembershipSpec / FuzzyRule の内部契約型（#498） | 未実装（Issue 本文が承認前の実装を禁じているため） |

## 局面接続と選んだ仕様

実装は `tools/fuzzy_logic/src/piyoru.cpp` と `piyoru_knowledge.cpp` です。

| 論点 | 選んだ案 | 理由と退けた案 |
| --- | --- | --- |
| 視点 | 手番側（指定側）の視点で直接抽出し、差の特徴は自分から相手を引きます | 先手視点で抽出して反転する案は、玉の特徴の入れ替えが別に必要です |
| 出力 | 局面評価を1つの出力にし、攻撃・防御の優先度は別の推論として返します | 優先度を評価へ掛ける案は、同じ特徴を二重に数えます |
| fallback | 同じ特徴の線形評価を基準評価にし、回数を記録します | 一律0の案は、手の区別が消えます |
| 詰み | 合法手の無い結果局面は、推論を通さず終局値にします | 規則で詰みを表す案は、厳密ルール優先に反します |
| 1-plyと探索 | 1-plyで合法手を確保してから、深さ2以上が完了した時だけαβの手を使います | αβだけの案は、期限内に手を返せない場合があります |
| 学習 | 重みと入力membershipの平行移動を、範囲を制限した座標降下で学習します | 全端点の自由な最適化は、順序の制約が崩れやすいです |
| 構造学習 | 学習組で候補を選び、選抜組が改善した時だけ採用します。保護規則は削除しません | 学習組だけで採否を決める案は、過適合を見逃します |
| Champion | 既存の昇格ゲート（`champion_gate`）を使います | 独自の判定は、重複になります |

特徴の範囲、初期規則13件、線形評価の重み、評価尺度2000、ノード上限100000、USIの深さ3、学習の刻みは暫定値です（#440）。逃走可能升は、飛び利きが玉を貫通する先を安全と数える近似です（#440）。発火ログは根の局面の静的な評価で、探索の末端の説明ではありません。

接続していない部分は次の2つです（#440）。AI Package（`ai_package`）の manifest 登録と、千日手を含む履歴の利用（#217 の履歴つき探索）です。

## 古典研究の出典

次の書誌は記憶に基づく記録で、原典や書誌データベースとは未照合です（実装環境から接続できないため、#440）。

- L. A. Zadeh, "Fuzzy sets", Information and Control 8(3), 338-353, 1965。
- E. H. Mamdani, S. Assilian, "An experiment in linguistic synthesis with a fuzzy logic controller", International Journal of Man-Machine Studies 7(1), 1-13, 1975。
- T. Takagi, M. Sugeno, "Fuzzy identification of systems and its applications to modeling and control", IEEE Transactions on Systems, Man, and Cybernetics SMC-15(1), 116-132, 1985。

## 規則の監査

`audit_rules` は推論結果の列を集計します。局面数、どの規則も発火しなかった未被覆局面数、fallback した局面数、規則ごとの発火・欠損・非発火の件数を求めます。低支持は発火局面数が呼び出し側の `min_support` 未満の規則です。`min_support` の既定値は持たず、閾値は呼び出し側が事前に固定します。局面数が0の時、未被覆・fallback の割合は 0 と区別するため `std::nullopt` を返します。実装は `tools/fuzzy_logic/src/rule_audit.cpp`、試験は `tests/fuzzy_rule_audit_test.cpp`（`kadoka_fuzzy_rule_audit_test`）です。規則の矛盾と重複は `inspect_structure` で調べます。規則は1段で中間概念が無いため、依存の循環は生じません。階層推論は未実装です（#440）。

## 特徴仕様（FeatureSpec）

`make_feature_spec` は名前が空でない・版が1以上・`min < max` で有限の仕様だけを作ります。`normalize_feature` は観測値を `[min, max]` から `[0, 1]` へ線形に写し、範囲外は切り詰めます。欠損（nullopt）と非有限は nullopt のまま返し、値0は欠損とは別の値として扱います。

`view_for_mover` は先手視点の観測値を手番視点へ変換します。後手番かつ `balance` が真の特徴（先後対称な差、例: 駒得 -M..M）だけ `min + max - x` で反転し、それ以外は値を変えません。持駒数のような数え上げは `balance` を偽にします。

## 補足

- 標本点数、基準値、重みの既定値は暫定で、Issue の確定値ではありません（#440）。
- 先後反転の検査のうち、特徴の値に対する反転は `view_for_mover` で試験済みです。局面の先後反転は `kadoka_fuzzy_piyoru_test` で試験済みです。単調性制約と規則の依存グラフは未実装です（#440）。
- 反転の対象は名前が `_balance` で終わる特徴です。数え上げ型は視点ごとに抽出するため反転しません。
