# 最後の生娘 v1（#350）

- 状態: v1 実装（一部未達。完了状況は後段に記載）
- 最終確認日: 2026-12-24

## 要約

最後の生娘は、割当済みの棋譜（自分に割り当てられた dataset）から局面ごとの着手頻度を推定し、勝率の許容幅に入る強い手の中で最も珍しい手を指す公式AIです。Registry ID は `last_maiden` です（#350 の提案。個体名は Issue 本文に従う）。

選択は辞書式です。第一に勝率を最大化し、許容幅（既定 0.05）の中で希少度（MoveUncommonness）を最大化します。品質の床を通らない手は、どれほど珍しくても選びません。床を通らず珍しい手は DEAD_END として記録だけし、DB から消しません。

リーグ全件の棋譜は参照しません（DataAccessPolicy = STANDARD_PARTICIPANT_DATASET）。入力は Engine へ渡された `FrequencyTable` だけです。

実装は `tools/last_maiden/`、テストは `tests/last_maiden_test.cpp`（CMake の `last_maiden_test`）です。

## 目的と非目標

- 目的: 同じ強さの候補の中で、定番でない手を選び、未踏の枝を開く。
- 非目標: 勝率を捨てて珍手だけを指すこと。リーグ全件 DB や FULL_LEAGUE_SNAPSHOT（#345、#346）を使うこと。

## データ境界

- 入力は `FrequencyTable` です。局面キーは SFEN の先頭3欄（手数を除く）、着手キーは USI、文脈キーは駒種・成り・打ちだけです（升目は含めません）。
- 割当棋譜の件数（assigned）と自己生成の件数（self）を別々に持ちます。頻度の合計は両方の和です。
- 表の指紋（FNV-1a）を個体の `search_config_hash` に入れ、割当データが変わると個体 ID が変わるようにします。

## 希少度（Rarity）

`estimate_rarity` は次の順で根拠を選びます。

1. 局面の合計が `min_samples`（既定 3）以上なら Exact。確率は `(件数 + α) / (合計 + α · 合法手数)`。
2. 足りず、文脈の合計があれば Context。確率は文脈件数の比を平滑化したものです。
3. どちらも無ければ Unobserved。一様の事前 `1 / 合法手数` を使います。

`rarity = -log(確率 + epsilon)` です。根手には、自己生成の発見 credit（`discovery_bonus` 既定 1.0）を加えます。credit は自己生成件数が 1 以上 `discovery_credit_limit`（既定 3）以下の間だけ与えます。

同じ手の件数が増えると確率が上がり、希少度は下がります（decay）。自己生成も合計に入るため、同じ手の連打では希少度を稼げません（self-generated handling）。

## 被覆状態（Coverage State）

`classify_coverage` は次の状態を返します。

| 状態 | 条件（上から順に判定） |
| --- | --- |
| COLONIZED | 自己生成があり、割当件数が `colonized_threshold`（既定 5）以上 |
| DISCOVERED | 自己生成だけがある |
| VIRGIN | 根拠が未観測。または UnplayedCandidate（exact 根拠で件数 0 かつ局面の合計が `unplayed_min_samples` 以上（既定 20。仮の値 #350）、子局面も観測済み） |
| DEEP_VIRGIN | UnplayedCandidate のうち、子局面が未観測 |
| COMMON / UNCOMMON / RARE | 確率が 0.2 以上 / 0.02 以上 / 未満 |

DEAD_END と GOLDEN_NOVELTY は品質の判定が要るため、分類（Classification）で扱います。

標本が `unplayed_min_samples` 未満の局面の件数 0 は VIRGIN にせず、確率の分類（UNCOMMON・RARE）に回します。件数 0 だけで判定すると、標本が少ない局面の 0 を未観測と区別できないためです。

`is_unplayed_candidate` は、局面の合計が標本数の下限以上で、着手の件数（割当と自己生成の和）が 0 の時に UnplayedCandidate と判定します。合法手であることは呼び出し側が保証します。

根手の辺の状態は `summarize_coverage` で状態ごとの件数に集約します（#350）。頻度表の観測部分は `summarize_table_coverage` で数えます（局面数・標本不足の局面数・観測された辺数・1件の辺数・自己生成だけの辺数）。

頻度表の全局面は `summarize_full_coverage` で走査し、観測部分に加えて次を数えます。

- 表の局面の合法手の総数（`legal_moves`）と、表に無い合法手（`unobserved_legal_moves`）。
- UnplayedCandidate の総数（`unplayed_candidates`）。
- 表に観測されたが合法手に無い着手（`mismatched_moves`。0 が正常）。

合法手は `legal_move_keys` が Core の `generate_legal_moves` で列挙します。局面キーに手数 1 を足して SFEN を復元します。表に現れない局面の合法手は数えません。

## 品質の床（QualityFloor）

`passes_quality_floor` は次をすべて満たす手だけを希少度の比較へ回します。

- 評価済みで、詰みの損失（mate_loss）が無い。
- 評価値が `catastrophic_floor_cp`（既定 -800）以上。
- 評価値が最善より `dropout_cp` 未満しか下がらない。

評価は、固定深さ（`reanalysis_depth`、既定 2）の minimax です。相手は最善応手を指すと想定します（anti-rarity exploiter の役割）。千日手は、履歴つきの要求の根手だけ `adjudicate_repetition` で判定します。

## 候補集合と選択

`select_rare_strong` は次の手順です。

1. 床を通る手を残します。
2. 残りの最大勝率を求めます。勝率は `1 / (1 + exp(-cp / 600))` の近似です。
3. `Pwin(a) >= max Pwin - epsilon_win` の手を候補集合 C とします。
4. C の中で希少度が最大の手を選びます。同点は次の順で決めます。

1. `novelty_amplification`（自分の希少度・相手応手の期待希少度・未踏の割合の和）が大きい手。相手まで未知へ引き込む手を優先します（#350）。
2. 勝率が高い手。
3. `seed` 付きのハッシュが小さい手。

比較用の規則（Pure/Reference）は、従来どおり勝率と seed の順で同点を決めます。

床を通る手が無い時は、評価の最大の手を返します。評価が無ければ合法手の先頭を返します。

## preset

| preset | epsilon_win | dropout_cp | catastrophic_floor_cp |
| --- | --- | --- | --- |
| SAFE_RARE | 0.01 | 50 | -800 |
| RARE（既定） | 0.05 | 150 | -800 |
| DEEP_RARE | 0.10 | 300 | -800 |
| CHAOTIC_DISCOVERY | 0.20 | 600 | -1000 |

値はすべて既定値です（#350）。実測後に見直します。

## 分類と金の新規性

`classify_candidate` は次の順で分類します。

- 確率が `rare_probability`（0.02）以上なら COMMON。
- 床を通らない希少手は DEAD_END。記録として残します。
- 候補集合 C の中で、未踏の割合（DownstreamNovelty）が 0.5 以上なら GOLDEN_NOVELTY。
- C の中なら PLAYABLE_RARE、それ以外は NEUTRAL_RARE。

金の新規性の指標は `rarity × Quality × DownstreamNovelty` です。Quality は最善からの余裕を `dropout_cp` で割った値を 0〜1 に切り詰めた値です。

## 未踏の子孫と NoveltyHorizon

着手後の局面から、頻度表の最頻手をたどります。標本が足りない局面、または最頻手が無い局面で止まり、その手数を NoveltyHorizon とします。上限は `horizon_max_plies`（既定 16）です。

DownstreamNovelty は `(上限 - horizon) / 上限` です。相手応手の期待希少度は、着手後の局面の観測分布で `Σ p · -log p` を求めます。標本が足りなければ `log(合法手数)` です。

## 比較用の純粋な規則（Pure/Reference）

`select_pure_reference` で次の5規則を比べられます。床や許容幅を使うかどうかが違います。

| 規則 | 登録名 | 内容 |
| --- | --- | --- |
| InverseFrequencyPolicy | pure_inverse_frequency_policy_v1 | 床を使わず、評価済み全体で希少度最大 |
| RareMoveSelector | pure_rare_move_selector_v1 | 床を通る手で希少度最大 |
| DownstreamNovelty | pure_downstream_novelty_v1 | 床を通る手で未踏の割合最大 |
| CoverageDirected | pure_coverage_directed_exploration_v1 | VIRGIN・DEEP_VIRGIN を優先し、希少度最大 |
| GoldenNoveltyFilter | pure_golden_novelty_filter_v1 | 金の新規性だけ通し、指標最大。無ければ空 |

## 予算・中断・合法性

- 予算は `node_limit`（無ければ `default_node_limit` 既定 200000）と `time_limit` です。256 ノードごとに時刻を確かめます。
- 中断は `request_cancel` の旗です。予算切れや中断では、評価が終わった手だけで選びます。
- 合法手と終局は Core（`generate_legal_moves`、`adjudicate_terminal_position`）だけを使います。終局の局面では指さずに終えます。
- 予算切れでも必ず合法手を返します（評価の最大、無ければ合法手の先頭）。

## Registry と league

- `make_last_maiden_participant` は種別 `classical`、層 `raw`、family と model_id を `last_maiden` にします。学習を行わないため、#488 と同じ判断です。
- `register_last_maiden_participant` は共通 `ParticipantRegistry` へ登録し、同じ ID の重複を拒否します。
- `run_last_maiden_league` は `ai_league` の計画で headless 対局を行います。

## 完了条件の達成状況（#350）

| 完了条件 | 状況 | 根拠 |
| --- | --- | --- |
| Rarity Score | 達成 | `estimate_rarity`。テストあり |
| exact/context/global frequency | 一部 | exact と context を実装。global は `global_move_frequency` で割当表の中の出現割合として実装（選択には未使用）。割当外の棋譜源による global は未実装（依存: 割当外の棋譜源は使わない方針。通常の dataset 割当に従う） |
| Coverage Map | 達成 | 辺ごとの状態分類 `classify_coverage`。根手の件数集約 `summarize_coverage`。頻度表の観測部分 `summarize_table_coverage`。未観測の合法手を含む全局面 `summarize_full_coverage`（合法手は Core の `legal_move_keys`）。テストあり |
| QualityFloor | 達成 | `passes_quality_floor`。テストあり |
| Virgin edge detection | 達成 | 完全な Virgin（UnplayedCandidate。exact 文脈の標本が 20 件以上で件数 0）。VIRGIN と DEEP_VIRGIN。解析経由のテストあり（#350） |
| rarity decay with DB growth | 達成 | 件数が増えると希少度が下がることをテストで確認 |
| self-generated frequency handling | 達成 | 自己生成を頻度に入れ、credit を初期数回に限る |
| Golden Novelty classifier | 達成 | `classify_candidate` |
| DEAD_END classifier | 達成 | 床を通らない希少手。DB からは消さない（台帳の永続化は呼び出し側） |
| DownstreamNovelty | 達成 | `walk_novelty`。解析経由のテストあり |
| Novelty Horizon | 達成 | 同上 |
| opponent novelty amplification | 一部 | 相手応手の期待希少度と、増幅の式 `novelty_amplification`（own + opp + downstream）は達成。`select_rare_strong` の希少度の同点処理へ統合（主指標は希少度のまま）。効果の対局評価は未実装（依存: 対局評価） |
| anti-rarity exploiter | 一部 | 最善応手を想定する minimax は達成。独立した exploiter 対局は未実装（依存: 対局評価） |
| reanalysis pipeline | 一部 | 固定深さの再解析は達成。多予算・自己対局拡張は未実装（依存: 対局評価、Core 探索の多予算化） |
| INDEX/RandomAvoid comparative benchmark | 未達 | #346（INDEX）と #207（RandomAvoid）の実装がリポジトリに無いため比較できない |
| Pure/Reference | 達成 | 5規則を `select_pure_reference` で提供 |
| #323 exploration dashboard | 未達 | GUI（#323）に依存するため、ここでは作らない |
| #16 Novelty Scout integration | 未達 | Merry Slime（#16）に依存するため、ここでは作らない |

## 退けた案

- 件数 0 だけで UnplayedCandidate と判定する案。標本が少ない局面の 0 は、未観測と区別できないので退けました。標本数の下限を置きます。
- 全リーグ DB の件数を参照して未踏を判定する案。データ境界（#345、#346 との差）に反するので退けました。
- 全リーグ DB の頻度を使う案。#345・#346 との差を出すため、データ境界に反するので退けました。
- 希少手を床の外からも選ぶ案。勝率の第一性を崩すので退けました。
- 千日手を探索木の内部まで扱う案。根手だけで十分な検証のため、今回は見送りました。

## 既定値（#350）

すべての閾値と係数は #350 の既定値です。`rarity` の平滑化・閾値、`discovery_bonus`、`preset` の許容幅と床、`kWinScaleCp`（600）、`golden` の下限 0.5、`reanalysis_depth`（2）、`default_node_limit`（200000）、`horizon_max_plies`（16）が該当します。

UnplayedCandidate の標本数の下限 `unplayed_min_samples` は 20 です（仮の値 #350）。実測後に、同一条件の未学習評価で見直します。

## 関連

- [データセット割当の仕様](../specifications/DATASET_RECIPE_RESOLVER.md)
- [名前なし手法単体AIの設計](../development/PURE_REFERENCE_AI_DESIGN.md)
