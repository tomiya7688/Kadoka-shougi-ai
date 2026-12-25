# 共通AI契約 GameAdapter / Strategy / Trainer v1

- 目的: Shougi・Othello・Mahjong・Chess・Tetris で AI の思想を共有するため、ゲーム固有の盤面と規則（GameAdapter）と、AI の手法（Strategy・Trainer）を分ける共通契約を定めます。
- 状態: v1 仕様（契約のヘッダーと検査は実装済み。manifest 接続、chance 拡張、Evaluator・Router・Orchestrator は未実装）
- 最終確認日: 2026-12-25
- 関連文書: [Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)、[αβ探索 v1](tree/ALPHA_BETA_SEARCH_V1.md)、[Kadoka Best 構成 manifest v1](KADOKA_BEST_MANIFEST_V1.md)（Issue #205 の manifest 接続先）
- 実装: `tools/game_ai_contract/include/kadoka/game_ai/game_ai_contract.hpp`（ヘッダーのみ）、検査: `tests/game_ai_contract_test.cpp`（CTest 名 `game_ai_contract_test`）
- 対象外: 盤面型、合法手生成、個別ゲームの規則。これらは各ゲームの Adapter が持ち、この契約へ型を漏らしません。

## 目的と原則

完全情報ゲームだけを前提にせず、不完全情報（Mahjong の手牌）、確率事象（Mahjong の山、Tetris の出現順）、継続的な意思決定（Tetris）も拡張点として表します。共通層には将棋の型を置きません。手法は「観測と合法手から順位表を作る」だけを共通の形にし、学習は「データから checkpoint を作り、checkpoint から再開する」形にします。

## 契約

| 契約            | 要求する型・関数                                                                                                                     | 役割                                  |
| ------------- | ---------------------------------------------------------------------------------------------------------------------------- | ----------------------------------- |
| GameAdapter   | 型 State、Action（== で比較可能）、Observation。`legal_actions`、`apply`、`is_terminal`、`observe(state, viewer)`、`outcome(state, viewer)` | ゲーム固有の盤面と規則。観測は視点ごとに作る              |
| ActionScore   | action、score（有限値、大きいほど優先）、confidence（任意、0 以上 1 以下）                                                                           | 1 つの合法手の評価                          |
| Strategy      | `rank(observation, actions, budget)` が全合法手を score の降順に並べた順位表を返す                                                              | select・rank・evaluate の共通形。観測だけを受け取る |
| select_action | Strategy の順位表を `validate_ranking` で検査し、先頭の手を返す                                                                               | select の共通処理                        |
| Trainer       | `train(dataset, budget)` と `resume(checkpoint, dataset, budget)` が Checkpoint を返す                                            | データセットから checkpoint を作り、再開する        |
| ComputeBudget | time_limit_ms、node_limit（未指定は上限なし）、cancel_flag（任意の中断要求）                                                                      | 計算量の上限と中断。上限の強制は各実装の責務              |

### 不変条件

- `validate_ranking` は、順位表が合法手と同じ件数で、各合法手をちょうど 1 回含み、score が有限値で降順、confidence があれば 0 以上 1 以下であることを確かめます。違反は `std::logic_error` です。
- 合法手が空なら `select_action` は `std::invalid_argument` を投げます。
- Strategy は同じ seed と同じ入力に対して同じ順位表を返します（決定的）。seed は Strategy の構築時に受け取ります。
- `outcome` は終局状態でだけ呼びます。値は視点ごとの有限値で、勝敗ゲームは 1、0.5、0 などの値、得点ゲームは得点を使えます。
- Strategy は観測に含まれない盤面を見ません。

## 5ゲームの表現レビュー

レビューは本文の記述による机上確認です。第三者レビューは未実施です。

| ゲーム     | 情報       | 合法手と規則                                         | 終局と outcome       | 観測と chance                                      | 判定                |
| ------- | -------- | ---------------------------------------------- | ----------------- | ----------------------------------------------- | ----------------- |
| Shougi  | 完全情報     | legal_actions と apply で表す。千日手や持将棋は Adapter の規則 | 勝敗（1、0、0.5）       | observe は全体を返す。chance なし                        | 表現可能              |
| Othello | 完全情報     | パスも Action として表す。パスの判定は Adapter                | 石数の差、または勝敗        | observe は全体を返す。chance なし                        | 表現可能              |
| Chess   | 完全情報     | 合法手の判定（王手の回避など）は Adapter。手数規則も Adapter         | 勝敗、引き分け           | observe は全体を返す。chance なし                        | 表現可能              |
| Mahjong | 不完全情報    | 鳴き、リーチなどの規則は Adapter                           | 得点または順位（有限値）      | observe(state, viewer) で自分の手牌だけを返す。山の配牌は chance | 部分的。chance 拡張が未実装 |
| Tetris  | 完全情報（1人） | 1 手ごとのピース配置を Action とする                        | 終局までの得点（有限値、勝敗なし） | 出現順は chance。継続的な意思決定は Action の列で表す              | 部分的。chance 拡張が未実装 |

## 未実装（依存先）

- manifest 接続: 手法の manifest を #205 の共通 manifest に載せる部分。#205 の manifest schema が未実装のため未実装（依存: #205）。
- chance と hidden-information の拡張: Mahjong の山、Tetris の出現順を表す拡張 concept。対応ゲームの Adapter の実装が必要なため未実装（依存: 対応ゲームの Adapter 実装）。この契約には含めていません。
- Evaluator、Searcher、Router、Orchestrator: v1 では Strategy の rank と budget で代替し、個別の型は作っていません。必要になった時に別の仕様として定めます（依存: 手法の実装 Issue）。
- 軽量 Strategy の差し替えは、Nim の Adapter 上で Random と Greedy の 2 種類を使って検査しています。Shougi、Othello、Mahjong、Chess、Tetris の Adapter での動作は未実装（依存: 各ゲームの Adapter）。
- checkpoint の永続化、中断後の再開の保存形式: 契約は `resume` の関数形だけを定めます。保存形式は checkpoint 管理の設計で定めます（既存の checkpoint 管理の文書を参照）。

## 仕様不足（#208）

以下は Issue #208 の本文だけでは決まらず、推測で定めていない項目です。次の設計で決めます。

- Evaluator、Searcher、Router、Orchestrator の型: Issue の設計対象に含まれますが、役割と入出力の形が未定です。v1 では Strategy の rank で代替しています。
- manifest 接続の形式: 手法（Strategy・Trainer）を #205 の共通 manifest のどの項目に載せるか、項目名と schema が未定です（`KADOKA_BEST_MANIFEST_V1` は Raw・Integrated・Full の構成を扱います）。
- chance と hidden-information の concept の形式: Mahjong の山、Tetris の出現順をどの型で表すかが未定です。
- Tetris の継続的な意思決定の粒度: 1 手をピース配置とするか、回転や移動の単位とするかが未定です。
- 制限（ComputeBudget、DecisionLimits）の数え方と設定 hash への正規化は、下の「決定: DecisionLimits の規則」で決めました。

### 決定: DecisionLimits の規則（#208）

`DecisionLimits` は、AI 手法の共通契約（#205 の `AI_TECHNIQUE_CATALOG_V1` と `contract.hpp`。本書の更新時点では main に未取り込み）の、1 手の決定に与える制限です。`time_limit`、`node_limit`、`depth_limit` を持ち、未指定は上限なしです。#205・#209 の `TechniqueRegistration` への変換が待っていた、設定 hash の正規化規則を次のとおり決めます。正規化の関数（`DecisionLimits`、`limits_config_map`、`search_config_map`、`canonical_config_json`）は `game_ai_contract.hpp` に実装済みです。SHA-256 の計算は含みません。hash は #205 の `compute_config_hash` で計算し、その接続は #205 の完了後に行います。

#### 決定（案 B）

1. 3 つの hash は、キーと値がどちらも文字列の平らな map にし、[Kadoka Best 構成 manifest v1](KADOKA_BEST_MANIFEST_V1.md) の `config_hash` の規則で計算します。C++ の `compute_config_hash` が受け取る型と同じです。Python から作る場合も、値に数値、真偽値、入れ子を入れません。
2. 制限のキーは `limits.time_limit_ms`、`limits.node_limit`、`limits.depth_limit` です。値は先頭に 0 を付けない 10 進の整数の文字列です（0 は `"0"`）。未指定の制限はキーを入れません。負の時間は拒否します。
3. 各 hash の入力は次のとおりです。制限は、登録する個体の既定の制限を使います。

| hash                       | 入力                                  |
| -------------------------- | ----------------------------------- |
| `search_config_hash`       | 制限のキーと、手法の設定。手法の設定のキーは `limits.` で始めません |
| `time_control_config_hash` | 制限のキーだけ                             |
| `orchestrator_config_hash` | orchestrator の設定。orchestrator がなければ空 map |

4. 手法を構築する時に固定する設定（固定の seed を含む）は、手法の設定に含めます。`DecisionRequest` の `seed`、中断要求（`cancel_flag`）、局面、合法手、checkpoint は含めません。checkpoint は `model_id` と `model_version` で区別します。
5. 時間は 1 手の決定の呼び出し（`decide`、`rank`）の開始から測ります。`node_limit` は評価ノード数を数えます（`contract.hpp` の定義）。`ComputeBudget` の `time_limit_ms` と `node_limit` は、同じ意味で対応します。

例: 時間 1000 ミリ秒、ノード 10000、深さ未指定の場合、正規化した JSON は `{"limits.node_limit":"10000","limits.time_limit_ms":"1000"}` で、`time_control_config_hash` は `sha256:7957925584117861ed81213dfb5f37a2ec58d704be1fd1facfdfc9df3240ecf9` です。orchestrator がない場合の `orchestrator_config_hash` は `sha256:44136fa355b3678a1146ad16f7e8649e94fb4fc21fe77e8310c060f61caaff8a`（空 config の値）です。

#### 理由

- 「`search_config_hash` は `DecisionRequest` の制限と手法の設定、`time_control_config_hash` は制限の既定値の設定」という、カタログ 4.6 の対応表をそのまま満たします。
- `ParticipantRegistry` は 3 つの hash を必須とするため、orchestrator がない手法にも、定義済みの空 config の値を使えます。新しい特別な値を作りません。
- 値を文字列にすると、C++ と Python の hash が一致します。

#### 比較した案

| 案                                              | 根拠                                       | 依存                      | 既存契約との整合                             | 判定 |
| ---------------------------------------------- | ---------------------------------------- | ----------------------- | ------------------------------------ | -- |
| A: 制限を分ける（時間は time_control、ノードと深さは search）       | 名前の意味で分けると重複がありません                       | 既存の hash 関数だけ           | 4.6 の「時間制御は `SearchLimits` の既定値の設定」と合いません | 退けた |
| B: search は制限と手法の設定、time_control は制限（採用）         | 4.6 の対応表、`compute_config_hash` の型         | 既存の hash 関数だけ           | 合います。既存の型と Registry を変えません                 | 採用 |
| C: 制限を入れ子の JSON として、数値のまま 1 つの hash にまとめる | Python の `config_hash` は入れ子を扱えます（#209 の枝） | C++ の正規化の拡張が必要です        | C++ の `map<string,string>` と 3 つの hash の構成に合いません | 退けた |

- 未指定の制限に `"unlimited"` などの値を入れる案も退けました。未指定は上限なしという既存の定義を、キーの省略で表せるためです。
- 制限を `search_config_hash` にも入れるため、時間制御だけを変えると 2 つの hash が変わります。個体 ID は 3 つの hash すべてから作るため、個体の区別には影響しません。

## 完了確認

- `game_ai_contract_test` は、Nim の Adapter が GameAdapter を満たすこと、Random と Greedy の Strategy が Strategy を満たすこと、ToyTrainer が Trainer を満たすことを static_assert で確かめます。
- Greedy を先手にした石数が 4 の倍数でない対局は、すべて先手が勝つことを確かめます。Random と Greedy の入れ替えでも全局が終局し、両視点の結果が整合することを確かめます。
- 同じ seed の順位表が一致すること、重複した手と範囲外の確信度が `std::logic_error` になること、合法手が空の拒否、中断要求、`resume` と `train` の一致を確かめます。
- `kadoka_shogi_game_ai_contract` はヘッダーのみの INTERFACE ライブラリとして通常の C++ ビルドに含まれます。
