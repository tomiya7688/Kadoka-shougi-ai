# ゆっくりこっくりカタツムリ v1（Issue #344）

- 状態: v1 の依存なし部分を実装。相手データ・対局評価・league は未実装（依存は後述）
- 最終確認日: 2026-12-24

## 要約

勝率を第一に守ったまま、勝てる手の中で長期戦の価値が高い手を選ぶ公式AIです。評価値の窓（Pwin の代理）で候補を絞り、AdvantageFloor（評価値の床と玉の安全度）を満たす手の中から LongGameValue が最大の手を選びます。LongGameValue は、相手の領域からの離脱、相手の既知度の減衰、飽和する長さ報酬、進展の無い手の減衰で構成します。

相手の領域の親和性と定跡の既知度は、#16 と #323 で接続します。接続するまでの既定は相手データを持たない `NeutralKnowledgeModel`（すべて 0）です。このため Domain Escape と Familiarity Decay は機構として実装済みですが、効果が出るのは相手データの接続後です。

## 実装の場所

| 役割 | ファイル |
| --- | --- |
| 目的関数・遅延分類・進展・有利維持・玉の監視・反事実・知識モデル | `tools/snail/include/kadoka/snail/snail_objective.hpp`、`tools/snail/src/snail_objective.cpp` |
| 根手探索 Engine・variant・Registry 個体 | `tools/snail/include/kadoka/snail/snail_engine.hpp`、`tools/snail/src/snail_engine.cpp` |
| テスト | `tests/snail_test.cpp`（`kadoka_snail_test`） |
| CMake | `kadoka_shogi_snail`（ライブラリ）と `kadoka_snail_test`（テスト） |

## 目的（辞書式）

```
Primary:   Pwin の代理（手番側の評価値 score_cp）が最大から epsilon_win_cp 以内の手を候補 C とする
Secondary: C の中で AdvantageFloor を満たす手から LongGameValue が最大の手を選ぶ
同点:      LongGameValue が同じなら score_cp が大きい方、次に合法手の位置が小さい方
```

Pwin は確率ではなく、固定深さ minimax の material 評価値で代用します（#344）。このため `epsilon_win_cp` は cp 単位です。WDL の確率モデルは学習データが無いため使いません。

## 報酬

```
勝ち:   R = 1 + LongGameBonus(terminal_ply)
引き分け: R = 0
負け:   R = -1
LongGameBonus(ply) = alpha * (1 - exp(-ply / tau_ply))   （0 以上 alpha 未満）
```

`alpha` は 1 未満に制限します（検証して拒否）。これで bonus が負けとの差を逆転しません。

## LongGameValue

```
LongGameValue = escape_weight * escape
              + familiarity_weight * familiarity_drop
              + LongGameBonus(ply) * 遅延重み * 進展係数
              - draw_penalty（引き分けの手のみ）
```

- 遅延重み: Strategic 1、Neutral 0.5、Useless 0（Safe Delay classifier）
- 進展係数: 候補の進展が無ければ `progress_decay`、直近 window の進展比が `progress_min_ratio` 未満なら `progress_decay`、それ以外は 1
- `escape` は根局面と候補局面の相手領域親和性の差（正なら離脱）
- `familiarity_drop` は相手の既知度の差（正なら減衰。Knowledge Exhaustion の局所値）

## Safe Delay classifier

| 分類 | 条件 | 扱い |
| --- | --- | --- |
| Useless | 引き分け、詰みの延期、進展が無い | bonus を与えない |
| Strategic | 領域の離脱または既知度の減衰がある | bonus を与える |
| Neutral | 上記以外（新規局面のみ） | bonus を半分にする |

「同じ局面の往復」は、履歴に同一局面が残るため進展なしに分類されます。

## 制約

- Progress Constraint: 候補が新規局面・駒の構成の変化（捕獲・成り・打ち駒。`material_structure_changed`）・領域離脱・既知度減衰のいずれも満たさない時、bonus に `progress_decay` を掛けます。window 単位では直近 `progress_window` 手の新規局面割合が `progress_min_ratio` 未満なら同じ係数を掛けます。
- AdvantageFloor（評価値）: 根の評価値が正の時、候補の評価値が `根 - advantage_max_drop_cp` 未満なら除外します。
- AdvantageFloor（玉の安全度）: 根の評価値が正の時、候補の手の前後で手番側の玉の安全度が `king_safety_max_drop` を超えて下がる手を除外します。玉の安全度は既存の `KingSafetyTerm`（味方の駒1枚につき 30 点）を使い、`king_safety_drop` で求めます。
- 全部が除外される時は、評価値の窓 C のまま使います（安全側）。
- 千日手・連続王手: Core の `adjudicate_repetition` で判定します。引き分けの手は、引き分けでない手があれば候補から外します。連続王手で手番側が負ける手は、他に手があれば外します。
- 合法手・終局・千日手は Core のみを使い、独自の生成をしません。

## 予算・取り消しと合法 fallback

- ノード上限（既定 20000。`pure_simulated_annealing` の既定と `population` の対局の値に揃えた。#344）と時間上限を両方見ます。
- 取り消しフラグ `cancel` が立つと打ち切ります。
- 予算切れ・取り消しの時は、完了した根手の評価だけで選びます。評価が1つも無い時は合法手の先頭を返します。
- `info` に `stop=completed`、`stop=budget_exhausted`、`stop=cancel`、`stop=fallback reason=...` を出します。

## Pure / Reference

`variant` で項を絞った Registry 個体を登録します。

| Registry ID | 有効な項 |
| --- | --- |
| `snail_long_game_v1` | 全項 |
| `pure_long_win_distance_v1` | 長さ bonus のみ |
| `pure_domain_escape_v1` | 領域離脱のみ |
| `pure_familiarity_decay_v1` | 既知度の減衰のみ |
| `pure_safe_delay_v1` | 遅延分類のみ |

## 既定値の決め方（#344）

既定値は、実測して決めるまでの初期値です。値は設定で変えられ、変えると個体の `search_config_hash` と ID も変わります。

| 項目 | 既定値 | 理由 | 確定に必要な測定 |
| --- | --- | --- | --- |
| `default_node_limit` | 20000 | `pure_simulated_annealing` の既定と `population` の対局の値に揃えた（#344） | 同一条件の対局での時間と勝率 |
| `alpha` | 0.5 | 1 未満が必須。0.5 は負けとの差を十分に残す値（#344） | 勝率を保った長さの分布 |
| `tau_ply` | 60 | 飽和の時定数（#344） | 勝ち局の手数分布 |
| `epsilon_win_cp` | 50 | 評価値の窓（#344） | 同条件の勝率差 |
| `advantage_max_drop_cp` | 300 | 有利の床（#344） | 有利局面の評価の推移 |
| `king_safety_max_drop` | 30 | 味方1枚分（`KingSafetyTerm` の点数）（#344） | 玉の安全度の低下と敗着の関係 |
| `draw_penalty` | 2.0 | 引き分けの罰（#344） | 引き分け率 |
| `escape_weight` / `familiarity_weight` | 1.0 | 項の重み（#344） | 相手データ接続後の効果 |
| `progress_decay` / `progress_window` / `progress_min_ratio` | 0.5 / 8 / 0.25 | 進展の判定（#344） | 千日手率と進展比 |
| `minimax_depth` | 2 | 根手の評価の深さ（#344） | 時間と勝率 |
| `long_threshold_ply` | 80 | 長い対局の境目（#344） | 勝ち局の手数分布 |

## 完了条件の状態

| 完了条件 | 状態 | 根拠・依存 |
| --- | --- | --- |
| Lexicographic long-game objective | 実装済み | `select_snail_move` |
| LongGameValue | 実装済み | `long_game_value` |
| Domain Escape Model | 機構のみ実装 | `escape` 項。相手データは未実装（依存: #16 #323） |
| Familiarity Decay | 機構のみ実装 | `familiarity_drop` 項。相手データは未実装（依存: #16 #323） |
| Safe Delay classifier | 実装済み | `classify_delay` |
| Progress Constraint | 実装済み | 候補単位（新規局面・駒の構成の変化・領域離脱・既知度減衰）と window 単位の減衰 |
| draw/repetition control | 実装済み | Core の千日手判定、引き分けの罰、連続王手の除外 |
| Advantage Preservation | 実装済み（評価値・玉の安全度）。戦術安全は仕様不足のため未実装（#344。指標の定義が本文に無い） | `passes_advantage_floor`、`king_safety_drop` |
| Opponent Knowledge Exhaustion | 機構のみ実装 | `knowledge_exhaustion`。値の供給は未実装（依存: #16 #323） |
| opponent adaptation model | 0/1 の重みのみ実装 | `OpponentBenefitLedger`。学習型は未実装（依存: #16 の League データ） |
| specialist escape benchmark | 判定と集計の関数のみ実装 | `passes_matched_win_gate`（matched WinRate）、`summarize_specialist_escape`（離脱率・有利の減少・距離との相関）。対局は未実装（依存: 専門AI #338〜#342、league 対局ハーネス） |
| counterfactual relabel | 選択関数のみ実装 | `relabel_counterfactual`。データセット生成は未実装（依存: 対局データ、#16） |
| Pure/Reference | 登録のみ実装 | variant と4個の Pure 個体。対局比較は未実装（依存: league 対局ハーネス） |
| #323 long-game dashboard | 未実装 | 依存: #323 の GUI |
| #343 symmetric benchmark | 未実装 | 依存: #343（特急レモン号）の実装 |
| #16 escape Expert integration | 未実装 | 依存: #16 の League Memory Expert |

## 仕様不足（#344）

Issue #344 の本文に定義が無く、推測で決めていない項目です。決めるまで実装しません。

| 項目 | 不足の内容 | 影響する完了条件 |
| --- | --- | --- |
| 戦術安全（tactical safety） | 指標の定義（何を読み、どの閾値で除外するか）が本文に無い。 | Advantage Preservation の戦術安全部分 |
| LongGameValue の追加項 | `SurvivalLength`、`OpeningBookDecay`、`PrecomputeDecay`、`OpponentUncertaintyGrowth`、`NoveltyAccumulation`、`SpecialistDilution`、`OwnRiskAccumulation`、`RepetitionRisk`、`ClockRisk` の算出式と重みが無い。現在は escape・既知度減衰・長さ bonus・引き分けの罰のみ。 | LongGameValue |
| Pwin の確率化 | 本文は Pwin を最大化すると書くが、確率の推定方法が無い。評価値の窓で代用している（#344 の決定）。 | Lexicographic objective の確率版 |
| 相手の領域親和性・既知度の供給元 | `OpponentDomainAffinity` と `Familiarity` の値を何から得るかが #16 と #323 の仕様待ち。 | Domain Escape、Familiarity Decay、Knowledge Exhaustion |
| 相手の学習型の適応モデル | `LongGameBenefit(opponent, position)` の学習手法とデータ仕様が無い。 | opponent adaptation model |
| 反事実ラベルのデータ項目 | 本文の「Dataset」の項目（Pwin/Pdraw/Ploss、advantage trajectory 等）の算出元が無い。 | counterfactual relabel、データ生成 |

## 試験

`kadoka_snail_test` で次を検証します。駒の構成の変化の判定と進展への扱い、報酬の順序と飽和、窓の辞書式、玉の安全度の監視、同点（score_cp、位置）、Safe Delay、Progress、評価値の床、千日手と引き分けの除外、空候補と全除外、variant、反事実、知識モデル、matched WinRate の判定、専門AI との局の集計（離脱率・有利の減少・距離との相関、不正入力）、合法性と予算切れ、取り消し、先後反転での評価の対称性、決定性と Registry。

## 退けた案

- 勝率を確率モデル（WDL）で推定する案: 学習データが無いため退けました。評価値の窓で代用します（#344）。
- bonus を `ply` 直線で与える案: 無限長化と、無意味な手待ちの助長を招くため退けました。飽和関数と遅延分類を使います。
- Useless Delay に負の値を与える案: 本文が「bonus を与えない」と定めるため、0 とします。
- 相手の既知度を手数で減らす案: 本文が「時間で消費するのではなく局面遷移で適用不能にする」と定めるため、局面単位の差分で測ります。
- 玉の安全度を独自の数え方で測る案: 既存の `KingSafetyTerm` と点数を揃えるため、既存の項を使います。
