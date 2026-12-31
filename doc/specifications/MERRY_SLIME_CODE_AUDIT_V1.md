# 賢者メリースライムの既存基盤と現コードの差分監査 v1

- 目的: Issue #443 の実装順の1番目「#16/#217 の既存基盤と現コード差分監査」の結果を記録します。
- 状態: 監査（実装の変更は含みません）
- 最終確認日: 2026-12-31

> 要約: 現コードには `Engine` / `SearchRequest` / `SearchResult` / `SearchLimits` と履歴つき探索の入口があります。一方、賢者メリースライムの `MerrySlimeEngine`、`ExpertSpec`、`RootEvidence`、探索の取消契約、telemetry は存在しません。#443 の実装順 2〜7 は、この監査の結果と仕様不足の解消を待ちます。

この文書の日本語版が正本です。

## 監査の範囲

- 対象: `origin/main` の `engine/include/kadoka/engine.hpp`、`tools/` 配下の探索実装、`tools/kadoka_best/`（参加者登録とチャンピオン判定）、`doc/ai_catalog/` の #16 と #217 の棚卸し。
- 方法: ソースの探索（rg）と、対象ヘッダの直接読取り。実行による試験は行いません。
- 対象外: 原論文の照合、全公式AIの個別の実装監査、数値閾値（#443 本文の「別作業」）。

## 既存基盤

| 項目 | 現状 | 所在 |
| --- | --- | --- |
| 探索制限 | `SearchLimits` が時間・ノード数・深さの任意指定を持つ | `engine/include/kadoka/engine.hpp` |
| 探索結果 | `SearchResult` が着手、`score_cp`（整数）、ノード数、深さ、`info`、`action` を持つ | 同上 |
| 探索要求 | `SearchRequest` が局面、制限、履歴の読み取り専用ビューを持つ（#217 の入口） | 同上 |
| 履歴つき探索 | `Engine::history_aware()`（既定 false）と、履歴を検証して旧 `search` へ委譲する既定実装がある | 同上 |
| 履歴つき探索の実装例 | `pure_best_first_search` が `history_aware()` を true にして履歴つき探索を実装する | `tools/pure_best_first_search/` |
| AlphaBeta | `AlphaBetaSearch` と評価項（`evaluation_terms`）がある | `tools/alpha_beta/` |
| 参加者登録 | `ParticipantRegistry`（種別: classical / external / experimental）がある | `tools/kadoka_best/include/kadoka/best/participant_registry.hpp` |
| チャンピオン判定 | `champion_gate` と manifest の検証がある | `tools/kadoka_best/` |

## 差分（#443 の要求に対して不足するもの）

| 要求（#443 本文） | 現コードの状態 | 判定 |
| --- | --- | --- |
| `MerrySlimeEngine` の骨格（Engine 派生） | 見つからない（`MerrySlime` / `merry` を含むソース無し） | 未実装 |
| `ExpertSpec`（入力、出力、費用、校正、version、cancel 契約） | 存在しない | 未実装。内部型は本文で「提案」と明記され、既存型との照合が必要 |
| `RootEvidence`（score 種別、尺度、根手、境界、証明参照、版） | `SearchResult.score_cp` は種別を持たない単一の整数で、境界と証明の区別がない | 未実装。既存型に無条件に足すと互換性に影響する |
| 取消契約（外部 cancel） | `SearchLimits` に取消の入口が無い | 未実装 |
| 予算配分と telemetry | 残時間・ノードの配分は呼び出し側の責務で、共通の仕組みは無い | 未実装 |
| 独立 MCTS / solver の接続 | `pure_flat_monte_carlo` 等の単体実装はあるが、root での接続は無い | 未実装 |
| randomizer = 0 の決定論モード | 部品レベルのみ（#16 の棚卸し） | 未実装 |

## 仕様不足（実装せず、判断を残すもの）

1. `ExpertSpec` と `RootEvidence` の正本が #16 と #443 のどちらか未確定です（`doc/development/gap_lists/yuki.md` の項目 07 と同じ指摘）。
2. `score_cp` の尺度（先手視点か手番視点か、境界値を表すか）を、#443 は「既存型と照合して確定」とだけ書いています。既存の値の意味を変えない方法が決まっていません。
3. 取消契約（cancel の型、遅延の上限、空候補のときの戻り値）が未定です。
4. 依存先（#305、#435、#436、#312 など）の状態は本監査で確認していません。依存先の接続部分は、依存先が決まってから決めます。

## 次の作業への引き継ぎ

- 仕様不足 1〜3 を決めてから、実装順 2（AB baseline と契約整備）に進みます。
- 実装順 2〜7 は本監査では変更していません。#443 の完了条件のチェック欄も更新していません。
