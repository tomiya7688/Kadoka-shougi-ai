# 欠落リスト: 涙のハートゴーレム（#309）

- 目的: #309 の完了条件16件について、実装の有無を一覧にします。
- 最終確認日: 2026-12-18
- 状態: 未承認（承認欄は空。主担当が Issue 本文の更新を確認し、日付を書く。D-49 と D-53 に従う）
- 関連: [涙のハートゴーレム 設計書](../../ai/NAMIDA_GOLEM_V1.md)

## 要約

#309 の完了条件16件のうち、達成は7件、部分は8件、未達は1件です（照合は 2026-12-18、続編 [涙のハートゴーレム v1 続編](../../ai/NAMIDA_GOLEM_LEARNING_V1.md) の実測に基づく）。汎用の CFR、checkpoint の再開、最良応答による搾取可能性、同一計算量の比較、Preset レジストリ、Expert の抽象と直列化に加え、Deep CFR（Kuhn・Leduc で動作。精度は表より低い）、完全情報の反実仮想学習（三目並べの標本で模倣を上回る）、AI Pool と League（Registry・Rating・厳密な対戦表）を作りました。未達は公式 AI manifest（承認待ち）の1件です。公式 AI の ID での League 登録も承認待ちで、実験個体としての Registry 登録だけ済んでいるため部分です。GPU 実機での実行は、この環境に GPU が無く未検証です。

## 完了条件の照合

| 完了条件                                          | 状態  | 根拠 / 未達の理由                                                                                                                                                                                                     |
| --------------------------------------------- | --- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 公式AI manifest                                 | 未達  | 承認が未了です（D-51、欠落リストは未承認）。承認後に作ります。                                                                                                                                                                              |
| CFR/CFR+/DCFR reference benchmark             | 達成  | 参照実装 `KuhnCfrSolver` と汎用 `GenericCfrSolver`。Kuhn poker で参照と一致（テスト）、Leduc poker で CFR+ の収束を確認（テスト）。DCFR の割引指数は 7 ゲーム（追加の 5 つ）で計測し、採択値が全ゲームで最良ではないことまで記録しました。                                                    |
| Deep CFR training pipeline                    | 部分  | `tools/namida_learn/deep_cfr.py`（外部サンプリングの走査・貯水池・後悔ネット・平均戦略ネット・checkpoint の再開一致）。Kuhn（0.458 → 0.0225）と Leduc（2.38 → 0.31〜0.36）で学習が効くことを確認。同じ標本の表より精度が低く（Kuhn 0.0055、Leduc 0.114）、GPU 実機での実行と麻雀規模の検証は未了のため部分です。自動選択の割引指数は標本の重み t^alpha・t^gamma に写します（#309）。Kuhn の 3 seed の A/B では線形と差が出ず（続編の表）、Leduc での判定は未了です（#309）。 |
| information-set対応                             | 部分  | `GameRules` で任意の展開可能なゲームを与え、情報集合キーで束ねます（Kuhn 12、Leduc 288、Goofspiel 4 は 1474 など計 7 ゲーム）。完全記憶（perfect recall）は規則の作者の責任で、検査していません。麻雀の Adapter は未実装です。                                                            |
| regret / average-strategy model分離             | 達成  | `ArtifactKind` の別々の artifact（参照実装）。汎用版も後悔和と戦略和を別に保持。Deep CFR も `regret_net_p0.pt`・`regret_net_p1.pt`・`strategy_net.pt` を別ファイルで保存します。                                                                           |
| counterfactual dataset schema                 | 達成  | C++ の `CounterfactualRecord` と、完全情報向けの Python の `CounterfactualDataset`（nullable、NaN・-1 で欠損を持ち、npz に保存・読込）。C++ の記録の永続化パイプラインは未実装です。                                                                            |
| candidate provenance/confidence               | 部分  | 記録に source_engine・source_confidence・relabel_provenance、Python のデータに出所・信頼度・探索の深さを持たせました。評価源は厳密列挙と三目並べの厳密 minimax・雑音付き浅い評価のみで、実戦の複数 Engine の統合は未実装です。                                                            |
| Active Regret Reanalysis                      | 部分  | 優先度と厳密な再解析を実装（Leduc で上位10%の誤差 0.957 対 先頭10% 0.819）。完全情報の三目並べでは、後悔優先の再解析がランダム選択を上回らず、効果は出ませんでした（続編の表）。深い探索や別の Expert による再解析、キューの常駐は未実装です。                                                                       |
| complete-information向けcounterfactual learning | 部分  | `tools/namida_learn/counterfactual.py`（Game Adapter 無し）。三目並べの標本で、同一計算量の ON/OFF 比較を実測（続編）。将棋・チェスの実データと実戦の勝率での比較は未実施です。依存: 将棋の履歴付き局面・合法手・終局判定（#217）。                                                                                          |
| imperfect-information exploitability評価        | 達成  | 情報集合ごとの最良応答で搾取可能性を計算します。Kuhn で参照の全列挙と一致（テスト）、Leduc で 288 情報集合でも計算でき、Python の独立実装とも 1e-13 で一致します。                                                                                                               |
| same-compute ablation                         | 達成  | ノード訪問数を揃えて比較します（Leduc、予算 30万で vanilla 0.118、CFR+ 0.034、DCFR 0.033）。ニューラル近似と同じ標本の表の比較、反実仮想学習 ON/OFF の同一計算量の比較も続編に記録しました。対局基盤での比較は未実施です。                                                                         |
| held-out opponent評価                           | 部分  | 学習に使わない固定方策（一様・常に先頭・常に末尾）と古い checkpoint を AI Pool に入れ、両席の厳密な期待利得の対戦表を作ります。他の公式 AI は未実装のため、それらを相手にした評価は未了です。                                                                                                    |
| checkpoint/versioning                         | 達成  | 汎用版は版（v1）、game の指紋、割引指数、反復数、ノード訪問数を書き、途中再開は止めない実行と一致します（テスト）。Deep CFR も版・game の指紋・Adapter の版・設定を検査し、再開が一致します（テスト）。                                                                                             |
| AI Pool / League登録                            | 部分  | `tools/namida_golem/src/league_pool.cpp`。参加者（学習した戦略・古い checkpoint・固定方策）を個体 Registry へ登録し、総当たりで Rating と対戦表を作ります（テスト）。公式 AI の ID での登録と `FIRST_LEAGUE_ROSTER` への記載は承認が要るため未了です。                                  |
| 賢者メリースライムExpert I/F                           | 部分  | `RegretExpertReport` に加え、抽象 `Expert`、`RegretExpert`、報告の直列化と読込・検査を作りました（テスト）。メリースライムの Engine（#16）がこのリポジトリに無く、Engine からの呼び出しは未接続です。                                                                              |
| 汎用CFR Presetとの分離                              | 達成  | namespace `kadoka::namida_golem` と `tools/namida_golem/` で分け、Preset manifest（`cfr-generic`）の検査と、`PresetRegistry`（登録・検索・重複拒否・origin ごとの保存先の規則）を実装しテストしました。アプリからの選択と、レジストリの永続化は未実装です。                            |

## 未確認の項目

- DCFR の割引指数は固定の既定値にせず、学習するゲームでの自己計測（搾取可能性）で実行時に選びます（`select_discount_params`、テストあり）。学習の実行経路（`run_learning`、`run_deep_cfr`）に接続済みで、選んだ値は Deep CFR の標本の重み（t^alpha・t^gamma）にも入ります（#309）。線形との A/B の結果は続編を参照します。
- Leduc poker のゲーム値は約 -0.0093 と計算しましたが、文献値との照合は未確認です（規則の差の可能性）。
- 「実装着手仕様 v2」にある「初期値・内部型は提案、実装前に承認・既存コード照合を行う」は、承認が未了のため未確認です。
- 信頼度の式 `1 - (搾取可能性 / 一様戦略の搾取可能性)` と、困難局面の閾値 0.05 は、#309 の仮値です。
- Rating（勝敗数）は、チップの期待値で測るゲームでは強さの順位を反映しないことが Kuhn で分かりました。League の主指標は厳密な対戦表です。

## 承認

- 承認: 未承認
