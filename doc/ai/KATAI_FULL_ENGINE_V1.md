# かたいやつ Full Engine v1

- 状態: v1 実装（閾値と重みは仮値。#200 で実測後に定義する）
- 最終確認日: 2026-12-18
- 関連 Issue: #200（本体）、#15（BadMoveEvaluator I/F）、#199（Katai 用 Fusion）、#379（least-bad の上位）

## 目的と要約

かたいやつは、最善手を最大化する AI ではなく、危険手を除いて安全に指す防御特化の公式 AI です。本書は、既存の部品（合法手生成、危険探索、Score Fusion、安全手選択）を1本のパイプラインに接続した Full Engine の構成を定めます。全手が危険なときは投了せず、最も危険度の低い合法手を指します（least-bad）。

## パイプライン

```text
Position
  → 合法手生成（kadoka_shogi_core）
  → BadMoveEvaluator（ShallowBadMoveEvaluator：暫定の1手先評価）
  → 危険探索（RiskSearchStrategy：応手ごとの素材差を WorstCase または Cvar で集約）
  → Score Fusion（WeightedFusion：badness / risk / collapse / 危険探索の4成分を加重平均）
  → select_safest_or_least_bad（危険度が閾値以下の安全手の最善、無ければ least-bad）
  → 指し手（投了は合法手が無い局面だけ）
```

通常値（normal value）による tie-break は v1 では入れていません。同点は合法手の列挙順で決まります（ArgmaxSelector の規則）。

## 構成要素と場所

| 要素 | 場所 | 役割 |
| --- | --- | --- |
| BadMoveEvaluator（I/F） | `tools/katai/include/kadoka/katai/bad_move_evaluator.hpp` | 合法手ごとに badness / risk / collapse / confidence を [0,1] で返す（#15） |
| ShallowBadMoveEvaluator | 同上（`tools/katai/src/bad_move_evaluator.cpp`） | 指した後の相手の1手応手だけを見る決定的な暫定評価器 |
| KataiEngine | `tools/katai/include/kadoka/katai/katai_engine.hpp` | パイプライン全体を組む Engine。`analyze` で手ごとの評価を返す |
| USI 統合 | `tools/katai/include/kadoka/katai/usi_driver.hpp`、`tools/katai/main.cpp` | `kadoka_katai_usi` として USI の読み取りループを動かす |
| AI Package / participant | `tools/katai/include/kadoka/katai/katai_package.hpp` | manifest JSON と league 参加者の登録情報（`kadoka::best::Participant`） |
| テスト | `tests/katai_engine_test.cpp`（`kadoka_katai_test`） | 決定的な検査。1局通しの対局を含む |

## 評価式（v1 の暫定値）

- 1手先評価（ShallowBadMoveEvaluator）
  - 応手のうち自分の駒を取る応手の価値の最大を `badness = min(1, 最大の取られた価値 / 20)` とする。
  - 取る応手の割合を `risk` とする（応手が無ければ 0）。
  - 取られた升の数を `collapse = min(1, 升数 / 2)` とする。
  - `confidence` は 0.5 の固定値とする（読みが1手分だけのため）。
- 危険探索（KataiEngine）
  - 応手ごとの素材差（手番側から見た、応手後の素材差から、現局面の素材差を引いた値）を RiskSearch で集約する。
  - 既定は WorstCase（最も悪い応手）。Cvar（alpha 指定）も選べる。
  - `search_danger = min(1, -集約値 / 20)`。応手が無い手は 0 とする。
- Score Fusion
  - 4成分の加重平均。既定の重みは badness 0.3、risk 0.2、collapse 0.2、search 0.3。
  - 成分の重みに評価器の confidence を掛ける（search は 1）。
- 安全手選択
  - `unsafe_threshold = 0.5`（#200 の仮値）。融合危険度がこの値以下なら安全。
  - 安全手があれば、その中で融合危険度が最小の手。無ければ全手の中で最小の手（least-bad）。

## 設定と再現性

- `KataiConfig` の既定値はすべて仮値です（#200）。範囲外の値（NaN、閾値の [0,1] 外、alpha の (0,1] 外、重みの合計が0以下）は `std::invalid_argument` で拒否します。
- 乱数は使いません。同じ局面と同じ設定なら同じ手を返します（テストで2回の対局の棋譜が一致することを確かめます）。
- manifest（`katai_manifest_json`）は固定の順でキーを並べ、`random_seed` を `null` にします。
- participant の config hash は設定値の文字列から作ります（`compute_config_hash`）。

## 完了条件の照合

| 完了条件（#200） | 状態 | 根拠・未達の理由 |
| --- | --- | --- |
| 1局通して対局可能な Engine 構成 | 達成 | `KataiEngine` が1局を通す。テスト `full_game` が初期局面から最大200手を指し、全手の合法性と再現性を確かめる |
| #15 evaluator 接続 | 達成（暫定） | `BadMoveEvaluator` I/F と `ShallowBadMoveEvaluator` を接続。学習 Evaluator（#198）は未実装のため、暫定評価器を使う |
| RiskSearchStrategy 接続 | 達成 | `risk_search::WorstCaseStrategy` / `CvarStrategy` を `analyze` で使う |
| Score Fusion 接続 | 達成 | `score_fusion::WeightedFusion` で4成分を統合する。Katai 専用の Fusion（#199）は重みの実測待ちのため、汎用の加重平均を仮に使う |
| least-bad fallback | 達成 | `select_safest_or_least_bad` を使う。テスト `least_bad_fallback` で、全手危険時に投了せず最小危険度の手を指すことを確かめる |
| USI 統合 | 達成 | `kadoka_katai_usi` が usi / isready / position / go / quit に応答する。テスト `usi_loop` で確かめる |
| AI Package 化 | 達成（manifest 形式） | manifest JSON を作る。サンドボックス付きのアーカイブ化は未実施（後述） |
| league participant 化 | 達成（登録情報） | `make_katai_participant` が検証に通り、`ParticipantRegistry` へ登録できることをテストで確かめる。名簿（`FIRST_LEAGUE_ROSTER.md`）への追記は未実施 |
| deterministic smoke test | 達成 | `kadoka_katai_test` が9件すべて通る |
| doc | 達成 | 本書。`doc/README.md` に索引を追加 |

## 未達と残課題

- 学習 BadMoveEvaluator（#198）は未実装です。v1 は1手先の取り返しだけを見る暫定評価器です。
- 閾値（0.5）、重み、20・2 の正規化除数は仮値です（#200）。採用条件（#200、#201）の実測後に定義し直します。
- 時間制御と中断（time-control / cancellation）は一部実装です（#200）。`SearchLimits::time_limit` を超えたら、評価済みの手の中から選びます（先頭の1手は必ず評価します）。`KataiEngine::request_cancel` で中断を要求でき、USI の `go movetime <ms>` を時間上限として受け付けます。ただし USI の `stop` と、`btime` 等の持ち時間は未対応です（同期の読み取りループのため。#498 の未決事項）。時間で打ち切った結果は `info` に `partial=評価数/合法手数` を書きます。
- seed の保存は不要です（乱数を使わない）。将来乱数を入れる場合は manifest へ保存する必要があります（#200）。
- 「相手ミス検出と勝ちへの変換」の独立モジュール（#200、#379）は未実装です。
- AI Package のサンドボックス付きアーカイブと Model Hub の metadata は未実装です。
- 公式 AI の一覧（official/）への登録と、リーグ名簿への追記は主担当が行います。
