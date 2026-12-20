# ゆっくりこっくりカタツムリ v1（Issue #344）

- 状態: v1 実装（一部は外部依存のため未接続）
- 最終確認日: 2026-12-20

## 要約

勝率を第一に守ったまま、勝てる手の中で長期戦の価値が高い手を選ぶ公式AIです。Pwin の代理（評価値の窓）で候補を絞り、AdvantageFloor を満たす手の中から LongGameValue が最大の手を選びます。LongGameValue は、相手の領域からの離脱、相手の既知度の減衰、飽和する長さ報酬、進展の無い手の減衰、千日手・連続王手・詰みの延期の扱いで構成します。

相手のデータ（領域の親和性、定跡の既知度）は #16 と #323 で接続するため、v1 の既定は相手データを持たない `NeutralKnowledgeModel`（すべて 0）です。このため Domain Escape と Familiarity Decay は機構として実装しましたが、実効果は相手データの接続後に出ます。

## 実装の場所

| 役割 | ファイル |
| --- | --- |
| 目的関数・遅延分類・進展・有利維持・反実仮想・知識モデル | `tools/snail/include/kadoka/snail/snail_objective.hpp`、`tools/snail/src/snail_objective.cpp` |
| 根手探索 Engine・variant・Registry 個体 | `tools/snail/include/kadoka/snail/snail_engine.hpp`、`tools/snail/src/snail_engine.cpp` |
| テスト | `tests/snail_test.cpp`（`kadoka_snail_test`） |
| CMake | `kadoka_shogi_snail`（ライブラリ）と `kadoka_snail_test`（テスト） |

## 目的（辞書式）

```
Primary:   Pwin の代理（手番側の評価値 score_cp）が最大から epsilon_win_cp 以内の手を候補 C とする
Secondary: C の中で AdvantageFloor を満たす手から LongGameValue が最大の手を選ぶ
同点:      score_cp が大きい方、次に合法手の位置が小さい方
```

Pwin は確率ではなく、固定深さ minimax の material 評価値で代用します（仮。#344）。このため `epsilon_win_cp` は cp 単位です。

## 報酬

```
勝ち:   R = 1 + LongGameBonus(ply)
引き分け: R = 0
負け:   R = -1
LongGameBonus(ply) = alpha * (1 - exp(-ply / tau_ply))   （0 以上 alpha 未満）
```

`alpha` は 1 未満に制限します（検証して拒否）。これで bonus が負けとの差を逆転しません。既定値 `alpha = 0.5`、`tau_ply = 60` は仮です（#344）。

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

- Progress Constraint: 候補が新規局面・領域離脱・既知度減衰のいずれも満たさない時、bonus に `progress_decay` を掛けます。window 単位では直近 `progress_window` 手の新規局面割合が `progress_min_ratio` 未満なら同じ係数を掛けます。
- AdvantageFloor: 根の評価値が正の時、候補の評価値が `根 - advantage_max_drop_cp` 未満なら除外します。全部除外される時は C のまま使います（安全側）。`+1000 を +50` の手は除外されます。
- 千日手・連続王手: Core の `adjudicate_repetition` で判定します。引き分けの手は、引き分けでない手があれば候補から外します。連続王手で手番側が負ける手は、他に手があれば外します。
- 合法手・終局・千日手は Core のみを使い、独自の生成をしません。

## 予算と合法 fallback

- ノード上限（既定 20000、仮 #344）と時間上限を両方見ます。
- 予算切れの時は、完了した根手の評価だけで選びます。評価が1つも無い時は合法手の先頭を返します。
- `stop=budget_exhausted` と `stop=fallback` を `info` に出します。

## Pure / Reference

`variant` で項を絞った Registry 個体を登録します。

| Registry ID | 有効な項 |
| --- | --- |
| `snail_long_game_v1` | 全項 |
| `pure_long_win_distance_v1` | 長さ bonus のみ |
| `pure_domain_escape_v1` | 領域離脱のみ |
| `pure_familiarity_decay_v1` | 既知度の減衰のみ |
| `pure_safe_delay_v1` | 遅延分類のみ |

対局による比較（matched WinRate）は未実施です（後述）。

## 完了条件の状態

| 完了条件 | 状態 | 根拠 |
| --- | --- | --- |
| Lexicographic long-game objective | 達成 | `select_snail_move` |
| LongGameValue | 達成 | `long_game_value` |
| Domain Escape Model | 部分 | 機構と `escape` 項は実装。相手データ未接続（#16 #323） |
| Familiarity Decay | 部分 | 機構と `familiarity_drop` 項は実装。相手データ未接続（#16 #323） |
| Safe Delay classifier | 達成 | `classify_delay` |
| Progress Constraint | 達成 | 候補単位と window 単位の減衰 |
| draw/repetition control | 達成 | Core の千日手判定、引き分けの罰、連続王手の除外 |
| Advantage Preservation | 部分 | 評価値の床のみ。玉の安全度と戦術安全は未監視 |
| Opponent Knowledge Exhaustion | 部分 | `knowledge_exhaustion` は実装。値の供給は相手データ待ち |
| opponent adaptation model | 部分 | 系統ごとの 0/1 の重み（`OpponentBenefitLedger`）。学習型は未実装 |
| specialist escape benchmark | 部分 | matched WinRate の判定関数のみ。専門AI #338〜#342 が未実装のため対局は未実施 |
| counterfactual relabel | 部分 | 教師の選択関数 `relabel_counterfactual` のみ。データセット生成は未実装 |
| Pure/Reference | 達成（登録） | variant と4個の Pure 個体。対局比較は未実施 |
| #323 long-game dashboard | 未達 | #323 の GUI が未実装のため接続先が無い |
| #343 symmetric benchmark | 未達 | #343（特急レモン号）が未実装のため対称実験の相手が無い |
| #16 escape Expert integration | 未達 | #16 の League Memory Expert が未実装のため接続先が無い |

## 退けた案

- 勝率を確率モデル（WDL）で推定する案: 学習データが無いため退けました。評価値の窓で代用します（#344）。
- bonus を `ply` 直線で与える案: 無限長化と、無意味な手待ちの助長を招くため退けました。飽和関数と遅延分類を使います。
- Useless Delay に負の値を与える案: 本文が「bonus を与えない」と定めるため、0 とします。
- 相手の既知度を手数で減らす案: 本文が「時間で消費するのではなく局面遷移で適用不能にする」と定めるため、局面単位の差分で測ります。

## 仮の値（#344）

`epsilon_win_cp`、`alpha`、`tau_ply`、`advantage_max_drop_cp`、`draw_penalty`、`escape_weight`、`familiarity_weight`、`progress_decay`、`progress_window`、`progress_min_ratio`、`minimax_depth`、`default_node_limit`、`long_threshold_ply` は仮です。実測後に決めます。設定を変えたら個体の `search_config_hash` と ID も変わります。
