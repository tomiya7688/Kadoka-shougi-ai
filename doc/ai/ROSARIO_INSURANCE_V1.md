# 十字架のロザリオ 保険評価 v1

- 目的: 候補手ごとに、事故後にどれだけ復旧できるかを「保険」として測る評価式と、その保険契約の形式を定義します。
- 状態: v1 仕様（純関数の部品と保険契約の集計を実装済み。探索による事故集合の作成・Objective 統合・ベンチマークは未実装で、下の前提不足に記載）
- 最終確認日: 2026-12-23
- 関連: [Issue #388 の対応状況](../ai_catalog/ISSUES_428-357.md)、[Risk Search 戦略](../training/RISK_SEARCH_STRATEGY_V1.md)、[逃げ恥 Courage ablation v1](FEAR_LAB_V1.md)

## 要約

候補手の後に起こりうる事故について、残っている復旧経路を種類ごとに数え、補償（InsuranceCoverage）・保険料（InsurancePremium）・補償外の尾部（UninsuredTail）を求めます。通常評価に補償を加え、保険料と補償外の尾部を引いたものを InsuredScore とします。補償は事故直後の値や復旧幅ではなく、復旧後の値で測るため、大きく崩れた事故ほど得をする報酬の悪用を防ぎます。実装は探索に依存しない純関数（`tools/rosario`）で、固定入力のテストで検査します。

## 対象と対象外

| 項目 | 扱い | 根拠 |
| --- | --- | --- |
| RecoveryRoute・RecoveryDiversity・RecoveryProbability | 実装（純関数） | Issue #388 の完了条件 |
| InsuranceCoverage・InsurancePremium・UninsuredTail | 実装（純関数） | Issue #388 の完了条件 |
| InsurancePolicy telemetry（保険契約の内訳） | 実装（値の構造。JSON 出力は未実装） | Issue #388 の完了条件 |
| deterministic fixtures・false-insurance test | 実装（`tests/rosario_insurance_test.cpp`） | Issue #388 の完了条件 |
| AccidentSet from existing search | 未実装（前提不足） | 下の前提不足 |
| RecoverySearchPolicy・bounded top-N/K budget | 未実装（前提不足） | 下の前提不足 |
| InsuranceObjective（SpecialtyObjective への統合） | 未実装（前提不足） | 事故集合と復旧探索が前提 |
| Pure/Reference・GUI・dataset recipe・benchmark | 未実装（後続） | 採用条件（実測後に閾値を定義） |

## 用語と式

事故 $\omega$ ごとに、復旧手段の種類 $k$（`RecoveryKind` の8種）の代表経路の成功確率 $p_k$ を使います。同じ種類の経路は最大確率の1本を代表にし、同じ救済資源を二重に数えません。

| 量 | 式 | 意味 |
| --- | --- | --- |
| 復旧の下限の除外 | 復旧後の値 < `survival_floor` の経路を除く | 逃げ道に見えても、その先で詰む経路を数えない |
| RecoveryProbability | $1 - \prod_k (1 - p_k)$ | 少なくとも1つの復旧手段が成功する確率（独立性の仮定） |
| RecoveryDiversity | $1 - \sum_k s_k^2$、$s_k = p_k / \sum p$ | 経路の種類の分散。1種類だけなら 0 |
| FinalRecoveredValue | 成功確率で重み付けした代表の復旧後の値 | 復旧後の値。無ければ事故直後の値 |
| Coverage | $P \cdot \frac{V+1}{2} \cdot D \cdot C$ | 補償。$C$ は信頼度（PolicyConfidence）で、低い信頼度は補償を割り引く |
| UninsuredTail | 復旧確率 $P <$ `viable_probability` の事故の重みの合計 | 補償外になる危険な事故の質量 |
| InsuranceCoverage | 事故の補償の悪い側 `cvar_alpha` の重み付き平均 | 尾部を無視しない集約（CVaR 型） |
| InsurancePremium | 即時の価値の犠牲 + 手番の損 + 駒を遊ばせるコスト + 機会損失 | 保険料 |
| InsuredScore | $\mathrm{primary} + \lambda \cdot \mathrm{Coverage} - \mu \cdot \mathrm{Premium} - \nu \cdot \mathrm{UninsuredTail}$ | 保険を含めた評価。範囲は正規化しない |

RecoveryGain（復旧後の値から事故直後の値を引いた値）は `recovery_gain` で求めますが、補償の式には使いません。大事故ほど回復幅が大きくなり、保険として過大評価されるためです。

## 既定値と設定

`InsuranceConfig` の既定値は、実測前の仮の値です。すべて Issue #388 の採用条件で、実測後に確定します。

| 設定 | 既定値（仮） | 意味 |
| --- | --- | --- |
| `lambda` | 1.0 | 補償の重み |
| `premium_weight` | 1.0 | 保険料の重み |
| `uninsured_weight` | 1.0 | 補償外の尾部の重み |
| `cvar_alpha` | 0.2 | 補償の集約で見る悪い側の質量 |
| `viable_probability` | 0.3 | 復旧成立とみなす最小の復旧確率 |
| `survival_floor` | -0.5 | 生存の下限（[-1,1]） |

## 値の範囲と検査

- 評価値（通常評価・事故直後の値・復旧後の値）は既存の Objective と同じ [-1,1] の値として扱います。
- 確率・信頼度・事故の重みは [0,1]。事故の重みの合計は 1 以下です。
- 範囲外・非有限・負の保険料・`cvar_alpha` が (0,1] の外などは `invalid_argument` で拒否します。
- 事故の重みが 0 の時、補償は 0 とします（対象の事故が無いため、保険は不要と扱う）。

## 検証

`kadoka_rosario_insurance_test`（CTest 登録済み）で次を固定入力で検査します。

- 復旧幅の式と範囲外の拒否
- 種類の分散（1種類は 0、同じ2種類は 0.5、独立の和）
- 悪い側の質量の平均と件数の不一致の拒否
- 保険料の合計と負の項目の拒否
- 偽の保険: 信頼度が低い経路は補償が小さい。生存の下限を下回る逃げ道は除かれ、補償外になる
- 報酬の悪用防止: 事故直後の値だけが違う事故の補償は同じ
- 多様性: 1本の経路の補償は 0、2種類の経路の補償は正
- 保険契約: 補償外の尾部・保険料・InsuredScore の式、同じ入力で同じ結果、事故の重みの合計の拒否
- 設定の検査（`cvar_alpha`・`viable_probability`・負の重み）

## 前提不足（未実装の部分）

Issue #388 の以下は、main に前提の部品が無いため実装していません。

1. AccidentSet from existing search: 既存の Risk Search は応手の危険度を集約する `RiskSearchStrategy` と、最も怖い応手を1つ返す `scariest_response` を持ちます。候補手ごとに上位 K 件の危険な応手を集める処理は main に無いため、作るには探索側の対応が必要です。
2. RecoverySearchPolicy: 事故直後の局面から自分側の復旧手順（王手返し・駒の交換・退却など）を浅く探索する方針は main に無く、`RecoveryRoute` の値を作れません。
3. bounded top-N/K budget と InsuranceObjective: 1 と 2 が前提のため、通常評価と統合する SpecialtyObjective（#378）と候補ごとのキャッシュは後続です。
4. 上記の前提が揃うまで、本実装は呼び出し側が事故と復旧経路の値を渡す形で使えます。

## 未解決

- 単一経路の補償が 0 になる設計（多様性を掛けるため）は、Issue の「1本だけなら脆い」に沿う仮の判断です。実測で、強い単一経路を過小評価していないかを確かめます。
- 独立性の仮定で復旧確率を合成しているため、経路が同じ駒や同じ局面の手段に依存する場合は過大評価になります。同じ救済資源の判定を探索側で行う必要があります。
- 既定値は仮です（上の表）。採用条件（同一条件の未学習評価で固有目的が改善すること）で確定します。
- telemetry の JSON 出力と GUI（Insurance Dashboard）は後続です。
