# 探索ファミリの共通設定と停止条件（v1）

- 目的: αβ・MCTS・Expectimax・Beam の4つの探索ファミリに共通の設定（計算予算・停止条件・信頼度）と、停止判定の規則を定めます。
- 状態: 一部実装（共通設定・停止条件（時間の上限を含む）・Strategy への包み（time_limit の時計停止を含む）と既定値はテスト付き、CMake に登録済み。代表ゲームの baseline と既存探索への接続は未実装）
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
| `beam`       | Beam Search・best-first（幅の制御）               | `tools/pure_best_first_search` は幅の制御を持たない                      | 未実装（依存: #208 の共通 Strategy 契約）                     |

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
- `time_limit` は `max_time` の上限として取り込みます（短い方を採ります）。1ms 未満は `invalid_argument` です（#210）。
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
- 時間の上限（`max_time`、ミリ秒、1ms 以上）は、停止条件の中で最後に判定します。経過時間（`Progress::elapsed`、0 以上）は呼び出し側が計測して渡します。判定関数の中では時計を読みません。経過時間は減らないことが必要で、減る step は `invalid_argument` です（#210）。
- 時間の判定を最後にするのは、ノード数・深さ・信頼度だけで決まる停止が、時計の値に依らず同じ結果になるためです。時間の上限を先に判定する案は、同じ設定でも実行速度で止まる理由が変わるため退けました。
- `FamilyStrategy::decide` の `time_limit` は、decide の開始から `steady_clock` で測り、各反復の後に `Progress::elapsed` へ入れます。時計を読むのは `decide` だけで、判定関数は読みません（#210）。
- 反復の途中では止まりません。上限を反復1回分の時間だけ超えることがあります。反復関数に期限を渡す契約は未実装です（依存: #208）。

## 規則

- 同じ設定と同じ経過なら、同じ停止理由と反復回数になります。乱数は使いません。
- 不正な設定（予算0、深さ0、信頼度の範囲外・非有限、未知のファミリ）は `invalid_argument` です。
- 経過の信頼度が範囲外なら `invalid_argument` です。
- step が空、深さが減る、ノード数が増えない場合は `invalid_argument` です。

## 未実施（依存先）

- 代表ゲーム（将棋、Othello、Tetris など）の baseline を取ること（依存: #208 の共通 Strategy 契約、対局ランナー）。
- 既存 `AlphaBetaSearch` と `UctStrategy` の探索ループを `run_until_stop` に接続すること（依存: #208）。
- Expectimax の chance node と Beam の幅制御（依存: #208、Game Adapter 契約）。
- ファミリごとの既定値（上の表）の置き換え（依存: 上記 baseline）。
- 信頼度の定義の統一（αβ・Expectimax・Beam の信頼度は反復関数が返す値のみ。定義は #208 の confidence 契約）。
- StrategyEngine への接続（依存: #205 の StrategyEngine、#208 の Game Adapter）。

## 仕様不足（#210）

完了条件（共通設定・停止条件・confidence・compute budget 対応の定義と、代表ゲームでの baseline）のうち、次は依存先の仕様が無いため未完了です。

- 代表ゲームの baseline: 対局ランナーと Game Adapter の共通契約（#208）が必要です。必要な仕様は、局面の合法手列挙、終局判定、対局の勝敗と手数の記録、同じ予算での複数ファミリの対戦方法です。
- αβ・MCTS の既存探索ループの `run_until_stop` への接続: #208 の evaluator / confidence 契約が必要です。必要な仕様は、各反復が使ったノード数を返す規則と、MCTS の訪問数の取り方です。
- Expectimax の chance node と Beam の幅制御: #208 の chance event 契約と Game Adapter 契約が必要です。必要な仕様は、確率的な分岐の表現と、各深さで残す候補数の決め方です。
- 既定値の置き換え（上の表の仮の値）: 上の baseline が必要です。現状の値はすべて #210 の仮の値です。
- `FamilyStrategy::decide` の `time_limit` による途中停止: 反復の境界での停止は実装済みです。反復の途中で止めるには、反復関数に期限を渡す契約が必要です（依存: #208 の Strategy 契約）。
- 信頼度の統一定義: #208 の confidence 契約が必要です。

## 検査

`kadoka_search_family_test`（CTest 登録）で次を確かめます。

- 4つのファミリの識別名と、未知の値の拒否。
- 設定の不正値（予算0、深さ0、NaN や 1 超の信頼度、未知のファミリ）が拒否されること。
- 予算・深さ・信頼度の判定と、予算の優先。
- 時間の上限の判定、時間が最後に判定されること、0ms・負の経過・減る経過時間の拒否。
- 訪問割合の信頼度の計算と不正入力の拒否。

`kadoka_search_family_strategy_test`（CTest 登録）で次を確かめます。

- 識別子が `is_valid_technique_id` を満たすこと、不正な版の拒否。
- 4ファミリの既定値が契約を満たすこと。
- 計算予算での停止（累計ノード数・深さ・停止理由）。
- 要求の `node_limit` と `depth_limit` が設定より厳しい時に優先されること。
- 信頼度の閾値での停止。
- 要求の `time_limit` での停止（反復の境界で計測した経過時間による `time_limit_reached`、反復1回分のノード数）。
- 合法手が空、`time_limit` が 0ms、`min_confidence` が 0、0ノードの反復、合法手外の手の拒否。
- 同じ予算の設定を4つのファミリで回すと、同じ反復回数で止まること。
- MCTS の信頼度閾値、αβ の深さ上限で止まること。
- ノード数が増えない step、深さが減る step、空の step の拒否。
