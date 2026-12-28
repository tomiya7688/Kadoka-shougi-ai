# Kadoka Shougi AI

Kadoka Shougi AI は、どれだけ計算資源を積むかではなく、複数のエンジンの性格を作り、比べ、そこから学ぶことを目的とした実験的な将棋 AI プロジェクトです。

このプロジェクトには次のものを含めます。

- 評価関数によるエンジン
- 評価関数と機械学習を組み合わせたエンジン
- 非常に速い候補更新型のエンジン
- Mine Learning（状態や履歴を変えた学習実験）
- 木構造の学習実験
- Kadoka や Maru などの、性格を明確に持たせた「おばけ」エンジン
- 再現可能な自己対局、ベンチマーク、分析ツール

## 本書の位置づけ

このファイルはリポジトリの入口です。正本は日本語です（[文書言語方針](doc/architecture/DOCUMENTATION_POLICY.md)）。英語版 [README.en.md](README.en.md) は補助翻訳で、内容が異なる場合は日本語版を正とします。

## プロジェクトの状態

🚧 中核の実装段階です。

現在の中核には、盤と持ち駒の表現、SFEN の読み書き、擬似合法手と合法手の処理、検証済みの小さな実行ループがあります。探索、学習エンジン、千日手と連続王手の完成、USI は、今後の主要な目標です。

## 設計の原則

1. **AI なしで動く将棋の中核を先に作る。** 中核は、AI パッケージを入れなくても普通の将棋アプリとして動く必要があります。ルール、対局の進行、勝敗の判定、棋譜、人が指す対局は AI に依存しません。
2. **強さより正しさを先にする。** 中核が不正な局面を作るなら、探索も学習も役に立ちません。
3. **プレイヤーは交換可能にする。** 人間、内蔵、外部、スクリプトのプレイヤーは、同じ対局向けの境界を使います。対局は通常の観測できる状態を渡し、行動を受け取ります。合法手の一覧は、AI の必須入力ではありません。
4. **持ち時間は一級の仕様にする。** 時間制限があるときは、エンジンがその時点で持っている最善の結果を返せるようにします。
5. **説明できることを重視する。** 評価型のエンジンは、局面にその点数が付いた理由を示せるようにします。
6. **実験は再現できるようにする。** 乱数の種、エンジンの設定、モデルの版、対局の記録を残せるようにします。
7. **おばけは愚かでよいが、ルールを壊してはいけない。** キャラクターの振る舞いは、正しい合法手の判定より上の層に置きます。
8. **実装の作業は局所化する。** Codex や人間の貢献者が、対象の部分、受け入れ試験、対象外の振る舞いをすぐに特定できるようにします。

## ビルド

Windows では次のコマンドを実行します。

```bat
build.bat
```

このコマンドは、構成の検査、CMake の構成、Release ビルド、CTest の実行を行います。

CI は、姉妹プロジェクトと同じ形式に従います。

- Linux: CMake ビルド、CTest、`kadoka_training_smoke` の実行
- Windows: `build.bat`、CLI の簡単な動作確認、開発者向け実行ファイルの成果物

アップロードされる実行ファイルは開発者向けのビルド成果物です。まだ正式に定めた配布パッケージではありません。

## AI 支援の開発

まず `AI_CONTEXT.md` から始め、広い文書を開く前に作業の経路を決めます。

```text
python tools/context_route.py --list
python tools/context_route.py move-generation
python tools/kadoka_rule_checker/script/kadoka_rule_checker.py .
```

このリポジトリは、Kadoka Othello AI の文脈経路と依存関係の検査を取り入れています。そのうえで、将棋固有の正しさの境界を残しています。

## 予定の構成

```text
engine/       将棋の局面と中核のルール
engines/      個別の AI 実装
protocol/     USI などのフロントエンド
tools/        学習、自己対局、変換、分析のツール
tests/        正しさと回帰のテスト
doc/          詳しい開発文書
  architecture/    構成と依存関係の決定
  specifications/  ルール、API、ファイル形式の仕様
  diagrams/        図、表、視覚的な設計メモ
models/       モデルの情報と参照先。大きな学習済みデータはここにはコミットしない
```

リポジトリ全体の情報はこの README に置きます。詳しい文書は通常 `doc/` の下に、適切な下位フォルダを使って追加します。関係の異なるファイルを `doc/` の直下に並べないようにします。

## 文書

- [日本語正本と既存英語文書の移行方針](doc/architecture/DOCUMENTATION_POLICY.md)
- [Architecture（構成）](doc/architecture/ARCHITECTURE.md)
- [Context routing（文脈の経路）](doc/architecture/CONTEXT_ROUTING.md)
- [開発・PR作業手順（日本語）](doc/development/PR_WORKFLOW.md)
- [Sibling project alignment（姉妹プロジェクトとの整合）](doc/architecture/SIBLING_PROJECT_ALIGNMENT.md)
- [手法移植の出典・ライセンス記録](doc/architecture/METHOD_PORTING_PROVENANCE.md)
- [Engine runtime（エンジンの実行環境）](doc/specifications/ENGINE_RUNTIME.md)
- [Model Registry v1（日本語）](doc/model_hub/MODEL_REGISTRY_V1.md)
- [Move generation specification（手の生成の仕様）](doc/specifications/MOVE_GENERATION.md)
- [Dataset Registry v1（日本語）](doc/training/DATASET_REGISTRY_V1.md)
- [C++安全性CI](doc/architecture/CPP_SAFETY_CI.md)
- [1.0.0 リリース到達条件](doc/release/1.0.0.md)
- [図の領域（Diagram area）](doc/diagrams/README.md)

## 初期のエンジン系統

- **Evaluate（評価）** — 手で作った評価と探索
- **Evaluate Learning（評価と学習）** — 評価と学習で得た部品の組み合わせ
- **Hyper Fast（超高速）** — 応答時間を最優先にした候補更新型のエンジン
- **Mine Learning（マイン学習）** — 状態や履歴を変えた複数の学習実験
- **Tree AI（木構造 AI）** — 学習とともに育てられる木構造の学習データ
- **Kadoka Best AI（最強の総合型）** — 時間の予算の中で実用的に最も強い、複数手法の組み合わせ
- **Super Star（スーパースター）** — 実績のある手法を集めた大型のアンサンブル
- **Obake Kadoka / Maru（おばけ Kadoka / まる）** — UI とテストのために、わざと弱く性格を持たせたエンジン

## 配布物の検証

配布物は SHA-256 と GitHub Artifact Attestation で検証できます。手順は [ダウンロードした配布物の検証方法](tools/release_gate/VERIFY.md) を参照してください。詳しい対応状況は [配布成果物の checksum と Artifact Attestation](doc/release/ARTIFACT_ATTESTATION.md) にあります。

## ライセンス

このリポジトリは 3 つのライセンスの層を使います。それぞれの区分の定義は [LICENSING.md](LICENSING.md) に書いていますが、制限の対象になるコードの場所の一覧はまだ完成していません（同書の「棚卸しの状況」を参照）。

- **Apache License 2.0**（`LICENSE`、`NOTICE`）— オープンソースの部分に適用します。GUI ツール、将棋のリーグ、AI を作るためのツール（手法の部品、データ生成、学習の流れ、USI の対局実行、インストーラ）が対象です。
- **KADOKA-RESTRICTED-1.0**（`official/LICENSE.md`、フォルダ `official/`）— 名前のある公式 AI（例: 賢者メリースライム）と公式プリセットに適用します。ソースコードは読めます。利用は個人の試験利用に限ります。改変は認めません。再配布は、商用か否かを問わず、事前の相談が必要です。このライセンスは法務の確認前の草案です。
- **Kadoka Shougi AI Character License**（`CHARACTER_LICENSE.md`）— 公式 AI のキャラクター名と、見た目のデザインや画像に適用します。

この変更の前に MIT License で公開されたソフトウェアは、引き続き MIT License のもとで利用できます。
