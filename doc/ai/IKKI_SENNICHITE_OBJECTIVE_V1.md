# 一揆千日 先後別の目的関数 v1 設計

- 目的: 先手は勝ち、後手は千日手を主目的とする先後非対称の目的関数と、後手の千日手評価の純粋な部品を定める。
- 状態: v1 実装済み、v1.1 で RepetitionGraph・代償モデル・先後別集計の純粋部分を追加（Issue #356）。探索・学習・対局評価に依存する部分は未実装（下の「未実装」を参照）。
- 最終確認日: 2026-12-24
- 関連文書: [ISSUES_356-302（#356 の完了条件）](../ai_catalog/ISSUES_356-302.md)、[千日手判定の仕様](../specifications/REPETITION_ADJUDICATION.md)

## 要約

一揆千日は、先手では通常どおり勝率を最大化し、後手では千日手の確率を最大化する公式 AI です。この文書の v1 は、目的関数の重みの切替（先後・方針別）、効用の計算、サイクルの品質の分類とスコア、Draw Funnel の値の計算を、探索や学習に依存しない純粋な関数として実装します。実装は `engine/include/kadoka/sennichite_objective.hpp` と `engine/src/sennichite_objective.cpp` です。千日手の判定そのものは既存の `adjudicate_repetition`（`engine/include/kadoka/repetition.hpp`）を唯一の正として使い、重複して実装しません。

## 範囲

- 対象: `engine/include/kadoka/sennichite_objective.hpp`、`engine/src/sennichite_objective.cpp`、試験 `tests/sennichite_objective_test.cpp`（ctest 名 `sennichite_objective_test`）。
- 既存の再利用: 千日手の判定は `adjudicate_repetition`（連続王手の反則を含む）を使います。新規の判定は作りません。
- v1.1 の追加: `engine/include/kadoka/repetition_graph.hpp` と `engine/src/repetition_graph.cpp`、`engine/include/kadoka/refusal_model.hpp` と `engine/src/refusal_model.cpp`、`engine/include/kadoka/sennichite_split_metrics.hpp` と `engine/src/sennichite_split_metrics.cpp`、試験 `tests/ikki_sennichite_parts_test.cpp`（ctest 名 `ikki_sennichite_parts_test`）。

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
- `tests/ikki_sennichite_parts_test.cpp` で次を確認します。
  - 代償は重み付き和になり、既定の重みは 1、負・非有限の入力は拒否される。
  - 閉じた 4 節点のサイクルを認め、順序の逆転・重複・欠けた辺・1 節点は閉じていないと判定する。
  - 脱出辺は相手の手番の節点から外へ出る辺だけを数え、入口辺は外からサイクルへ入る辺だけを数える。
  - 閉じていないサイクル、未登録の端点、手番の食い違い、重複する辺は拒否される。
  - 先後別の集計は手番ごとの局だけを数え、局数は 4 つの結果の和に一致する。局数が 0 の率は 0 となる。

## 完了条件の状態（#356）

| 完了条件                               | 状態                                   | 根拠または依存                                                           |
| ---------------------------------- | ------------------------------------ | ----------------------------------------------------------------- |
| side-conditional objective router  | 実装済み（純粋部分）                           | `select_objective`                                                |
| exact repetition rules integration | 既存の engine で実装済み                     | `adjudicate_repetition`。対局への接続は未実装（依存: 対局評価）                      |
| perpetual-check handling           | 一部実装済み                               | 判定は `adjudicate_repetition`。分類は `classify_cycle`                  |
| RepetitionState                    | 一部実装（履歴から出現回数・手数・連続王手の状態）          | `RepetitionState`、`build_repetition_state`。脱出辺・次の出現距離・サイクル署名は未実装（依存: 探索）     |
| RepetitionGraph                    | 純粋部分を実装済み（`RepetitionGraph` の辺・入口辺・脱出辺）。探索の局面グラフからの構築は未実装（依存: 探索）                    | —                                                                 |
| Draw Funnel                        | 値の計算のみ実装済み                           | `draw_funnel_value`。入力の推定は未実装（依存: 探索・学習）                          |
| CycleQuality                       | 分類とスコアを実装済み                          | `classify_cycle`、`cycle_quality_score`。P(draw) の推定は未実装（依存: 学習・探索） |
| repetition-aware search            | 未実装（依存: 探索）                          | —                                                                 |
| refusal model                      | 純粋部分を実装済み（`refusal_cost`、重み付き和）。成分の推定は未実装（依存: 探索・学習・対局評価）                  | —                                                                 |
| anti-sennichite exploiter          | 未実装（依存: 学習・対局評価）                     | —                                                                 |
| Gote draw/repetition heads         | 未実装（依存: 学習）                          | —                                                                 |
| strong Sente engine                | 未実装（依存: 探索・学習の基盤）                    | —                                                                 |
| Sente mainstream opening portfolio | 未実装（依存: 定跡・#349）                     | —                                                                 |
| #349 teacher/expert integration    | 未実装（依存: #349）                        | —                                                                 |
| time-control benchmark             | 未実装（依存: 対局評価）                        | —                                                                 |
| Sente/Gote split metrics           | 純粋部分を実装済み（`split_metrics`、先後別の集計）。対局の記録の取得は未実装（依存: 対局評価）                     | —                                                                 |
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

## 追加の純粋部品（v1.1）

探索に依存しない部品のうち、#356 の完了条件に対応するものを追加しました。いずれも局面や対局の中身を持たない純粋な型と関数です。

### RepetitionGraph（`repetition_graph.hpp`）

- 節点は呼び出し側が決める局面の鍵（`uint64_t`）と手番、辺は着手元・着手先・着手の識別子です。探索の局面グラフからの構築は、探索の実装後に行います。
- 閉じたサイクルは節点の並びで表し、節点数が 2 以上、重複がなく、各節点から次の節点（最後は先頭）へ辺がある場合だけ閉じているとみなします。
- 脱出辺（`escape_edges`）は、後手（keeper）以外の手番の節点から出る辺のうち、着手先がサイクルの外にあるものです。`CycleMetrics::opponent_can_escape` は、脱出辺が空かどうかから与えられます。
- 入口辺（`entry_edges`）は、サイクルの外からサイクル内の節点へ入る辺です。
- 既定値の理由: #356 は脱出辺の定義を示していないため、上の定義を採用しました。退けた案は次のとおりです。(a) 後手の着手からの逃げ道も数える案。目的関数の側で後手の千日手の価値を見るため、ここでは相手の脱出だけを数えることにしました。(b) 辺の情報から千日手を再計算する案。判定の正本 `adjudicate_repetition` と二重実装になるため退けました。

### 代償モデル（`refusal_model.hpp`）

- `refusal_cost` は、評価の損失・玉の安全度の損失・歩の弱体化・駒の譲歩・消費時間・複雑さの 6 成分の重み付き和です。
- 既定の重みは、すべて 1.0 としました（#356 の未確定値）。成分の単位が #356 に無いため、呼び出し側が単位を揃える前提です。退けた案は、成分を探索や学習から自動で推定する案です。探索も学習も無い段階では値が得られないため退けました。

### 先後別の集計（`sennichite_split_metrics.hpp`）

- `GameRecord` は、AI が指した手番と、AI の立場から見た結果（勝ち・負け・千日手・その他の引き分け）です。
- `split_metrics` は、先手（`sente`）と後手（`gote`）の集計を分けて返します。`sente.win_rate` が SenteWinRate、`gote.repetition_draw_rate` が GoteSennichiteRate に当たり、#356 の Primary KPI に従って別々に評価します。
- 局数が 0 の手番の率は 0 とします。退けた案は NaN を返す案です。集計を受け取る側で例外の扱いが増えるため退けました。

## 未実装（依存）

- 探索に依存するもの（RepetitionState の脱出辺・次の出現距離、RepetitionGraph、repetition-aware search、refusal model）は、探索の局面グラフと合法手生成の接続が必要です。
- 学習に依存するもの（Gote heads、P(draw) の推定、exploiter）は、学習基盤と対局評価が必要です。
- 対局評価に依存するもの（time-control benchmark、Split metrics、Pure/Reference、#16 と #323 の接続）は、対局評価と画面の接続が必要です。

## 仕様不足（#356）

#356 の本文だけでは決まらず、推測で実装しなかった項目です。実装前に仕様を決める必要があります。

- サイクル署名（`cycle_signature`）: 署名に含める情報（局面鍵の並び、手番、着手の列のどれか）が #356 に無い。
- 脱出辺の範囲: 相手の脱出だけを数えるか、後手の逃げ道も含めるかが #356 に無い。v1.1 では相手の脱出のみを採用した。
- 次の出現距離（`distance_to_next_occurrence`）: 将来の何手先まで見るかの探索の上限が #356 に無い。
- 代償の各成分の単位と重み: 評価・玉の安全度・歩・駒・時間・複雑さの単位と既定値が #356 に無い（既定 1.0 は仮）。
- 罰則（1.0）、重み（1.0 / 0.5）、閾値（0.5）: 数値の根拠が #356 に無い。実測後に設定化して決める。
- PRACTICAL の「明白な勝ち」の条件: 数値基準が #356 に無い。現状は `keep_forced_win` の二値のみ。
- Draw Funnel の入力（RepetitionReachability、CycleStability、OpponentReturnPressure など）の推定方法が #356 に無い。
- P(draw) と P(loss after escape) の推定方法（探索か学習か）が #356 に無い。
- 時間制御の比較の具体値（short、byoyomi、increment などの秒数）が #356 に無い。
- Gote の repetition head と draw-reachability head の入力・教師データの形式が #356 に無い。

## 未解決事項

- サイクル署名の定義（#356 に仕様が無い）。脱出辺は v1.1 で上の定義を仮に採用しました。
- 代償の各成分の単位と重み（既定 1.0、#356 の未確定値）。探索の値を入れて実測後に決めます。
- 重み 1.0 / 0.5、罰則 1.0、閾値 0.5 は #356 の未確定値です。実測後に設定化して決めます。
- PRACTICAL の「明白な勝ちとみなす条件」は #356 で数値が未定のため、`keep_forced_win` の二値だけを置いています。
