# ファジィ推論 v1（長老ピヨルの推論核）

- 目的: 長老ピヨル（Issue #440）の推論核として、ファジィ集合・min/max演算・Mamdani型とSugeno型の推論を局面に依存しない純粋関数で定めます。
- 状態: v1 実装（Issue #440）。推論核、特徴仕様、発火ログ、規則の監査の純粋関数を実装済みです。将棋の特徴抽出・探索統合・学習・Champion管理は未達です（後述の状態表）。
- 最終確認日: 2026-12-25

## 要約

ファジィ推論核は、三角・台形のmembershipで所属度を求め、前件の min（AND）で発火度を決め、規則の後件を min で切り取り、max で集約して重心を求めます。所属度は確率や勝率ではなく、同じ入力が複数の概念に重なって所属できます。

入力の欠損（nullopt または非有限）と所属度0は区別します。欠損の規則は `MissingInput` として trace に残り、発火しません。発火なし・重心の分母0・不正な規則や入力は、呼び出し側が指定した基準値へ fallback し、理由（`FallbackReason`）を結果に残します。競合する規則は恣意的に上書きせず、両方を trace に残して集約します。

実装は `tools/fuzzy_logic/`（ライブラリ `kadoka_shogi_fuzzy_logic`）と `tests/fuzzy_logic_test.cpp`（`kadoka_fuzzy_logic_test`）です。特徴仕様は `feature_spec.hpp` と `tests/fuzzy_feature_spec_test.cpp`（`kadoka_fuzzy_feature_spec_test`）に置きます。局面、Core、Registry には依存しません。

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
| 規則構造の検査 | 規則集合の中の重複と、同じ前件で後件が異なる競合候補を指摘する | 実装済み（`rule_structure.hpp`、`inspect_rule_structure`。#440） |
| 将棋の特徴抽出 | 局面から観測量を得る | 未達（#440。局面 API への接続が必要） |

## 推論結果の記録

`InferenceResult` は値、`FallbackReason`、規則ごとの `RuleTrace` を持ちます。`RuleStatus` は `Fired`、`NotFired`、`MissingInput` のいずれかです。Mamdani型の重心は標本点による離散化の近似であり、固定局面の参照値として扱います。

`format_firing_log` は trace から1行の決定的な文字列を作ります。形式は `{"value":..,"fallback":..,"fired":[{"id":..,"degree":..}],"missing_input":[..],"not_fired":[..]}` で、規則IDは JSON の文字列としてエスケープします。説明は、この発火ログから生成し、後付けしません。実装は `tools/fuzzy_logic/src/firing_log.cpp`、試験は `tests/fuzzy_firing_log_test.cpp`（`kadoka_fuzzy_firing_log_test`）です。

## 状態

| 完了条件（Issue #440） | 状態 |
| --- | --- |
| ファジィ集合・推論器・数値境界テスト | 実装済み（`fuzzy_logic_test`） |
| 将棋特徴抽出と初期規則集、発火ログ | 一部実装（特徴仕様・正規化・先後反転・欠損と0の区別、発火ログの整形）。局面からの抽出と初期規則集は未達（#440。局面 API への接続と初期規則数の確定が必要） |
| 1-plyとAlpha-Beta統合、同特徴baseline | 未達（#440。探索 Adapter が必要） |
| membership/規則重み学習、知恵袋archive | 未達（#440。対局外の学習基盤が必要） |
| 規則構造改善、独立評価、Champion管理 | 未達（#440） |
| USI/AI Package・リーグ登録、古典研究の出典確認 | 未達（#440。人格・初期規則数の確定が必要） |
| MembershipSpec / FuzzyRule の内部契約型（#498） | 未実装（Issue 本文が承認前の実装を禁じているため。推論核の `Membership` / `Rule` は契約型ではなく汎用の型） |

## 規則の監査

`audit_rules` は推論結果の列を集計します。局面数、どの規則も発火しなかった未被覆局面数、fallback した局面数、規則ごとの発火・欠損・非発火の件数を求めます。低支持は発火局面数が呼び出し側の `min_support` 未満の規則です。`min_support` の既定値は持たず、閾値は呼び出し側が事前に固定します。局面数が0の時、未被覆・fallback の割合は 0 と区別するため `std::nullopt` を返します。実装は `tools/fuzzy_logic/src/rule_audit.cpp`、試験は `tests/fuzzy_rule_audit_test.cpp`（`kadoka_fuzzy_rule_audit_test`）です。規則の依存DAG（循環検査）は、中間概念を持つ階層推論が入る時に行うため未実装です（#440）。

## 規則構造の検査

`inspect_rule_structure` は規則集合の全ての組を調べ、次の2種類を指摘します（#440）。

- `Duplicate`: 前件の集合が一致し、後件（`output_set` と `constant_output`）も一致する組です。前件の順序と重複、重みの違いは無視します。
- `SameAntecedentConflict`: 前件の集合が一致し、後件が異なる組です。矛盾かどうかは判定せず、候補として報告します。採否は呼び出し側が決めます。

矛盾の厳密な定義は仕様不足のため未定です（#440）。`constant_output` が NaN の規則は後件が一致しないと扱うため、重複にはならず競合候補として報告されます。有限性の検査は `validate_rules` が前提です。実装は `tools/fuzzy_logic/src/rule_structure.cpp`、試験は `tests/fuzzy_rule_structure_test.cpp`（`kadoka_fuzzy_rule_structure_test`）です。

## 特徴仕様（FeatureSpec）

`make_feature_spec` は名前が空でない・版が1以上・`min < max` で有限の仕様だけを作ります。`normalize_feature` は観測値を `[min, max]` から `[0, 1]` へ線形に写し、範囲外は切り詰めます。欠損（nullopt）と非有限は nullopt のまま返し、値0は欠損とは別の値として扱います。

`view_for_mover` は先手視点の観測値を手番視点へ変換します。後手番かつ `balance` が真の特徴（先後対称な差、例: 駒得 -M..M）だけ `min + max - x` で反転し、それ以外は値を変えません。持駒数のような数え上げは `balance` を偽にします。

## 補足

- 標本点数、基準値、重みの既定値は暫定で、Issue の確定値ではありません（#440）。
- 先後反転の検査のうち、特徴の値に対する反転は `view_for_mover` で試験済みです。局面の先後反転、単調性制約、規則の依存グラフは特徴抽出の実装後に行います（#440）。
- 反転の対象になる特徴の一覧と、数え上げ型の特徴の扱いは仕様不足のため未定です（#440）。
