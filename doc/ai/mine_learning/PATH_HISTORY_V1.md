# 経路履歴 v1

- 状態: v1 仕様
- 最終確認日: 2026-12-28

## 目的

湯のみコウモリなど、同じ盤面でもそこへ至った手順を特徴として使うAI向けに、現在局面と保持する着手列を一つの履歴として扱います。

```cpp
FullMovePathHistory history{initial_sfen};
history.record("7g7f", next_sfen);
const std::string key = history.identity();
```

`FullMovePathHistory` は記録した全着手を残します。`LastNMovePathHistory` は指定数まで直近の着手を残します。どちらも `current_position_sfen()` で最新局面を返し、同じ局面でも保持着手列が異なれば別の `identity()` を返します。

## 記録のしかた

`record(move_usi, resulting_position_sfen)` は、着手と着手適用後のSFENを同時に渡します。SFENの生成と着手の合法性確認は呼び出し側の責務です。この型は入力を再生せず、学習用の経路情報を保存します。

`FullMovePathHistory` を使うと、経路の全手順を保持します。`LastNMovePathHistory(capacity, initial_sfen)` は最大 `capacity` 手を保持します。capacityが0なら着手列を残さず、現在局面だけを更新します。

## 保存形式

保存データは `KPH\0` magic、64-bit big-endianのformat version、形式種別、保持上限、現在SFEN、着手数、各USI着手のUTF-8 byte長と内容を順に並べたバイナリ形式です。各整数と文字列の長さは8 byteです。version 1では形式種別 `1` が全手、`2` が直近N手です。全手形式の保持上限は0です。

文字列は長さで区切るため、区切り文字や改行を含んでも切り分けを誤りません。復元時に未知version・未知形式・切り詰め・余分なbyte・空の着手を検出すると `std::invalid_argument` を送出します。

```cpp
const std::string bytes = history.serialize();
std::unique_ptr<PathHistory> restored = deserialize_path_history(bytes);
```

`identity()` は保存形式と同じ正準バイト列を返します。これはハッシュではなく内容を完全に含む識別子です。そのためハッシュ衝突はありませんが、完全な履歴を使う場合は着手列に比例した長さになります。直近N手形式のidentityには、現在SFEN、保持着手列、設定上限が含まれます。

局面は局面ハッシュではなくSFENで、着手列とは別の項目として保存します。#17 の実装着手仕様 v2 は「局面hash」と書いていますが、ハッシュは衝突の可能性があり局面を復元できないため退けました。SFENなら衝突がなく、学習sampleや開始局面との照合にそのまま使えます。

## 開始局面と照合

履歴の開始SFENは呼び出し側が保持します。保存形式と `identity()` には含みません。開始局面が違っても、現在局面と着手列が同じなら `identity()` は一致します。区別が必要な場合は、開始SFENと `identity()` を組にして扱います。

開始SFENの取り違えは `path_history_matches_start(history, start_sfen)` で検出します。開始局面から保持着手を合法手として再生し、盤面・持ち駒・手番を現在局面と比べます。手数の欄は比べません。非合法手や不一致は `false`、解析できないSFENは `std::invalid_argument` です。直近N手形式では、保持している最初の着手の直前の局面を渡します。`record` は従来どおり再生しないため、確認が必要な呼び出し側だけがこの関数を使います。

比較した案は次の3つです。

| 案 | 判断 |
| --- | --- |
| 開始SFENを保存形式に追加する | 退けました。形式versionの更新が必要で、開始SFENを呼び出し側が持つ方針（#17 実装詳細 v3）に反します。 |
| 手番と手数の偶奇だけで確認する | 退けました。手番が同じ別の局面を見分けられません。 |
| 着手を再生して照合する | 採用しました。形式を変えず、既存の合法手生成で取り違えを検出できます。 |

再生で同じ現在局面に着く別の開始局面は、区別できません。

## 未接続の部分

次は他のIssueの実装につなぐ口で、この型では接続していません。

- 対局側の確定着手記録から `record` を呼ぶ接続と、終局判定は [#217](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/217) で扱います。`SearchHistoryView` は局面列だけを持つため、差分から着手を推定しません。
- 経路を使う候補手評価は [#57](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/57) で扱います。
- 経路特徴を使う学習と、経路の有無を比べる評価は [#75](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/75) で扱います。

学習sampleへの取り込みは [Training Sample v1](../../training/TRAINING_SAMPLE_V1.md) の `from_path_history` が実装しています。

## 確認

`path_history_test` は全手・直近N手の保存と復元、同一局面へ至る異なる経路の識別、空履歴、0手保持、直近N手の境界、開始SFENの照合、合法な手順前後で同じ局面に着く経路の識別、破損データ拒否を確認します。
