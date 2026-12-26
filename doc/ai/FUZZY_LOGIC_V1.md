# ファジィ推論 v1（長老ピヨルの推論核）

- 目的: 長老ピヨル（Issue #440）の推論核として、ファジィ集合・min/max演算・Mamdani型とSugeno型の推論を局面に依存しない純粋関数で定めます。
- 状態: v1 実装（Issue #440）。推論核のみ実装済みです。将棋の特徴抽出・探索統合・学習・Champion管理は未達です（後述の状態表）。
- 最終確認日: 2026-12-20

## 要約

ファジィ推論核は、三角・台形のmembershipで所属度を求め、前件の min（AND）で発火度を決め、規則の後件を min で切り取り、max で集約して重心を求めます。所属度は確率や勝率ではなく、同じ入力が複数の概念に重なって所属できます。

入力の欠損（nullopt または非有限）と所属度0は区別します。欠損の規則は `MissingInput` として trace に残り、発火しません。発火なし・重心の分母0・不正な規則や入力は、呼び出し側が指定した基準値へ fallback し、理由（`FallbackReason`）を結果に残します。競合する規則は恣意的に上書きせず、両方を trace に残して集約します。

実装は `tools/fuzzy_logic/`（ライブラリ `kadoka_shogi_fuzzy_logic`）と `tests/fuzzy_logic_test.cpp`（`kadoka_fuzzy_logic_test`）です。局面、Core、Registry には依存しません。

## 対象読者と使い方

長老ピヨルの規則を組み立てる開発者向けです。

- `Membership::triangle` / `Membership::trapezoid`: 所属度関数を作ります。不正なパラメータは `std::nullopt` を返します。
- `Membership::degree`: 値の所属度を返します。欠損は `std::nullopt` です。
- `validate_rules`: 規則の ID（空でなく一意）、前件（1件以上、番号が範囲内）、重み（0以上1以下）、後件の番号を検査します。
- `validate_feature_spec` / `normalize_feature`: 特徴量の定義（名前、単位、範囲、正規化、視点、版）を検査し、観測値を正規化します。欠損（nullopt）と観測値0は区別され、Linear01 は範囲外を端へ切り詰めます。視点は記録のみで、先後反転は行いません（特徴抽出の実装後）。
- `infer_mamdani`: AND=min、含意=min、集約=max、重心法で出力を求めます。`MamdaniConfig` の標本点数と基準値を使います。
- `infer_sugeno`: 発火度による重み付き平均で出力を求める高速版です。

## 境界

| 境界 | 役割 | v1 の実装 |
| --- | --- | --- |
| `Membership` | 1つの概念の所属度 | 三角・台形（区分線形） |
| `Rule` | 前件・後件・重み | ID、前件、Mamdani後件番号、Sugeno定数、重み |
| `infer_mamdani` | 基準の推論（reference） | min含意、max集約、標本点による重心 |
| `infer_sugeno` | 高速版の比較対象 | 発火度の加重平均 |
| `FeatureSpec` | 観測量の単位・範囲・正規化・視点・版 | 定義と正規化を実装（局面からの値の取得は未実装、依存: #217） |
| 将棋の特徴抽出 | 局面から観測量を得る | 未実装（依存: #217） |

## 推論結果の記録

`InferenceResult` は値、`FallbackReason`、規則ごとの `RuleTrace` を持ちます。`RuleStatus` は `Fired`、`NotFired`、`MissingInput` のいずれかです。Mamdani型の重心は標本点による離散化の近似であり、固定局面の参照値として扱います。

## 状態

| 完了条件（Issue #440） | 状態 |
| --- | --- |
| ファジィ集合・推論器・数値境界テスト | 実装済み（`fuzzy_logic_test`） |
| FeatureSpec（定義・正規化・欠損の区別） | 実装済み（`fuzzy_logic_test` の `test_feature_spec`） |
| 将棋特徴抽出と初期規則集、発火ログ | 未実装（依存: #217。Core の合法手・盤面 API が必要。FeatureSpec 以外は未着手） |
| 先後反転の検査、局面からの特徴値の取得 | 未実装（依存: #217） |
| 1-plyとAlpha-Beta統合、同特徴baseline | 未実装（依存: #217。探索 Adapter と Engine/SearchRequest への接続が必要） |
| membership/規則重み学習、知恵袋archive | 未達（#440。対局外の学習基盤が必要） |
| 規則構造改善、独立評価、Champion管理 | 未達（#440） |
| USI/AI Package・リーグ登録、古典研究の出典確認 | 未達（#440。人格・初期規則数の確定が必要） |
| MembershipSpec / FuzzyRule の内部契約型（#498） | 未実装（Issue 本文が承認前の実装を禁じているため。推論核の `Membership` / `Rule` は契約型ではなく汎用の型） |

## 補足

- 標本点数、基準値、重みの既定値、FeatureSpec の既定の範囲と版は仮の値（#440）で、Issue の確定値ではありません。
- 先後反転の検査、単調性制約、規則の依存グラフは未実装です（依存: #217。特徴抽出の実装後に行います）。
