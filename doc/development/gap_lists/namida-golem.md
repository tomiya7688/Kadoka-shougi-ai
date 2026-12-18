# 欠落リスト: 涙のハートゴーレム（#309）

- 目的: #309 の完了条件16件について、実装の有無を一覧にします。
- 最終確認日: 2026-12-18
- 状態: 未承認（承認欄は空。主担当が Issue 本文の更新を確認し、日付を書く。D-49 に従う）
- 関連: [涙のハートゴーレム 設計書](../../ai/NAMIDA_GOLEM_V1.md)

## 要約

#309 の完了条件16件のうち、Kuhn poker の参照実装で確かめられるものを達成としました。Deep CFR の学習パイプライン、Mahjong 向け Adapter、リーグ登録、メリースライム I/F、同一計算量の ablation、held-out 評価は未実装です。Issue 本文には具体的な反復数や reservoir 数がなく、実装前の承認も求められているため、仮値を使った箇所は設計書に明記しました。

## 完了条件の照合

| 完了条件                                          | 状態  | 根拠 / 未達の理由                                                                                    |
| --------------------------------------------- | --- | --------------------------------------------------------------------------------------------- |
| 公式AI manifest                                 | 未達  | `official/` に manifest を作っていません。AI 本体の公式化は承認後の作業です。                                           |
| CFR/CFR+/DCFR reference benchmark             | 達成  | `KuhnCfrSolver`（vanilla / plus / discounted）。テストで搾取可能性とゲーム値 -1/18 を検査。Kuhn poker 規模に限ります。     |
| Deep CFR training pipeline                    | 未達  | ニューラル近似器・traversal・reservoir を未実装。                                                            |
| information-set対応                             | 部分  | Kuhn の12情報集合を `player:card:history` で表します。Game Adapter の一般化は未実装です。                            |
| regret / average-strategy model分離             | 達成  | `ArtifactKind` と別々の `TableArtifact` として直列化・読込。ニューラルモデルは対象外です。                                 |
| counterfactual dataset schema                 | 達成  | `CounterfactualRecord` と `validate_record`。永続化・データセット生成パイプラインは未実装です。                          |
| candidate provenance/confidence               | 部分  | 記録に source_engine・source_confidence・relabel_provenance を持たせました。複数の評価源の統合は未実装です。               |
| Active Regret Reanalysis                      | 未達  | 優先度付けと再解析の実行基盤が未実装です。                                                                         |
| complete-information向けcounterfactual learning | 未達  | 完全情報ゲームの adapter がありません。reach_probability を nullable にしたのみです。                                 |
| imperfect-information exploitability評価        | 達成  | 全純粋戦略の列挙による最良応答で搾取可能性を計算します（テストあり）。                                                           |
| same-compute ablation                         | 未達  | 対局基盤との接続がありません。                                                                               |
| held-out opponent評価                           | 未達  | 対戦相手の AI Pool と評価基盤が未接続です。                                                                    |
| checkpoint/versioning                         | 部分  | artifact に版（v1）・adapter 版・反復数を保存します。ソルバーの再開（resume）は未実装です。                                    |
| AI Pool / League登録                            | 未達  | `FIRST_LEAGUE_ROSTER.md` の登録がまだ無く、Registry への登録もありません。                                        |
| 賢者メリースライムExpert I/F                           | 未達  | 候補の後悔・代替価値を返す I/F を未実装です。                                                                     |
| 汎用CFR Presetとの分離                              | 部分  | `tools/namida_golem` と namespace `kadoka::namida_golem` で分けました。PRESET_CONTRACT_V1 との接続は未確認です。 |

## 未確認の項目

- Issue 本文の仮値（DCFR の割引指数など）は、本文に具体値がないため文献の既定値を仮値にしました（#309）。実測後に定義し直す必要があります。
- 「実装着手仕様 v2」にある「初期値・内部型は提案、実装前に承認・既存コード照合を行う」は、承認が未了のため未確認です。

## 承認

- 承認: 未承認
