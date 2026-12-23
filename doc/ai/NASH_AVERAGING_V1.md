# Nash Averaging v1

- 目的: Elo/Glicko の rating だけに頼らず、個体同士の勝率行列（payoff matrix）から Nash weight・matchup vector・population contribution を求める方式を定めます（Issue #239）。
- 状態: 一部実装（純粋計算のみ。対局結果の集計、保存形式、学習・評価への接続は未実装）
- 最終確認日: 2026-12-23

## 要約

Nash averaging は、個体同士の対局から作った勝率行列を対称ゼロ和ゲームとみなし、その Nash 均衡の混合戦略で個体の重要度を測ります。循環する相性（A が B に勝ち、B が C に勝ち、C が A に勝つ）がある場合、個体の Elo が低くても、強い相手に勝つ個体は population として重要になります。v1 は、個体 rating と勝率行列から次の4つの値を別々に返す純粋計算を提供します。rating は入力をそのまま保持し、計算しません。

## 入力

- `individual_rating`: 個体ごとの rating（Elo/Glicko など、入力と同じ順序）。
- `win_rate`: n×n の勝率行列。`win_rate[i][j]` は個体 i が個体 j に勝った割合です。引き分けは 0.5 として数えます。

入力の条件は次のとおりです。

- 個体数 n は 2 以上です。
- 行列は正方で、値は [0, 1] の有限値です。
- 自己対局は `win_rate[i][i] = 0.5` です。
- 任意の i, j について `win_rate[i][j] + win_rate[j][i] = 1` です（許容誤差 1e-9。#239）。
- 全ての対について対局が存在することを呼び出し側が保証します。欠けた対は拒否します。

違反した入力は `std::invalid_argument` で拒否します。

## 計算

1. 中心化済みの利得 `A[i][j] = (win_rate[i][j] - win_rate[j][i]) / 2` を作ります。A は反対称で、|A| \<= 0.5 です。
2. Nash weight `x` を求めます。対称ゼロ和ゲームの均衡は、`B = A + 1`（正の行列）に対する `max Σy s.t. By <= 1, y >= 0` の解 `y` を `x = y / Σy` と正規化して得ます。単体法は Bland 則で枢軸を選び、循環を防ぎます。値 `1 / Σy - 1` が 0 から 1e-7 を超えてずれた場合は数値的な失敗として例外にします（許容 1e-7 は #239）。
3. matchup vector は A の各行です。`matchup_vector[i][j]` は個体 i が個体 j に対して得る中心化済みの得点を表します。
4. population contribution は、全体の Nash 混合戦略が全個体に対して受ける最大得点 `E(S)` を使い、個体 i を除いたときの増加量 `E(全体 \ {i}) - E(全体)` とします。`E(S)` は、S の Nash 混合戦略 `x^S` に対して全個体 k が得る `Σ_{j∈S} x^S_j A[k][j]` の最大値です。Nash weight が 0 の個体は、残りの混合戦略を変えないため contribution も 0 になります。

## 4つの値の保存

結果は `NashAveragingResult` の4つのフィールドに分けて保持します。`individual_rating`、`matchup_vector`、`nash_weight`、`population_contribution` は互いに混ぜず、個体の添字は入力の順序と対応します。個体の ID との対応付けは呼び出し側が行います。

## 数値の根拠

Issue #239 の本文に数値の指定はありません。既存の類似実装（`grep -ril` で Nash・payoff の実装を探した結果、該当なし）は見つかりませんでした。そのため、次の値は既存の数値計算の慣例（1e-9 前後の許容誤差、1e-12 前後の枢軸判定）に合わせ、各値の定義箇所に Issue 番号を書きました。

| 値           | 既定値     | 用途                      |
| ----------- | ------- | ----------------------- |
| 対称性・範囲の許容誤差 | 1e-9    | 入力の表記誤差の吸収（#239）        |
| 枢軸判定の許容誤差   | 1e-12   | 単体法の枢軸判定（#239）          |
| 最大枢軸回数      | 1000000 | 単体法の暴走防止（#239）          |
| 値の検査の許容誤差   | 1e-7    | Nash 値 0 からのずれの検査（#239） |

## 検証

`tests/kadoka_nash_averaging_test.cpp`（CTest 名 `kadoka_nash_averaging_test`）で次を確認します。

- 3すくみの Nash weight は 1/3 ずつ、population contribution は 0.5 ずつになります。
- 全員に負ける個体の Nash weight と contribution は 0 になります。
- 非自明な5個体の勝率行列で、Nash 条件（どの個体にも負け越さない）と総和 1 が成り立ちます。
- individual rating は入力のまま保持され、4つの値は個体数と同じ大きさです。
- 不正な入力（個体数不足、大きさ不一致、対称性違反、自己対局の勝率違反、範囲外）は拒否されます。

## 未実装（依存）

- 対局結果から勝率行列を集計する処理（依存: 対局結果 Store `MATCH_RESULT_STORE_V1`、リーグ対局の実行結果）。
- 4つの値の保存形式と読み込み（依存: 保存形式の設計。rating store の保存形式との整合を含む）。
- 学習本体・Core・対局評価への接続、Nash averaging を用いた選択や昇格の判断（依存: 学習本体、Core、対局評価）。

## 関連

- [AIリーグRating Store v1](LEAGUE_RATING_STORE_V1.md)（個体の Elo/Glicko 相当の rating）
- [AIリーグ対局 Scheduler v1](LEAGUE_MATCH_SCHEDULER_V1.md)（対局の組み方）
