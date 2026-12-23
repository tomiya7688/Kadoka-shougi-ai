# Rectified Nash による戦略的ニッチの生成（v1）

## 要約

- 目的: 利得行列（総当たりの対局結果）から、戦略どうしの循環（非推移性）を検出し、Rectified Nash の考え方で「ニッチ」（ある戦略を負かす相手の分布）を作り、ニッチごとの champion を殿堂（Hall of Fame）へ入れる純粋計算の部品を定めます。Issue #240 の純粋部分です。
- 状態: 一部実装（純粋計算の核と循環検出、テストを CMake に登録済み）。学習本体・Core・対局評価に依存する部分は「完了条件の状態」の表に未実装として残します。
- 最終確認日: 2026-12-23
- 親ページ: [設計書の目次](../README.md)
- 関連: #205（親）、#239（Nash Averaging。Nash の求め方が重なるため、実装時に統合を検討する）、#240（本件）

> **この文書は日本語正本（canonical document）です。**

## 範囲

- 対象（実装済み）:
  - 利得行列の検査（正方・有限・[-1, 1]・反対称）。
  - 対称ゼロ和ゲームの最適混合戦略（Nash）の計算。線形計画を単体法（Bland 則）で解き、exploitability を返す。
  - 循環の検出。利得が margin を超える向きの有向グラフの強連結成分（2 体以上）を循環として報告する。
  - Rectified ニッチの分布（対象を負かす population 戦略の Nash 重み）の作成。対象を負かす者が無ければ作らない。
  - ニッチに対する champion の選択（期待利得が最大の候補。同点は index が小さい方）。
  - 殿堂への重複のない追加。
- 未実装（依存先を併記）:
  - ニッチごとの best response の学習: 依存 学習本体（TRAINER_V1 系・学習レシピ）と Core の対局評価。
  - 利得行列を実際の対局結果から作る処理: 依存 AI リーグの対局結果（LEAGUE_MATCH_SCHEDULER_V1 と LEAGUE_RATING_STORE_V1 の出力）。
  - 戦略循環の測定（Shougi / Chess / Othello）: 依存 上の対局結果の収集と、対局評価の実行。
  - PSRO 風の反復（population へ champion を入れ、次のニッチを作る一連の流れ）: 依存 上の学習と対局評価。
  - Hall of Fame を永続化する保存形式と、名簿（FIRST_LEAGUE_ROSTER）への登録。

## 定義

利得 A[i][j] は戦略 i の戦略 j に対する期待利得で、[-1, 1] の反対称行列とします（勝率 w から 2w - 1 で作る）。

```
最適混合戦略  s  : 対称ゼロ和ゲームの均衡（値 0）。(A s)_i <= 0 がすべての i
exploitability = max(0, max_i (A s)_i)                          （0 に近いほど均衡）
循環          : 利得 > margin の辺で作る有向グラフの強連結成分のうち、2 体以上のもの
rectified 重み: w_j = s_j * max(0, A[j][t])  を合計 1 に正規化   （t を負かす者の Nash 重み）
champion      : argmax_c sum_j w_j * C[c][j]                    （C は候補 x population の利得）
殿堂          : 既存の殿堂に無い champion を末尾へ追加
```

rectified 重みは、Balduzzi ら（2019）の Rectified Nash の考え方（対象に勝つ相手だけを、Nash 重みを付けて使う）を、本文の要求「ニッチごとに best response 候補を育成する」に合わせて単純化したものです。

## 数値の定め方

Issue #240 は数値を指定していないため、次のとおり定めました。

| 値            | 既定値           | 根拠                                                      |
| ------------ | ------------- | ------------------------------------------------------- |
| 反対称性・範囲の許容誤差 | 1e-12         | 既存の rating_store（tools/ai_league）の相対誤差と同じ桁（Issue #240）  |
| 単体法の係数の判定    | 1e-12         | 同上（Issue #240）                                          |
| 確率の合計の許容誤差   | 1e-9          | 単精度の丸めを避ける余裕。合計は既定で正規化するため、実際の誤差は 1e-15 程度（Issue #240）  |
| 循環の margin   | 0.0（呼び出し側が指定） | 本文に値が無い。0 は「わずかでも勝つ」を意味する。実測の雑音を見て呼び出し側で上げる（Issue #240） |
| 単体法の枢軸の上限    | 1000000       | Bland 則は有限回で止まるため、超えたら不具合として扱う安全上限（Issue #240）          |

## 構成

| 部品        | 場所                                                                      | 役割                                                |
| --------- | ----------------------------------------------------------------------- | ------------------------------------------------- |
| 利得行列・結果の型 | `tools/rectified_niche/include/kadoka/niche/rectified_niche.hpp`        | PayoffMatrix、NashResult、CycleReport、NicheChampion |
| 計算の本体     | `tools/rectified_niche/src/rectified_niche.cpp`                         | 検査、Nash、循環、rectified 重み、champion、殿堂               |
| テスト       | `tests/rectified_niche_test.cpp`                                        | 3すくみ・推移的・非対称の Nash、循環、不正入力、重み、champion、殿堂         |
| CMake 登録  | `CMakeLists.txt`（`kadoka_shogi_rectified_niche`、`rectified_niche_test`） | 純粋計算のライブラリとテスト（標準ライブラリのみに依存）                      |

## 完了条件の状態

| 完了条件（Issue #240）                                      | 状態  | 根拠・後続                                              |
| ----------------------------------------------------- | --- | -------------------------------------------------- |
| payoff matrix から cyclic / non-transitive 構造を検出する      | 達成  | `detect_cycles`。テストは循環ありと推移的の両方を確認                 |
| niche ごとに best response 候補を育成し、niche champion を殿堂へ入れる | 部分  | ニッチと champion の選択、殿堂への追加は実装済み。育成（学習）は未実装（依存: 学習本体） |
| Shougi / Chess / Othello で戦略循環の程度を測る                  | 未達  | 依存: 対局結果の収集と対局評価                                   |

## 検証

- `rectified_niche_test`（38 件の検査）を CTest に登録し、通過を確認しました。
- 3すくみ・推移的な利得・非対称な利得で Nash の性質（確率の合計、非負、exploitability の小ささ）を確認します。
- 不正入力（空・非正方・非反対称・範囲外・NaN・対角が非 0）は `std::invalid_argument` で拒否します。
