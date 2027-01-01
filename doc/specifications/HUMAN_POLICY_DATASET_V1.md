# Human Policy Dataset v1

- 目的: Shougi man Lv1〜Lv4（Issue #361）の学習に使う、人間同士の対局記録の絞り込みと HumanGame の形を定めます。
- 状態: 一部実装（v1）。人間同士の絞り込みと HumanGame の形を実装し、テスト（`tests/human_policy_filter_test.py`）を備えます。取得器・Lv 境界・学習・評価は未実装です。
- 最終確認日: 2027-01-01

> **この文書は日本語正本（canonical document）です。**

## 要約

Human Policy は、棋力帯ごとの人間棋譜だけから「その棋力帯の人間が打ちやすい手」を学ぶ方式です。この文書は、その入口として、取得済みの対局記録から人間同士の対局だけを残し、プレイヤー識別子を含まない HumanGame の形へ変換する規則を定めます。実装は `tools/human_policy/human_game_filter.py` の `filter_human_games` で、入力は source 由来の対局記録の一覧、出力は残した HumanGame と除外理由ごとの件数です。

## 範囲

実装済み:

- 両者の bot / AI 判定が明示的に False の対局だけを残す。判定が無い（None）対局は人間と確認できないため除外する。
- 指し手が空の対局、結果が `sente_win` / `gote_win` / `draw` 以外の対局、日付が不正な対局、出典（source）が無い対局を除外する。
- 除外理由ごとの件数を返す。
- HumanGame の形へ変換する。プレイヤー名・アカウント ID は複製しない。game_id は `source:game_id` の SHA-256 にする。日付は年月（`date_bucket`）にする。`human_verified` は True にする。棋力は source 固有の値のまま保持する。

未実装（後続の作業で扱う）:

- human game source の確定と利用条件の確認。
- gentle fetcher（取得器）。
- rating 分布の調査と、Lv1〜Lv4 の棋力境界の決定。棋力境界は取得後の分布を見て決めるため、この文書では固定しません。
- Lv 別 dataset の生成、Lv 別 Human Policy の学習。
- held-out の人間の手による benchmark。
- self-evaluation との学習境界。
- #323 の表示と Pure / Reference 登録。

## HumanGame の形

```
HumanGame {
  source
  game_id_hash
  player_strength_sente   （source 固有の値。None 可）
  player_strength_gote    （source 固有の値。None 可）
  strength_system
  moves
  result                  （sente_win / gote_win / draw）
  time_control
  date_bucket             （YYYY-MM）
  human_verified          （常に True）
}
```

不要なプレイヤー識別子は、学習 dataset に残しません。

## 仕様不足（実装しない部分）

次の項目は、本文に具体的な値や規則が無いため、推測で実装していません。

- gentle fetcher の数値（request 間隔、jitter の幅、backoff の初期値と上限）。本文は「十分な間隔」「jitter」などの方針のみを示します。
- source の選定と、その利用条件（Lishogi の API 利用条件を含む）。
- 棋力境界の値。取得後の分布を見て決める方針です。
- 対局記録の入力形式（Lishogi の JSON など）。source の確定後に、変換の層を別途定めます。
- 学習後の評価の閾値。実測後に定義する方針です。
