# 一揆千日（先後非対称の公式AI）v1

- 目的: 先手は勝ち、後手は千日手到達を主目的にする目的の切替、千日手の判定、後手の効用、サイクルの分類、固定条件の着手決定を定めます。
- 状態: v1 実装中（目的切替・効用・サイクル分類・Core 接続の着手決定の第1単位。完了条件の残りは後続単位）
- 最終確認日: 2026-12-23
- 承認: 未承認（主担当の判断待ち）
- 関連: [Issue #356](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/356)（親 #205）、[千日手の裁定](../specifications/REPETITION_ADJUDICATION.md)、[探索要求 Search Request v1](../specifications/SEARCH_REQUEST_V1.md)、[鳴（Promotion 特化の公式AI）v1](MEI_PROMOTION_V1.md)

## 要約

一揆千日は、先手なら勝ちに行き、後手なら千日手による引き分けを主目的にする公式AIです。目的は先後で完全に分けます。先手は千日手に加点しません。

この文書は、目的の切替（router）、Core の千日手判定の取り込み、後手の効用（千日手の重みを勝ちより大きくする Strict と、勝ちが明白なら勝ちを選ぶ Practical）、千日手サイクルの5分類、固定条件の着手決定を定めます。

純粋な目的の式は `tools/ikki_sennichite/src/ikki_policy.cpp`（stdlib のみ）にあり、千日手の判定と履歴の扱いは `ikki_core.cpp`（Core へ依存）にあります。数値（重み・閾値）は仮の値で、Issue #356 の番号を付けています。学習による推定は後続です。

## 範囲と対象外

- 対象: 先後の目的の切替、千日手の判定（Core の `adjudicate_repetition` のみを使う）、連続王手の反則の罰、後手の効用、先手の効用、サイクルの5分類とサイクルの質の値、固定条件の着手決定。
- 対象外: RepetitionState・RepetitionGraph・Draw Funnel の探索、refusal model、anti-sennichite exploiter、Gote の学習 head、Sente の強い探索（#305）と定跡の入口（#349）、時間制御の比較、Registry 登録、対局ループへの接続、GUI（#323）、#16 の stress test。これらは「完了条件と後続単位」の表に理由つきで残します。

## 構成

| 区分             | 場所                                                                                  | 依存                  |
| -------------- | ----------------------------------------------------------------------------------- | ------------------- |
| 純粋な目的・効用・分類・選択 | `tools/ikki_sennichite/include/kadoka/ikki/ikki_policy.hpp` と `src/ikki_policy.cpp` | 標準ライブラリ             |
| Core 接続と着手決定   | `tools/ikki_sennichite/include/kadoka/ikki/ikki_core.hpp` と `src/ikki_core.cpp`     | `kadoka_shogi_core` |
| 検査             | `tests/ikki_sennichite_test.cpp`（CTest `ikki_sennichite_test`）                      | `kadoka_shogi_ikki` |

CMake のライブラリ名は `kadoka_shogi_ikki` です。

## 先後の目的（router）

先後は対局開始時に決め、途中では変えません。`objective_for_side` は先手（Black）に `WinSeeking` を、後手（White）に `RepetitionSeeking` を返します。

- 先手（WinSeeking）の効用は `P(win) - P(loss)` です。千日手は 0 とし、加点しません（#356 14 節）。連続王手で先手が負ける場合は -1 とします。
- 後手（RepetitionSeeking）の効用は次の式です。

```
GoteUtility = w_draw * P(draw) + w_win * P(win) - w_loss * P(loss) - 反則の罰
```

## 千日手の判定（Core に従う）

千日手は `adjudicate_repetition` の結果だけで判定します（単一の正）。同一局面は盤面・両者の持ち駒・手番で決まります。判定の結果は手番側の視点に変えます（`RepetitionOutcome`）。

| Core の結果     | 手番側の視点         | 後手の効用                   |
| ------------ | -------------- | ----------------------- |
| None         | None           | 評価器の P(win)・P(loss) を使う |
| Draw         | Draw           | `w_draw`（千日手）           |
| 連続王手で相手が負ける  | MoverWins      | `w_win`                 |
| 連続王手で手番側が負ける | MoverLoses（反則） | `-(w_loss + 反則の罰)`      |

連続王手の千日手は、通常の引き分けとして扱いません。手番側が連続王手をかけていた場合は MoverLoses になり、罰を受けます。

## 確率の扱い

- P(draw) は、履歴による決定的な 0 か 1 だけを使います。確率の推定（学習）は後続です（#356）。
- P(win)・P(loss) は呼び出し側の評価器が返します。非千日手の局面だけで使います。
- 評価器は、手番側の視点の値を返します。値は 0 以上 1 以下でなければなりません。

## 先後の千日手の扱い（Strict と Practical）

- Strict（既定の寄り）: `w_draw > w_win` を要求します。千日手は勝ちより優先します。強制勝ちが明白でも千日手を選びます（#356 1 節の STRICT）。
- Practical: 勝ちの確率が `practical_win_threshold` 以上の手、または連続王手の相手負けの手を先に選びます。それ以外は効用で選びます（#356 10 節）。
- 先手では mode を使いません。

同点は、合法手の生成順で先に並んだ候補を選びます。乱数は使いません。

## サイクルの分類

`classify_cycle` は次の順で5種に分けます（#356 8 節）。

1. 連続王手の反則を含む: `IllegalPerpetualCheck`
1. 脱出後に負ける確率が `losing_cycle_threshold` 以上: `LosingCycle`
1. 千日手の確率が `forced_draw_threshold` 以上: `Forced`
1. 千日手の確率が `stable_draw_threshold` 以上: `Stable`
1. それ以外: `Fragile`

サイクルの質の値は `P(draw) - P(loss after escape) - 反則の罰` です。

## 仮の値（#356）

すべての数値は仮の値で、`IkkiConfig` のフィールドにあります。リーグ結果による自動調整の入口は `IkkiConfig` の差し替えです。学習器はまだありません。

| 名前                        | 既定値  | 意味                                        |
| ------------------------- | ---- | ----------------------------------------- |
| `w_draw`                  | 1.0  | 千日手の重み（#356）                              |
| `w_win`                   | 0.8  | 勝ちの重み。Strict では `w_draw` より小さい必要がある（#356） |
| `w_loss`                  | 1.0  | 負けの重み（#356）                               |
| `perpetual_penalty`       | 10.0 | 連続王手の反則の罰（#356）                           |
| `practical_win_threshold` | 0.6  | Practical で勝ちを優先する確率（#356）                |
| `forced_draw_threshold`   | 0.9  | Forced の千日手の確率（#356）                      |
| `stable_draw_threshold`   | 0.6  | Stable の千日手の確率（#356）                      |
| `losing_cycle_threshold`  | 0.5  | LosingCycle の脱出後の負けの確率（#356）              |

## 着手決定（`decide_fixed`）

入力は、対局の全履歴（初期局面から最後の局面まで）、版、千日手の扱い、設定、評価器です。最後の局面で着手を1つ決めます。

1. 履歴と評価器を検査する。
1. 最後の局面が終局なら `Terminal` で止める。
1. 合法手を生成し、各手の子局面を履歴に足して千日手を判定する。
1. 千日手でない手だけ評価器を呼ぶ。
1. 手番の先後から目的を決め、候補の効用で1つ選ぶ。

取消・予算・trace の集計は後続です。trace は各候補の千日手の状態と効用を残します。

## 完了条件と後続単位

| 完了条件（#356）                         | 状態  | 備考                                                        |
| ---------------------------------- | --- | --------------------------------------------------------- |
| side-conditional objective router  | 部分  | 先後から目的を決める関数は実装。対局開始時の固定は対局ループへの接続（後続）                    |
| exact repetition rules integration | 部分  | Core の `adjudicate_repetition` を単一の正として使う。対局の全履歴は呼び出し側が渡す |
| perpetual-check handling           | 部分  | 反則の罰と分類を実装。Core 上の多手の連続王手の fixture は後続                    |
| RepetitionState                    | 未実装 | 後続                                                        |
| RepetitionGraph                    | 未実装 | 後続                                                        |
| Draw Funnel                        | 未実装 | 後続                                                        |
| CycleQuality                       | 部分  | 5分類と質の値を実装。確率の推定は後続                                       |
| repetition-aware search            | 未実装 | 1手の千日手判定のみ。探索への統合は後続（#217）                                |
| refusal model                      | 未実装 | 後続                                                        |
| anti-sennichite exploiter          | 未実装 | 後続                                                        |
| Gote draw/repetition heads         | 未実装 | 学習は後続                                                     |
| strong Sente engine                | 未実装 | #305                                                      |
| Sente mainstream opening portfolio | 未実装 | #349                                                      |
| #349 teacher/expert integration    | 未実装 | #349                                                      |
| time-control benchmark             | 未実装 | 後続                                                        |
| Sente/Gote split metrics           | 未実装 | trace のみ。集計は後続（#323）                                      |
| Pure/Reference                     | 未実装 | 後続                                                        |
| #323 visualization                 | 未実装 | #323                                                      |
| #16 stress-test integration        | 未実装 | #16                                                       |

## 検証

`ikki_sennichite_test` で次を確かめます。

- 先後の目的の切替。
- 先手は千日手に加点しないこと。
- 後手の Strict は、勝ちが明白でも千日手を選ぶこと。
- 後手の Practical は、勝ちが明白なら勝ちを選び、そうでなければ千日手を選ぶこと。
- 連続王手の反則は罰を受け、選ばれないこと。
- 空の候補と同点の扱い。
- 設定の範囲外と、Strict で `w_draw <= w_win` の拒否。
- サイクルの5分類と質の値。
- Core の千日手判定を使い、12手の往復で後手が4回目の出現（千日手）を選ぶこと。Practical では勝ちを選ぶこと。

## 未解決の事項

- 対局の履歴を、対局ループから渡す経路（#217 と対局ループの接続）。
- 仮の値の調整（リーグ結果による自動調整）と、その学習器。
- 先手の強い探索（#305）と定跡（#349）との接続。
- 承認は未承認（主担当の判断待ち）です。
