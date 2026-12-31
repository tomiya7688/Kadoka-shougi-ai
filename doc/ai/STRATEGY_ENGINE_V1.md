# StrategyEngine・Game Adapter・Manifest の接続（v1）

- 目的: Game Adapter（局面と合法手）・Strategy（手法）・Manifest（識別情報）を StrategyEngine で束ね、依存元の型（ユキムラ #305 の YukiExpert・ExpertManifest、メリースライム #443 の ExpertRunner・RootEvidence・ExpertSpec）へ接続します（Issue #210）。
- 状態: 一部実装（StrategyEngine・将棋の Game Adapter・ユキムラの Strategy 包み・Manifest 変換・専門AI実行器への変換はテスト付き。ExpertRunner への登録は取消契約（#498）待ち）
- 最終確認日: 2026-12-25
- 親ページ: [探索ファミリの共通設定と停止条件 v1](tree/SEARCH_FAMILY_V1.md)（#210）
- 関連: [AI手法カタログと Strategy / Trainer 共通 I/F v1](AI_TECHNIQUE_CATALOG_V1.md)（#205、#208）

> **この文書は日本語正本（canonical document）です。**

## 要約

- `StrategyEngine<Adapter>` は、Game Adapter が作った合法手の中から、識別子で選んだ手法に1手を決めさせます。結果は `checked_decide`（#205 の契約）で検査します。
- 将棋の Game Adapter（`ShogiAdapter`）は `shogi::Position` と `ShogiMoveKey` を供給します。`ShogiMoveKey` は `shogi::Move` に `==` が無いため、比べられる値として包んだものです。
- ユキムラ（`YukiExpert`）は `YukiStrategy` で StrategyLike に包みます。時間制限（`time_limit`）が必須です。
- Manifest は `from_expert_manifest` で `ExpertManifest` から作ります。識別子は `expert.<id>@<network_version>` です。
- メリースライムへは `to_expert_spec`（ExpertSpec）、`make_root_evidence`（RootEvidence）、`make_expert_call`（ExpertCall）で接続します。

## 接続の対応

| 項目 | 実装 | 依存元 |
| --- | --- | --- |
| 登録・決定・契約検査 | `StrategyEngine<Adapter>` | #205 の `checked_decide` |
| 合法手・局面 | `ShogiAdapter`、`ShogiMoveKey` | kadoka_shogi_core（`generate_legal_moves`） |
| 手法（ユキムラ） | `YukiStrategy` | #305 の `YukiExpert::choose`、`profile_for_time` |
| 識別情報 | `StrategyManifest`、`from_expert_manifest` | #305 の `ExpertManifest` |
| 専門AIの宣言 | `to_expert_spec` | #443 の `ExpertSpec` |
| 根の評価 | `make_root_evidence` | #443 の `RootEvidence`、`move_to_usi` |
| 専門AIの実行関数 | `make_expert_call` | #443 の `ExpertCall`、`ExpertCallResult` |

## 既定値と決定の扱い

- 時間制限: `YukiStrategy` は `time_limit` が無ければ拒否します。既定の予算は未決定のため、値を置いていません（#210）。
- ノード・深さの制限: `YukiStrategy` は未対応のため、指定があれば拒否します（#210）。
- 確信度: `YukiStrategy` は empty を返します。確信度の定義は #212 で決めます。
- 尺度: `make_root_evidence` は評価値を `CentiPawn` と仮定します。ユキムラの評価値が cp 相当かは未確認です（#210）。
- 割り当て時間の換算: `make_expert_call` は割り当て時間をミリ秒に切り捨てて `time_limit` にします。ノード数は指定せず、超過は ExpertRunner が事後に判定します（#443）。
- `family` は `expert` に固定します。専門AIごとに変える案は、family が手法の系統を表すため退けました（#210）。

## 未解決（残り）

- `ExpertRunner::register_expert` は取消可能な専門AIだけを受け付けます。`YukiExpert` には取消の契約が無いため、`to_expert_spec` は `cancellable = false` とし、登録は拒否されます。取消契約は #498 で実装します（#498）。
- 代表ゲームでの baseline と、既存の探索（αβ・MCTS）への接続は未実装です（#210）。
- 評価値の尺度（cp 相当かどうか）の確認は未完了です（#210）。

## 検証

- テスト: `tests/strategy_engine_test.cpp`（CMake の `kadoka_strategy_engine_test`）。登録と契約違反、2種類の Strategy の差し替え、将棋の合法手、Manifest 変換、ユキムラの時間制限つき決定、ExpertCall から RootEvidence への変換を確かめます。
