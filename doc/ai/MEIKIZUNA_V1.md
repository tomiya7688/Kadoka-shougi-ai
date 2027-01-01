# 命絆 v1（Issue #391）

## 要約

- 目的: Issue #391 の命絆（小さな方策生物が繁殖・淘汰・突然変異・共生する生態系AI）の、中核となる生態系の仕組みを定めます。
- 状態: 中核実装済み（`tools/meikizuna`）。試験 `kadoka_meikizuna_test` が通ります。Engine 接続・Registry 登録・League 対局・GUI・データセット・共生の繁殖bonus・オフライン調整は未実装です。
- 承認: 未承認（主担当の判断待ち）
- 最終確認日: 2026-12-23
- 親ページ: [設計書の目次](../README.md)
- 関連: #391（本件）、#217（履歴つき探索。Engine 接続で使う、未完）、#378（Specialty 共通基盤）、#382（実装の責務分類）、#428（学習の共通基盤）

## 背景と範囲

- 解決する問題: 固定の expert を重み付けで足し合わせる ensemble では、構成が変わりません。命絆は、個体群そのものが増減して構成が変わる仕組みで、その動き（誕生・死亡・突然変異・種の交代）を指す「生態系の意思決定」を目指します。
- 対象（本版）: Genome・Organism・Species（固定 archetype 7種）・初期生態系の manifest・候補手の採点（organism scorer）・EcoVote・食料と代謝・fitness の credit・誕生・死亡・突然変異・密集の罰・個体数の上限・seed による再現・系譜（lineage の親子記録）・多様性の指標・全滅時の種子銀行からの復元。
- 対象外（未実装）: 既存 Engine への接続（`SearchRequest` と履歴は #217 の完了を待つ）、ParticipantRegistry への登録、League の対局、Ecosystem Viewer（#323）、Pure/Reference の登録、データセット recipe、共生の繁殖 bonus（v1+）、食物網の相互作用行列（v1+）、対局を跨ぐ PersistentPopulation（研究 preset）、オフライン進化による初期値の調整（後述）。

## 生態系の状態（EpisodeState）

- 1局の開始時に `build_starter_state` で初期生態系を作ります。対局の途中の状態は `EcosystemState` が持ち、対局が終わると捨てます（既定は一局ごとのリセットです。PersistentPopulation は研究 preset として後で扱います）。
- 候補手の採点（`evaluate_candidates`）は状態を変えません。探索の枝や候補の評価で個体群を動かさないためです。
- 実際に指された手の後にだけ `commit_transition` で反映します。反映の順は次のとおりです。
  1. 提案の質と結果の差から報酬を作り、fitness と食料・代謝を更新する。
  2. energy が 0 以下の個体は死亡する。寿命と fitness による死亡は、種の最低数を守る。
  3. energy が閾値以上の個体は繁殖する。子は親の Genome の1形質だけを揺らす。この手で生まれた個体は、この手では繁殖しない。
  4. 個体数が上限を超えたら、fitness の低い個体から取り除く（種の最低数を守る）。
  5. 全滅したら種子銀行の複製を新しい識別子で戻す（Restore）。

## 採点と選択（EcoVote）

- 個体 `i` の候補手 `c` の採点は、Genome と特徴量の内積です: `score_i(c) = Σ_k genome_i[k] × features_c[k]`。特徴量は全個体で共有し、個体ごとの木探索は行いません。
- 個体の重みは次の積です。
  - confidence_i = spread_i / (spread_i + confidence_scale)。spread_i は個体の採点の最大と最小の差です。
  - normalized_energy_i = energy_i / Σ energy（負の energy は 0 とみなす）。
  - diversity_weight_i = max(min_diversity_weight, 1 / (1 + density_penalty × share × 種数))。share は同種の占有率です。
- `EcoVote(c) = Σ_i score_i(c) × confidence_i × normalized_energy_i × diversity_weight_i`。
- 基本評価（BaseScore）を渡した時は、基本評価が最良から `base_floor_epsilon` 以内の候補だけを選択の対象にします。基本評価を渡さない時は、全候補が対象です（純粋な生態系）。同点は添字の小さい方を選びます。

## 食料・代謝・fitness の credit

- 個体の提案は、その個体の採点が最大の候補です。提案の質は、提案の採点から候補の平均を引いた値です（[-1, 1] に丸める）。
- 実際に選ばれた手と提案が一致した個体には、結果の差（遅延 TD 信号、[-1, 1] に丸める）を加えます。一致しない個体には加えません。
- 報酬 `reward_i = quality_i + [一致した時] outcome` を使い、`fitness_ema ← (1 − α) fitness_ema + α reward_i`、`energy ← energy + food_scale × max(0, reward_i) − metabolism` とします。
- 一手の即時評価だけで適応度を決めません。結果の差は、選ばれた手に一致した個体だけに入ります。これにより、一つの手に投票した個体だけが増える崩壊を避けます。

## 数値の扱い（仮の値）

| 名前                                       | 既定値       | 扱い                                |
| ---------------------------------------- | --------- | --------------------------------- |
| population_cap                           | 64        | 仮の値（#391）。Issue の 32〜64 の上限に合わせる。 |
| min_per_species                          | 2         | 仮の値（#391）。希少種の保護に使う。              |
| metabolism                               | 0.02      | 仮の値（#391）。                        |
| food_scale                               | 0.2       | 仮の値（#391）。                        |
| birth_threshold / birth_cost             | 1.0 / 0.5 | 仮の値（#391）。                        |
| fitness_alpha                            | 0.1       | 仮の値（#391）。                        |
| poor_fitness / min_age_for_fitness_death | -0.5 / 20 | 仮の値（#391）。                        |
| max_age                                  | 200       | 仮の値（#391）。                        |
| density_penalty                          | 0.5       | 仮の値（#391）。                        |
| mutation_step                            | 0.05      | 仮の値（#391）。                        |
| confidence_scale                         | 1.0       | 仮の値（#391）。                        |
| min_diversity_weight                     | 0.05      | 仮の値（#391）。                        |
| base_floor_epsilon                       | 0.0       | 仮の値（#391）。                        |
| dominance_collapse                       | 0.9       | 仮の値（#391）。Issue の「90%以上」に合わせる。    |

- すべての値は `EcoConfig` の設定として外から渡します。コード中に固定しません。
- 数値の自動調整（リーグを繰り返して初期生態系を調整する仕組み）は、Issue の「Offline evolution」として求められています。本版では実装していません。後続では、リーグの系譜統計から初期 manifest を作り、公式チェックポイントの更新時だけ反映します（#391 の後続）。対局の途中の進化を次の対局へ持ち越しません。

## 乱数と再現

- 乱数は splitmix64 を自前で実装します。標準ライブラリの分布は処理系で結果が変わりうるため使いません。
- 同じ manifest（seed）と同じ入力列なら、同じ生態系になります。`state_fingerprint` で内容を64bitにまとめ、再現を確かめます。
- 突然変異は、1形質を `[-mutation_step, mutation_step]` で揺らし、`[0, 1]` に収めます。

## 系譜と多様性

- 繁殖と死亡は `LifeEvent` として記録します（親の識別子 → 子の識別子）。系譜は、この記録から後で追えます。
- 多様性（`compute_biodiversity`）: 種の数（richness）、Shannon 指数、形質の標準偏差の平均（genome_diversity）、最大の種の占有率（dominance）、単一種崩壊（dominance が 0.9 以上）、絶滅した種の数（extinct_species）を出します。単一種崩壊は欠陥とはみなさず、データとして記録します（Issue の「MonocultureCollapse」）。

## 完了条件の達成状況（Issue #391 の受け入れ項目）

| 項目                                   | 状態  | 根拠                                                                          |
| ------------------------------------ | --- | --------------------------------------------------------------------------- |
| Genome / Organism / Species          | 達成  | `ecosystem.hpp` の構造体と `SpeciesId`                                           |
| EcosystemState と初期 manifest          | 達成  | `build_starter_state`（試験 `test_starter_population_has_minimum_per_species`） |
| organism scorer と EcoVote            | 達成  | `evaluate_candidates`（試験 `test_evaluate_selects_by_eco_vote_and_floor`）     |
| energy / metabolism / fitness credit | 達成  | `commit_transition` 段1                                                      |
| birth / death / mutation             | 達成  | 試験 `test_birth_death_and_lineage`、`test_population_cap_and_bounded_traits`  |
| density competition と population cap | 達成  | `density_penalty`、上限の処理（試験 `test_population_cap_and_bounded_traits`）        |
| seed による replay                      | 達成  | 試験 `test_seed_replay_is_deterministic`                                      |
| lineage                              | 部分  | 親子の出来事は記録する。系譜の検索・保存は未実装                                                    |
| biodiversity metrics                 | 達成  | `compute_biodiversity`（試験 `test_biodiversity_metrics`）                      |
| EpisodeState commit semantics        | 達成  | 採点は状態を変えず、反映だけが状態を変える（試験 `test_evaluate_selects_by_eco_vote_and_floor`）     |
| Pure/Reference                       | 未達  | 参照の登録は未実装                                                                   |
| GUI Ecosystem Viewer                 | 未達  | #323 の後で扱う                                                                  |
| dataset recipe                       | 未達  | 後続                                                                          |

## 検証

- `kadoka_meikizuna_test`（`ctest -R kadoka_meikizuna_test`）で、種の名前・初期集団・EcoVote と基本評価の下限・入力の拒否・反映の入力の拒否・seed の再現・上限と形質の範囲・誕生と死亡・全滅時の復元・多様性の指標を検証します。

## 関連

- [酒酔いアメーバ v1](SAKEYOI_AMEBA_V1.md)、[シーソー v1](SEESAW_V1.md)（同じ設計書の書き方の参考）
- Issue #391、#217、#378、#382、#428
