# ボウケンシャA v1

- 目的: Issue #394 のボウケンシャA（局面評価を HP、対局全体の思考予算を MP、追加計算を Skill として扱う公式AI）のうち、資源経済の MP 指標と判定の既定値を定めます。
- 状態: v1 の部品（資源経済・判定関数）を実装済み。Battle HUD（#323）と Skill 実行器・探索接続（#217）は依存先が main にないため未実装です。
- 最終確認日: 2026-12-24

## 要約

ボウケンシャAの MP 指標のうち、仕様が足りなかった3点を既定値で決めました。

1. WASTED_MANA（終局時の無駄な MP）: 終局時に残った MP の割合が 0.5 を超えたら無駄とします。閾値は仮の値です（#394）。
2. MP by phase（局面区分別の MP）: 手数帯で区分します。序盤は手数 1 から 40、中盤は 41 から 80、終盤は 81 以降です。区分の境界は仮の値です（#394）。
3. skill activation success と value gained per MP: 発動後に評価値が閾値以上改善した割合を成功率とします。消費 MP あたりの評価値改善は、改善量の合計を消費 MP の合計で割った値とします。改善の閾値は 30 センチポーンの仮の値です（#394）。

これらは純粋関数として `runtime/include/kadoka/runtime/resource_economy.hpp` に置きました。Skill 実行器が無いため、実際の対局からの集計は行いません。既定値は実測の telemetry で校正します。

## 目的と非目標

- 目的: MP の使い方を後から評価できる指標（無駄な MP、局面別の消費、発動の効果）を、決定的な関数で定めること。
- 非目標:
  - 既定値の最適化。実測の前に閾値を調整しない。
  - Battle HUD の表示（#323）と、Skill 実行器・探索への接続（#217）。
  - 学習型の価値関数（MPValueFunction）。

## 既定値

| 項目 | 既定値 | 種別 | 定義の場所 |
| --- | --- | --- | --- |
| WASTED_MANA の残 MP 割合の閾値 | 0.5 | 仮の値（#394） | `EconomyConfig::wasted_mana_remaining_fraction` |
| 発動成功の評価値改善の閾値 | 30 センチポーン | 仮の値（#394） | `EconomyConfig::activation_gain_threshold_cp` |
| 序盤・中盤の境界 | 手数 40 まで序盤、80 まで中盤 | 仮の値（#394） | `phase_of_ply`（定数として実装） |

## 判定の定義

### WASTED_MANA

`is_wasted_mana(reserve, config)` は、`reserve.mp / reserve.max_mp > wasted_mana_remaining_fraction` のときに真を返します。`max_mp` が 0 以下なら `std::invalid_argument` を送出します。

### MP by phase

`phase_of_ply(ply)` で手数から局面区分を求めます。`SkillGrant` に発動時の手数を持たせ、`SkillResourceManager::finish` が実使用 MP を `EconomyTelemetry::mp_spent_by_phase` に加えます。区分は要求時の手数で決めます。

### skill activation success

`activation_succeeded(before, after, config)` は `after - before >= activation_gain_threshold_cp` のときに真です。評価値は同じ手番側の視点で測ります。`skill_activation_success_rate` は成功数を件数で割った値を返し、件数が 0 なら値なし（`std::nullopt`）です。

### value gained per MP

`value_gained_per_mp` は、各発動の改善量（`after - before`）の合計を消費 MP の合計で割った値を返します。悪化は負の値として合計に含めます。消費 MP の合計が 0 なら値なし、負の消費 MP は `std::invalid_argument` です。

## 理由と退けた案

### WASTED_MANA の閾値 0.5

- 理由: 半分以上の MP を終局まで残すと、計算資源の大半が使われていないとみなせます。半分以下の残りは、終盤の不確実性に備えた正常な残りとして扱えます。
- 退けた案:
  - 残 MP が 0 より大きければ無駄とする案は、少量の残りまで失敗扱いにしてしまうため退けました。
  - 残 MP の絶対量で判定する案は、`max_mp` の設定によって意味が変わるため退けました。
  - 0.8 など高い閾値は、過度な節約をほとんど検出できないため退けました。

### 手数帯による局面区分

- 理由: 手数は対局の状態から決定的に求まり、既存の `ply` 入力だけで足ります。Issue の例（手数 1 から 40 など）にも合います。
- 退けた案:
  - 駒数や材料による区分は、材料の定義を別途決める必要があるため退けました。
  - 残り手数の推定（`estimate_turns_remaining`）による区分は、推定の誤差を区分に持ち込むため退けました。
  - 時計の状態による区分は、MP の消費と時計の残りが結びつきすぎるため退けました。

### 発動成功と改善閾値 30 センチポーン

- 理由: 評価値の改善は発動の効果を直接表します。閾値 30 は既存の `close_candidate_gap_cp`（同じ粒度）と揃えました。
- 退けた案:
  - 最善手が変わったかで判定する案は、改善の大きさが分からないため退けました。
  - 勝率で判定する案は、ノイズが大きく、勝率を目的にしない方針（非目標）に反するため退けました。
  - 改善が正なら成功とする案は、評価のわずかな揺れを成功に含めるため退けました。

### 消費 MP あたりの改善

- 理由: 合計の改善量を合計の消費 MP で割ると、消費の大きい発動が重みを持ち、悪化も隠れません。
- 退けた案:
  - 発動ごとの比の平均は、消費 MP が小さい発動の外れ値に支配されるため退けました。
  - 正の改善だけを合計する案は、悪化を隠すため退けました。

## 仕様不足（#394）

Issue #394 の本文に数値や方式が無く、推測で決めなかった点を列挙します。既存実装の値は、いずれも仮の値として扱います。

- HP の変換関数の形と MaxHP の値（`hp_from_eval`）: 有界変換の方式、評価値の飽和点、MaxHP の値が Issue に無い（#394）。
- MP と実時間の換算係数（`calibrate_ms_per_mp` の既定値）: ハードウェア別の校正方法と初期値が Issue に無い（#394）。
- TargetReserve の曲線の形と数値（`target_reserve_mp`）: 序盤の過剰消費を防ぐ具体的な曲線が Issue に無い（#394）。
- CRISIS / OPPORTUNITY の検出閾値（`detect_situation`）: HP の急落幅、不確実性の閾値、候補差の閾値が Issue に無い（#394）。
- 残り手数の推定係数（`estimate_turns_remaining`）: 手数帯と駒数に基づく係数が Issue に無い（#394）。
- Skill chain の最大長、All In の発動条件、安全マージンの値が Issue に無い（#394）。
- Skill cooldown の採否: Issue は v0 で物理的な MP コストだけで足りるかの検証を求めるだけで、採否が未定（#394）。
- 時間制御ごとのベンチマーク合否閾値: Issue は「数値閾値は実測後に定義する」としているため、未定（#394）。

## 未解決事項（依存先）

- Battle HUD（#323）: 残 MP、発動ログ、終局時の WASTED_MANA を表示する。依存先が main にないため未実装。
- Skill 実行器・探索接続（#217）: 実際の発動で `activation_succeeded` の入力（発動前後の評価値）を得る。依存先が main にないため未実装。
- 既定値の校正: 3 つの仮の値は、実測の telemetry で校正します。校正前に変更しません。
- 参加者 identity: 新しい閾値（`wasted_mana_remaining_fraction` と `activation_gain_threshold_cp`）は `reserve_policy_hash` に含めていません。含めると既存の identity 値が変わるため、校正と合わせて別の作業で扱います。

## 検証

- `ctest -R resource_economy` で `resource_economy_test` を検証します。手数帯、MP の局面別集計、WASTED_MANA の境界、発動成功率と消費 MP あたりの改善を試験します。
- 文書の検査は `python3 tools/check_docs.py doc` と `python3 tools/check_links.py doc/README.md` です。
