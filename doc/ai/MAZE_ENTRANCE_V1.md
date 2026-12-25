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
ここでいう学習は機械学習だけを指しません。対局や試行の記録から、複雑性の予測と記憶の使い方を更新する仕組み全体を指します。
そのため次の経路を入れます。

1. 対局データ（`MazeObservation`: 局面・採った手・結果・採った手の評価・相手と自分の実測探索負荷）を、`build_training_records` が `TrainingRecord` に変換する。
1. 変換は決定的に行う。記録の数が `max_records` を超える時だけ、`seed` から作る固定の擬似乱数（splitmix64）で部分集合を選ぶ。同じ入力と同じ seed なら同じ記録になる。
1. 変換した記録を `fit_predictor` に渡す。重みを更新するのは、呼び出し側が `fit_predictor` を明示的に呼んだ時だけ。選択処理（`choose_maze_move`）は重みを読むだけで、重みを書き換えない。
1. 学習結果は記憶（MazeMemory）の鍵に含め、重みが変われば古い結果を再利用しない。
1. 非学習型（PureSafeSelector、初期の重み）には学習を強制しない。

対局データの収集と保存（リーグ対局や probe から `MazeObservation` を集める方法）は、#323 と #326 の後続で決めます。
本実装は、呼び出し側が集めた `MazeObservation` を変換して学習に渡すところまでを担当します。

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
- 目標値（target）は、観測した相手の実測探索負荷（nodes）から、自分の実測探索負荷（nodes）を引いた値です（`target = opponent_nodes - self_nodes`）。
- 特徴量は選択と同じ定義で求めます。候補手の 2 手先の評価、相手の有力応手数、自分の有力手数、応手数の 4 つです。
- `build_training_records(observations, config, max_records, seed)` は、観測を記録に変換します。
  - 局面が終局している、手が合法でない、または手後に詰まされる観測は、記録に含めません。
  - `max_records` が 0 か、観測の数以下なら、すべての観測を順に変換します。超える時は `seed` から作る固定の擬似乱数で部分集合を選び、元の順序を保ちます。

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
- 目標値が `opponent_nodes - self_nodes` になること。
- 観測から作った記録の特徴量が、選択と同じ定義（応手数など）になること。
- 記録の生成が決定的であること（同じ入力と seed で同じ記録になる）。`max_records` を超える時は件数が一致し、seed が同じなら部分集合も一致すること。
- 合法でない手の観測は記録に含めないこと。
- 記録を作っても、選択処理が予測器の重み（初期値 (1, -1, 0, 0)）を変えないこと。

## 退けた案

- **記録をオンラインで都度作る**（対局中の候補ごとに記録を作り、その場で重みを更新する）: 同じ局面で選ぶ手が対局中の更新で変わり、決定性と MazeMemory の前提が崩れます。試験で再現もできないため退けます。学習は `fit_predictor` の明示呼び出しに限ります。
- **評価の正解を自分の探索だけで決める**（自分の読みの結果だけを教師にする）: 自分の読みの癖を覚えるだけになり、「相手にとって難しい」を測れません。また特定の探索実装だけに効く（OPPONENT_OVERFIT）おそれがあります。そのため、目標値は相手の実測負荷から自分の実測負荷を引いた値にします。

## 未実装（後続）

- AI Pool / League 登録と、manifest「迷宮の入口」。
- Probe Committee（AB・MCTS・policy の probe による教師データ生成）。
- 時間制御ベンチマークと clock-blind ベンチマーク。
- 対局データ（`MazeObservation`）の収集・保存と、#323 の League GUI での表示。
- Pure/Reference variant の登録（pure_position_complexity_maximizer_v1 など）。
- 失敗分類の残り（対局の結果が必要）。
- 計算量の実測（nodes・時間）と、compute exchange rate の実測。

## 関連

- Issue #326（迷宮の入口）、#325（酒酔いアメーバ）、#323（League GUI）、#16（対賢者メリースライム）
- 設計の入口: [doc/README.md](../README.md)
