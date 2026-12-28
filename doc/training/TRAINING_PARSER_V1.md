# 学習データParser（Training Parser）v1

- 状態: 現行（v1）
- 最終確認日: 2026-12-28
- 行数の理由: 1つのParserの入力形式と検証項目を1文書にまとめているため。分割は別作業とします。

## 目的

AI作成ツールが複数の入力形式を、後段の前処理・学習から独立した共通中間Recordへ変換できるようにします。

最も基本的なimport形式は、Kadoka Core が出力する次の組み合わせとします。

- BoardState JSONL
- GameAux JSONL

Core schema 自体を AI Tools の都合で変更しません。

仕様の正本は [GameHistory 記録仕様](../specifications/GAME_HISTORY_RECORD.md) です。本書の入力形式は同仕様と次の点で一致させます（確認日 2026-12-28、Issue #92）。

- schema名は `kadoka.board_state` / `kadoka.game_aux` とする。
- 2 stream は `game_id + ply` で join する。`game_id` は ULID（26文字）とする。
- BoardState の `ply` は 0 開始で、合法手ごとに 1 増える。違法操作では増えない。
- GameAux の `event_index` は 0 開始で単調増加し、同一 ply の複数 event の順序を保持する。
- 違法手も GameAux event として残し、意味を変換しない。

## 配置

```text
tools/training_parser/
  include/kadoka/training/
    parser.hpp
    core_history_parser.hpp
    sfen_lines_parser.hpp
  src/
    parser.cpp
    core_history_parser.cpp
    sfen_lines_parser.cpp
```

CMake ターゲット:

```text
kadoka_shogi_training_parser
```

依存方向:

```text
Training Parser
      ↓
Runtime history/player contracts
      ↓
Authoritative Core
```

Runtime / Core から Training Parser への逆依存は作りません。

## Parserインターフェース

```cpp
class Parser {
public:
    virtual std::string_view id() const noexcept = 0;
    virtual std::string_view display_name() const noexcept = 0;

    virtual ParseSummary parse(
        std::span<const ParserSource> sources,
        ParsedRecordSink& sink
    ) const = 0;
};
```

Parser はファイル探索をしません。

入力は次の形とし、実ファイル、memory stream、archive 展開結果、network stream などを caller 側で自由に供給できます。

```cpp
struct ParserSource {
    std::string name;
    std::istream* stream;
};
```

#109 の再帰 Importer は次の責務を持ちます。

1. folder を探索する
2. source 候補を発見する
3. ParserSource を構築する
4. registry から Parser を選択する
5. parse する

## ParsedRecord（解析済み Record）

v1 中間 Record:

```cpp
struct ParsedRecord {
    std::optional<std::string> game_id;
    std::optional<std::uint64_t> ply;
    std::string sfen;
    Color side_to_move;
    runtime::HistoryClock clock;
    std::vector<ParsedEvent> events;
    SourceProvenance provenance;
};
```

保持するもの:

- canonical 局面
- 手番（side-to-move）
- 表示用の持ち時計（visible clock）
- 同一 ply の action / terminal event
- 出所（source provenance）

保持しないもの:

- policy target（方策の教師）
- 価値（value / Q）
- 学習重み（training weight）
- 分割（split）
- 正規化済み特徴テンソル（normalized feature tensor）
- モデル固有の符号化（model-specific encoding）
- 探索ログ（search log）

これらは後段の Dataset / Preprocess / Training 層で生成します。

## 出所（Provenance）

```cpp
struct SourceLocation {
    std::string source_name;
    std::uint64_t line;
};

struct SourceProvenance {
    std::string parser_id;
    std::vector<SourceLocation> locations;
};
```

Core history の 1 つの ParsedRecord には、次をすべて記録します。

- 対応する BoardState 行
- 同一 `game_id + ply` の GameAux 行

これにより、後から元データへ追跡できます。

## ParsedEvent（解析済みイベント）

```cpp
struct ParsedEvent {
    std::uint64_t event_index;
    ParsedEventType type;
    std::optional<Color> actor;
    std::optional<PlayerAction> action;
    std::optional<ActionResult> result;
    std::optional<GameOutcome> terminal;
    SourceLocation source;
};
```

GameAux の意味を学習ツールの都合で変換せず、そのまま保持します。違法手も event として残します。

## エラー契約

```cpp
enum class ParseErrorCode {
    InvalidInputCount,
    DuplicateSourceName,
    UnsupportedInput,
    MalformedRecord,
    JoinMismatch,
    OrderingViolation,
    InternalError,
};
```

`ParseError` は次を保持します。

- parser_id
- source_name
- line
- message
- recoverable

streaming parser は data error を例外だけで外へ投げず、可能なものは sink へ構造化して報告します。

## ParsedRecordSink（出力先インターフェース）

```cpp
class ParsedRecordSink {
public:
    virtual void on_record(ParsedRecord record) = 0;
    virtual void on_error(ParseError error) = 0;
};
```

Parser は vector を返すことを必須にしません。大量データでは caller が次のいずれかを行えます。

- DB へ逐次保存する
- Dataset builder へ逐次送信する
- batch buffer へ追加する

テストや小規模利用向けに `CollectingParsedRecordSink` も提供します。

## Parserレジストリ

```cpp
ParserRegistry registry =
    make_reference_parser_registry();
```

reference registry には次を登録します。

- `kadoka.core_history.v1`
- `reference.sfen_lines.v1`

ID の重複は拒否します。registry により format の実装を差し替え可能にし、他ソフト由来の棋譜や CSV などを後から追加できるようにします。

## Core履歴Parser

Parser ID（識別子）:

```text
kadoka.core_history.v1
```

入力は 2 stream です。

- BoardState JSONL
- GameAux JSONL

source の順序や filename には依存せず、先頭 data record の `schema` で役割を識別します。

### ストリーミング結合

全 record を一括で load せず、両 stream を 1 record ずつ先読みします。

```text
BoardState ply 0 ─┐
GameAux ply 0 #0  ├→ ParsedRecord ply 0
GameAux ply 0 #1  ┘

BoardState ply 1 ─┐
GameAux ply 1 #2  ├→ ParsedRecord ply 1
GameAux ply 1 #3  ┘
```

検証項目:

- BoardState の ply は 0 開始、1 ずつ増加する
- game_id は pair 内で一定である
- GameAux の game_id が BoardState と一致する
- GameAux の event_index は 0 開始、1 ずつ増加する
- GameAux の ply に対応する BoardState が存在する
- terminal の後に追加 event がない
- terminal の後に追加 BoardState がない
- schema / version の検証は Runtime 正本 reader を使う

違法手が同一 ply に複数存在しても、正常に join します。

## SFEN行の参照Parser

Parser ID（識別子）:

```text
reference.sfen_lines.v1
```

1 source を受け取り、1 行 1 SFEN として読みます。

例:

```text
# comment
lnsgkgsnl/1r5b1/... b - 1
lnsgkgsnl/1r5b1/... w - 2
```

- 空行は無視する
- `#` で始まる行は無視する
- valid な SFEN は 1 ParsedRecord とする
- game_id / ply は null とする
- clock / events は空とする
- malformed 行は recoverable error とし、その後も読み続ける

これは追加 Parser 実装の最小 reference であり、本番の棋譜 format を定義するものではありません。

## 非対象

このIssueでは実装しません。

- 再帰的なフォルダ走査（#109）
- schema自動判定のレジストリ調停（#109）
- 前処理（preprocessing）
- train / validation の分割
- 学習対象（training target）の生成
- 学習器（trainer）
- GUI
- モデル選択器（model selector）

## 次の接続

```text
Folder Import (#109)
      ↓
Parser Registry / Parser (#11)
      ↓
ParsedRecord stream
      ↓
Preprocess / Split
      ↓
Trainer
```

これにより、ユーザーは最終的に親 folder を 1 つ選択するだけで、配下の Core 履歴をまとめて AI Tools へ流せるようになります。
