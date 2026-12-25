# AutoCFR（学習則・探索則の自動探索）（v1）

- 目的: AI が新しい学習則・探索則を提案する研究枠の、最初の部品を定めます。後悔の更新則、候補手の重み付け、信頼度の結合、持ち時間の配分、データのサンプリング重みの5項目を有限の探索空間として扱い、訓練ゲームで探索し、held-out ゲームで検証したルールだけを可読な manifest に保存します。Issue #237 の部品です。
- 状態: 一部実装（探索空間、訓練ゲームでの探索、held-out の採否、manifest の保存と読み戻しを、テスト付きで CMake に登録済み）。CFR 本体へ各項目を適用する部分と、実際の対局による評価は未実装です（依存: CFR 実装、対局評価器）。
- 最終確認日: 2026-12-23
- 親ページ: Issue #205 の手法カタログ（親ページは無し）
- 関連: [Auto Tuning Strategy v1](AUTO_TUNING_STRATEGY_V1.md)（候補生成と最良候補選択の共通境界。本文書は学習則そのものを探索対象にする）

> **この文書は日本語正本（canonical document）です。**

## 要約

学習則を人手で1つに決めず、候補の集合から探索します。探索は訓練ゲームの評価だけで行い、最後に既定のルールと探索の結果を held-out ゲームで比べます。held-out で改善が確認できなかったルールは採用しません。採否と経過は manifest として JSON に書き、読み戻して同じ内容になることを確かめます。

## 範囲

- 対象（実装済み）:
  - 探索空間: 5項目（後悔の更新則 3 候補、候補手の重み付け 3 候補、信頼度の結合 3 候補、持ち時間の配分 2 候補、サンプリング重み 5 候補）。全体で 270 組です。
  - 候補の作り方: 現在のルールから1項目だけ変えた候補を作ります。項目は、過去にその項目を採用した回数が多いほど選ばれやすくします（経験による調整）。
  - 探索: 世代ごとに候補を作り、訓練ゲームで評価します。最も良い候補が現在より厳密に良い時だけ採用します。評価はキャッシュし、同じ候補を二度評価しません。
  - held-out の採否: 既定のルールと採用候補を held-out ゲームで評価し、改善が `min_gain` を超えた時だけ採用します。採用が無い時は held-out を使わずに不採用にします。held-out が空、または訓練と重なる時は拒否します。
  - manifest: 採否、訓練・held-out の評価値、採用の経過（世代・項目・評価値）、held-out の識別子を JSON にします。項目は名前で書きます。
- 対象外（未実装）:
  - CFR 本体へ5項目を適用すること（依存: CFR 実装。現在のリポジトリに CFR の学習器はありません）。
  - 対局による評価器の実装（依存: 対局の実行基盤）。本モジュールは評価器を外から受け取ります。
  - ゲームの分割（訓練と held-out）。呼び出し側が [kadoka_dataset_splitter](../../tools/dataset_split/include/kadoka/dataset/dataset_splitter.hpp) で行う想定です。
  - 探索アルゴリズムの高度化（CMA-ES などへの差し替え）。

## 探索空間と既定値

| 項目 | 候補（既定は先頭、またはサンプリング重みの 1.0） | 意味 |
| --- | --- | --- |
| `regret_update_rule` | `vanilla`、`cfr_plus`、`discounted` | 後悔の累積の仕方 |
| `candidate_weighting` | `uniform`、`visit_count`、`prior` | 候補手の重み |
| `confidence_combination` | `mean`、`minimum`、`geometric_mean` | 信頼度の結合 |
| `time_allocation` | `fixed_budget`、`uncertainty_weighted` | 持ち時間の配分 |
| `dataset_sampling_weight` | `0.25`、`0.5`、`1`、`2`、`4` | データの倍率（既定は一様の `1`） |

- 既定のルールは、既存の標準の規則（一様な重み、標準の後悔更新、平均）です。調整の効果は held-out の比較で判定します。
- サンプリング重みは、既定の 1.0 を中心に 4 分の 1 倍から 4 倍までの格子にしました。範囲は、極端な偏りでデータが偏ることを避けるための安全側の選択です。

## 探索の設定と既定値の根拠

| 設定 | 既定 | 根拠 |
| --- | --- | --- |
| `rounds` | 10 | 1世代で候補を 8 個評価し、合計 80 回程度の評価で探索空間 270 組の一部を見る予算です。対局コストに合わせて設定で変えます。 |
| `candidates_per_round` | 8 | 1世代あたりの候補数です。候補は1項目の変更なので、5項目の近傍をある程度網羅できる数としました。 |
| `min_gain` | 0.0 | 改善が厳密に上回ることを求めます。評価の揺らぎ（分散）をまだ測っていないため、改善の下限を正の値にする根拠がありません。揺らぎの測定後に見直します。 |

## 完了条件の状態

| 本文の要求 | 状態 | 根拠（テスト） |
| --- | --- | --- |
| regret update rule、candidate weighting、confidence combination、time allocation heuristic、dataset sampling weight を meta-optimization の対象にする | 一部（探索空間と探索は実装。CFR への適用は未実装。依存: CFR 実装） | `option_space`、`propose_changes_exactly_one_field`、`search_accepts_heldout_gain` |
| 生成されたルールは必ず held-out ゲームで検証する | 実装済み（採否は held-out でだけ決まる。held-out が空なら拒否）。実対局の評価は依存: 対局評価器 | `heldout_gate_rejects_overfit`、`search_guards` |
| 可読な manifest として保存する | 実装済み（保存と読み戻しが同じ内容になる） | `manifest_round_trip`、`manifest_rejects_bad_input` |

## 検証の方法

- テストでは、対局の代わりに規則ごとの点を返す合成の評価器を使います（実対局ではありません）。「訓練ゲームだけで加点する評価器」では held-out の段階で不採用になること、「両方で加点する評価器」では採用されることを確かめます。
- 同じ seed と同じ評価器なら同じ探索になります。候補の選択は標準の分布を使わず、`mt19937_64` の出力だけで決めるため、標準ライブラリに依らず同じ列になります。

## 実装

- ヘッダ: `tools/auto_cfr/include/kadoka/auto_cfr/auto_cfr.hpp`
- 実装: `tools/auto_cfr/src/auto_cfr.cpp`
- テスト: `tests/auto_cfr_test.cpp`（CMake の `auto_cfr_test`）
- 依存: `kadoka_shogi_json`（manifest の読み戻し）
