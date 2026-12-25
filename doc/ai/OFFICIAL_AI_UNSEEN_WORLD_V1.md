# 公式 AI「まだない世界」の設計入口 v1

- 状態: v1 設計入口（純粋部分の実装へのリンクと未完了の完了条件の一覧。学習・League 登録・benchmark は未実装）
- 最終確認日: 2026-12-25
- 関連 Issue: #301（まだない世界）。親: #205。
- 関連文書: [Preset と公式 AI の契約（設計案）](PRESET_CONTRACT_V1.md)、[World Model + Planning 純粋部分 v1](WORLD_MODEL_PLANNING_PURE_V1.md)、[公式 AI「まだない世界」の manifest 純粋部分 v1](OFFICIAL_AI_MANIFEST_V1.md)、[学習設定の純粋部分 v1](LEARNING_SETTING_PURE_V1.md)

## 要約

「まだない世界」は、World Model と Planning を中核にして Kadoka の実戦での強さを追求する、名前付きの公式 AI です。MuZero や World Model などの一般手法は、AI 作成ツールから誰でも使える汎用の Preset として別に維持します。本書は、公式 AI の完了条件と、それぞれの実装の状態、依存先、仕様不足の項目を一覧にします。

本書は設計の入口です。値や閾値は書きません。実装の詳細は各純粋部分の文書に書きます。

## 目的と非目標

- 目的: 公式 AI を汎用 Preset から分けて定義し、完了条件ごとに何が済み、何が未着手かを追えるようにします。
- 非目標: 論文の再現。モデルを使わない探索を公式 AI の目的にすること。学習や対局の実行を本書で行うこと。

## 分離の原則

- Preset（汎用手法の組み合わせ）と公式 AI の個体（名前・版・checkpoint を持つ独立した個体）は分けて扱います。
- 「まだない世界」は Preset の既定値ではありません。
- 採否は、同一条件の未学習評価で固有の目的（計画寄与、予測精度、Elo）が改善し、既存の制約を満たすかで決めます。勝率だけで設計を変えません。

## 完了条件と実装の状態

| 完了条件 | 状態 | 対応する文書・実装 | 依存先 |
| --- | --- | --- | --- |
| 汎用 World Model Preset と独立した公式 AI 定義 | 純粋部分のみ | [manifest 純粋部分](OFFICIAL_AI_MANIFEST_V1.md) | Preset 契約の確定 |
| 学習・推論・checkpoint の設定 | 純粋部分のみ | [学習設定](LEARNING_SETTING_PURE_V1.md)、[World Model + Planning](WORLD_MODEL_PLANNING_PURE_V1.md) | 学習基盤 |
| Standard baseline | 未実装（仕様不足） | 下の仕様不足の節 | 実測と GTX1080 級の計測 |
| League 登録 | 未実装 | 参加個体の登録は [競技個体 Registry](PARTICIPANT_REGISTRY_V1.md) | Core と League 基盤 |
| benchmark | 未実装 | 評価指標は下の一覧 | Core と League 基盤 |
| 強さ改善 loop | 未実装（判定閾値は仕様不足） | 採用条件は本書の分離の原則 | 実測 |
| manifest / versioning | 純粋部分のみ | [manifest 純粋部分](OFFICIAL_AI_MANIFEST_V1.md) | 学習基盤（checkpoint の実在確認） |

## 評価指標

単一の loss では判定しません。次の項目を別々に計測します。

- League の rating と対戦相手ごとの勝率の表。
- 同一 compute での勝率。
- 推論の遅延。
- 探索の効率。
- 確信度の較正（calibration）。
- 古い世代に対する退行の有無。
- 異なる方式の AI の held-out に対する頑健さ。

## 仕様不足（#301）

次の項目は #301 の本文に値や基準がないため、推測で値を作りません。実測または仕様の確定の後に別途扱います。

- Standard baseline の具体的な構成（GTX1080 級での計算量とモデルサイズの値）。
- 強さ改善 loop の採否の閾値（#301 の本文で「閾値は実測後に定義する」とあるため）。
- World Model + Planning の先読みの予算の既定値と、深さの上限（[World Model + Planning 純粋部分 v1](WORLD_MODEL_PLANNING_PURE_V1.md) の仕様不足を参照）。
- 学習設定の unroll 長の上限と、損失の重み付き合計（[学習設定の純粋部分 v1](LEARNING_SETTING_PURE_V1.md) の仕様不足を参照）。
- 候補数の上限。Core への接続の時に決めます（依存: Core）。
- Core への接続（局面・合法手・終局判定の履歴付き利用）は #217 の履歴付き SearchRequest と千日手・連続王手の統合（open）に依存するため未実装です。履歴の読み取り専用ビュー（`SearchHistoryView`）は engine に既にあります。
- 実装接続仕様と構成の設計は #498、データ生成専用の参加者は #500 に依存するため、representation・dynamics・prediction の学習器の接続は未実装です。

## 退けた案

- Standard baseline の値を、既存の一般 Preset の既定値から流用する案は退けました。公式 AI の計測の根拠にならないためです。
- 強さ改善 loop の閾値を勝率だけで定める案は退けました。#301 の採用条件に反するためです。

## 未実装

- 学習の実行と checkpoint の保存・読み込み（依存: 学習基盤）。
- Core の局面・合法手への接続（依存: Core）。
- League への登録と benchmark の実行（依存: Core と League 基盤）。
- Standard baseline の実測（依存: 学習基盤と実測環境）。
