# 特急レモン号 v1（Issue #343）

- 状態: v1 実装（部分。未完了の項目は後述）
- 最終確認日: 2026-12-25
- 関連: [競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)、[αβ探索 v1](tree/ALPHA_BETA_SEARCH_V1.md)、[公式モデル昇格ゲート](../specifications/CHAMPION_GATE.md)、[Issue カタログ（356〜302）](../ai_catalog/ISSUES_356-302.md)

## 目的と範囲

特急レモン号は、勝率を第一目的に保ったまま、勝てる手の中で勝利までの残り手数が短い手を選ぶ公式AIです。対象は Core（合法手・終局・千日手）の上の Engine、Registry 登録、昇格判定の部品です。対局ハーネス（league の実行）、#323 の画面、#16 の Merry Slime との接続は含みません。

## 選択の規則（辞書式）

1. 各根手の勝率 `p_win` を求めます。
2. 許容帯 `C = { a | p_win(a) >= max p_win - epsilon_win }` を作ります。`epsilon_win` の既定は 0 です（暫定 #343）。
3. 最大勝率が `win_confidence_floor`（既定 0.6、暫定 #343）以上なら、帯を下限でも絞り、その中で残り手数の期待値が最小の手を選びます。同点は勝率の差、強制度、経路の不安定さ、seed から作る順で決めます。
4. 最大勝率が下限未満なら速さを見ず、勝率と駒得だけで選びます（負けや互角で速度報酬を与えないため）。

`SafeExpress` は下限を `safe_win_floor`（既定 0.9、暫定 #343）、許容差を 0 にした版です。`NoSpeedControl` は速度を見ません。

## 候補ごとの推定

| 項目      | 求め方                                                      | 状態     |
| ------- | -------------------------------------------------------- | ------ |
| 盤上の終局   | Core の `adjudicate_terminal_position` で詰み・合法手ゼロを判定する     | 実装     |
| 千日手     | 履歴つき探索で Core の `adjudicate_repetition` を使う               | 実装     |
| 詰み探索    | 攻め手数の上限（既定 3、暫定 #343）まで、全応手に対する詰みを予算付きで探す                | 実装     |
| 勝率      | 詰みが確定すれば 1。そうでなければ minimax の評価値を sigmoid で写す（尺度は暫定 #343） | 実装（近似） |
| 残り手数の分布 | 詰みが確定すれば確定手数。そうでなければ長い尾を持つ推定                             | 実装（近似） |
| 強制度     | `1 / (1 + 相手の合法手数)`。王手に自動で高い値は与えない                       | 実装（近似） |
| 相手の粘り   | `log2(1 + 相手の合法手数)`                                      | 実装（近似） |
| 経路の不安定さ | minimax の値と静的評価の差（ポーン単位）                                 | 実装（近似） |
| 計算量     | 根手1つの評価に使ったノード数（minimax と詰み探索の合計）。`info` の `compute_nodes` に出す | 実装 |

## 終局の区別

`TerminalKind` で、盤上の詰み（`BoardCheckmate`、`BoardNoLegalMoves`）、千日手（`RepetitionDraw`、`PerpetualCheckLoss`）、投了（`Resignation`）を分けます。投了は棋譜の終了であり、詰みの手数として扱いません。探索は投了を返しません。

## 反事実の速さラベル

`relabel_counterfactual` は、同じ局面の別手の結果から `FastestSafe`（最短の安全な勝ち）、`SlowWin`（より短い安全な勝ちがある）、`NotWinning`（勝率が下限未満）を付けます。罠（下限未満で最短の手）が存在する時は `trap_shorter_exists` を立てます。

## 昇格判定

`evaluate_promotion_gate` は、勝率（勝ち＋引き分けの半分）の低下が許容内か、大敗率が上限以内か、勝ち手数の中央値と 90 パーセンタイルが基準より短いかを判定します。閾値は暫定です（許容低下 0.02、大敗率上限 0.05、最少対局数 100。いずれも #343）。

## 個体と Registry

| 選択方式           | Registry ID                   |
| -------------- | ----------------------------- |
| Express        | `express_lemon_v1`            |
| SafeExpress    | `express_lemon_safe_v1`       |
| NoSpeedControl | `express_lemon_no_speed_v1`   |
| 参照: 勝率と手数の線形和  | `pure_win_distance_value_v1`  |
| 参照: 許容帯の中で手数だけ | `pure_lexicographic_speed_v1` |
| 参照: 勝率と強制度     | `pure_forcingness_v1`         |
| 参照: 勝率と相手の粘り   | `pure_survival_horizon_v1`    |

設定の値は `search_config_hash` に入り、変えると個体 ID も変わります。

## 完了条件の状態（Issue #343）

- 実装済み（単体試験あり）: Lexicographic objective、Outcome と WinDistance の頭、分布、Fastest Safe（詰みの優先）、Opponent Survival（近似）、Forcingness（近似）、mate solver（Core のみ、#190 の再利用はしない）、終局の区別、昇格判定の関数、Pure/Reference の4方式（Registry 登録）。
- 部分: Victory Route Planner（`CandidateTrace` と辞書式の選択、`compute_nodes` まで。`route_stability` は仕様不足のため未実装）、counterfactual speed relabel（ラベルの関数のみ。実局面の再解析と教師データの生成は未実施）、anti-speed adversarial dataset（合成の罠表のみ。実局面の罠データは未作成）。
- 未実装: WallClockWinHead（ゲームの時計は Core の外のため）、#323 の speed dashboard（画面が無い）、#16 conversion Expert integration（Merry Slime の実装がリポジトリに無い）、league 対局ハーネス（`run_*_league` 相当）。

## 検証

- 単体試験: `kadoka_express_lemon_test`（`tests/express_lemon_test.cpp`）。1手詰め、終局の区別、辞書式の選択、罠の表、予算切れの合法 fallback、履歴つき探索、固定条件の対局の再現、Registry、昇格判定、反事実ラベル。
- 検査: `tools/check_json_comments.py`（変更した C++）、`tools/check_shortcuts.py`、`tools/check_docs.py doc`。

## 仕様不足（#343）

Issue 本文に定義が無く、推測で決めていない項目です。決めるまで該当の実装は行いません。

- `route_stability`（Victory Route Planner の経路の安定度）: 定義式が無いため未実装です。現在の `route_variance`（探索値と静的評価の差）で代用していますが、同じ量かは未確定です。
- `WallClockWinHead`（実時間の勝利までの時間）: ゲームの時計は Core の外にあり、対局ハーネス側の時間の取り方と棋譜の時刻の形式が決まっていません。
- 反事実の速さラベルの教師データ生成と、敵対的な罠データセット（実局面）: 同じ局面の再解析に使う予算（エンジン・深さ・ノード数）と、対象局面の抽出元が未指定です。学習と対局の実行も本作業では行っていません。
- #323 の速度ダッシュボードの表示項目と、#16（Merry Slime）との接続の入出力: #323 の画面と Merry Slime の実装がリポジトリに無いため、接続の形式を決められません。
- league の対局ハーネス（`run_*_league` 相当）: 対局の時間制御と対局数の既定値が未指定です。

## 未解決事項

- 勝率の換算尺度、既定の閾値、探索の深さは暫定値（#343）です。対局試験の結果で決めます。
- 詰み探索の攻め手数と予算は、実局面で時間を測ってから決めます。
