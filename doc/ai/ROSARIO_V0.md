# 十字架のロザリオ v0 設計

- 目的: 候補手の後に起こりうる事故から、事故後に復旧できる見込みを「保険」として評価し、保険を加味した選択スコア（InsuredScore）を定める。
- 状態: v0 純粋関数の実装（Issue #388 の一部）。事故ごとの復旧経路・保険の補償・保険料・無保険の尾部・選択規則・telemetry の形式を実装済み。Core 探索からの事故集合の取得（Engine 連携）、Registry 登録、Pure/Reference 登録、GUI、データセット作成は後続単位（下の未解決事項）。
- 承認: 主担当 / 承認日: 2026-12-22
- 最終確認日: 2026-12-22
- 関連文書: [ISSUES_428-357（#388 の完了条件）](../ai_catalog/ISSUES_428-357.md)、[メタルスライムのロム v0](ROM_DISENGAGEMENT_V0.md)（同じ構成の参考）

## 要約

十字架のロザリオは「事故後の回復可能性を買う」公式AIです。危険な手を避けるのではなく、事故が起きた後に戻って来られるかを評価します。候補手ごとに、事故の場面（AccidentScenario）を入力とし、その場面から復旧できる経路（RecoveryRoute）の見込みを数えます。復旧できる見込みが高く、経路が複数の種類に分かれているほど保険（InsuranceCoverage）が強くなります。保険料（InsurancePremium）と、復旧できない事故の質量（UninsuredTail）を差し引いた値（InsuredScore）が最大の手を選びます。

この v0 は、事故の場面と復旧経路が与えられた時の計算だけを行う純粋関数です。Core の探索結果から事故の場面を作る部分は、まだ接続していません（未解決事項を参照）。

## 範囲

- 対象: `tools/rosario`（ライブラリ `kadoka_shogi_rosario`）、`tests/rosario_test.cpp`（試験 `kadoka_rosario_test`）。
- 実装済み（v0）: 事故の種類（AccidentType）、復旧カテゴリ（RecoveryCategory）、復旧経路（RecoveryRoute）、事故の場面（AccidentScenario）、復旧確率・多様性・復旧後の評価・保険の補償（事故ごと）、補償の下側尾部平均（CVaR 型の集計）、無保険の尾部、保険料、InsuredScore、事故数の予算、保険を加味した選択、telemetry の 1 行 JSON。
- 対象外（v0 では行わない）: 学習（機械学習）、リーグ結果による数値の自動更新、GUI。

## 学習と数値の扱い

- 学習は作りません。Issue #388 は対局結果から振る舞いや数値を変える仕組みを求めていません。採用条件に「非学習型には学習を強制しない」とあるため、v0 は手で定めた式と設定値だけで動きます。将来の RecoveryPredictor（復旧探索の近似）は、データセットの作り方（下の「データ」）を満たした後の別単位です。
- 数値（`InsuranceConfig` の既定値）はすべて仮の値です。各行に `#388` を書いています。リーグ結果から数値を自動で書き換える経路は作りません。採用条件に「閾値は実測後に定義」とあり、実測の結果を見てから決めるためです。実測は後続単位で行います。

## 構成

```mermaid
flowchart LR
  Scen[AccidentScenario の列] --> Budget[clip_accident_budget]
  Budget --> Eval[evaluate_accident]
  Eval --> Cov[insurance_coverage の CVaR 型集計]
  Eval --> Tail[uninsured_tail]
  Prem[PremiumInput] --> Pol[build_policy]
  Cov --> Pol
  Tail --> Pol
  Pol --> Sel[select_insured_index]
  Pol --> Tel[policy_to_json_line]
```

- `insurance`（`tools/rosario/include/kadoka/rosario/insurance.hpp`）: 上の関数群と型を定める。
- 入力は、事故の場面の列・保険料の内訳・基準評価（primary_value）・設定（InsuranceConfig）。出力は InsurancePolicy の列と、選んだ候補の添字。

## 事故と復旧

事故の種類（AccidentType、v0 の 8 分類）: 戦術的な反駁（TacticalRefutation）、大駒の損失（MajorPieceLoss）、王への攻め（KingAttack）、攻めの失敗（FailedAttack）、犠牲の失敗（FailedSacrifice）、成りの失敗（PromotionFailure）、構造の崩壊（StructureCollapse）、探索の不確かさ（SearchUncertainty）。

復旧カテゴリ（RecoveryCategory、v0 の 5 分類）: 玉の逃げ（KingEscape）、反撃・王手（ForcingCounter）、交換・簡略化（Simplification）、駒の回収（MaterialRecovery）、駒の退避（PieceRetreat）。

復旧経路（RecoveryRoute）は次のフィールドを持ちます。

| フィールド       | 意味                                            |
| ----------- | --------------------------------------------- |
| category    | 復旧カテゴリ                                        |
| resource_id | 救済資源の識別子。同じ資源を使う経路は二重に数えない                    |
| probability | 探索で得た復旧成功の見込み [0,1]                           |
| confidence  | その見込みの確信度 [0,1]。低いほど割り引く（False Insurance の抑制） |
| final_value | 復旧後の評価（センチポーン）                                |

事故の場面（AccidentScenario）は、事故の種類・事故の質量（accident_weight）・事故直後の評価（crash_value）・生存の下限（survival_floor）・復旧経路の列を持ちます。

## 指標

| 指標         | 定義                                                     |
| ---------- | ------------------------------------------------------ |
| 有効な見込み     | 経路の見込み × 確信度。ただし復旧後の評価が生存の下限（survival_floor）未満なら 0     |
| 復旧確率       | 資源ごとに有効な見込みの最大を取り、資源を独立とみなして `1 - Π(1 - p)` で合わせる      |
| 復旧カテゴリの多様性 | 有効な見込みを持つ経路の、異なるカテゴリ数 ÷ `diversity_full_count`（1 で頭打ち） |
| 復旧後の評価     | 有効な経路の復旧後の評価の最大。有効な経路が無い時は事故直後の評価                      |
| 補償（事故ごと）   | 復旧確率 × `clamp(復旧後の評価 / coverage_scale, 0, 1)` × 多様性    |
| 偽の保険       | 見込みが正の経路はあるが、復旧確率が 0 の事故（見かけの逃げ道が先で詰む）                 |
| 復旧の利得      | 復旧後の評価 - 事故直後の評価。報告にだけ使い、補償には使わない                      |

**復旧の利得を補償に使わない理由**: 利得だけを補償に使うと、「最初に大事故を起こすほど回復幅が大きい」という報酬の抜け道になります。補償は復旧後の評価と復旧確率だけで決め、事故直後の評価の大きさを加点に使いません。

## 集計

- 保険の補償（InsuranceCoverage）: 事故の質量を正規化し、補償の低い順に並べ、下側 `cvar_alpha` の質量の平均を取ります（CVaR 型）。`cvar_alpha` が 1 なら質量の平均になります。尾部の事故を無視しないための集計です。
- 無保険の尾部（UninsuredTail）: 復旧確率が 0 の事故の質量の割合（[0,1]）。補償が高くても、即詰みが 1 本だけ無保険なら、この値が大きくなります。
- 保険料（InsurancePremium）: 直接の駒の損失・手番の損失（tempo）・受け身の駒のコスト・機会損失の和。
- InsuredScore: `PrimaryValue + lambda × Coverage - mu × Premium - nu × UninsuredTail`。
- 保険の根拠が無い時（事故の場面が無い、または質量の合計が 0）: 補償と尾部を 0 とし、`has_accident_evidence` を false にします。保険の加点は与えず、保険料だけを引きます。根拠の無い保険を加点しないための規則です。

## 予算

- 事故数の上限（accident_top_k）: 事故の質量の大きい順に上位 K 件だけを評価します。同点は元の順序を優先します。既定値は 4（仮の値 #388）。
- 根の候補数の上限（root_top_n \<= 8）: 呼び出し側（Engine 連携）の責務です。v0 の純粋関数には含めません（未解決事項）。

## 選択

- `select_insured_index`: InsuredScore が最大の方策の添字を返します。同点は添字の小さい方を選びます。空の列は nullopt を返します。InsuredScore が有限でない時は拒否します。

## telemetry

- `policy_to_json_line`: 1 候補 1 行の JSON（`schema` は `rosario_policy_v0`）を返します。事故ごとに種類・質量・復旧後の評価・復旧確率・多様性・補償・偽の保険の有無を書きます。

## 検査（v0 の試験）

`tests/rosario_test.cpp` で次を検査します。

- 確信度と生存の下限が、有効な見込みを割り引くこと。
- 同じ救済資源の経路を二重に数えないこと。
- 復旧カテゴリの多様性（カテゴリ数で上がり、同じカテゴリでは上がらない）。
- 事故直後の評価の大きさが補償を変えないこと（報酬の抜け道の防止）。
- 無保険の尾部が、復旧できない事故の質量の割合になること。
- CVaR 型の集計が下側の平均になること（平均と異なる値になる例を含む）。
- 保険料の式と InsuredScore の式。
- 根拠が無い時に保険を加点しないこと。
- 事故数の予算（質量の大きい順の上位 K 件）。
- 保険を加味した選択（安全な手より、補償の高い攻めの手を選ぶ例）と、同点・空の列の扱い。
- 不正な入力（負の質量、範囲外の確率、0 以下の alpha）の拒否と、telemetry の形式。

## 使い方（v0 の入口）

```cpp
#include "kadoka/rosario/insurance.hpp"

// 候補ごとに事故の場面と保険料の内訳を作り、build_policy で方策にする
kadoka::rosario::InsuranceConfig config{};
auto policy = kadoka::rosario::build_policy(candidate_index, primary_value, premium, scenarios, config);
// policies は候補手ごとに作った InsurancePolicy の列
auto chosen = kadoka::rosario::select_insured_index(policies);
```

## データ

- 将来の RecoveryPredictor 用のデータは、自己棋譜（league・self-play の再評価）から、候補手・危険な応手・事故の場面・復旧の試み・成功した復旧・最終的な回復を保存する形を想定します。ラベルは事故の種類・復旧経路・復旧の成否・復旧までの時間・復旧後の評価・偽の保険（復旧できると見えたが、できなかった）・未使用の保険とします。
- v0 はデータを作りません。データの取り方は本設計の範囲で固定し、保存の実装は後続単位です（未解決事項）。

## 未解決事項（後続単位）

- Core 探索から事故の場面（AccidentSet）と復旧経路を作る Engine 連携（RecoverySearchPolicy、根の候補数の上限 root_top_n、候補ごとの探索結果のキャッシュ）。 #388
- `InsuranceObjective`（SpecialtyObjective への接続）と Registry 登録。 #388
- Pure/Reference（`pure_recovery_value_v1` などの参照実装）と、同条件の Insurance OFF との比較、ベンチマーク。 #388
- 数値（lambda・mu・nu・coverage_scale・cvar_alpha・diversity_full_count・accident_top_k）の実測による定義。 #388
- メリースライムへの接続（Recovery / Insurance Expert としての経路選択）。 #388
- GUI（Insurance Dashboard）の設計と実装。 #388
- データ保存（RecoveryPredictor 用の dataset recipe）の実装。 #388
