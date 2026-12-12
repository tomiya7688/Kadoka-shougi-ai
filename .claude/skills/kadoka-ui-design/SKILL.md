---
name: kadoka-ui-design
description: Kadoka Shougi AI の画面（対局・AI作成・学習と評価・Model Hub）を作る時に使う。ADR-0003 の静的 HTML/CSS/JS の形、doc/ui/DESIGN_TOKENS_V1.md の色・文字・間隔、UI Analyzer の検査項目に合わせて、画面を設計・実装・確認する。
---

# Kadoka 画面デザイン

## 最初に読む

1. `doc/adr/0003-gui-technology.md`: 技術（ビルド工程なしの静的 HTML/CSS/JS、ローカルサーバー、C++ 変換コマンド）
2. `doc/ui/DESIGN_TOKENS_V1.md`: 色・文字・間隔の変数
3. `doc/ui/UI_ANALYZER_V1.md`: 画面が通すべき検査

## 手順

1. 画面の目的と操作を 1 行で書く（例: 「人間が将棋を 1 局完了できる」）。
2. 主要な操作には、UI Analyzer が探す `data-testid` を付ける。
3. 色は必ず `var(--color-…)` を使う。直接の色の値を書かない。
4. 操作できない・失敗・完了の状態は、色だけでなく文字でも示す。
5. キーボードだけで主要な操作に届くことを確かめる（Tab の順序を崩さない）。
6. 実装したら、ヘッドレスブラウザでスクリーンショットを撮り、盤面と文字が重ならないことを目で確かめる（幅 1280px と 960px の 2 通り）。

## 禁止

- 外部のフォントや CDN の読み込み（ネットワークに依存させない）
- 色だけで状態を示すこと
- フォーカス枠を消すこと
- ローカルサーバーを 127.0.0.1 以外で待ち受けること

## 完了の確認

- `python3 tools/check_docs.py doc` と `python3 tools/check_links.py <変更した文書>` が通る。
- UI Analyzer（実装後）の必須検査が全部通る。
