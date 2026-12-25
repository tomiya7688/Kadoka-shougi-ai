# 涙のハートゴーレム 後悔最小化コア v1

- 目的: 公式AI「涙のハートゴーレム」（Issue #309）の核として、選ばなかった手の後悔（regret）から方針を更新する CFR 系の部品と、反実仮想学習データの schema を提供します。
- 状態: 実装済み（テスト付き、CMake に登録済み）。将棋の本体統合、Deep CFR、リーグ登録、公式 manifest は未実装です。
- 最終確認日: 2026-12-25
- 親ページ: [AI の一覧（doc/ai）](../../README.md)
- Issue: #309（親 #205、関連 #16 #302）

> **この文書は日本語正本（canonical document）です。**

## 要約

涙のハートゴーレムは、実際に選んだ手だけを正解にせず、**選ばなかった候補の反実仮想の値**から後悔を作り、その後悔で方針を更新する AI です。本 v1 では次を作りました。

- regret matching と、CFR・CFR+・DCFR の更新則（`RegretVariant`）。
- Kuhn ポーカーを使う CFR の参照実装 `KuhnCfrSolver`。ゲーム値と exploitability（最良応答との差）を厳密に測れます。
- 累積後悔（regret model）と平均戦略（average strategy model）を別の artifact として保存・読み込みし、途中から再開できる仕組み。
- 反実仮想学習データの schema、評価の出どころと信頼度（provenance / confidence）、後悔の目標の生成。実際に選んだ手は目標にしません。
- Active Regret Reanalysis の優先度付き選択と、呼び出し側の評価関数で指定手を再解析して評価を更新する `relabel_sample`（将棋エンジンへの接続は未実装）。
- 人が編集する手動の調整シート。読み込みは明示的に呼んだ時だけで、学習は値を書き換えません。

## 学習の扱い（主担当の判断）

Issue #309 は、対局の経験から方針を改善し続ける AI です（「戦略そのものを改善し続ける」「League評価」「strength gate 通過時のみ昇格」）。ここでいう学習は機械学習に限りません。CFR の後悔の累積は、自己対局の結果から方針を変える学習そのものです。そのため本 AI は学習のある AI として扱います。

- 学習の本体は `KuhnCfrSolver::iterate` の反復です。反復の結果で後悔と平均戦略が変わります。
- 数値（割引指数・再解析の件数）は、リーグ対局の結果を見て人が `TuningSheet` を書き換えて与えます。コードは値を自動で変えません。
- 採用の判断（昇格の閾値）は、同一条件の未学習評価との比較で実測後に決めます。本 v1 では閾値を定めません。

## 仕様（Issue の意図から決めた案）

Issue には DCFR の割引指数、再解析の件数、優先度の式が書かれていません。以下は Issue の意図に沿う最も妥当な案です。承認欄の主担当承認を受けた案として扱います。

| 項目         | 決めた案                        | 根拠                                 | 状態                       |
| ---------- | --------------------------- | ---------------------------------- | ------------------------ |
| DCFR の割引指数 | alpha=1.5, beta=0, gamma=2  | DCFR 論文（Brown & Sandholm 2019）の推奨値 | 論文の既定値。実測で変える場合は調整シートで行う |
| 正の後悔の割引    | t^alpha / (t^alpha + 1)     | DCFR の定義                           | 実装済み                     |
| 負の後悔の割引    | t^beta / (t^beta + 1)       | DCFR の定義                           | 実装済み                     |
| 平均戦略の割引    | (t / (t + 1))^gamma を累積へ掛ける | DCFR の定義                           | 実装済み                     |
| CFR+ の平均戦略 | 反復番号 t で重み付け                | CFR+ の定義                           | 実装済み                     |
| 再解析の件数     | 16 件                        | 仮の値 #309。実測後に確定                    | 仮                        |
| 再解析の優先度    | 最大後悔 × (1 - 信頼度)            | 大きな後悔かつ信頼度の低い局面を先に検証する             | 仮の式 #309。実測後に見直す         |
| 後悔の目標      | max(0, 候補の値 - 実際の手の値)       | Issue の「後悔の定義」                     | 実装済み                     |
| 目標の信頼度     | 両評価の信頼度の小さい方                | 浅い推測と高品質な再解析を同一視しない                | 実装済み                     |
| 代用値        | 作らない（欠損は欠損のまま）              | Issue の「未探索代替は欠損」                  | 実装済み                     |

## 反実仮想学習データの schema

`CounterfactualSample` は次の項目を持ちます。完全情報ゲームでは情報集合と到達確率を `nullopt` にし、値を捏造しません。

- `game`、`state_ref`、`model_version`、`legal_candidates`（重複なし）、`actual_action`。
- `information_set_ref`、`reach_probability`（不完全情報だけ。完全情報では空）。
- 候補ごとの `CandidateEvaluation`。評価値（未探索なら空）、出どころ（`CandidateSource`）、信頼度 [0,1]、探索のノード数・深さ・時間（任意）、来歴（任意）。

検査は `validate_counterfactual_sample` で行い、契約違反は `std::invalid_argument` にします。

## 同梱の実装

| 対象                   | 場所                                                                                                                         |
| -------------------- | -------------------------------------------------------------------------------------------------------------------------- |
| 更新則・表・artifact・調整シート | `tools/tears_golem/include/kadoka/tears_golem/regret_core.hpp`、`tools/tears_golem/src/regret_core.cpp`                     |
| Kuhn CFR 参照実装        | `tools/tears_golem/include/kadoka/tears_golem/kuhn_cfr.hpp`、`tools/tears_golem/src/kuhn_cfr.cpp`                           |
| 反実仮想目標・再解析の優先度       | `tools/tears_golem/include/kadoka/tears_golem/counterfactual_target.hpp`、`tools/tears_golem/src/counterfactual_target.cpp` |
| 試験                   | `tests/tears_golem_test.cpp`（CTest 名 `tears_golem_test`）                                                                   |

CMake の登録名は `kadoka_tears_golem` です。標準ライブラリだけに依存します。

## artifact の形式

- regret model: 1行目 `KTG-REGRET-ARTIFACT\t1`、続けて `game_adapter`、`variant`、`iteration` の meta 行、`entry\t<識別子>\t<値 値 ...>` の行。
- average strategy model: 同じ形式で、先頭が `KTG-AVERAGE-ARTIFACT\t1`。
- 値は `%.17g` で書くため、往復で値が変わりません。末尾の改行が無い（切り詰め）、版ヘッダの違い、識別子の重複、負の平均戦略、NaN は拒否します。
- 再開は `KuhnCfrSolver::restore` で両方の artifact から行います。途中保存して再開した結果と、続けて実行した結果の artifact は完全に一致します（試験で確認）。

## 試験結果（Kuhn ポーカー）

5000 反復の結果（ゲーム値の既知値は -1/18 ≒ -0.0556）。

| 更新則        | ゲーム値     | exploitability |
| ---------- | -------- | -------------- |
| vanilla    | -0.05551 | 0.00233        |
| cfr_plus   | -0.05572 | 0.00194        |
| discounted | -0.05557 | 0.00107        |

試験の閾値は、ゲーム値が既知値から 0.01 以内、exploitability が 0.01 未満です。

## 完了条件の状態（Issue #309）

- [ ] 公式AI manifest: 未実装（公式登録は後続）。
- [x] CFR/CFR+/DCFR reference benchmark: Kuhn で収束を確認（上の表）。
- [ ] Deep CFR training pipeline: 未実装（後続）。
- [x] information-set対応: 手札と履歴の識別子で表す（Kuhn の範囲）。
- [x] regret / average-strategy model分離: 別の artifact で保存・読み込み。
- [x] counterfactual dataset schema: `CounterfactualSample` と検査。
- [x] candidate provenance/confidence: 候補ごとに持ち、目標へ引き継ぐ。
- [~] Active Regret Reanalysis: 優先度付きの選択と、評価関数を与える `relabel_sample` まで。将棋エンジンによる再解析の実行は未実装（依存: 将棋アダプタと探索エンジン接続）。
- [ ] complete-information向けcounterfactual learning: 将棋への統合は未実装（schema と目標生成のみ）。
- [~] imperfect-information exploitability評価: Kuhn で厳密に測定。Mahjong のアダプタは未実装。
- [ ] same-compute ablation: 未実装。
- [ ] held-out opponent評価: 未実装。
- [~] checkpoint/versioning: artifact と版ヘッダ、再開の一致まで。チェックポイントの世代管理は未実装。
- [ ] AI Pool / League登録: 未実装。
- [ ] 賢者メリースライムExpert I/F: 未実装。
- [~] 汎用CFR Presetとの分離: 本 AI の部品は `kadoka::tears_golem` に閉じています。汎用 Preset としての公開は未実装です。

## 未解決点

- 将棋（完全情報）への統合、relabel、再解析の実行、リーグとの接続は後続の作業です。
- 再解析の件数と優先度の式は仮です（#309）。採用条件の閾値は実測後に定めます。
- Deep CFR のニューラル近似器と、同一計算量の ablation は未着手です。

## 仕様不足（#309）

次の項目は、依存先の未実装部分を待つため本 v1 には書きません。推測の値は置きません。

- 公式AI manifest: 依存: 公式AIの登録仕様（#16、#302 の Preset/Trainer 分離の後）。
- Deep CFR training pipeline: 依存: ニューラル近似器と学習基盤（Issue 本文の Deep CFR 構成候補の確定）。
- complete-information向けcounterfactual learning（将棋統合）: 依存: 将棋の Game Adapter と履歴付き局面（#217）、多エンジン relabel の接続。
- Active Regret Reanalysis の実行: 依存: 将棋の探索エンジンへの接続（`relabel_sample` の評価関数に渡す実装）。再解析の件数・優先度の式は仮（上の表）。
- same-compute ablation / held-out opponent評価: 依存: AI Pool と対局基盤（#302 の方針、League）。同一計算量の予算の単位（時間・ノード・反復）は未定。
- AI Pool / League登録と賢者メリースライムExpert I/F: 依存: League 基盤と Meta-AI（#16）。
- checkpoint の世代管理: 依存: 学習の保存先と世代の方針（#498 #500 の学習契約）。

## 承認

承認: 主担当 / 承認日: 2026-12-22

## 検証

- `ctest --test-dir build -R tears_golem` で `tears_golem_test` が通ること。
- 再解析の relabel は、未選択候補の評価が既存より信頼度の高い再解析で置き換わること、低い信頼度では残ること、元の学習データが変わらないこと、合法手外・出どころ違いを拒否することを確認します。
- 試験は、未選択候補からの後悔、完全情報の空項目、信頼度の付与、regret model と average model の分離、再開の一致、exploitability の収束、artifact の拒否を確認します。
