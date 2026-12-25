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
| Standard baseline | 定義は決定済み。値は未計測で、未実装 | 下の「Standard baseline の決定」 | 学習基盤、#217、#498、GTX1080 級の計測（#301） |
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

- Standard baseline の数値（モデルサイズ、計算量、batch の値）。根拠がないため、下の手順で実測して定めます（#301）。構成と手順は次の節で決定しています。
- 強さ改善 loop の採否の閾値（#301 の本文で「閾値は実測後に定義する」とあるため）。
- World Model + Planning の先読みの予算の既定値と、深さの上限（[World Model + Planning 純粋部分 v1](WORLD_MODEL_PLANNING_PURE_V1.md) の仕様不足を参照）。
- 学習設定の unroll 長の上限と、損失の重み付き合計（[学習設定の純粋部分 v1](LEARNING_SETTING_PURE_V1.md) の仕様不足を参照）。
- 候補数の上限。Core への接続の時に決めます（依存: Core）。
- Core への接続（局面・合法手・終局判定の履歴付き利用）は #217 の履歴付き SearchRequest と千日手・連続王手の統合（open）に依存するため未実装です。履歴の読み取り専用ビュー（`SearchHistoryView`）は engine に既にあります。
- 実装接続仕様と構成の設計は #498、データ生成専用の参加者は #500 に依存するため、representation・dynamics・prediction の学習器の接続は未実装です。

### Standard baseline の決定（2026-12-25）

決定: Standard baseline は「表現・遷移と報酬・policy と value・planning をそろえた最小構成」とします。モデルサイズと計算量の値は、GTX1080 級の計測で定めます（#301）。

| 案 | 内容 | 根拠と既存設計との整合 | 依存 | 判定 |
| --- | --- | --- | --- | --- |
| A | 潜在次元・層数・探索回数などの数値を今決める | #301 の本文とコメント、既存の設計書に数値の根拠がありません。 | なし | 退けます |
| B | 他の Issue や一般 Preset の値を流用する | 別の AI の比較用の値や汎用の既定値で、この公式 AI の計測の根拠になりません。 | 流用元 | 退けます |
| C | 構成と実測手順を今決め、数値は実測で定める | #301 の想定構成、2026-12-16 のコメントの比較 A〜D、v3 の「初期値は提案」に合います。 | 学習基盤、GTX1080 級の計測機 | 採用します |

#### 構成

- representation、dynamics と reward、prediction（policy と value）を別々の version にします（v3）。
- planning は latent 上の vanilla PUCT とします。policy と value を使え、呼び出し回数で打ち切れるため、#301 の比較候補の中で基準に向きます。合法手の確定は実局面の根手だけで行います（v3）。
- 木の深さの上限は既存の `kDefaultPlanningDepth`、学習の unroll 長は既存の `kDefaultUnrollLength` を初期値にします。
- 再解析、蒸留、Gumbel と Sequential Halving、sampled actions、実局面での読み直し、不確実さによる深さの打ち切り、teacher committee は含めません。比較で改善を確かめた部品だけを追加します。
- 学習データは自己対局を使います。v3 の「再解析を中心に」は、再解析を足した構成 D の比較で採否を決めます。
- 比較は 2026-12-16 のコメントに合わせ、A（representation と policy/value のみ）、B（A に dynamics を追加、planning なし）、C（B に planning を追加。これが Standard baseline）、D（C に再解析を追加）を、同じ学習と探索の計算量で行います。

latent 上の PUCT は未実装です（#301）。既存の `plan_within_budget` は全候補を一様平均する先読みで、呼び出し回数が候補数の指数で増え、policy と value を使いません。小さな fixture の参照実装として残し、Standard baseline の planner にはしません。

#### 上限の定義

数値ではなく、満たす条件で定めます。次の両方を GTX1080 級の実機で満たす構成だけを候補にします。

- モデルサイズ: 推論は CPU へのオフロードなしで GPU に載ること。学習は fp16、勾配累積、勾配チェックポイントまでを使い、メモリ不足で停止しないこと。
- 計算量: 1 手の推論と planning の p95 が、対局の持ち時間設定（`time_control_config_hash` で識別するもの）に収まること。

#### 実測の手順

1. 計測の前に、計測機、持ち時間設定、seed、開始局面の集合、対局数、信頼水準を記録して固定します。値は実測で定めます（#301）。
2. 動作する最小のモデルから始め、latent の次元、各モデルの層と幅、batch を 1 軸ずつ大きくします。刻みは記録に残し、値は実測で定めます（#301）。
3. 構成ごとに parameter 数、peak VRAM、推論の遅延（平均と p95）、毎秒の model 呼び出し数を測ります。上限の条件を外れた軸は、そこで止めます。
4. 持ち時間の p95 に収まる最大の model 呼び出し回数を、その構成の `max_model_calls` にします。値は実測で定めます（#301）。
5. 候補を同じ学習データ量、同じ持ち時間、先後を入れ替えた対局で比べます。勝率の信頼区間が 0.5 をまたぐ場合は、小さい構成を選びます。
6. 選んだ構成の値と計測記録を、checkpoint の版とともに本書へ追記します（#301）。

GTX1080 級の実機がない間は、値を「未確定」のままにします。別の GPU や CPU の結果では代用しません。

### 実装範囲と残り（2026-12-25 確認）

- 今回の作業: 新しいコードは追加していません。既存の純粋部分（manifest・学習設定・World Model + Planning）を、対象の試験 3 件だけで確認しました。
- 独立した公式 AI 定義、学習・推論・checkpoint の設定（純粋部分）: 既存の実装で完了しています。
- Standard baseline: 構成、上限の定義、実測の手順は決定済みです。実装と実測は未着手です（#301）。
- 残り（実測または仕様確定が必要）: Standard baseline の数値（#301）、強さ改善 loop の閾値、先読みの上限、unroll 長の上限、損失の重み付き合計、候補数の上限。
- 残り（依存先）: Core 接続（#217）、学習器の接続（#498・#500）、League 登録と benchmark（Core と League 基盤）。

## 退けた案

- Standard baseline の数値を根拠なしに今決める案は退けました。計測の前提が変わると比較できないためです。
- Standard baseline の planner を全候補の先読みや Gumbel 系にする案は退けました。前者は呼び出し回数が指数で増え、後者は比較で追加する部品（#302、#312）だからです。
- Standard baseline の値を、既存の一般 Preset の既定値から流用する案は退けました。公式 AI の計測の根拠にならないためです。
- 強さ改善 loop の閾値を勝率だけで定める案は退けました。#301 の採用条件に反するためです。

## 未実装

- 学習の実行と checkpoint の保存・読み込み（依存: 学習基盤）。
- Core の局面・合法手への接続（依存: Core）。
- League への登録と benchmark の実行（依存: Core と League 基盤）。
- Standard baseline の実測（依存: 学習基盤と実測環境）。
