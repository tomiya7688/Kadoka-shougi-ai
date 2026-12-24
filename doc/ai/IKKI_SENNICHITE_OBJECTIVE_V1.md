# 一揆千日 先後別の目的関数 v1 設計

- 目的: 先手は勝ち、後手は千日手を主目的とする先後非対称の目的関数と、後手の千日手評価の純粋な部品を定める。
- 状態: v1 実装済み（Issue #356 の純粋部分）。探索・学習・対局評価に依存する部分は未実装（下の「未実装」を参照）。
- 最終確認日: 2026-12-24
- 関連文書: [ISSUES_356-302（#356 の完了条件）](../ai_catalog/ISSUES_356-302.md)、[千日手判定の仕様](../specifications/REPETITION_ADJUDICATION.md)

## 要約

一揆千日は、先手では通常どおり勝率を最大化し、後手では千日手の確率を最大化する公式 AI です。この文書の v1 は、目的関数の重みの切替（先後・方針別）、効用の計算、サイクルの品質の分類とスコア、Draw Funnel の値の計算を、探索や学習に依存しない純粋な関数として実装します。実装は `engine/include/kadoka/sennichite_objective.hpp` と `engine/src/sennichite_objective.cpp` です。千日手の判定そのものは既存の `adjudicate_repetition`（`engine/include/kadoka/repetition.hpp`）を唯一の正として使い、重複して実装しません。

## 範囲

- 対象: `engine/include/kadoka/sennichite_objective.hpp`、`engine/src/sennichite_objective.cpp`、試験 `tests/sennichite_objective_test.cpp`（ctest 名 `sennichite_objective_test`）。
- 既存の再利用: 千日手の判定は `adjudicate_repetition`（連続王手の反則を含む）を使います。新規の判定は作りません。

## 目的関数

先後の目的は次のとおりです。

| 手番        | 主目的                        | 副目的          | 三次          | 千日手の評価                                |
| --------- | -------------------------- | ------------ | ----------- | ------------------------------------- |
| 先手（Black） | P(win) の最大化                | P(loss) の最小化 | 通常の強さ       | 使わない（`repetition_preference = false`） |
| 後手（White） | P(draw by repetition) の最大化 | P(loss) の最小化 | P(win) の最大化 | 使う（`repetition_preference = true`）    |

重みの既定値（`select_objective`）は次のとおりです。

- 先手: `w_win = 1.0`、`w_loss = 1.0`、`w_draw = 0.0`。
- 後手: `w_draw = 1.0`、`w_loss = 1.0`、`w_win = 0.5`。`w_draw > w_win` を満たします（#356 の STRICT 条件）。
- 後手の方針: `Strict` は `keep_forced_win = true`（強制勝ちを千日手より優先）、`Practical` は `false`。公式の既定値は Strict です（#356）。

効用（`objective_utility`）は次の式です。

- 先手: `w_win * P(win) - w_loss * P(loss)`。千日手の確率と補正項は入れません（#356「No Draw Contamination on Sente」）。
- 後手: 先手の式に `w_draw * P(draw)` を加え、`funnel_bonus + cycle_stability - escape_risk - perpetual_check_risk` を加減します。

## サイクルの品質

`classify_cycle` は次の順に判定します。

1. 連続王手の反則を含む: `IllegalPerpetualCheck`。
2. 相手がサイクルから抜けられない: `Forced`。
3. スコア `P(draw) - P(loss after escape)`（反則なら罰則 1 を引く）が 0.5 以上: `Stable`。0 以上: `Fragile`。0 未満: `LosingCycle`。

数値の出典は次のとおりです。

- 罰則 1.0: #356 の未確定値。スコアの桁（確率の差、最大 1）に合わせた。
- 0.5 の閾値: #356 の未確定値。既存の確率判定の桁（0.5）に合わせた。
- 後手の勝ちの重み 0.5: #356 の未確定値。STRICT の条件を満たす桁に合わせた。

## Draw Funnel

`draw_funnel_value` は本文の式を、重み 1 で計算します。

`DrawFunnelValue = RepetitionReachability + CycleStability + OpponentReturnPressure - EscapeQuality - TacticalRisk`

各入力は [0, 1] の確率または指標です。式の重みは #356 の本文どおり 1 とし、新しい数値は導入しません。

## 検証

- `tests/sennichite_objective_test.cpp` で次を確認します。
  - 先手と後手で目的関数が切り替わり、先手に千日手の評価がない。
  - STRICT と PRACTICAL で強制勝ちの扱いが異なり、先手は方針の影響を受けない。
  - 先手の効用は千日手の確率と補正項の影響を受けない。
  - 後手の効用は千日手の確率と補正項を式どおり加減する。
  - 連続王手の反則は、通常の引き分けでなく `IllegalPerpetualCheck` に分類される。
  - サイクルの分類が 5 種類の判定順に従う。
  - 不正な入力（範囲外、合計が 1 でない、負の補正項、非有限）は `std::invalid_argument` で拒否される。
  - 履歴から出現回数・サイクルの長さ・連続王手の状態を数える（空の履歴、初期局面、2 手順後、3 手順後）。
  - 局面の同一性は手数を無視し、手番を見る。

## 完了条件の状態（#356）

| 完了条件                               | 状態                                   | 根拠または依存                                                           |
| ---------------------------------- | ------------------------------------ | ----------------------------------------------------------------- |
| side-conditional objective router  | 実装済み（純粋部分）                           | `select_objective`                                                |
| exact repetition rules integration | 既存の engine で実装済み                     | `adjudicate_repetition`。対局への接続は未実装（依存: 対局評価）                      |
| perpetual-check handling           | 一部実装済み                               | 判定は `adjudicate_repetition`。分類は `classify_cycle`                  |
| RepetitionState                    | 一部実装（履歴から出現回数・手数・連続王手の状態）          | `RepetitionState`、`build_repetition_state`。脱出辺・次の出現距離・サイクル署名は未実装（依存: 探索）     |
| RepetitionGraph                    | 未実装（依存: 探索の局面グラフ）                    | —                                                                 |
| Draw Funnel                        | 値の計算のみ実装済み                           | `draw_funnel_value`。入力の推定は未実装（依存: 探索・学習）                          |
| CycleQuality                       | 分類とスコアを実装済み                          | `classify_cycle`、`cycle_quality_score`。P(draw) の推定は未実装（依存: 学習・探索） |
| repetition-aware search            | 未実装（依存: 探索）                          | —                                                                 |
| refusal model                      | 未実装（依存: 探索・学習・対局評価）                  | —                                                                 |
| anti-sennichite exploiter          | 未実装（依存: 学習・対局評価）                     | —                                                                 |
| Gote draw/repetition heads         | 未実装（依存: 学習）                          | —                                                                 |
| strong Sente engine                | 未実装（依存: 探索・学習の基盤）                    | —                                                                 |
| Sente mainstream opening portfolio | 未実装（依存: 定跡・#349）                     | —                                                                 |
| #349 teacher/expert integration    | 未実装（依存: #349）                        | —                                                                 |
| time-control benchmark             | 未実装（依存: 対局評価）                        | —                                                                 |
| Sente/Gote split metrics           | 未実装（依存: 対局評価の集計）                     | —                                                                 |
| Pure/Reference                     | 未実装（依存: Registry・Pure/Reference の登録） | —                                                                 |
| #323 visualization                 | 未実装（依存: #323 の画面）                    | —                                                                 |
| #16 stress-test integration        | 未実装（依存: #16）                         | —                                                                 |

## RepetitionState

`build_repetition_state` は履歴（初期局面から最新まで）から次を作ります。

- `occurrence_count`: 最新と同一局面（盤面・持駒・手番、手数は無視）の出現回数。最新を含みます。
- `cycle_length`: 直前の同一局面からの手数。同一局面が 1 回以下なら 0。
- `side_to_move`: 最新局面の手番。
- `perpetual_check_status`: `adjudicate_repetition` の判定。連続王手の反則を含みます。

同一局面の判定は `same_repetition_identity`（`repetition.hpp`）を使い、`adjudicate_repetition` と共有します。

仕様不足の項目（推測で作らない）は次のとおりです。

- `distance_to_next_occurrence`: 将来の出現を見るため、探索の展開が必要です。
- `cycle_signature`、`escape_edges`、`opponent_break_edges`: サイクルの署名と脱出辺の定義が #356 に無く、探索の局面グラフが必要です。

## 未実装（依存）

- 探索に依存するもの（RepetitionState の脱出辺・次の出現距離、RepetitionGraph、repetition-aware search、refusal model）は、探索の局面グラフと合法手生成の接続が必要です。
- 学習に依存するもの（Gote heads、P(draw) の推定、exploiter）は、学習基盤と対局評価が必要です。
- 対局評価に依存するもの（time-control benchmark、Split metrics、Pure/Reference、#16 と #323 の接続）は、対局評価と画面の接続が必要です。

## 未解決事項

- 脱出辺・サイクル署名の定義（#356 に仕様が無い）。
- 重み 1.0 / 0.5、罰則 1.0、閾値 0.5 は #356 の未確定値です。実測後に設定化して決めます。
- PRACTICAL の「明白な勝ちとみなす条件」は #356 で数値が未定のため、`keep_forced_win` の二値だけを置いています。
