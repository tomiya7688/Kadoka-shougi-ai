# 共通AI契約 GameAdapter / Strategy / Trainer v1

- 目的: Shougi・Othello・Mahjong・Chess・Tetris で AI の思想を共有するため、ゲーム固有の盤面と規則（GameAdapter）と、AI の手法（Strategy・Trainer）を分ける共通契約を定めます。
- 状態: v1 仕様（契約、将棋・オセロ・チェス・テトリスの Adapter、将棋の StrategyEngine は実装済み。麻雀の Adapter は仕様不足で未実装（#208）。manifest 接続は #205、Searcher は #210 待ち）
- 最終確認日: 2026-12-28
- 関連文書: [Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md)、[αβ探索 v1](tree/ALPHA_BETA_SEARCH_V1.md)、[Kadoka Best 構成 manifest v1](KADOKA_BEST_MANIFEST_V1.md)（Issue #205 の manifest 接続先）
- 実装: `tools/game_ai_contract/include/kadoka/game_ai/`（ヘッダーのみ。契約は `game_ai_contract.hpp`）、検査: `tests/game_ai_contract_test.cpp`、`tests/game_ai_adapters_test.cpp`
- 契約の共通部分の対象外: 盤面型、合法手生成、個別ゲームの規則。これらは各ゲームの Adapter が持ち、`game_ai_contract.hpp` へ型を漏らしません。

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
| Shougi  | 完全情報     | legal_actions と apply で表す。千日手や持将棋は Adapter の規則 | 勝敗（1、0、0.5）       | observe は全体を返す。chance なし                        | 実装済み（下の「実ゲームの Adapter」） |
| Othello | 完全情報     | パスも Action として表す。パスの判定は Adapter                | 石数の差、または勝敗        | observe は全体を返す。chance なし                        | 実装済み（下の「実ゲームの Adapter」） |
| Chess   | 完全情報     | 合法手の判定（王手の回避など）は Adapter。手数規則も Adapter         | 勝敗、引き分け           | observe は全体を返す。chance なし                        | 実装済み（下の「実ゲームの Adapter」） |
| Mahjong | 不完全情報    | 鳴き、リーチなどの規則は Adapter                           | 得点または順位（有限値）      | observe(state, viewer) で自分の手牌だけを返す。山の配牌は chance | 型で表現可能。実ゲームの Adapter は仕様不足で未実装（#208） |
| Tetris  | 完全情報（1人） | 1 手ごとのピース配置を Action とする                        | 終局までの得点（有限値、勝敗なし） | 出現順は chance。継続的な意思決定は Action の列で表す              | 実装済み（下の「実ゲームの Adapter」） |

## 実ゲームの Adapter（#208）

| 型 | ヘッダー | 手と規則 | outcome（視点 0 は先手） |
| --- | --- | --- | --- |
| `ShogiAdapter` | `shogi_adapter.hpp` | 合法手は将棋 Core。State は局面の履歴で、千日手、連続王手、500 手持将棋も Core で裁定します | 勝ち 1、負け 0、引き分け 0.5 |
| `OthelloAdapter` | `othello_adapter.hpp` | 8x8。置けない側はパス（64）。両者とも置けなければ終局 | 石数で 1、0、0.5 |
| `ChessAdapter` | `chess_adapter.hpp` | FEN から作成可能。キャスリング、アンパッサン、昇格、詰み、手詰まり、戦力不足（キング以外なし、小駒 1 枚、同色升のビショップだけ） | 勝ち 1、負け 0、引き分け 0.5 |
| `TetrisAdapter` | `tetris_adapter.hpp` | 10x20。1 手は回転と列を選ぶ真上からの落下。出現は chance node | 消した行数 |

- 入玉宣言と合意による持将棋は指し手ではないため、`ShogiAdapter` の合法手に含めません（Runtime の責務）。
- チェスの 50 手と同一局面 3 回は、申告を待たず引き分けにします。自動対局に申告の手がないためです。申告の手を足す案は、他ゲームにない Action の種類が増えるため退けました。
- テトリスの 10x20、7 種が独立で等確率の出現、行数だけの得点、回し入れ・先読み・7-bag なしは仮の規則です（#208）。
- オセロの outcome は石差ではなく勝敗にします。他の 2 人ゲームと同じ尺度で扱うためです。
- `game_ai_adapters_test` は、将棋（深さ 3 は 25470）、オセロ（深さ 6 は 8200）、チェス（3 局面）の末端局面数を既知の値と照合します。

### 決定: 将棋の StrategyEngine（#208）

`shogi_strategy_engine.hpp` の `ShogiStrategyEngine` は、#205 のカタログ 4.5（枝 `claude/ai-issue-205-w57-1798424948`、本書の更新時点では未取り込み）の「`Engine` を継承し、Strategy の結果を `SearchResult` へ変換する」という決定に従います。

| 項目 | 採用した案 | 理由 | 退けた案と理由 |
| --- | --- | --- | --- |
| Strategy の呼び出し | 本書の `rank` を呼ぶ | 取り込み済みの契約です。`decide` を持つ #205 の `contract.hpp` はまだありません（依存: #205） | `decide` の型をここで作る案。#205 の型と二重定義になります |
| `score_cp` への丸め | 四捨五入し、int32 の範囲に収める | 範囲外の値でも未定義動作になりません | 切り捨て。負の値で丸めの向きが偏ります |
| 合法手がない時 | `EngineAction::Resign` | 既存の `EngineAction` だけで表せます | 例外。履歴の千日手などで対局側が落ちます |
| 制限 | 時間（負は 0）とノード数を `ComputeBudget` へ渡す | 項目が対応します | 深さは `ComputeBudget` に項目がないため渡しません |

## 未実装（依存先）

- manifest 接続: 手法の manifest（#205 の `TechniqueRegistration`、#209 の JSON schema）から登録する部分。どちらも main にないため未接続です（依存: #205、#209）。共通 Registry 側の設定 hash は下の決定で実装済みです。
- Mahjong の Adapter: 規則（役、点数、鳴き、局の進行）が未定のため未実装（#208）。hidden-information の型の検査は検証用の小さなゲームで行っています。
- Searcher の型: v1 では Strategy の rank と budget で代替します（依存: #210 の探索ファミリ）。
- 軽量 Strategy の差し替えは、Nim の Random と Greedy に加え、実装した 4 ゲームの Adapter で「先頭を選ぶ」と「乱数」の 2 種類を使って検査しています。Mahjong は未実施です（#208）。
- checkpoint の永続化、中断後の再開の保存形式: 契約は `resume` の関数形だけを定めます。保存形式は checkpoint 管理の設計で定めます（既存の checkpoint 管理の文書を参照）。

## 仕様不足（#208）

以下は Issue #208 の本文と既存の設計書だけでは決まらず、推測で定めていない項目です。

- Searcher の型: 探索に状態の `apply` が必要かは #210 の探索方式で決まります。v1 では Strategy の rank で代替し、型の形は #210 で定めます（依存: #210）。判断の根拠は下の「Searcher と Tetris の粒度」を参照。
- manifest 接続の形式: 手法（Strategy・Trainer）を #205 の共通 manifest のどの項目に載せるか、項目名と schema が未定です（`KADOKA_BEST_MANIFEST_V1` は Raw・Integrated・Full の構成を扱います）。main に #205 の `AI_TECHNIQUE_CATALOG_V1` と `contract.hpp` がないため接続できません（依存: #205）。
- Mahjong の規則: どのルール（役、符と点数の計算、赤牌、鳴き、流局、半荘の進行）を Adapter にするかが、Issue の本文と設計書のどこにもありません。推測では定めません（#208）。
- Orchestrator の重み付き ensemble、計算資源の配分、fallback: 配分の規則と重みの根拠がまだありません（依存: #213）。

## 決定（#208）

各項目は 2 案を比べて決めました。宣言は `game_ai_contract.hpp`、検査は `game_ai_contract_test` にあります。

| 項目 | 採用した案 | 理由 | 退けた案と理由 |
| --- | --- | --- | --- |
| chance node の表現 | Adapter の追加契約 `ChanceGameAdapter`。`chance_outcomes(state)` と `apply_chance(state, event)` を持ち、事象は `ChanceEvent` 型です | 完全情報ゲームの `GameAdapter`・`Strategy` を変えずに追加できます。探索ファミリ（#210）の Expectimax が分岐を直接読めます | 事象を特別な席の `Action` にする案。`Action` に指し手と事象が混ざり、`Strategy` が事象を選べる形になります |
| chance の確率の型 | 整数の重み `ChanceOutcome::weight`（確率は重み / 合計） | 山の残り枚数や出現順の候補をそのまま書けます。丸めの許容誤差を決めずに検査できます | `double` の確率。合計が 1 かを調べる許容誤差が必要で、処理系による丸めの差も出ます |
| hidden-information の表現 | `observe` はそのまま使い、`HiddenInformationGameAdapter` の `sample_state(observation, viewer, seed)` で矛盾しない状態を 1 つ抽出します | 引数に真の状態を取らないため、「Strategy は観測に含まれない盤面を見ない」を保てます。seed で再現できます | 矛盾しない状態の全列挙と確率を返す案。Mahjong の手牌と山では組み合わせが多すぎます |
| Evaluator の型 | 観測 1 つの評価 `evaluate(observation, budget) -> Evaluation` | 合法手ごとの順位付けは `Strategy::rank` が既に表すため、重ならない役割にします | 合法手ごとの評価列を返す案（`BadMoveEvaluator` の形）。`rank` と同じ役割になります。badness は「高いほど危険」なので、接続する時は Adapter で符号を明示して変換します |
| confidence の型 | `std::optional<double>`（0 以上 1 以下、評価値自体の確信度） | `ActionScore` と同じ形で、`BadMoveEvaluator` の confidence の意味と合います。uncertainty は [Confidence / Uncertainty Scorer v1](CONFIDENCE_SCORER_V1.md) と同じ `1 - confidence` です | confidence と uncertainty の 2 項目を持つ型。同じ情報を二重に持ち、食い違いを検査する必要が出ます |
| Router の型 | `route(observation, actions, budget)` が手法の番号を返します | テンプレートの concept のままで、型消去を使わずに手法を切り替えられます | 選んだ Strategy の参照を返す案。型の異なる手法を 1 つの戻り値にするため、型消去が必要です |
| Orchestrator の型 | Orchestrator は `Strategy` を満たします。参照実装は `RoutedOrchestrator` です | 単体の手法と差し替えでき、`select_action` と順位表の検査をそのまま使えます | 専用の concept を作る案。対局側が 2 種類の呼び出し口を持つ必要があります |

- chance node では `legal_actions` が空を返し、chance node でない状態（終局を含む）では `chance_outcomes` が空を返します。`validate_chance_outcomes` は空、重み 0、合計の超過、事象の重複を `std::logic_error` にします。
- `sample_consistent_state` は、抽出した状態の観測が入力と一致しなければ `std::logic_error` にします。抽出の確率分布は Adapter が定めます。
- `Evaluation::value` の尺度は Evaluator ごとに異なり、手法の間で直接比べません。
- `RoutedOrchestrator` は、範囲外の番号を `std::logic_error` にします。`ComputeBudget` は選んだ手法へそのまま渡します。
- 制限（ComputeBudget、DecisionLimits）の数え方と設定 hash への正規化は、次の節で決めました。

### 決定: Searcher と Tetris の粒度（#208）

| 項目 | 採用した案 | 理由 | 退けた案と理由 |
| --- | --- | --- | --- |
| Tetris の継続的な意思決定の粒度 | 1 手 = 1 ピースの配置（回転・列・落下を含む完成形）。出現順は `ChanceGameAdapter` の chance で表す | 合法手は有限で数十件程度のため全列挙でき、1 回の `rank` で全手を比べられます。手の評価尺度（配置の良さ）が手の段階で変わりません | 回転・移動の単位ごとに手を分ける案。途中のピース（落下中の状態）を State と Observation に持つ必要があり、途中の手同士を `rank` が比べることになります |
| Searcher の型 | v1 では型を追加せず、Strategy の rank で代替する（依存: #210） | 探索に状態の `apply` が要るかは #210 の探索方式で決まります。今決めると消費者がないまま形が固定されます。Strategy は観測だけを受けるため、探索が盤面を読む形は「Strategy は観測に含まれない盤面を見ない」と衝突する可能性があり、#210 で別途検討します | (a) `search(adapter, state, budget)` を今定義する案。消費者がなく、観測の境界と衝突します。(b) Strategy に `search` を足す案。`rank` と役割が重なります |

- Tetris の 1 手が 1 ピースの配置のため、「継続的な意思決定」は Action の列（ピースごとの配置）で表します。終局の得点は `outcome` が返します。
- Searcher の型は #210 の完了時に決めます。それまでの v1 の利用は `rank` と `ComputeBudget` だけです。

### 決定: DecisionLimits の規則（#208）

`DecisionLimits` は、AI 手法の共通契約（#205 の `AI_TECHNIQUE_CATALOG_V1` と `contract.hpp`。本書の更新時点では main に未取り込み）の、1 手の決定に与える制限です。`time_limit_ms`、`node_limit`、`depth_limit` を持ち、未指定は上限なしです。#205・#209 の `TechniqueRegistration` への変換が待っていた、設定 hash の正規化規則を次のとおり決めます。正規化の関数（`DecisionLimits`、`limits_config_map`、`search_config_map`、`canonical_config_json`）は `game_ai_contract.hpp` に実装済みです。SHA-256 の計算は含みません。hash は Kadoka Best の `kadoka::best::compute_config_hash`（`tools/kadoka_best/include/kadoka/best/manifest.hpp`、main に存在）で計算し、`game_ai_contract_test` が本書の例の hash 値と一致することを確かめます。`ParticipantRegistry` に登録するための 3 つの hash は、次の節の `strategy_config_hashes` で作ります。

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

### 決定: 共通 Registry への接続口（#208）

`strategy_config_hashes.hpp` の `strategy_config_hashes(limits, technique_settings, orchestrator_settings)` が、`kadoka::best::Participant` と同じ名前の 3 つの設定 hash を返します。呼び出し側は family、model_id、model_version、layer、kind を設定し、`participant_id` で ID を作って `ParticipantRegistry` に登録します。

| 案 | 理由と判定 |
| --- | --- |
| A: 3 つの hash だけを返す（採用） | main にある `compute_config_hash` と `Participant` だけで作れます。#205 の `TechniqueRegistration` も同じ 3 項目を持つため、そのまま入力にできます |
| B: `Participant` までを作る | 手法の識別子と分類から family などを決める規則は #205 の `to_participant` が持つため、二重定義になります。退けました |
| C: #205 の枝を取り込んで接続する | 他の Issue の未レビューの実装を持ち込むことになります。退けました |

## 完了確認

- `game_ai_contract_test` は、制限の設定 hash（時間 1000 ミリ秒、ノード 10000 の例、空 config）が `kadoka::best::compute_config_hash` の値と一致すること、Nim の Adapter が GameAdapter を満たすこと、Random と Greedy の Strategy が Strategy を満たすこと、ToyTrainer が Trainer を満たすことを static_assert で確かめます。
- Greedy を先手にした石数が 4 の倍数でない対局は、すべて先手が勝つことを確かめます。Random と Greedy の入れ替えでも全局が終局し、両視点の結果が整合することを確かめます。
- 検証用の札のゲームで chance node と hidden-information の契約を確かめ、Evaluator の不正値と `RoutedOrchestrator` の手法の切り替えと範囲外の番号を確かめます。
- 同じ seed の順位表が一致すること、重複した手と範囲外の確信度が `std::logic_error` になること、合法手が空の拒否、中断要求、`resume` と `train` の一致を確かめます。
- `game_ai_contract_test` は、`strategy_config_hashes` の値を持つ個体を `ParticipantRegistry` に登録し、保存形式から復元できることを確かめます。
- `kadoka_shogi_game_ai_contract`、`kadoka_shogi_game_ai_shogi_adapter`、`kadoka_shogi_game_ai_registration` はヘッダーのみの INTERFACE ライブラリです。
