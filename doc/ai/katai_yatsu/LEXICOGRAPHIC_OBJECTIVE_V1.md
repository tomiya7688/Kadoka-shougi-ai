# かたいやつ用 辞書順目的関数（LexicographicObjective）v1

- 目的: 公式AI「かたいやつ」の選択を、「負けない > 勝つ > 相手に判断を要求する」の辞書順で行う純粋部分を定めます。
- 状態: 一部実装（純粋部分はテスト付きで CMake に登録済み）。探索・学習・Core・対局評価に依存する部分は未実装です。
- 最終確認日: 2026-12-24
- Issue: #379（親 #15、関連 #199 #200 #201 #299 #300）
- 親ページ: [Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

「かたいやつ」で最も重要なのは **負けないこと** です。そのうえで、負けにくさが同程度なら勝てる手を選び、勝敗期待も同程度なら相手へ難しい判断を要求する手を選びます。単一の加重和では、勝利の加点が危険手を復活させるおそれがあるため、上位の目的を閾値とゲートで守る **辞書順（lexicographic）** の選択を基本方式とします。

v1 では、依存せずに作れる純粋部分を実装しました。`choose_lexicographic` は、合法手ごとの `loss_risk`・`win_value`・`opponent_pressure`・`uncertainty`（すべて `[0, 1]`）から、決定的に1手を選びます。負けにくさの段には既存の `bad_move::select_safe_move`（[悪手評価 v1](BAD_MOVE_EVALUATOR_V1.md)）を再利用します。`win_value` と `opponent_pressure` の算出は、後続の探索・学習の成果を呼び出し側が与えます。

## 優先順位

```text
Priority 1: Loss avoidance / catastrophic safety
Priority 2: Win conversion
Priority 3: Opponent decision pressure / mistake opportunity
Priority 4: secondary positional utility
```

## なぜ単純加重和にしないか

`-100 * loss_risk + 10 * win_prob + pressure` のような方式では、勝利の加点が積み重なって危険手が復活するおそれがあります。「勝てそうだから少し危険な手を選ぶ」が第一目的を壊さないように、上位の目的を閾値・ゲートとして満たした候補だけを次の段へ送ります。

## 選択の流れ

```text
legal moves
  ↓
catastrophic / loss-risk gate（安全閾値未満）
  ↓
最も負けにくい候補集合（同等の幅の内）
  ↓
win-conversion comparison（同等の幅の内で勝ちへの度合いが最大）
  ↓
同程度なら opponent-pressure comparison（判断要求が最大）
  ↓
同点は入力順で先の手（secondary tie break の代わり）
```

全候補が安全閾値以上なら、後段を通さず least-bad（負けにくさが最小の手）を返します。投了はしません。

## 同等の判定（epsilon と不確かさ）

「同程度」は次で定義します。

```text
同等の幅 = epsilon + uncertainty_weight * (候補の不確かさ + 基準の不確かさ)
|値 - 基準の値| <= 同等の幅  なら同等
```

- `epsilon` の既定値は 0.05 です。badness の 0.1 刻みに合わせた桁ですが、仕様は #379 で未確定のため、実測で校正します。
- `uncertainty_weight` の既定値は 1.0 です。不確かさを幅へ1対1で加えます（#379、仕様未確定のため実測で校正します）。
- 安全閾値 `unsafe_threshold` の既定値 0.5 は、[悪手評価 v1](BAD_MOVE_EVALUATOR_V1.md) の既定に合わせます（#15）。閾値ちょうどの手は危険として扱います。
- 同等の判定は、各段の基準の候補との差で行います。基準は、負けにくさは最小の手、勝ちは段1の集合で最大の手です。

## 既定値の理由と退けた案（#379 仕様未確定のため）

仕様が確定していない数値は、次の既定値で進めます。実測の後に変更してよい値です。

| 項目 | 既定値 | 理由 | 退けた案 |
| --- | --- | --- | --- |
| `epsilon` | 0.05 | badness の 0.1 刻みの半分にあたり、1刻みの差は同等とみなさない | 0（完全一致のみ同等とすると、ノイズで段が潰れ判断要求の段が働かない）、0.1 以上（危険の差が同等に入り負けにくさの段が緩む） |
| `uncertainty_weight` | 1.0 | 不確かさを幅へ1対1で加えると、解釈が単純で校正しやすい | 0（不確かさを無視すると、信頼度の低い評価が勝ちの段で有利になる）、2 以上（同等の集合が過大になる） |
| `unsafe_threshold` | 0.5 | [悪手評価 v1](BAD_MOVE_EVALUATOR_V1.md) と #15 の既定に合わせ、設計の一貫性を保つ | 0.3 など厳しい閾値（安全手が無くなり least-bad が多発する） |
| 段1の信頼度 | 1.0 固定 | 不確かさは同等の幅で扱うため、信頼度の閾値で二重に除外しない | `min_confidence` による除外（不確かさを二重に扱い、信頼度の低い安全手を失う） |
| 同点の決定 | 入力順で先の手 | 乱数を使わず、同じ入力で同じ結果になる決定性を守る | 乱数による同点破り（決定性に反する）、手の値による辞書順（局面依存の偏りが入る） |

## 実装済みの範囲

| 完了条件（Issue #379）                        | 状態   | 内容                                                                                        |
| --------------------------------------- | ---- | ----------------------------------------------------------------------------------------- |
| LexicographicObjective I/F              | 実装済み | `ObjectiveCandidate`、`LexicographicConfig`、`LexicographicDecision`、`choose_lexicographic` |
| loss-risk first gate                    | 実装済み | `bad_move::select_safe_move` を再利用し、安全閾値未満の手だけを段1へ送る                                       |
| win-conversion second stage             | 実装済み | 段1の集合で `win_value` が最大の基準と同等な候補を残す                                                        |
| opponent-pressure third stage           | 実装済み | 段2の集合で `opponent_pressure` が最大の手を選ぶ。同点は入力順                                                |
| epsilon / uncertainty-aware equivalence | 実装済み | `is_equivalent`。既定値は #379 で校正前の値                                                          |
| weighted sum だけでは上位目的を破れないことのテスト        | 実装済み | `test_lexicographic_beats_weighted_sum`。同じ値の重み付き和では危険手が選ばれ、辞書順では安全手が選ばれることを確かめる           |
| 全候補危険時は least-bad へ接続                   | 実装済み | least-bad の手を返し、後段の段は通さない（`least_bad` を true にする）                                         |
| deterministic tests                     | 実装済み | 同じ入力の反復、入力順の同点、不正入力の拒否を確かめる                                                               |
| canonical doc                           | 実装済み | 本書                                                                                        |

## 未実装（依存先つき）

純粋部分の入力値を作る処理は、次の依存を満たした後に実装します。値は呼び出し側から [0, 1] で与えます。

### 負けにくさ（Priority 1）の候補指標

- collapse probability、forced-loss entry、mate risk、king-safety collapse: **未実装（依存: 探索と崩壊検出。#200 系）**。
- worst-case / CVaR utility: **未実装（依存: [RiskSearchStrategy v1](../../training/RISK_SEARCH_STRATEGY_V1.md) の応手集約を符号反転と正規化して接続する adapter）**。
- catastrophic badness、uncertainty-adjusted risk: 悪手評価の `badness` と `confidence` で代替できる部分のみ既に接続可能です。`badness` の算出は学習 Evaluator の後続 Issue に依存します。
- 駒損による badness は [悪手評価 v1](BAD_MOVE_EVALUATOR_V1.md) の参照評価器が出します。

### 勝ち（Priority 2）

- forced win、mate / forced conversion: **未実装（依存: 探索。詰み・強制勝ちの検出）**。
- stable material advantage、winning probability、advantage retention: **未実装（依存: 評価値の校正と対局評価）**。
- 勝勢でも逃げ続けないための規則（明確な安全勝ちを拒否しない）: **未実装（依存: 対局評価による passivity 判定）**。

### 相手への判断要求（Priority 3）

- good reply が限定される度合い、相手の応手間の quality gap、only-move / narrow-safe-reply の構造、tactical / strategic decision complexity、opponent model disagreement、mistake sensitivity: **未実装（依存: 探索による応手分布と、相手モデルの評価）**。
- 単に合法手数が多いことを難しさとしない方針は、判定の定義として守ります（分岐数を直接 `opponent_pressure` に使わない）。
- 関連: 未確定のまま残す判断は #298 の punishability、#300 の uncertainty_abstention、#291 の pareto_selection に依存します。いずれもコードには未実装です。

### 二次の目的（Priority 4）

- secondary positional utility: **未実装（依存: 局面評価）**。v1 は入力順の同点処理で代替します。

## 長期戦の扱い

長引くこと自体には罰を与えません。互角・劣勢で、自分の危険を増やさずに相手へ判断を要求し続けられるなら、長期戦は正当な戦略です。一方で、明確な安全勝ちがあるのに勝利を拒否して長引かせる場合は passivity として扱います。passivity の判定は対局評価の依存先で実装します（上の未実装を参照）。

## 決定性

同じ局面、同じモデル、同じ設定、同じ予算なら、同じ候補集合と同じ選択になります。v1 は候補の順序を同点の決定に使い、乱数を使いません。

## AIの存在目的と採用条件（#428）

- 到達目標: 負けない、勝つ、判断を要求するの順を守ります。
- 非目標: 勝率優先への逆転。
- 採用条件: 同一条件の未学習評価で固有目的が改善し、既存制約を満たすことです。勝率だけで設計変更を正当化しません。非学習型には学習を強制しません。
- 過去のユーザー発言との照合: 「とにかく負けないことが一番大事。ただし勝てる時には勝つ。指し続ければ強い AI でもミスをするため、その機会を逃さない」を設計上の優先事項とします。評価指標候補は、ユーザーが確定した仕様ではありません。

## 仕様不足（#379）

Issue #379 の本文だけでは次が確定しません。推測で固定せず、既定値（上の表）か未実装として扱います。

- `epsilon` と `uncertainty_weight` の値と、不確かさの合成方法（現在は加算の1対1）。実測で校正するまで暫定です。
- 安全閾値（`unsafe_threshold`）の値。悪手評価 v1 の既定 0.5 を流用しています（#15）。
- 「明確な安全勝ち」の判定基準と、勝利を拒否して長引かせる passivity の閾値（対局評価に依存）。
- 相手への判断要求（`opponent_pressure`）の算出式。合法手数を直接使わない方針のみ確定しています。
- 段の順序の間に、重み付き和の要素（secondary utility）をどう混ぜるか。v1 は入力順の同点処理です。
- 不確かさを段1の信頼度除外に使うか（v1 は同等の幅で扱い、除外には使いません）。

## 非対象

- 探索本体、学習、Core の局面評価、対局評価への接続
- USI 統合と Full Engine への組み込み
- 上記の未実装の値の算出（依存先の Issue で扱う）

## テスト

`tests/lexicographic_objective_test.cpp`（CTest 名 `lexicographic_objective_test`）で次を検証します。

- 辞書順が、同じ値の重み付き和と異なる手を選ぶ（安全手を優先する）。
- 同等の幅の内の候補だけが勝ちの段へ進み、幅の外の候補は負けにくさの段で除外される。
- 同等の幅の境界（ちょうどは同等、超えると非同等）と、不確かさによる幅の拡大。
- 判断要求の段と、全値が同じ時の入力順の同点処理。
- 全候補が閾値以上なら least-bad を返し、閾値ちょうども危険とする。
- 空候補は `nullopt`。NaN・範囲外・不確かさの負の値・着手の重複・不正な設定は `std::invalid_argument` で拒否する。
- 同じ入力を2回評価して同じ結果になる。

## 関連

- [Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)
- [RiskSearchStrategy v1](../../training/RISK_SEARCH_STRATEGY_V1.md)
