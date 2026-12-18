# 砂漠のおてんば姫 v1 設計

- 目的: Issue #304「砂漠のおてんば姫」の公式 AI について、実装済みの部品・契約と、完了条件ごとの達成状況を記録します。
- 状態: v1 実装中（完了条件は未達あり。#304）
- 最終確認日: 2026-12-18

## 要約

砂漠のおてんば姫は、Student of Games の思想（guided search・self-play・game-theoretic reasoning）を主軸にして Kadoka が継続的に強さを追求する名前付きの公式 AI です。v1 では、公式 AI manifest、baseline 構成、checkpoint 保存、AI Pool 登録、benchmark 定義と集計、継続改善 loop の骨組みを実装しました。実際の guided search と self-play の学習、実対局の接続（#428）、Elo の算出は未実装です。完了条件 6 項目のうち、達成は 2 項目、部分は 4 項目です。

## 対象読者と使い方

砂漠のおてんば姫の構成・benchmark・学習 loop を扱う開発者向けです。C++ 側は `tools/sabaku/include/kadoka/sabaku/sabaku_ai.hpp`、Python 側は `tools/sabaku/` を使います。

## 構成

| 部品 | 場所 | 役割 |
| --- | --- | --- |
| baseline 構成 | `make_sabaku_baseline`（C++） | model・search・training・時間制御の設定値（すべて仮値、#304） |
| 公式 AI manifest | `build_sabaku_manifest`（C++） | `kadoka.best_manifest.v1`（layer full）を作り、検証する |
| AI Pool 登録 | `register_sabaku_participant`（C++） | 個体を Registry へ登録する（kind は experimental、公式 AI 用の種別は承認待ち、#304） |
| checkpoint 保存 | `save_sabaku_checkpoint`（C++） | training_config_hash を manifest の config_hash と照合し、latest・periodic・best を保存する |
| benchmark 定義 | `build_sabaku_benchmark` / `validate_sabaku_benchmark`（C++） | 相手の種類、同一 compute 条件、matchup matrix と近似指標の定義を検査する |
| benchmark 集計 | `tools/sabaku/benchmark_runner.py` | 相手ごとの勝率、robustness、近似 best response の値を集計する |
| quota 分配 | `benchmark_runner.split_quota` | 自己対局・旧世代・異種対戦を別 quota として総対局数を分ける |
| 最悪相手層の gate | `benchmark_runner.worst_population_gate` | 相手ごとの勝率低下が許容値を超えないかを判定する |
| 継続改善 loop | `tools/sabaku/continuous_loop.py` | 契機の判定、学習・評価の呼び出し、採否（最悪相手層の gate を含む）を行う |

## 採否と測定の契約

- 近似 best response の値は `1 - robustness` で求めます。これは近似値であり、厳密な exploitability とは呼びません（#304 v3）。
- 自己対局・旧世代・異種対戦は別 quota にします（#304 v3）。
- 採用は、既存の採否 gate（`tools/league_learning/adoption_gate.py`）で改善を確認したうえで、最悪の相手層で退行しないことを `worst_population_gate` で確認した場合だけ行います。どちらかを満たさなければ不採用です。
- 閾値（最小改善量・最小局数・許容低下量）は仮値で、実測後に定義します（#304）。

## 完了条件の達成状況（#304）

| 完了条件 | 状態 | 根拠 | 残り |
| --- | --- | --- | --- |
| 1. 公式 AI manifest | 達成 | `build_sabaku_manifest` と CTest `kadoka_sabaku_ai_test`（manifest 検証、6 要素、round trip） | なし |
| 2. baseline model / search / training 構成 | 部分 | `make_sabaku_baseline` の設定値（guided search・self-play・quota） | 設定値は仮値。guided search と self-play の実行部は未実装（#304） |
| 3. checkpoint pipeline | 達成 | `save_sabaku_checkpoint` と CTest（checkpoint pipeline テスト） | 版管理の実運用は学習実行（#304）に依存 |
| 4. AI Pool 登録 | 部分 | `register_sabaku_participant` と CTest（登録の一意性、experimental） | 公式 AI の種別は承認待ち（#304） |
| 5. benchmark | 部分 | benchmark 定義・検査（C++）、`run_benchmark`・`split_quota`・`worst_population_gate`（Python、単体テスト 9 件） | 実対局の接続（`play_game`）は #428 の対局基盤に依存。Elo は未算出（`elo` は None）（#428） |
| 6. 継続改善 loop | 部分 | `run_cycle`・`decide_with_population_gate`（単体テスト） | `train` と `evaluate` は呼び出し側の callable。リーグ棋譜からの学習データ投入は #428 に依存 |

## 本文の要素の状態（#304）

| 要素 | 状態 | 理由・Issue |
| --- | --- | --- |
| guided search・self-play の実行 | 未達 | 実行部が無い。#304 |
| game-theoretic reasoning・情報集合の定義 | 未達 | 完全情報将棋の退化形の具体が未確定（#304） |
| heterogeneous AI Pool との対局 | 未達 | 実対局接続が #428 に依存（#428） |
| 強さの候補 10 項目の A/B 採否 | 未達 | 採否の実験が未実施。候補の順序も未確定（#304） |
| Raw / Integrated / Full の計測 | 未達 | 計測の仕組みが無い（#304） |
| Elo・matchup matrix・robustness | 部分 | matchup matrix と robustness は算出。Elo は #428 の rating_store 接続が必要（#428） |
| Preset との分離 | 未達 | Preset 側の契約（#302）が未実装（#302） |
| 採用条件の「既存制約」 | 未達 | 制約の一覧が本文に無い（#304） |

## 検証

- C++: `cmake --build` の後、`ctest -R sabaku` で `kadoka_sabaku_ai_test` が通ること。
- Python: `python3 -m pytest tests/sabaku` で 9 件が通ること。
- 文書: `python3 tools/check_docs.py` と `python3 tools/check_links.py` が通ること。

## 未解決

- 実対局の接続と Elo の算出は #428 の対局基盤に依存します。
- guided search・self-play・情報集合の実装、強さの候補の A/B は #304 で未実施です。
- 完了条件の閾値と「既存制約」の一覧は、#304 の本文で決める必要があります。
