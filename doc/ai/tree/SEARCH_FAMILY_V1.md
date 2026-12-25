# 探索ファミリの共通設定と停止条件（v1）

- 目的: αβ・MCTS・Expectimax・Beam の4つの探索ファミリに共通の設定（計算予算・停止条件・信頼度）と、停止判定の規則を定めます。
- 状態: 一部実装（共通設定・停止条件・Beam の幅制御・Strategy への包みと既定値はテスト付き、CMake に登録済み。代表ゲームの baseline と既存探索への接続は未実装）
- 最終確認日: 2026-12-25
- 親ページ: [αβ探索 v1](ALPHA_BETA_SEARCH_V1.md)
- 関連: [AI手法カタログと Strategy / Trainer 共通 I/F v1](../AI_TECHNIQUE_CATALOG_V1.md)（#205）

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
| `beam`       | Beam Search・best-first（幅の制御）               | `tools/pure_best_first_search` は幅の制御を持たない                      | 幅の制御の純粋関数 `beam_top_indices` は実装済み。探索への接続は未実装（依存: #208 の共通 Strategy 契約） |

## 設定の契約

`FamilyConfig` は、どのファミリでも同じ項目を持ちます。

| 項目             | 意味                                             | 既定値 |
| -------------- | ---------------------------------------------- | --- |
| `family`       | 探索ファミリ                                         | `alpha_beta` |
| `max_nodes`    | 計算予算（累計ノード数）。1以上が必要                           | なし（必ず指定） |
| `max_depth`    | 深さの上限。未指定（nullopt）なら深さでは止めない。指定時は1以上         | 未指定 |
| `min_confidence` | 信頼度の閾値。未指定なら信頼度では止めない。指定時は0以上1以下の有限値 | 未指定 |

`FamilyConfig` 自体には既定値を置きません。ファミリごとの仮の既定値は、次の `default_family_config` が返します。

## 既定値（仮。#210）

`default_family_config(family)` が返す値です。根拠になる baseline がまだ無いため、すべて仮の値です（#210）。代表ゲームの baseline を取った後に置き換えます。

| ファミリ | `max_nodes` | `max_depth` | `min_confidence` | 理由 |
| --- | --- | --- | --- | --- |
| `alpha_beta` | 2,000,000（#210 仮） | 6（#210 仮） | 未指定 | 反復深化の深さの目安。αβ は確信度を持たないため止めない |
| `mcts` | 20,000（#210 仮） | 未指定 | 0.9（#210 仮） | 最善の子が訪問の9割を占めたら止める。深さの概念が木の展開と揃わないため未指定 |
| `expectimax` | 500,000（#210 仮） | 4（#210 仮） | 未指定 | chance node は分岐が多いため、深さを浅くする |
| `beam` | 100,000（#210 仮） | 8（#210 仮） | 未指定 | 幅は未実装のため、深さで止める |

退けた案:

- 4ファミリで同じ既定値にする案。ファミリごとに1手あたりの探索量が桁違いなので退けます。
- `min_confidence` を 0.5 程度に下げる案。訪問割合が半分程度で止まると最善手が揺れるため退けます（未計測の判断。baseline で確かめます）。
- 既定の `max_nodes` を置かず、呼び出し側に必ず指定させる案（前版の方針）。Strategy として既定で呼べないため、仮の値を置いて #210 で置き換える方を採りました。

## Strategy への接続（#205 の契約）

`FamilyStrategy<State, Move>`（`kadoka/search_family/family_strategy.hpp`）は、#205 の `StrategyLike` を満たします。

- `name()` は `family_technique_id` の結果（例: `search.alpha_beta@1`）を返します。版は呼び出し側が渡します。
- 反復関数（`IterationFunction`）は、1反復分の最善手・評価・信頼度・使ったノード数・深さを返します。ファミリ固有の中身は反復関数の中に残します。反復関数は `remaining_nodes` を超えて使ってはいけません。超えた場合は `logic_error` にします。
- `decide` は、要求の `node_limit` と `depth_limit` を設定に取り込みます（短い方を採ります）。停止は `run_until_stop` に任せます。
- `time_limit` は未対応のため `invalid_argument` にします（#210 の後続で時計による停止を入れます）。
- `seed` は使いません。同じ設定と同じ反復関数なら同じ結果になります。
- `min_confidence` が 0 の設定は、最初の反復の前に止まるため拒否します。

## 作業の経緯（#210 の継続）

- 土台にした枝: `claude/ai-issue-210-w209n-1798025435`（3d71e3c、2026-12-23 11:34 UTC）。同じ Issue の枝のうち最新で、main の直後に1コミット進んでいたため採りました。もう一方の `claude/ai-issue-210-w126-1798022416`（2026-12-23 10:43 UTC）は古いため退けました（内容の比較はしていません）。
- #205 の契約: main には `tools/ai_technique` が無いため、`claude/ai-issue-205-cont-1798200000`（04f6cf6）を取り込みました。`FamilyStrategy` はこの契約に載せるため、依存の先に当たります。

## 停止条件と信頼度

- `Progress` は、累計ノード数、到達深さ、信頼度を持ちます。
- 判定の順序は、計算予算、深さ、信頼度です。予算に達した探索は、他の条件を見ずに止めます。
- 信頼度は 0 以上 1 以下の有限値です。MCTS では `visit_share_confidence(最善の子の訪問数, 子の訪問数の合計)` を使います。αβ・Expectimax・Beam の信頼度は、各探索が定義する値を渡します。定義は未実装です（依存: #208 の evaluator / confidence 契約）。
- `run_until_stop` は、判定、step の実行、経過の検査を繰り返します。step の累計ノード数は必ず増える必要があります。増えない step は無限ループになるため拒否します。
- 予算は反復の前に判定するため、最後の反復で上限を超えることがあります。

## Beam の幅制御

`beam_top_indices(scores, width)` は、候補の評価 `scores` から、評価の高い順に幅の数だけ候補の位置を返す純粋関数です。Beam Search や best-first で、次の層に残す候補を決めるために使います。

- 並び順は評価の降順です。同点は位置の小さい順にします（乱数を使わないため、同じ入力には同じ結果を返します）。
- 候補数が幅より少なければ、全候補の位置を返します。候補が空なら空を返します。
- 幅は `FamilyConfig` に入れません。Beam の幅は探索ごとに決めるため、呼び出し側が引数で渡します。幅の既定値は置きません（仮の値（#210）は baseline の後に決めます）。
- 評価が NaN や無限大、幅が0のときは `invalid_argument` にします。
- 探索の反復関数への接続（次の層の生成）は #208 の後続です。

## 規則

- 同じ設定と同じ経過なら、同じ停止理由と反復回数になります。乱数は使いません。
- 不正な設定（予算0、深さ0、信頼度の範囲外・非有限、未知のファミリ）は `invalid_argument` です。
- 経過の信頼度が範囲外なら `invalid_argument` です。
- step が空、深さが減る、ノード数が増えない場合は `invalid_argument` です。

## 未実施（依存先）

- 代表ゲーム（将棋、Othello、Tetris など）の baseline を取ること（依存: #208 の共通 Strategy 契約、対局ランナー）。
- 既存 `AlphaBetaSearch` と `UctStrategy` の探索ループを `run_until_stop` に接続すること（依存: #208）。
- Expectimax の chance node と、Beam の幅制御の探索への接続（依存: #208、Game Adapter 契約。幅の純粋関数は実装済み）。
- ファミリごとの既定値（上の表）の置き換え（依存: 上記 baseline）。
- `time_limit` による停止（依存: 時計の判定の設計）。
- 信頼度の定義の統一（αβ・Expectimax・Beam の信頼度は反復関数が返す値のみ。定義は #208 の confidence 契約）。
- StrategyEngine への接続（依存: #205 の StrategyEngine、#208 の Game Adapter）。

## 検査

`kadoka_search_family_test`（CTest 登録）で次を確かめます。

- 4つのファミリの識別名と、未知の値の拒否。
- 設定の不正値（予算0、深さ0、NaN や 1 超の信頼度、未知のファミリ）が拒否されること。
- 予算・深さ・信頼度の判定と、予算の優先。
- 訪問割合の信頼度の計算と不正入力の拒否。
- Beam の幅制御が評価の高い順・同点は位置の小さい順に並ぶこと、幅が候補より多い時と候補が空の時、幅0・NaN・無限大の拒否。

`kadoka_search_family_strategy_test`（CTest 登録）で次を確かめます。

- 識別子が `is_valid_technique_id` を満たすこと、不正な版の拒否。
- 4ファミリの既定値が契約を満たすこと。
- 計算予算での停止（累計ノード数・深さ・停止理由）。
- 要求の `node_limit` と `depth_limit` が設定より厳しい時に優先されること。
- 信頼度の閾値での停止。
- 合法手が空、`time_limit` あり、`min_confidence` が 0、0ノードの反復、合法手外の手の拒否。
- 同じ予算の設定を4つのファミリで回すと、同じ反復回数で止まること。
- MCTS の信頼度閾値、αβ の深さ上限で止まること。
- ノード数が増えない step、深さが減る step、空の step の拒否。
