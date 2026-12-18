# まだない世界 v1（World Model 公式AI）

- 状態: v1 実装（学習・League 対局・強さの計測は未了）
- 最終確認日: 2026-12-18
- Issue: [#301](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/301)（親: #205）
- 欠落リスト: [mada-nai](../development/gap_lists/mada-nai.md)

## 要約

まだない世界は、汎用の World Model preset とは独立した Kadoka の公式AI個体です。実局面から潜在状態を作り、行動を条件に次の潜在状態・報酬・評価を予測し、合法根手だけを1手先まで評価して指します。v1 では、構造（公式AI定義、潜在モデル、計画、Engine、League 登録口、誤差計測、CLI）と、その検査（テスト）を実装しました。学習済みの重みはまだ作っていないため、既定の重みは未学習（すべて0）です。未学習の状態では、取った駒の点と材料の差だけで指します。

## 目的と非目標

- 目的: World Model と計画で実戦の強さを追求する（論文の再現は目的にしません）。
- 非目標: モデルを使わない探索（#301 の本文どおり）。

## 公式AI定義と汎用 preset の分離

公式AIは `OfficialAiDefinition` で表します。`preset_dependency` は常に `none` で、汎用 preset（[PRESET_CONTRACT_V1](PRESET_CONTRACT_V1.md)）を参照しません。定義の版（表現・遷移・予測）、構成の段階（profile）、探索設定（horizon・discount）、学習状態（untrained か loaded）、重みの hash を持ち、`definition_identity` で SHA-256 の識別子にします。版・重み・設定のどれかが変わると識別子も変わります。

`WorldModelEngine` は定義と重みの hash が一致しないと作れません（取り違えの防止）。

## 構成（実装の場所）

| 段階 | 役割 | 実装 |
| --- | --- | --- |
| 表現 (representation) | 実局面 → 8次元の潜在状態（先手視点の駒得、持ち駒差、両玉の位置、手番の符号、合法手数） | `LatentWorldModel::encode` |
| 指し手の特徴量 | 打ち・成り・取る駒の点・動かす駒の点の4次元 | `LatentWorldModel::action_features` |
| 遷移 (dynamics) | 潜在状態と指し手 → 次の潜在状態。駒得・持ち駒・手番は規則の事前知識で更新し、残差行列で補正 | `LatentWorldModel::transition` |
| 報酬・評価・方策 | 取った駒の点＋残差、手番側の評価、方策のlogit（方策は探索で未使用） | `reward` / `value` / `policy_logit` |
| 計画 | 合法根手だけを1手先まで評価。終局は規則で判定し、それ以外は報酬と相手の評価（割引つき）で点数化 | `plan_root` |
| Engine | 予算（node_limit）を渡し、手・点数・trace（停止理由）を返す | `WorldModelEngine::search` |
| 誤差計測 | 実棋譜で1手誤差と連鎖誤差を測る | `measure_drift` |
| League 登録 | 個体IDと設定 hash を作り、Registry へ登録する | `register_official_ai` |
| CLI | search・drift・definition を実行する | `tools/world_model/main.cpp`（`kadoka_world_model`） |

ソース: `tools/world_model/include/kadoka/world_model/world_model.hpp`、`tools/world_model/src/world_model.cpp`。テスト: `tests/world_model_test.cpp`（`world_model_test`）と、CTest の `kadoka_world_model_search`・`kadoka_world_model_definition`。

## 完了条件と実施状況

| 完了条件（#301） | 状態 | 実施場所・未了の内容 |
| --- | --- | --- |
| 汎用 World Model preset とは独立した公式AI定義 | 実施 | `OfficialAiDefinition`、`validate_definition`（`preset_dependency` は none 固定）。テストは `world_model_test` |
| 学習 / 推論 / checkpoint 設定 | 一部実施 | 推論と重みの保存形式（`ModelWeights::to_text`/`from_text`）と hash は実施。学習器は未実装（依存: 学習パイプライン、#301 の学習は未了） |
| Standard baseline（GTX1080 級） | 一部実施 | Standard の既定値（discount 0.9、horizon 1）は仮の値（#301）。GPU を使う推論・学習の計測は未了（GPU 環境がないため） |
| League 登録 | 一部実施 | `register_official_ai` で Registry に登録できる。League の対局は未了（依存: #323・#428） |
| benchmark | 一部実施 | `measure_drift`（1手誤差・連鎖誤差）と CLI の drift を実施。League rating・同一 compute の勝率・inference latency・search efficiency・calibration・old-generation regression・held-out robustness は未了（依存: #323・#428、時間予算の統合） |
| 強さ改善 loop | 未了 | 依存: #428（リーグ対戦からの学習）、学習器 |
| manifest / versioning | 実施 | 定義の版・重み hash・識別子（`definition_identity`）。Orchestrator の定義は未実装（#301） |

## 計画の規則

- 合法根手は `generate_legal_moves` で作ります。latent 内部の合法性は推定とし、根手の合法性は規則で確かめます。
- 予算は `node_limit` で、評価する根手数の上限です（0 は1手評価として扱い、投了しません）。停止理由は `completed`・`node_limit`・`terminal_root`・`no_candidates` のいずれかです。
- 同点は合法手の列挙順で先のものを選びます（決定的な結果）。
- 終局の判定（詰み・投了など）は規則に任せ、モデルの予測には使いません。

## 未了と仮の値（Issue 番号つき）

- 仮の値（#301）: 駒点の簡易表、discount 0.9、Standard の既定 profile。実測後に定義します。
- 未実装（#301）: 多段の計画（horizon 2 以上。定義の検査で拒否）、Strong と Experimental の構成、方策の探索への利用、時間予算（`time_limit` は未使用）、depth_limit（無視）、探索の取消。
- 未実装（依存）: 学習器と学習データの選択（#428）、League の対局（#323）、共通部分（リーグ対局の時間切れ、駒損と玉の安全度のコマンド）。これらは [AI 構築キュー](../development/AI_BUILD_QUEUE.md) の共通部分に当たり、本 v1 の検査には不要です。
- 未確定（#301 の本文）: 評価指標の定義（本文の3つの定義が揃っていません）、採用の閾値、失敗時の扱い、Standard の具体値、Orchestrator の役割。

## 検査

- `world_model_test`: 保存形式の往復と不正入力、表現と手番の符号、取る駒の特徴量、取れる駒を取る手、同点の決定、予算と停止理由、根の終局、1手詰めの選択、定義の検査、版管理、取り違えの拒否、誤差計測、残差の効果、League 登録。
- `kadoka_world_model search`: 平手の探索（投了しないこと、trace の出力）。
- `kadoka_world_model definition`: 定義の識別子と個体IDの出力。
