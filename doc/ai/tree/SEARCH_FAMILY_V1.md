# 探索ファミリの共通設定と停止条件（v1）

- 目的: αβ・MCTS・Expectimax・Beam の4つの探索ファミリに共通の設定（計算予算・停止条件・信頼度）と、停止判定の規則を定めます。
- 状態: 一部実装（共通設定と停止条件はテスト付き、CMake に登録済み。代表ゲームの baseline と既存探索への接続は未実装）
- 最終確認日: 2026-12-23
- 親ページ: [αβ探索 v1](ALPHA_BETA_SEARCH_V1.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

探索ファミリは、同じ設定の型と同じ停止規則で比較・差し替えます。停止条件は、累計ノード数（計算予算）、探索深さ、信頼度の3つです。どのファミリも同じ判定関数を通すため、ゲームごとに探索の中身を同一にする必要はありません。ファミリ固有の処理（αβ の窓、MCTS の展開、chance node の期待値）は、各探索の step 関数の中に残します。

## 範囲

- 対象: `SearchFamily`、`FamilyConfig`、`Progress`、`decide_stop`、`visit_share_confidence`、`run_until_stop`、設定と経過の検査。
- 対象外: 各探索の中身（既存部品への接続は後続）、代表ゲームの baseline 計測、Game Adapter 契約（#208）、Technique Manifest（#209）。

## 探索ファミリ

| ファミリ       | 含むもの                                      | 既存部品                                                          | 状態                                                |
| ---------- | ----------------------------------------- | ------------------------------------------------------------- | ------------------------------------------------- |
| `alpha_beta` | Minimax・NegaMax・Alpha-Beta（反復深化、置換表、手順順序） | `tools/alpha_beta` の `AlphaBetaSearch`                         | 設定契約の型は実装済み。既存探索への接続は未実装（依存: #208）                |
| `mcts`       | MCTS・UCT・PUCT                             | `tools/tree_strategy` の `UctStrategy` / `PuctStrategy`（子選択）  | 信頼度の計算（`visit_share_confidence`）は実装済み。木の展開への接続は未実装（依存: #208） |
| `expectimax` | Expectimax・chance node                    | なし                                                            | 未実装（依存: #208 の chance event 契約、Game Adapter）          |
| `beam`       | Beam Search・best-first（幅の制御）               | `tools/pure_best_first_search` は幅の制御を持たない                      | 未実装（依存: #208 の共通 Strategy 契約）                     |

## 設定の契約

`FamilyConfig` は、どのファミリでも同じ項目を持ちます。

| 項目             | 意味                                             | 既定値 |
| -------------- | ---------------------------------------------- | --- |
| `family`       | 探索ファミリ                                         | `alpha_beta` |
| `max_nodes`    | 計算予算（累計ノード数）。1以上が必要                           | なし（必ず指定） |
| `max_depth`    | 深さの上限。未指定（nullopt）なら深さでは止めない。指定時は1以上         | 未指定 |
| `min_confidence` | 信頼度の閾値。未指定なら信頼度では止めない。指定時は0以上1以下の有限値 | 未指定 |

既定値を置かないのは、根拠になる baseline がまだ無いためです。`max_nodes` は呼び出し側が必ず指定し、`min_confidence` と `max_depth` は未指定のままにします。値は代表ゲームの baseline を取った後に決めます。

## 停止条件と信頼度

- `Progress` は、累計ノード数、到達深さ、信頼度を持ちます。
- 判定の順序は、計算予算、深さ、信頼度です。予算に達した探索は、他の条件を見ずに止めます。
- 信頼度は 0 以上 1 以下の有限値です。MCTS では `visit_share_confidence(最善の子の訪問数, 子の訪問数の合計)` を使います。αβ・Expectimax・Beam の信頼度は、各探索が定義する値を渡します。定義は未実装です（依存: #208 の evaluator / confidence 契約）。
- `run_until_stop` は、判定、step の実行、経過の検査を繰り返します。step の累計ノード数は必ず増える必要があります。増えない step は無限ループになるため拒否します。
- 予算は反復の前に判定するため、最後の反復で上限を超えることがあります。

## 規則

- 同じ設定と同じ経過なら、同じ停止理由と反復回数になります。乱数は使いません。
- 不正な設定（予算0、深さ0、信頼度の範囲外・非有限、未知のファミリ）は `invalid_argument` です。
- 経過の信頼度が範囲外なら `invalid_argument` です。
- step が空、深さが減る、ノード数が増えない場合は `invalid_argument` です。

## 未実施（依存先）

- 代表ゲーム（将棋、Othello、Tetris など）の baseline を取ること（依存: #208 の共通 Strategy 契約、対局ランナー）。
- 既存 `AlphaBetaSearch` と `UctStrategy` の探索ループを `run_until_stop` に接続すること（依存: #208）。
- Expectimax の chance node と Beam の幅制御（依存: #208、Game Adapter 契約）。
- ファミリごとの既定の `min_confidence` と `max_depth` の決定（依存: 上記 baseline）。

## 検査

`kadoka_search_family_test`（CTest 登録）で次を確かめます。

- 4つのファミリの識別名と、未知の値の拒否。
- 設定の不正値（予算0、深さ0、NaN や 1 超の信頼度、未知のファミリ）が拒否されること。
- 予算・深さ・信頼度の判定と、予算の優先。
- 訪問割合の信頼度の計算と不正入力の拒否。
- 同じ予算の設定を4つのファミリで回すと、同じ反復回数で止まること。
- MCTS の信頼度閾値、αβ の深さ上限で止まること。
- ノード数が増えない step、深さが減る step、空の step の拒否。
