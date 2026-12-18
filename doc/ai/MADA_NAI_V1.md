# まだない世界 公式AI個体 V1

- 目的: 「まだない世界」（公式AI、Issue #301）の個体定義・Standard 構成・計測・強さ改善 loop の部品を定めます。
- 状態: 現行（部分実装）
- 最終確認日: 2026-12-18

## 要約

「まだない世界」は、汎用 World Model preset とは独立した公式AI個体です。本ページは、個体定義（identity と版）、GTX1080 級の Standard 構成、計測の指標、同一条件での採否判定の部品を説明します。World Model 本体（representation・dynamics・policy/value・planning）は未実装で、[欠落リスト](../development/gap_lists/mada-nai.md) に残します。

## 個体定義

- 識別子は `mada-nai`、表示名は「まだない世界」です。種別は `official` で、`preset_ref` は汎用 preset を指します（自分自身を指さない）。
- 想定構成（#301 本文）の7部品（representation・latent_dynamics・reward・policy_value・planning・confidence・orchestrator）すべてに版を持たせます。1部品でも欠けると不備です。
- checkpoint identity は、重み版（components）・planner 設定・budget・dataset recipe から SHA-256 で求めます。版は `mada-nai-<12桁>` の形式です（#301 のコメント）。
- 実装: `tools/mada_nai/mada_nai_definition.py`

## Standard 構成

- GTX1080 のビデオメモリ 8192 MB を上限にします。
- 値（VRAM 上限、1手の時間、latent 次元、unroll 長、simulations、replay 容量）は仮の値です（#301）。本文に具体値が無いため、実測後に確定します。unroll 長 5 は #500 の初期比較値です。
- 実装: `tools/mada_nai/mada_nai_baseline.py`

## 計測

同一 compute の勝率、推論遅延（平均・p50・p95）、1000 ノードあたりの勝率（探索効率）、期待校正誤差（ECE）、相手群ごとの最低勝率（held-out への頑健性）を求めます。探索効率と ECE の区間数は定義が本文に無いため仮の値です（#301）。
- 実装: `tools/mada_nai/mada_nai_benchmark.py`

## 強さ改善 loop

学習プロファイルを `tools/league_learning/learning_profile.py` で検査し、採用指標 `win_rate` を `tools/league_learning/adoption_gate.py` の判定で比べます。採用・不採用・判定不能を終了コードで返します。学習は起動しません。
- 実装: `tools/mada_nai/mada_nai_loop.py`

## 未実装

- World Model 本体（#301 の実装着手仕様 v2）
- League 登録の実処理（C++ の participant registry への登録。`league_entry` は記録だけを作ります）
- 研究枠 #221・#226・#312・#222、World Model の公式AI #331（欠落リストに理由を記載）
