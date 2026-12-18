# まだない世界 v1（World Model 公式AI）

- 状態: v1 実装（学習・League 対局・強さの計測は未了）
- 最終確認日: 2026-12-18
- Issue: [#301](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/301)（親: #205）
- 欠落リスト: [mada-nai](../development/gap_lists/mada-nai.md)

## 要約

まだない世界は、汎用の World Model preset とは独立した Kadoka の公式AI個体です。実局面から潜在状態を作り、行動を条件に次の潜在状態・報酬・評価を予測し、合法手を指定の段数（1〜3手先）まで読んで指します。構成の段階（standard・strong・experimental）ごとに段数の上限と方策の使い方が決まり、時間予算・ノード予算・取消を探索で使います。学習済みの重みはまだ作っていないため、既定の重みは未学習（すべて0）です。未学習の状態では、取った駒の点と材料の差だけで指します。

## 目的と非目標

- 目的: World Model と計画で実戦の強さを追求する（論文の再現は目的にしません）。
- 非目標: モデルを使わない探索（#301 の本文どおり）。

## 公式AI定義と汎用 preset の分離

公式AIは `OfficialAiDefinition` で表します。`preset_dependency` は常に `none` で、汎用 preset（[PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md)）を参照しません。定義は版（表現・遷移・予測）、構成の段階（profile）、探索設定（段数 horizon・割引 discount・方策の重み policy_weight）、学習状態（untrained か loaded）、重みの hash を持ち、`definition_identity` で SHA-256 の識別子にします。版・重み・設定のどれかが変わると識別子も変わります。

`WorldModelEngine` は定義と重みの hash が一致しないと作れません（取り違えの防止）。

## 構成の段階

| 段階 | 段数の上限・既定 | 方策の重み | 状態 |
| --- | --- | --- | --- |
| standard | 1 | 0（方策を使わない基準線） | 実装 |
| strong | 2 | 0.01 | 実装（分類は暫定。#301） |
| experimental | 3 | 0.01 | 実装（分類は暫定。#301） |

段階の分類は暫定です（#301）。理由と退けた案は「未了と仮の値」の節にあります。

## 構成（実装の場所）

| 段階 | 役割 | 実装 |
| --- | --- | --- |
| 表現 (representation) | 実局面 → 8次元の潜在状態（先手視点の駒得、持ち駒差、両玉の位置、手番の符号、合法手数） | `LatentWorldModel::encode` |
| 指し手の特徴量 | 打ち・成り・取る駒の点・動かす駒の点の4次元 | `LatentWorldModel::action_features` |
| 遷移 (dynamics) | 潜在状態と指し手 → 次の潜在状態。駒得・持ち駒・手番は規則の事前知識で更新し、残差行列で補正 | `LatentWorldModel::transition` |
| 報酬・評価・方策 | 取った駒の点＋残差、手番側の評価、方策のlogit（探索では重みを掛けた事前分布として使う） | `reward` / `value` / `policy_logit` |
| 計画 | 合法手を段数まで読む（負のmax法）。終局は規則で判定し、それ以外は潜在モデルで点数化 | `plan_root`、`score_move`、`negamax_value` |
| 予算と取消 | 根手数（node_limit）、時間（time_limit）、取消フラグ（request_cancel） | `PlanOptions`、`SearchControl` |
| Engine | 段数・予算・時間・取消を渡し、手・点数・trace（停止理由、段数、局面数）を返す | `WorldModelEngine::search`、`request_cancel` |
| 誤差計測 | 実棋譜で1手誤差と連鎖誤差を測る | `measure_drift` |
| League 登録 | 個体IDと設定 hash を作り、Registry へ登録する | `register_official_ai` |
| CLI | search（--nodes・--time-ms・--depth・--profile）、drift、definition を実行する | `tools/world_model/main.cpp`（`kadoka_world_model`） |

ソース: `tools/world_model/include/kadoka/world_model/world_model.hpp`、`tools/world_model/src/world_model.cpp`。テスト: `tests/world_model_test.cpp`（`world_model_test`）と、CTest の `kadoka_world_model_search`・`kadoka_world_model_definition`。

## 計画の規則

- 段数 `horizon` は1以上です。`depth_limit` を要求すると、1以上に丸めて構成の上限以下に抑えます。無ければ定義の段数を使います。
- 内部の手も、実局面の合法手（規則）から作ります。遷移と報酬は潜在モデルで計算し、終局は規則で判定します。これは「合法性を推定しない」ための選択で、潜在状態だけから手を作る案は、未学習の方策では候補の順序も無いため退けました（#301）。
- 根手は、`legal` の順に評価します。同点は先に列挙された手を選びます（決定的な結果）。
- 予算 `node_limit` は評価する根手数です。0 は1手として扱い、投了しません。
- 時間 `time_limit` は、探索の開始からの時刻で確かめます。取消 `request_cancel` は、探索中の確認点で止まります。確認点は各局面の評価の前です。
- 途中で止まった根手は採用しません。完了した根手が無いときは、最初の合法手を点数0で返します（投了しないため）。停止理由（`stop`）は `completed`・`node_limit`・`time_limit`・`cancelled`・`terminal_root`・`no_candidates` のいずれかです。
- 方策の重みは、報酬に足す事前分布として使います（`policy_weight × logit`）。standard は 0 なので使いません。
- 取消フラグは探索の開始時に下ろします。そのため、開始前の取消要求は効きません。

## 完了条件と実施状況

| 完了条件（#301） | 状態 | 実施場所・未了の内容 |
| --- | --- | --- |
| 汎用 World Model preset とは独立した公式AI定義 | 実施 | `OfficialAiDefinition`、`validate_definition`（`preset_dependency` は none 固定）。テストは `world_model_test` |
| 学習 / 推論 / checkpoint 設定 | 一部 | 推論、段数・予算・取消、重みの保存形式（`ModelWeights::to_text`/`from_text`）と hash は実施。学習器は未実装（依存: #428） |
| Standard baseline（GTX1080 級） | 一部 | standard（段数1、方策なし）を実装。既定値（discount 0.9）は仮の値（#301）。GPU での計測は未了（GPU 環境がないため、依存: 学習済み重みと #323） |
| League 登録 | 一部 | `register_official_ai` で Registry に登録できる。League の対局は未了（依存: #323・#428） |
| benchmark | 一部 | `measure_drift`（1手誤差・連鎖誤差）と CLI の drift を実施。League rating・同一 compute の勝率・inference latency・search efficiency・calibration・old-generation regression・held-out robustness は未了（依存: #323・#428） |
| 強さ改善 loop | 未了 | 依存: #428（リーグ対戦からの学習）と学習器 |
| manifest / versioning | 実施 | 定義の版・段数・方策の重み・重み hash・識別子（`definition_identity`）。Orchestrator の定義は未確定（依存: 下記の未確定事項） |

## 未了と仮の値（Issue 番号つき）

- 仮の値（#301）: 駒点の簡易表、discount 0.9、方策の重み 0.01（strong と experimental）。実測後に定義します。
- 段階の分類（#301・暫定）: 理由: 設計書は「より重い Strong/Experimental 構成」としか書いていないため、段数と方策の使い方で区別しました。退けた案: 潜在次元を増やす案（学習のやり直しが要るため、学習器の完成後に検討）。暫定の区分: strong は段数2・方策あり、experimental は段数3・方策あり（#301）。
- 未実装（依存）: 学習器と学習データの選択（#428）、League の対局（#323）、強さの benchmark と改善 loop（#323・#428）。
- 未実装（依存）: Orchestrator（定義は #301 の未確定事項。役割と入出力が本文にないため、定義が決まるまで追加しません）。
- 未確定（#301 の本文）: 評価指標の定義（本文の3つの定義が揃っていません）、採用の閾値、失敗時の扱い、Standard の具体値。

## 検査

- `world_model_test`: 保存形式の往復と不正入力、表現と手番の符号、取る駒の特徴量、取れる駒を取る手、同点の決定、予算と停止理由、多段の計画（2手先で取り返される手を避ける）、時間予算（0で停止）、取消（立っていれば停止、下ろせば完了）、根の終局、1手詰めの選択、段数の要求と上限、方策の重みの効果、定義の検査（段階ごとの段数）、版管理、取り違えの拒否、誤差計測、残差の効果、League 登録。
- `kadoka_world_model search`: 平手の探索（投了しないこと、trace の出力）。
- `kadoka_world_model definition`: 定義の識別子と個体IDの出力。
