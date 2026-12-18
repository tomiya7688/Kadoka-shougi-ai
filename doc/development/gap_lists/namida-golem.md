# 欠落リスト: 涙のハートゴーレム（#309）

- 目的: #309 の完了条件16件について、実装の有無を一覧にします。
- 最終確認日: 2026-12-18
- 状態: 未承認（承認欄は空。主担当が Issue 本文の更新を確認し、日付を書く。D-49 と D-53 に従う）
- 関連: [涙のハートゴーレム 設計書](../../ai/NAMIDA_GOLEM_V1.md)

## 要約

#309 の完了条件16件のうち、達成は6件、部分は6件、未達は4件です。汎用の CFR（任意の game tree、Kuhn poker と Leduc poker で検証）、checkpoint の再開、最良応答による搾取可能性、同一計算量の比較、held-out 評価、再解析の優先度、Expert 報告の I/F、Preset manifest の検査を作りました。Deep CFR（ニューラル近似）、麻雀・将棋の Adapter、完全情報の反実仮想学習、リーグ登録、公式 AI manifest は未実装です。リーグ登録と公式 AI manifest は承認が必要なため進めていません。

## 完了条件の照合

| 完了条件 | 状態 | 根拠 / 未達の理由 |
| --- | --- | --- |
| 公式AI manifest | 未達 | 承認が未了です（D-51、欠落リストは未承認）。承認後に作ります。 |
| CFR/CFR+/DCFR reference benchmark | 達成 | 参照実装 `KuhnCfrSolver` と汎用 `GenericCfrSolver`。Kuhn poker で参照と一致（テスト）、Leduc poker で CFR+ の収束を確認（テスト）。 |
| Deep CFR training pipeline | 未達 | ニューラル近似器・traversal・reservoir を未実装です。C++ のニューラル学習基盤が無く、学習環境の判断が必要です。 |
| information-set対応 | 部分 | `GameRules` で任意の展開可能なゲームを与え、情報集合キーで束ねます（Kuhn 12、Leduc 288）。完全記憶（perfect recall）は規則の作者の責任で、検査していません。麻雀の Adapter は未実装です。 |
| regret / average-strategy model分離 | 達成 | `ArtifactKind` の別々の artifact（参照実装）。汎用版も後悔和と戦略和を別に保持し、checkpoint にも別々に書きます。ニューラルモデルは対象外です。 |
| counterfactual dataset schema | 達成 | `CounterfactualRecord` の項目を汎用の記録（`build_generic_records`）でも埋めます。データセット生成の永続化パイプラインは未実装です。 |
| candidate provenance/confidence | 部分 | 記録に source_engine・source_confidence・relabel_provenance を持たせます。評価元は厳密列挙（`exact_tree`）のみで、複数の評価源の統合は未実装です。 |
| Active Regret Reanalysis | 部分 | 優先度（瞬間的後悔の絶対値の降順）と厳密な再解析を実装し、テストで優先度の効果を確かめました（上位10%の誤差 0.957 対 先頭10% 0.819）。深い探索や別の Expert による再解析、キューの常駐は未実装です。 |
| complete-information向けcounterfactual learning | 未達 | 完全情報ゲームの Adapter（将棋・チェス等）が無く、学習の対象になりません。代替手の後悔の目標値 `alternative_regret_target` のみ作りました。 |
| imperfect-information exploitability評価 | 達成 | 情報集合ごとの最良応答で搾取可能性を計算します。Kuhn で参照の全列挙と一致（テスト）、Leduc で 288 情報集合でも計算できます。 |
| same-compute ablation | 達成 | ノード訪問数を揃えて比較します（Leduc、予算 30万で vanilla 0.118、CFR+ 0.034、DCFR 0.033）。対局基盤での比較は未実施です。 |
| held-out opponent評価 | 部分 | 学習に使わない固定方策（一様・常に先頭・常に末尾）との両座席の期待利得を求めます。AI Pool の相手は未接続です。 |
| checkpoint/versioning | 達成 | checkpoint は版（v1）、game の指紋、割引指数、反復数、ノード訪問数を書きます。途中再開は、止めない実行と文字列として完全に一致します（テスト）。 |
| AI Pool / League登録 | 未達 | `FIRST_LEAGUE_ROSTER.md` への登録と Registry への接続は、承認が必要なため行っていません。 |
| 賢者メリースライムExpert I/F | 部分 | `RegretExpertReport`（候補の後悔、行動確率、信頼度、困難局面、版）と検査を作りました。メリースライムの Engine へは未接続です（#16 の Engine 骨格に依存）。 |
| 汎用CFR Presetとの分離 | 部分 | namespace `kadoka::namida_golem` と `tools/namida_golem/` で分けました。Preset manifest（`cfr-generic`、technique、trainable）は既存の検査を通ります（テスト）。Preset のレジストリと保存先への書き出しは未実装です。 |

## 未確認の項目

- DCFR の割引指数 (3.0, -0.5, 2.0) は、Kuhn poker と Leduc poker の2ゲームでのみ選びました（#309 の仮値を実測で置き換えた値）。他のゲームでの再検証は未実施です。
- Leduc poker のゲーム値は約 -0.0093 と計算しましたが、文献値との照合は未確認です（規則の差の可能性）。
- 「実装着手仕様 v2」にある「初期値・内部型は提案、実装前に承認・既存コード照合を行う」は、承認が未了のため未確認です。
- 信頼度の式 `1 - (搾取可能性 / 一様戦略の搾取可能性)` と、困難局面の閾値 0.05 は、#309 の仮値です。

## 承認

- 承認: 未承認
