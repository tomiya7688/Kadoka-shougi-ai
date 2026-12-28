# ユーザー登録 AI とユーザーのリーグ v1

- 目的: ユーザーが好きな AI を登録し、その AI を含むリーグを自分で作って、対局と Rating を見られる流れを定めます。
- 状態: 方針（設計のみ）。実装は Issue で扱います。
- 最終確認日: 2026-12-15

> 要約: ユーザーは、外部の USI エンジンや自作の AI を登録できます。登録した AI は、同じ条件の対局と Rating の仕組みで、他の AI と比べられます。登録された AI を実行するには、隔離（サンドボックス）が前提です。隔離が入るまでは、ユーザーが実行するものを、ユーザー自身の環境で起動する形に限ります。

この文書の日本語版が正本です。

## 目的

このアプリは、ユーザーが好きな AI を作れることを目的にしています。作った AI が、既存の AI と比べて強いか、どんな戦い方かを、ユーザー自身が確かめられる必要があります。そのために、登録とリーグ作成を一つの流れとして定めます。

## 流れ

1. **登録**: ユーザーが AI を登録します。登録の形は次の 2 つです。
   - 外部の USI エンジン（実行ファイルと設定）。
   - AI パッケージ（manifest を持つ自作の AI。[AI Package manifest の権限・資源](AI_PACKAGE_MANIFEST_PERMISSIONS.md) に従う）。
2. **参加者への追加**: 登録した AI は [Participant Registry v1](../ai/PARTICIPANT_REGISTRY_V1.md) に、出所（provenance）、ライセンス、model version、設定の hash とともに記録されます。
3. **リーグの作成**: ユーザーが、参加者の集合（例: 固定の基準 AI と、登録した AI）を選び、リーグを作ります。
4. **対局**: [AIリーグ対局 Scheduler v1](../ai/LEAGUE_MATCH_SCHEDULER_V1.md) が、先後入れ替え・固定の開始局面・固定の時間（またはノード数）で対局を組みます。
5. **結果と Rating**: [AIリーグ Rating Store v1](../ai/LEAGUE_RATING_STORE_V1.md) が Rating と不確実性を更新します。勝率の行列も保存します。

## 登録の条件

- 外部 USI エンジンは、標準入出力で USI に応答することを確認してから登録します（[USI 対局ランナー](USI_MATCH_RUNNER.md) の検査）。
- 登録時に、出所、ライセンス、評価関数の配布条件を記録します（[#60](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/60) の方針）。
- ライセンスが不明な評価関数は、そのユーザーのローカルでのみ使い、このアプリの配布物には含めません。

## 隔離の前提

- 登録された AI のコードは、信頼されていないものとして扱います。
- 実行は、隔離された AI Runner（[#63](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/63)）と、OS の隔離（[#79](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/79)）を経由します。
- 隔離が入るまでは、登録した外部 USI エンジンを、ユーザー自身の環境でプロセスとして起動する形に限ります。このアプリは、その AI のコードを読み込んだり、同じプロセスで実行したりしません。
- 権限（ネットワーク、ファイルの読み書き）は、manifest で宣言し、宣言外の権限は与えません（[#61](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/61)、[#24](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/24)）。

## 評価の扱い

- 登録した AI の強さは、そのリーグの中で Rating と勝率の行列として読みます。固定の基準 AI と比べるのが基本です。
- 水匠5 への勝率は、ユーザーのリーグの評価には使いません。水匠5 は、賢者メリースライム全体の合格条件に限ります（[賢者メリースライムの合格条件](SAGE_STRENGTH_TARGET.md)）。

## 対象外（v1）

- 登録した AI の、公開や配布（Model Hub での共有）。
- 登録した AI の学習（学習は、別の学習の仕様で扱います）。
- 隔離が入る前の、任意コードの実行。

## 関連

- [賢者メリースライムの構成と部品の評価](SAGE_COMPOSITION_V1.md)
- [USI 対局ランナー](USI_MATCH_RUNNER.md)
- [Participant Registry v1](../ai/PARTICIPANT_REGISTRY_V1.md)
- [AIリーグ対局 Scheduler v1](../ai/LEAGUE_MATCH_SCHEDULER_V1.md)
- [AIリーグ Rating Store v1](../ai/LEAGUE_RATING_STORE_V1.md)
- 関連する Issue: [#24](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/24)、[#36](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/36)、[#61](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/61)、[#63](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/63)、[#79](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/79)、[#99](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/99)
