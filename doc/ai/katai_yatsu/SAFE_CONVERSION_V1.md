# かたいやつ用 相手のミス検出と Safe Conversion（v1）

- 目的: 公式AI「かたいやつ」が、相手のミスで十分な安全マージンと勝ち筋が生まれた時だけ攻撃へ移り、安全性を保ったまま勝ちを回収するための状態機械と検出器のI/Fを定めます。
- 状態: 実装済み（参照実装とテスト付き、CMake に登録済み）。閾値は仮の値（#380）で、実測後に定義します。学習検出器・反事実 regret の生成・Full Engine への接続は後続Issueです。
- 最終確認日: 2026-12-23
- 親ページ: [かたいやつ用 Badness / Risk 評価I/F v1](BAD_MOVE_EVALUATOR_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

かたいやつは、通常は「負けない」を最優先する SURVIVE 状態で指します。相手が悪手や大きなミスを指し、危険が小さく勝ち筋も見えたら、まず PRESSURE へ進みます。勝ち筋が安全に確立したら CONVERT へ進み、攻撃を許します。どの状態でも、危険度が上限を超えたら攻撃を止め、確認を待たずに戻します。

昇格には確認回数（連続した手数）を要し、降格は危険の上昇で即時に行います。一時的な評価ノイズで攻撃へ飛ばないよう、hysteresis と確認回数で守ります。状態機械は乱数や時刻を使わないため、同じ入力列からは同じ記録列が得られます。

実装は `tools/safe_conversion/` の `kadoka::safe_conversion` 名前空間にあり、標準ライブラリだけに依存します。局面の評価・反事実 regret・危険度は呼び出し側が計算して `Observation` に入れます。

## 対象と対象外

| 項目                                                      | 扱い                          |
| ------------------------------------------------------- | --------------------------- |
| 状態機械（SURVIVE・PRESSURE・CONVERT）、遷移、hysteresis、rollback   | 対象（v1で実装）                   |
| 相手のミスの検出器 I/F と参照検出器（regret 閾値）                         | 対象（v1で実装）                   |
| 勝ち筋の条件（safe conversion criteria）と安全不変条件                 | 対象（v1で実装）                   |
| telemetry（1手ごとの記録と JSON 化）と決定的な参照プロファイル                 | 対象（v1で実装）                   |
| 反事実 regret の計算（#298）、危険度の統合（#199 の接続）、不確実性による追加探索（#300） | 対象外（後続。入力の生成元）              |
| 学習検出器、つめるやつとの統合                                         | 対象外（統合しない。詰み証明など共通部品の利用は許す） |
| 公式AIとしての Full Engine 統合（#200）、防御指標の昇格ゲート（#201）          | 対象外（後続）                     |

## 状態モデル

```mermaid
stateDiagram-v2
    [*] --> SURVIVE
    SURVIVE --> PRESSURE: 相手のミスが確認回数だけ連続
    PRESSURE --> CONVERT: 勝ち筋の条件が確認回数だけ連続
    PRESSURE --> SURVIVE: 検出が解除回数だけ無く、勝ち筋も無い
    CONVERT --> PRESSURE: 危険が CONVERT の上限を超える / 評価が保持下限を下回る
    CONVERT --> SURVIVE: 危険が絶対上限を超える
    PRESSURE --> SURVIVE: 危険が絶対上限を超える
```

| 状態         | 意味                                 | 攻撃               |
| ---------- | ---------------------------------- | ---------------- |
| `survive`  | 通常。最悪ケースと危険の最小化を優先し、長期戦を許容する       | 不可               |
| `pressure` | 相手が苦しくなったが、勝ちが安定していない。相手の安全な応手を狭める | 不可（危険を増やす攻撃はしない） |
| `convert`  | 安全な勝ち筋が確立した。長引かせることを価値にしない         | 可                |

状態名は実装時に変更できます。遷移の規則は次の節以降で定めます。

## 相手のミスの検出

### 検出器 I/F

`OpponentMistakeDetector` は、1手分の `Observation` から `MistakeSignal`（検出の有無と信頼度）を返す抽象基底です。検出器は単発の判定だけを返し、確認回数と信頼度の下限は状態機械が担当します。同じ入力には同じ結果を返すこと（決定性）を契約とします。

`Observation` の主な項目は次のとおりです。

| 項目                      | 意味                         | 値の範囲       |
| ----------------------- | -------------------------- | ---------- |
| `advantage_cp`          | 相手の着手後の、こちら側の評価            | 整数（評価器の単位） |
| `opponent_regret_cp`    | 相手の着手が最善応手から離れた量           | 0以上        |
| `opponent_forced_loss`  | 相手が強制負けの域に入ったか             | 真偽         |
| `detector_confidence`   | 検出根拠の信頼度                   | 0以上1以下     |
| `danger`                | 危険度（catastrophic risk の上界） | 0以上1以下     |
| `forced_win`            | 勝ちが証明済みか                   | 真偽         |
| `conversion_confidence` | 勝ち筋の信頼度                    | 0以上1以下     |

範囲外の値は `std::invalid_argument` で拒否し、状態を変えません。

### 参照検出器

`RegretThresholdDetector` は、相手が強制負けの域に入った時、または `opponent_regret_cp` が閾値以上の時に検出します。根拠の信頼度は `detector_confidence` をそのまま返します。学習を要しない決定的な参照実装で、学習検出器へ交換できます。

### 有効な検出

状態機械は、次の3条件をすべて満たす検出だけを「有効な検出」として数えます。

1. 検出器が検出を返している。
2. 信頼度が `detector_min_confidence` 以上である（単発の揺らぎを除く）。
3. 評価が `keep_advantage_cp` 以上である（相手のミスの後も、こちらの評価が維持されていること）。

## hysteresis と確認回数

- 昇格（SURVIVE → PRESSURE、PRESSURE → CONVERT）は、条件が `confirm_plies` 手だけ連続した時に行います。途切れた手で連続手数は0に戻ります。
- 降格のうち、危険の上昇による戻りは確認を待たず即時に行います（安全側の非対称）。
- CONVERT の入る条件（`convert_advantage_cp`）と保つ条件（`keep_advantage_cp`）を分け、評価が両者の間にある間は CONVERT を保ちます。
- PRESSURE から SURVIVE へは、有効な検出が `release_plies` 手だけ無く、かつ今の手で勝ち筋の条件も成立していない時に戻します。誤検出からの復帰はこの経路で行います。勝ち筋の構築中（条件が成立している間）は戻しません。

## 勝ち筋の条件（safe conversion criteria）

CONVERT への昇格には、次の条件が `confirm_plies` 手連続で成立することを要します。

- 危険度が `convert_danger_max` 以下である。
- 次のどちらかを満たす。
  - 勝ちが証明済み（`forced_win`）。
  - 評価が `convert_advantage_cp` 以上かつ、勝ち筋の信頼度が `convert_min_confidence` 以上。

`forced_win` でも危険度の条件は外しません。勝ちの証明は、危険が上限内であることの代わりにはなりません。

## 安全不変条件

すべての状態に共通する条件は次のとおりです。

**勝ちを取りに行くために catastrophic loss risk の許容上限を破らない。**

状態機械は、この条件を次の規則で守ります。

- 危険度が `danger_cap` を超えたら、どの状態からも `survive` へ戻します（即時）。
- 危険度が `convert_danger_max` を超えたら、`convert` から `pressure` へ戻します（即時）。
- `attack_permitted`（攻撃を許すか）は、遷移後の状態が `convert` の時だけ真になります。`convert` は危険度が上限内の時だけ成立するため、攻撃の許可は危険度の上限を必ず満たします。
- 遷移の規則は次のとおりです。`survive` から `convert` へは直接進みません。`convert` から `survive` へは絶対上限を超えた時だけ進みます。

これらは `tests/safe_conversion_test.cpp` の決定的な乱数列の試験で、各手ごとに確かめます。

## danger 増加時の rollback

| 状況                                               | 戻る先        | 理由（`reason`）           | 確認                |
| ------------------------------------------------ | ---------- | ---------------------- | ----------------- |
| `convert` で危険度が `convert_danger_max` を超えた        | `pressure` | `danger_soft_rollback` | 不要（即時）            |
| `convert` または `pressure` で危険度が `danger_cap` を超えた | `survive`  | `danger_hard_rollback` | 不要（即時）            |
| `convert` で評価が `keep_advantage_cp` を下回った         | `pressure` | `advantage_lost`       | 不要                |
| `pressure` で誤検出が解除された                            | `survive`  | `mistake_cleared`      | `release_plies` 手 |

安全域へ戻っても、CONVERT へは勝ち筋の条件を再び `confirm_plies` 手連続で満たすまで進みません。

## telemetry

`step` は1手ごとに `StepRecord` を返し、次の項目を記録します。

| 項目                                                      | 意味                                |
| ------------------------------------------------------- | --------------------------------- |
| `mode_before` / `mode_after`                            | 手の前後の状態                           |
| `reason`                                                | 遷移理由（変わらなければ `none`）              |
| `fallback`                                              | 攻撃へ進めなかった、または戻した理由                |
| `safety_margin`                                         | `danger_cap` から危険度を引いた余裕（負なら上限超過） |
| `opponent_regret_cp`                                    | 相手のミスの判定に使った regret               |
| `detected`                                              | 有効な検出があったか                        |
| `conversion_confidence`                                 | 勝ち筋の信頼度                           |
| `mistake_streak` / `conversion_streak` / `clear_streak` | 各連続手数                             |
| `attack_permitted`                                      | この手で攻撃を許すか                        |

`to_json` は1行の JSON にします。キーの順序と実数の桁数は固定です。

## 決定的なプロファイル

`reference_profile()` は次の固定値を返します。乱数と時刻を使いません。

| 項目                        | 参照値  | 意味                            |
| ------------------------- | ---- | ----------------------------- |
| `detector_min_confidence` | 0.6  | 有効な検出の信頼度の下限（仮の値 #380）        |
| `confirm_plies`           | 3    | 昇格に必要な連続手数（仮の値 #380）          |
| `release_plies`           | 4    | 誤検出からの復帰に必要な検出の無い手数（仮の値 #380） |
| `danger_cap`              | 0.2  | 危険度の絶対上限（仮の値 #380）            |
| `convert_danger_max`      | 0.05 | CONVERT を許す危険度の上限（仮の値 #380）   |
| `convert_advantage_cp`    | 500  | CONVERT へ入る評価の下限（仮の値 #380）    |
| `keep_advantage_cp`       | 200  | CONVERT を保つ評価の下限（仮の値 #380）    |
| `convert_min_confidence`  | 0.8  | 勝ち筋の信頼度の下限（仮の値 #380）          |

検出器の閾値（既定 regret 100）も、実測前の仮の値（#380）です。閾値は実測後に定めます。`validate_profile` は、確率・危険度が [0, 1] にあること、`convert_danger_max` が `danger_cap` 以下であること、`keep_advantage_cp` が `convert_advantage_cp` 以下であることを確かめます。

## 完了条件の対応状況（Issue #380）

| 完了条件                                   | 状態  | 根拠                                                                                               |
| -------------------------------------- | --- | ------------------------------------------------------------------------------------------------ |
| SURVIVE/PRESSURE/CONVERT state machine | 達成  | `SafeConversionController::step`。遷移の試験 `test_hysteresis_promotion` などあり                          |
| opponent mistake detector I/F          | 達成  | `OpponentMistakeDetector`、参照実装 `RegretThresholdDetector`。`test_detector_interface`               |
| hysteresis / confirmation              | 達成  | 連続手数と `confirm_plies`・`release_plies`、保持下限。`test_conversion_hysteresis`、`test_convert_keep_band` |
| safe conversion criteria               | 達成  | 勝ち筋の条件（危険上限・評価・信頼度・証明）。`test_conversion_hysteresis`                                              |
| danger 増加時の mode rollback              | 達成  | 即時の rollback。`test_danger_rollback`                                                              |
| safety invariant tests                 | 達成  | 決定的な乱数列で各手の不変条件と遷移規則を確かめる。`test_safety_invariant_random`                                         |
| telemetry                              | 達成  | `StepRecord` と `to_json`。`test_telemetry_json`                                                   |
| deterministic profile                  | 達成  | `reference_profile()` と再現の試験。`test_deterministic_replay`                                         |
| canonical doc                          | 達成  | 本文書                                                                                              |

反事実 regret の生成（#298）と、危険度の統合（#199 の ScoreFusion 接続）は、入力を作る後続の作業です。v1 の状態機械は、これらの値を呼び出し側から受け取ります。

## 前提の確認（依存）

| Issue                  | main での状態                         | 本設計への影響                                                 |
| ---------------------- | --------------------------------- | ------------------------------------------------------- |
| #198 BadMoveEvaluator  | 実装済み（`tools/bad_move_evaluator/`） | 危険度の入力元として後で接続可能。v1 の状態機械は依存しない                         |
| #199 ScoreFusion       | 一部実装（`tools/score_fusion/`）       | 危険度の統合の候補。v1 は依存しない                                     |
| #298 反事実 punishability | 未実装                               | 反事実 regret の生成元が無い。`opponent_regret_cp` を呼び出し側が与える前提にした |
| #300 不確実性による追加探索       | 未実装                               | 検出の不確実性の扱いは、v1 では信頼度の下限だけで行う                            |
| #201 防御指標の昇格           | 未実装                               | 閾値の実測評価に必要。v1 では閾値を仮の値とする                               |

前提不足の部品は、状態機械の動作には不要と判断しました。不足は「入力の生成元」だけです。

## 他の文書との境界

- 悪手の評価（badness・risk・collapse）は [BadMoveEvaluator](BAD_MOVE_EVALUATOR_V1.md) の担当で、本モジュールは評価の結果を受け取りません。
- 相手のミスを教師データに変える流れは [Mistake Collector](../../training/MISTAKE_COLLECTOR_V1.md) の担当で、本モジュールは学習しません。
- つめるやつとは統合しません。目的関数とモデルを共有せず、詰み証明などの共通部品だけを利用できます。

## 未解決事項

- 閾値（検出の regret、確認回数、危険の上限、評価の下限）は、実測後に定義します（#380）。
- 反事実 regret の生成と、危険度の統合の接続は後続Issueで行います（#298、#199）。
- 不確実性に応じた追加探索（escalation）は #300 で扱います。
- 学習検出器への交換と、その評価方法は後続で定めます。

## 検証

- 試験: `tests/safe_conversion_test.cpp`（CTest 名 `safe_conversion_test`）。
- 実行: `cmake --build <build> --target safe_conversion_test` の後に `ctest -R safe_conversion_test`。
- 検査: `python3 tools/check_docs.py doc`、`python3 tools/check_json_comments.py origin/main HEAD`、`python3 tools/check_shortcuts.py --base origin/main --head HEAD`。
