# どこか物憂げな少女（#418）仮説・反証の純粋ロジック v1

- 目的: 戦略仮説を型つきで立て、予測・反証・証拠台帳・改訂系譜・決定合成を、盤面に依存しない純粋ロジックとして定義します。
- 状態: v1 仕様（純粋ロジックは実装済み。Core・探索・Registry・GUI との接続と対局による評価は未着の後続単位）
- 最終確認日: 2026-12-25
- 親ページ: [設計書の目次](../README.md)
- 関連: [Issue カタログ（#418）](../ai_catalog/ISSUES_428-357.md)、[Preset と公式 AI の契約（設計案）](PRESET_CONTRACT_V1.md)、[逃げ恥の仕様（同種の参照実装）](FEAR_LAB_V1.md)

## 要約

「既知のルールのもとで局面の見立てを仮説として持ち、その仮説が外れる証拠を先に探す」AI の土台を定義します。仮説は種類・主張・範囲・予測・状態を持ち、予測が外れた仮説は削除せず反証済みとして残します。反証の価値、計算予算の割り振り、候補手の決定合成は、盤面を使わない関数として実装しました。対局に組み込む部分（Core の履歴から仮説を作る生成器、探索による検査、Registry 登録、GUI）は後続単位です。

## 対象と対象外

| 項目                                      | 扱い                                 | 根拠                                                   |
| --------------------------------------- | ---------------------------------- | ---------------------------------------------------- |
| 仮説の型（5種）と状態（7種）                        | 実装                                 | Issue #418 の Hypothesis types・status                   |
| 仮説スキーマ（予測が必須）と容量・重複判定              | 実装                                 | Issue #418 の Predictions are mandatory・HypothesisBudget |
| 証拠台帳と信念更新（同一根拠の減衰）                  | 実装                                 | Issue #418 の EvidenceCorrelationPenalty                 |
| 反証の価値（FalsificationValue）と計算予算の配分      | 実装                                 | Issue #418 の Falsification first・Compute allocation     |
| 改訂の系譜（親仮説から狭めた後継）                    | 実装                                 | Issue #418 の Revision                                    |
| 矛盾地図と競合仮説の多様性の検査                     | 実装                                 | Issue #418 の Contradiction map・Competing hypotheses      |
| 決定合成（DecisionScore）                     | 実装（候補の評価値は入力）                    | Issue #418 の Decision                                     |
| 仮説ジャーナル（終了した仮説の記録）                  | 実装（メモリ内のみ）                         | Issue #418 の Persistent Hypothesis Journal               |
| 同一性指標（予測精度・反証率・改訂カバー率）              | 実装                                 | Issue #418 の Metrics のうち3指標                            |
| 検査済み仮説の割合・反証の計算割合（配分計画の値）          | 実装                                 | Issue #418 の TestedHypothesisRate と FalsificationComputeRatio。後者は配分計画の割合で、実消費の測定は探索接続（後続）|
| 盤面・Core の履歴から仮説を作る生成器                | 対象外（後続。下の「依存」を参照）                 | 盤面の特徴抽出が要る                                           |
| 探索による予測の検査（Search as experiment）         | 対象外（後続。Search Request の接続が要る）       | Issue #418 の Search as experiment                       |
| Ablation の対局比較・League 登録・GUI             | 対象外（後続。runner・Registry・#323 が要る）    | Issue #418 の Ablation・League registration・GUI          |
| 永続化・別局面への転用                           | 対象外（仕様不足。下の「仕様不足」を参照）          | Issue #418 の Persistent Journal の scope 条件                 |
| 学習による仮説生成器（optional）                    | 対象外（学習は行わない）                       | Issue #418 の optional。学習の実行は runner 未着のため対象外         |

## 依存（main に無いもの）

以下は現在の main に無く、この v1 の純粋ロジックは直接依存しません。

- Core の履歴・合法手・終局判定（#217）: 仮説の生成と探索による検査で使う。v1 は盤面を読まないため未接続。
- Search Request v1 と Engine adapter: 「探索を実験として使う」接続で使う。未接続。
- Engine / Registry への登録と、固定条件の対局 runner: Ablation と League 登録で使う。runner は未着。
- GUI（#323）: Hypothesis Dashboard の表示で使う。未着。

## 構成

- `tools/melancholy_hypothesis/include/kadoka/melancholy/` の7ヘッダと `tools/melancholy_hypothesis/src/` の7実装:
  - `hypothesis.hpp`: 仮説の型・状態・予測・仮説集合（容量・改訂・反証・予算配分・仮説負債）。
  - `evidence.hpp`: 証拠台帳と信念更新（同じ独立性グループの証拠を減衰）。
  - `falsification.hpp`: 反証の価値と計算予算の割り振り（5役割）。
  - `decision.hpp`: 候補手の DecisionScore と、候補がない時の決定の扱い。
  - `contradiction.hpp`: 矛盾地図と、多様性が低い時の代替案の要否。
  - `journal.hpp`: 終了した仮説の記録。
  - `metrics.hpp`: 同一性指標。
- `tests/melancholy_hypothesis_test.cpp`: 検証（CTest 名 `kadoka_melancholy_hypothesis_test`）。
- `CMakeLists.txt`: ライブラリ `kadoka_shogi_melancholy_hypothesis`（標準ライブラリのみに依存）とテストの追記のみ。

## 仮説の記録

- 仮説は `id`・`type`・`claim`・`scope`・`prior`・`confidence`・`predictions`・`status`・改訂の親と世代を持ちます。
- 予測は `observation`（現れるべき観測）と `test`（検査の説明）を持ち、`tested`・`failed` で検査の結果を残します。予測のない仮説は登録できません。
- 状態は `Proposed`・`Active`・`Supported`・`Weakened`・`Falsified`・`Revised`・`Dormant` の7種です。「確定」は使いません。十分に支持されても `Supported` に留めます。
- 反証された仮説は削除しません（`Falsified`）。条件を狭めた後継は、親を `Revised` にして系譜を残します。

## 反証と信念の規則

- 反証の価値は `FalsificationValue(H,T) = P(反証) * DecisionImpact * Confidence / TestCost` です。`P(反証)` は入力として受け取り、実測の確率とは呼びません。
- 計算予算は `generation`・`support`・`falsification`・`alternatives`・`synthesis` の5役割へ整数で割り当てます（[既定値と理由](#既定値と理由)を参照）。
- 反証の検査は、最有力仮説に配分を多く受けさせ、支持だけを探す偏りを防ぎます（Confirmation Spiral の対策）。
- 信念は同じ独立性グループの証拠を減衰させて更新します。結果は厳密な事後確率とは呼びません。
- 反例のない仮説を真とは扱いません。反証が見つからないことは支持の証拠の一つに留まります。

## 決定の規則

- 候補手ごとに `DecisionScore = BaseStrength + SupportedHypothesisUtility + RobustAcrossHypotheses - FalsifiedAssumptionPenalty - UnresolvedCriticalRisk` を計算します。
- 最も信念の高い仮説の手だけは選びません。候補がない時は決定を返さず、呼び出し側が扱いを決めます。
- 重みは `DecisionWeights` で与えます。既定値は初期値です（[既定値と理由](#既定値と理由)を参照）。

## 既定値と理由

| 値                                    | 既定                         | 理由（Issue #418 の番号を付けて記録）                                  |
| ------------------------------------ | -------------------------- | -------------------------------------------------------- |
| 仮説の容量（HypothesisBudget）              | 16                         | #418 の v0 例 8〜32 の中央寄り。実測後に調整する                           |
| prior・confidence の初期値                | 0.5                        | 中立値。根拠は無い（仮の値）。実測後に決める                                    |
| 計算予算の比率（15/20/35/10/20%）            | 本文の例示値                     | #418 の例示。自動 tuning の対象として実測後に決める                             |
| DecisionScore の重み                    | 初期値                        | #418 の式の項に対する初期値。実測後に調整する                                  |
| 証拠の減衰                                | 初期値                        | 独立性グループの減衰。自動 tuning で決める                                 |
| 多様性の閾値（代替案を作る条件）                   | 2                          | 初期値。#418 の HypothesisDiversity の閾値は実測後に決める                    |

## 仕様不足（推測せず未決のまま残す）

- 盤面・Core の履歴から仮説と予測を作る規則（生成器の入力と、予測の作り方）は、#418 の本文に記載がないため未定です。
- 「仮説が別の局面へ転用できる条件（scope・generalization）」の判定は、局面の情報が要るため未実装です。ジャーナルの記録はこの判定を持ちません。
- 類似仮説のクラスタリング（cluster）は未実装です。現在の重複判定は、種類・主張・範囲の完全一致だけです。
- 仮説負債（HypothesisDebt）の失効条件（関係が無くなった時の扱い）は、本文に数値の基準がないため、関連の判定を後続で決めます。
- 「予測の反例が出た時に、別の仮説が説明できたか」の判定は、探索結果が要るため未実装です。
- Ablation の比較条件（no hypotheses・support-only などの7設定）は、対局 runner が着いてから実装します。

## 検証

- 正常系: 仮説の検証、予測の必須、容量と重複、改訂の系譜、反証の記録、証拠の減衰、反証価値の式、予算の整数配分、決定合成、矛盾地図、ジャーナル、同一性指標。
- 異常系: 不正な確率・範囲外の信念は `std::invalid_argument` を投げ、存在しない id は `false` で返します（各関数の注釈を参照）。
- 完了条件（v1 の範囲）: `kadoka_melancholy_hypothesis_test` が終了コード 0 で通ること。
- 実行: `taskset -c 0 nice -n 19 <build>/kadoka_melancholy_hypothesis_test`（1コアで実行）。
- 学習・対局の実行は行いません（runner が未着のため）。

## 未解決と後続単位

1. Core（#217）の履歴・合法手を読む生成器と、予測の作成。
2. Search Request v1 に接続する探索による検査（Search as experiment）。
3. 固定条件の対局 runner による Ablation（no hypotheses・support-only・falsification-enabled など）と、FalsificationGain の測定。
4. Registry 登録（League 参加）と GUI（#323）。
5. 永続化と、別局面への転用条件の判定（仕様不足の項を参照）。
