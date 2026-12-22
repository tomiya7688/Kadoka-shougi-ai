# 迷宮の入口 v1

- 状態: 部分実装（Issue #326）
- 最終確認日: 2026-12-22
- 承認: 主担当 / 承認日: 2026-12-22

## 要約

迷宮の入口は、勝敗を壊さない範囲で、相手にとって判断が難しい局面を作る公式AIの着手選択です。
手後の2手先の材料評価で、詰みと安全幅を超える損を除外し、勝勢では勝勢の下限を守ります。
その中で、相手の有力応手数から自分の有力手数を引いた非対称複雑性が最大の手を選びます。
複雑性の予測値は、明示的に与えた学習用の記録から最小二乗（リッジ）で求めた線形モデルで出します。
選択の途中で重みは変わりません。重みを更新するのは、呼び出し側が `fit_predictor` を明示的に呼んだ時だけです。

## 目的と非目標

- 目的: 安全な範囲で、相手の探索負荷と判断の難しさを増やす。勝ちを保ち、千日手へ落とさない。
- 非目標: 合法手数だけを増やすこと。自滅的な複雑化。対局中の自動更新。

## 学習の扱い（判断の根拠）

Issue #326 は「Learned Complexity Model」「learned Complexity Predictor」「TrainingRecord」を完了条件に挙げています。
つまり、対局や試行の結果から複雑性の予測を変える仕組みを求めています。
そのため、学習の仕組みを入れます。ただし次の制約を守ります。

- 学習は `fit_predictor` の明示的な呼び出しでだけ行う。選択処理（`choose_maze_move`）は重みを読むだけで、重みを書き換えない。
- 記録（TrainingRecord）は呼び出し側が渡す。リーグ対局や probe の結果をどう集めるかは、#323 と #326 の後続で決める。
- 学習結果は記憶（MazeMemory）の鍵に含め、重みが変われば古い結果を再利用しない。

## 仕様

### 候補手と2手先の評価

1. 合法手を取り、取り味の手を先に並べる。`max_candidates` が 0 でなければ、その数までに切る。
1. 各候補手について、手後の局面で相手の応手を全て調べる。
1. 相手が最も良くなる応手の材料差（自分の視点）を、その候補手の評価値（value）とする。
1. 手後に相手の1手で自分が詰まされる手は、詰みとして除外する（評価値 -1000）。
1. 手後に自分が詰ませる手は、評価値 +1000 とする。

材料差は歩=1とし、持駒を含めます。成駒は元の駒より高い固定値を使います（金相当は6、馬は9、龍は12）。

### Safety Envelope

- 詰みの候補は除外する。
- 根の材料差から、評価値が `safety_loss_limit`（初期値 3.0）を超えて減る手は除外する。
- 安全な手が無い時は、詰まされない手の中で評価の最も高い手を選び、`survival_fallback` を真にする。

### Winning Envelope

- 根の材料差が `winning_threshold`（初期値 3.0）以上の時、評価値が `winning_floor`（初期値 1.0）以上の手だけを残す。
- 残す手が無い時は絞らず、`winning_envelope_applied` を偽のままにする。

### 選択（Variant B）

1. 残った手の中で最善の評価値を求める。
1. 最善から `tolerance`（初期値 1.0）以内の手だけを候補にする（十分強い手の集合）。
1. 各手について非対称複雑性を求め、予測値が最大の手を選ぶ。同点は評価値の高い手、それでも同じなら合法手の順で先の手を選ぶ。

### 複雑性の量

| 名前                 | 意味                                                 |
| ------------------ | -------------------------------------------------- |
| opponent_plausible | 相手の応手のうち、最善から `plausible_band`（初期値 1.0）以内の数（有力分岐数） |
| self_plausible     | 相手の最善応手の後に、自分の手のうち最善から `plausible_band` 以内の数       |
| asymmetric         | opponent_plausible - self_plausible                |
| predicted          | 予測器の内積。特徴量は [相手の有力手数, 自分の有力手数, 評価値, 応手数]           |

Full は predicted で選びます。初期の重みは (1, -1, 0, 0) で、asymmetric と同じ値になります。
PureSafeSelector は opponent_plausible だけで選ぶ比較用の方式です。

### 予測器の学習（明示呼び出し）

- `fit_predictor(records, ridge)` は正規方程式 (XᵀX + ridge·I) w = Xᵀy を Gauss 消去法で解きます。
- 記録が空、ridge が負、行列が特異なら、初期の重みを返します。
- 目標値（target）は、呼び出し側が決めます。候補は、相手の実測探索負荷から自分の実測探索負荷を引いた値です。

### 時間区分

`config_for_time_control` は候補手の上限だけを変えます。

| 区分        | 候補手の上限（初期値） |
| --------- | ----------- |
| UltraFast | 8           |
| Fast      | 16          |
| Normal    | 32          |
| Long      | 0（上限なし）     |

上限の値は初期値です。実測の後に見直します。

### 計測と失敗分類

- `MazeTelemetry` に、合法手数、検討した候補数、応手数、詰み除外数、安全幅除外数、相手側と自分側の計算量の代理値、交換率の代理値を記録します。
- 代理値は分岐数です。実測の nodes と時間は、#323 のリーグで別に取ります。
- `classify_failure` は、UnsoundComplexity（最善から tolerance を超えて落ちた）と ComplexityOverpay（Full で非対称複雑性が 0 以下）を判定します。
- 残りの失敗分類（SELF_LOST_IN_MAZE、EASY_FOR_OPPONENT、DRAW_MAZE など）は、対局の記録が必要なため未実装です。

## 実装

- ヘッダ: `tools/maze_entrance/include/kadoka/maze/maze_entrance.hpp`
- 実装: `tools/maze_entrance/src/maze_entrance.cpp`
- 試験: `tests/maze_entrance_test.cpp`（CTest 名 `kadoka_maze_entrance_test`）
- CMake: ライブラリ `kadoka_shogi_maze_entrance`

## 試験

- 平手で合法手を選び、候補数と応手数が記録されること。
- 取れる飛車を取る手を選ぶこと（安全条件を満たす手の中で最善）。
- 同じ局面・同じ設定で同じ手になること。
- MazeMemory で同一局面の結果が cache_hit 付きで返ること。
- 時間区分の候補上限（8・16・32・0）と、上限で検討数が切られること。
- 無効な設定（負の tolerance）では手を返さず、stop_reason が invalid_config になること。
- 既知の線形関係から、fit_predictor が重みを回復すること。記録が空なら初期の重みになること。
- 平手の材料差が 0 になること。

## 未実装（後続）

- AI Pool / League 登録と、manifest「迷宮の入口」。
- Probe Committee（AB・MCTS・policy の probe による教師データ生成）。
- 時間制御ベンチマークと clock-blind ベンチマーク。
- 対局の記録からの TrainingRecord の生成と、#323 の League GUI での表示。
- Pure/Reference variant の登録（pure_position_complexity_maximizer_v1 など）。
- 失敗分類の残り（対局の結果が必要）。
- 計算量の実測（nodes・時間）と、compute exchange rate の実測。

## 関連

- Issue #326（迷宮の入口）、#325（酒酔いアメーバ）、#323（League GUI）、#16（対賢者メリースライム）
- 設計の入口: [doc/README.md](../README.md)
