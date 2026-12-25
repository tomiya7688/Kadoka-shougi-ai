# 命絆（生態系AI）v0 設計

- 目的: 内部の小さな方策生物（Organism）の集団が、局面への適応度に応じて繁殖・減衰・突然変異・共生し、その集団の投票で一手を選ぶ生態系AIの v0 の契約（個体・種・集団・EcoVote・代謝・淘汰・繁殖・突然変異・seed 再現・指標）を定める。
- 状態: v0 実装（Issue #391）。Core 非依存の純粋な実装と試験を含む。Core 接続（局面から候補を作る adapter）、Registry 登録、Pure/Reference の正式登録、GUI、永続進化、リーグ結果からの数値の自動調整は後続単位（下の未解決事項）。
- 最終確認日: 2026-12-22
- 承認: 主担当 / 承認日: 2026-12-22
- 関連文書: [ISSUES_428-357（#391 の完了条件）](../ai_catalog/ISSUES_428-357.md)、[鳴（Promotion 特化 AI）v1](MEI_PROMOTION_V1.md)（純粋関数として切り出す形の手本）

## 要約

命絆は「一番強い思考を選ぶのではなく、生き残った思考たちが次の手を作る」公式AIの設計です。v0 では、固定の7種（ATTACKER・DEFENDER・MATERIALIST・MOBILITY・KING_HUNTER・SIMPLIFIER・EXPLORER）に属する小さな個体（Organism）を最大64体まで住ませます。各個体は共有の候補手の特徴量（Core 非依存の数値の列）を読み、軽い線形の採点で候補手を評価します。個体の採点を、個体の代謝（energy）で重み付けして合計した EcoVote で一手を選びます。実際に指した後で、個体ごとに適応度（fitness）を更新し、代謝・死・繁殖・突然変異を順に行います。対局は一局ごとに初期集団へ戻ります（再現性のため）。

学習について: ここでの「学習」は機械学習ではありません。Issue が求めるのは、対局中の結果（指した後の評価の変化）によって個体の数と構成が変わる仕組みです。v0 はこれを、個体の適応度と代謝による淘汰・繁殖で実現します。ニューラルネットや勾配による推定は使いません。

## 範囲

- 対象: `tools/kizuna`（ライブラリ `kadoka_shogi_kizuna`、ヘッダー `kadoka/kizuna/kizuna.hpp`、実装 `tools/kizuna/src/kizuna.cpp`）、試験 `tests/kizuna_test.cpp`（試験名 `kadoka_kizuna_test`）。
- 依存: 標準ライブラリのみ。Core（`kadoka_shogi_core`）には依存しない。
- 実装済み（v0）: Genome、Species、Organism、初期集団の manifest、採点、EcoVote、安全候補の床（Base 強度の下限）、代謝、適応度の更新（反事実の質と実際の手の結果）、死、繁殖、突然変異、集団上限と置換、同種の密度罰、希少種の保護、全滅時の緊急の種子バンク、系譜（親子の記録）、共生の telemetry（異種の支持個体の組数）、多様性の指標、単一種への偏りの検出、判断の記録、状態のハッシュ（seed 再現の検査）、評価と確定の分離（候補の simulation では集団を変えない）。
- 未実装（後続）: 下の「未解決事項」を参照。

## 構成

```mermaid
flowchart LR
  Init[InitialPopulationManifest] --> State[EcosystemState]
  Cand[候補の特徴量 CandidateFeatures] --> Eval[evaluate_ecovote]
  State --> Eval
  Eval --> Dec[EcoDecision]
  Dec --> Commit[commit_transition]
  Outcome[実際の手の評価の変化] --> Commit
  Commit --> State
  Commit --> Rec[TurnRecord と EcoEvent と Lineage]
```

- `Genome`: 10個の特性（0 から 1 の値）。順に、物質の好み（Material）、玉の安全（KingSafety）、機動力（Mobility）、攻撃性（Aggression）、単純化（Simplification）、成り（Promotion）、中央（Center）、ランダム性（Randomness）、危険への耐性（Risk）、読みの深さの好み（HorizonPreference）。HorizonPreference は v0 の採点では使わない（予約。#391 の v1 で使う）。
- `CandidateFeatures`: 候補手1手分の固定長の特徴量（8個）と基準評価（BaseScore）。特徴量は呼び出し側が -1 から 1 程度に正規化して渡す。順に、物質、玉の安全、機動力、攻撃、単純化、成り、中央、危険（接触）。
- `Organism`: id、種、Genome、energy、fitness_ema、age、親の id（初代は空）、生まれた手番。
- `EcosystemState`: 集団、次の id、乱数の状態、初期 manifest、緊急の種子バンク、手番、判断の記録、事象の記録、系譜の記録。

## 採点と EcoVote

個体 i の候補手 m の採点は次の式です（w(g) = 2g - 1）。

```
score_i(m) = sum_{f=0..6} w(g_f) * x_m[f]
           + w(g_risk) * x_m[danger]
           + 0.5 * g_randomness * noise_i(m)
```

- `w(g_risk)` は危険（接触）の量への重みです。Risk が高い個体ほど危険を好み、低い個体は避けます。
- `noise_i(m)` は、集団の seed・個体 id・候補の番号・手番から作る決定的な値（-1 から 1）です。乱数の状態を変えません。
- 個体の提案（proposal）は score_i が最大の候補です（同点は番号の小さい方）。
- 確信度（confidence）: 最善と次善の差 gap（候補が1つなら 1.0）から `0.5 + 0.5 * gap / (gap + 1)` とします。
- 正規化した energy: `energy_i / 全体の energy の和`（和が 0 なら一様）。
- 同種の密度罰（DensityPenalty）: `diversity_i = 1 / (1 + density_penalty * 種 s の個体数 / 集団の大きさ)`。

```
EcoVote(m) = sum_i score_i(m) * confidence_i * normalized_energy_i * diversity_i
```

選択（`select_move`）:

1. 安全候補（SafeCandidates）: 有効な床のとき `BaseScore(m) >= best_base - epsilon` の候補だけ。床が無効（pure）のときは全候補。
1. 安全候補の中で EcoVote が最大の候補を選ぶ（同点は番号の小さい方）。候補が空なら例外。

評価（`evaluate_ecovote`）は状態を変えません。確定（`commit_transition`）だけが集団を変えます。

## 適応度・代謝・淘汰・繁殖（手番の確定）

実際に指した後、次の順に更新します（順序は固定）。

1. 手番を1つ進める。
1. 個体ごとに、反事実の質（提案の基準評価 - 候補の最善）を `closeness_i = 1 + clamp(quality / quality_scale, -1, 0)`（0 から 1）にする。
1. 支持個体（提案が実際の手と同じ個体）だけに、実際の手の結果 `td_i = clamp(eval_delta / td_scale, -1, 1)` を加える。非支持は 0。
1. `signal_i = clamp((closeness_i - 0.5) + 0.5 * td_i, -1, 1)`。`fitness_ema = (1 - alpha) * fitness_ema + alpha * signal_i`。`age` を1増やす。
1. 代謝: `energy += food_rate * signal_i - metabolism`。0 から energy_cap に収める。
1. 死: energy \<= 0、age > max_age、または（age >= grace かつ fitness_ema < death_fitness）。ただし種の個体数が rare_species_floor 以下になる死は保留する（希少種の保護）。
1. 繁殖: energy >= birth_threshold の個体を id の小さい順に見る。集団が上限未満なら生む。上限なら、fitness_ema が最も低い個体（希少種の保護を除く）が親より低いときだけ置き換える。親の energy から birth_cost を払い、子の energy は birth_cost。子の種は親と同じ。
1. 突然変異: 子は mutation_rate の確率で、1つか2つの特性を ±mutation_strength の範囲で動かす（0 から 1 に収める）。
1. 集団が空になったら、緊急の種子バンク（初期 manifest から作った集団）を個体の id を振り直して復元する（EmergencyRestore）。
1. 指標と判断の記録を作る。単一種の占有率が monoculture_threshold（既定 0.9）以上なら EcoCollapse を記録する。共生の telemetry は、実際の手を支持した個体のうち、種の違う組の数。

事象（EcoEvent）: Birth、Death、Mutation、Extinction（種の個体数が0になった時）、EmergencyRestore、EcoCollapse。系譜（Lineage）: 親の id、子の id、手番。

## 初期集団（InitialPopulationManifest）

- version: `initial_population_v0`。seed、集団の大きさ、種ごとの最低個体数（既定 1）を持つ。
- 種ごとに基準の特性（archetype）を持ち、その値に ±0.1 の一様なずれを乗せる。
- 最低個体数を満たした後、残りは種を順に回して埋める。
- 同じ manifest からは同じ集団ができる（seed 再現）。

## 指標

| 指標                      | 定義                                                        |
| ----------------------- | --------------------------------------------------------- |
| 種の多様性（SpeciesRichness）  | 個体数が1以上の種の数                                               |
| Shannon 多様性             | `-sum p_s ln p_s`（p_s は種 s の個体数の割合）                       |
| 遺伝的多様性（GenomeDiversity） | 全個体の組の Genome の距離（特性の Euclid 距離）の平均を `sqrt(10)` で割る。[0,1] |
| 占有率（Dominance）          | 最大の種の割合                                                   |

## プリセット

| 項目          | official_v0     | pure_ecovote_v1                                              |
| ----------- | --------------- | ------------------------------------------------------------ |
| 安全候補の床      | 有効（epsilon 0.5） | 無効                                                           |
| 集団の上限 / 初期数 | 64 / 32         | 8 / 8（固定に近く、挙動を見やすくする）。manifest の population_size は上限以下にすること |
| その他の値       | 下の既定値           | 同じ                                                           |

既定値（official_v0 と共通）: max_candidates 8、density_penalty 1.0、mutation_rate 0.5、mutation_strength 0.1、food_rate 0.2、metabolism 0.05、birth_threshold 1.0、birth_cost 0.5、energy_cap 2.0、初期 energy 0.5、alpha 0.1、max_age 200、grace 10、death_fitness -0.6、rare_species_floor 2、quality_scale 1.0、td_scale 1.0、monoculture_threshold 0.9。

これらは #391 の仮の値です（実測後に調整する。採用条件は Issue の採用条件を使う）。

## 試験

`kadoka_kizuna_test` で次を検査します。

- 同じ manifest と入力列からは、同じ状態ハッシュになる（seed 再現）。
- evaluate_ecovote は状態を変えない（commit の前後でハッシュが同じ）。
- 候補が空、または上限を超えると例外。
- 安全候補の床が効く（基準評価の低い手は選ばれない）。pure では床が無効。
- 同点は番号の小さい方。
- 集団の上限を超えない。energy は 0 から energy_cap の範囲。
- 繁殖・死・突然変異・系譜の記録が残る。親の id が存在する。
- 種の個体数が0になると Extinction。全滅時に緊急の種子バンクから復元する。
- 指標: 1種だけの集団では richness 1、dominance 1、Shannon 0。等分の集団では Shannon が ln(種数)。
- 希少種の保護: 個体数が rare_species_floor 以下の種は、死で減らない。

## 仕様不足（#391）

Issue #391 の完了条件のうち、Core や他 Issue の仕様を待つ項目です。推測の値は置かず、ここに依存先を残します。

- Dataset recipe（保存項目の形式）: Issue が挙げる保存項目（initial ecosystem、手番ごとの集団の要約、Genome と種、提案、fitness、birth/death、突然変異の系譜、選ばれた手、結果）はあるが、スキーマ・version・保存先が未定義。依存: 学習データの由来と保存形式を定める仕様（`doc/training/TRAINING_RECIPE_V1.md` 系）。
- Pure/Reference の残り5件（#317）: `pure_birth_death_population_v1`、`pure_mutation_population_v1`、`pure_niche_selection_v1`、`pure_density_competition_v1`、`pure_symbiosis_credit_v1` の各設定（どの機構を止めるか）が未定義。v0 で定義したのは `pure_ecovote_v1` のみ。依存: #317 の Pure/Reference 仕様。
- Pure/Reference の Registry 登録: 依存: Core の Registry（#217 系）。
- Core 接続 adapter（局面から候補と特徴量を作る）: 依存: #217（Core の履歴・合法手・終局判定）。
- GUI Ecosystem Viewer: 依存: #323 の表示仕様（個体の表示、時系列、事象の表示の形式）。
- 永続進化（PersistentPopulation）の checkpoint と hash の形式: 未定義。依存: checkpoint 仕様。
- 採用条件の閾値（固有目的の改善、生態系 OFF との比較、ablation）: 実測が必要。依存: Core の対局（league）結果。閾値は実測後に定義する。

## 未解決事項（後続単位）

- Core 接続（#391 の後続。`#217` の Core 履歴・合法手・終局判定から候補と特徴量を作る adapter）: 未実装。
- Registry 登録・Pure/Reference の正式登録・対局の統合（Merry Slime から1 Expert として呼ぶ）: 未実装（#391）。
- GUI Ecosystem Viewer（個体の表示、時系列、事象の表示）: 未実装（#391）。
- 永続進化（PersistentPopulation、checkpoint と hash）: 未実装（#391。v0 は一局ごとに初期化）。
- 共生の繁殖 bonus（SymbiosisCredit）: 未実装（#391 の v1）。v0 は telemetry だけ。
- Food Web（種間の相互作用行列）: 未実装（#391 の v1+）。
- HorizonPreference を採点に使うこと: 未実装（#391 の v1）。
- リーグ結果の系譜統計から starter ecosystem を調整すること（オフライン進化）: 未実装（#391）。採用条件の閾値は実測後に定義する。
- 種の自動 clustering（speciation）: 未実装（#391 の v1+）。
- 同条件の「生態系 OFF」比較、ablation（集団の大きさ・突然変異率・密度罰）: 試験の入口だけ。実測は未実施（#391）。
- 採用条件（Issue の「固有目的が改善し、既存制約を満たす」）の判定: 未実施（#391。勝率のみで設計を正当化しない）。
