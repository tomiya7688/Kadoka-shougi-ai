# 履歴つき探索の共有契約 v1（#217）

- 目的: 対局の局面履歴を Runtime から Engine へ読み取り専用で渡す共有 I/F を確定し、千日手・連続王手の裁定を Core に一本化する前提を定めます。
- 状態: 設計案（第1段階の I/F、第3段階の USI 履歴構築、第4段階の判定関数は実装済み。Runtime からの供給と探索への統合は未実装）
- 最終確認日: 2026-12-26
- 承認: 未承認（主担当の判断待ち）
- 関連: [探索要求 Search Request v1](../specifications/SEARCH_REQUEST_V1.md)、[千日手の裁定](../specifications/REPETITION_ADJUDICATION.md)、[Engine Runtime Contract](../specifications/ENGINE_RUNTIME.md)、[AI 実装の接続レビュー](../development/AI_IMPLEMENTATION_CONNECTION_REVIEW.md)

> **この文書は日本語正本（canonical document）です。**

## 要約

既存の `Engine::search(const Position&, const SearchLimits&)` は、探索開始前の対局履歴を受け取れません。そのため、探索木の中で千日手や連続王手を正しく裁定できません。この文書は、履歴を借用の読み取り専用ビュー `SearchHistoryView` として渡し、それを `SearchRequest` にまとめる共有 I/F を定めます。既存の `search(position, limits)` は壊しません。既定の `search(request)` は互換アダプタとして動き、履歴を検証してからレガシー `search` へ委譲します。

後続（Runtime からの供給、USI の moves 列からの履歴構築、探索の prefix と local path、千日手の探索統合、TT の扱い）は、この文書の契約に従って段階的に接続します。本文書は I/F と不変条件を確定します。探索アルゴリズムの変更は含みません。

## 用語

| 用語                | 意味                                                             |
| ----------------- | -------------------------------------------------------------- |
| canonical history | Runtime が保持する、対局の正本の局面列。AI は変更できません。                           |
| prefix            | 探索開始前の履歴（canonical history のうち、探索対象より前の部分）。                    |
| local path        | 探索中に子局面を辿って作る仮想的な局面列。Runtime の履歴は変えません。                        |
| history-aware     | 履歴を読んで千日手・連続王手を探索内で扱う Engine。`history_aware()` が `true` を返します。 |

## 共有 I/F（確定）

既に `engine/include/kadoka/engine.hpp` にあり、本文書がその契約を確定します。

```cpp
struct SearchHistoryView {
    std::span<const Position> positions;
};

struct SearchRequest {
    const Position& position;
    SearchLimits limits;
    SearchHistoryView history;
};

class Engine {
  public:
    virtual SearchResult search(const Position& position, const SearchLimits& limits) = 0;
    virtual bool history_aware() const;                       // 既定 false
    virtual SearchResult search(const SearchRequest& request); // 既定は互換アダプタ
};
```

### 履歴の不変条件

- `positions` は、初期局面から accepted legal move 後の各局面までを時系列に含みます。
- 末尾の要素は `SearchRequest::position` と盤面・持ち駒・手番で一致します（手数は比べません）。
- 空の履歴、または末尾が一致しない要求は `std::invalid_argument` で拒否します。この検査は既定の `search(request)` が行います。
- `positions` は借用です。`SearchRequest` の寿命（`search` の呼び出し中）を呼び出し側が保証します。Engine は、対局の後にこの参照や span を保存しません。
- Engine は履歴を変更しません。履歴は `std::span<const Position>` でのみ渡します。

### 互換アダプタ

- 既存の派生クラスは `search(position, limits)` だけを実装したままで動きます。
- 既定の `search(request)` は、履歴の末尾の検査のあと `search(request.position, request.limits)` を呼びます。
- 既定の `history_aware()` は `false` です。アダプタは、履歴を使って千日手を探索したとは見なしません。したがって履歴つきの能力を偽装しません。
- 既定のアダプタは、先頭側の履歴が正しい対局列かは検証しません（末尾の一致だけを検証します）。先頭側の整合は Runtime の責務です。

### Capability（能力の表明）

- Engine の能力は `history_aware()` で表します。これが `false` の AI も対局には参加できます。ただし、その AI は探索内で将来の反復を認識できないことを、telemetry と provenance から識別できる必要があります。
- 参加者 Registry（[競技個体 Registry v1](PARTICIPANT_REGISTRY_V1.md)）へ載せるメタデータの名前（例: `history_aware_search`）は仮の名前です。#217 の主担当が確定します。

## 千日手の裁定

- 千日手と連続王手の裁定は、既存の `adjudicate_repetition(std::span<const Position>)`（`engine/include/kadoka/repetition.hpp`）と同じ規則を使います。同一性は盤面・両者の持ち駒・手番で決まり、手数は無視されます。
- 各 AI は独自の千日手判定を作りません。裁定の正本は Core です。
- 探索の中で千日手を扱う時の好み（引き分けを避けるか等）は、各 AI の探索の設計で定めます。裁定そのものは変えません。

## 探索木内の扱い（方針）

- 探索開始前の履歴を prefix、探索中の子局面を local path とみなし、論理的には `prefix + local_path` を千日手判定の対象にします。
- 各ノードで履歴 vector を全コピーしません。初版は正しさを優先した参照実装とし、その後の計測で incremental な反復キー・件数キャッシュへ置き換えます。
- 探索中の仮想履歴は Search 側の stack / path で扱い、Runtime の履歴を変更しません。

## 置換表（TT）との関係（契約）

- 千日手・連続王手の結果は履歴に依存します。盤面の key だけで作った TT entry を、無条件に厳密な終局値として再利用してはいけません。
- 履歴に依存しない通常の評価値と、履歴に依存する終局結果を区別して扱います。
- TT の実装そのものは本 Issue の範囲外です。ただし「履歴つきの結果を盤面だけで正本化しない」を契約として守ります。

## Runtime と USI からの供給（方針）

- Runtime は、対局の進行に合わせて accepted legal move 後の局面列を保持し、探索要求ごとに `SearchHistoryView` を作って渡します。
- USI の `position ... moves ...` は履歴を復元できます。`history_from_usi_position(command)`（`engine/include/kadoka/usi.hpp`）は、`position startpos|sfen ... [moves ...]` から、初期局面と各合法手の後の局面を時系列の `std::vector<Position>` として返します。呼び出し側は、この vector を `SearchHistoryView` に包んで `SearchRequest` へ渡します。
- 不正なコマンドや合法手でない指し手は `std::invalid_argument` で拒否します。
- Runtime からの供給（Runtime の型名と配置、`AIBackend::decide` の契約）は未実装です。現在の `AIBackend::decide(position, limits)` は履歴を受け取れないため、契約の変更を含めて段階2で確定します（依存: #217 段階2の仕様確定。仕様不足）。

## API の利用例

```cpp
// 履歴つきの探索要求を作る（履歴の寿命は search の呼び出しの間）
std::vector<Position> history = {start, after_first_move};
SearchRequest request{history.back(), limits, SearchHistoryView{history}};
SearchResult result = engine.search(request);
```

- USI の指し手列から履歴を作る例:

```cpp
// position startpos moves ... の指し手列から、初期局面を含む履歴を復元する
std::vector<Position> history = history_from_usi_position("position startpos moves 5i5h 5a5b");
SearchRequest request{history.back(), limits, SearchHistoryView{history}};
SearchResult result = engine.search(request);
```

- 履歴を使わない呼び出し側は、従来どおり `engine.search(position, limits)` を使えます。ただし、この呼び出しは現在局面だけの履歴として扱われ、千日手は判定できません。

## 段階

| 段階  | 内容                                                                      | 状態                                                                |
| --- | ----------------------------------------------------------------------- | ----------------------------------------------------------------- |
| 1   | `SearchHistoryView`、`SearchRequest`、`history_aware()`、既定の互換アダプタ、末尾の一致検査 | 実装済み（[SEARCH_REQUEST_V1](../specifications/SEARCH_REQUEST_V1.md)） |
| 2   | Runtime から Engine への canonical history の受け渡し                            | 未実装（依存: #217 段階2の Runtime 型名と AIBackend 契約の確定。仕様不足）                 |
| 3   | USI の moves 列から履歴を構築する adapter                                          | 実装済み（`history_from_usi_position`、[usi_history_test](../../tests/usi_history_test.cpp)） |
| 4   | 探索の prefix と local path の参照実装、千日手・連続王手の探索統合                             | 判定関数 `adjudicate_search_path` のみ実装（参照実装）。探索への統合は仕様不足（#217） |
| 5   | history-aware な TT の扱い、incremental 化の計測                                 | 未実装（依存: #217 段階4の探索への統合）                                             |

## 検証（第1段階）

- テストは `tests/search_request_test.cpp`（CTest 名 `search_request_test`）です。
- 末尾が一致する履歴、手数だけが違う同一局面、3局面以上の履歴、末尾が一致しない要求（局面・手番・持ち駒の違い、逆順）、空の履歴、`history_aware()` の既定値、既存の override だけの派生クラスの動作を確かめます。
- `SearchHistoryView::positions` が `span<const Position>` であることと、`SearchRequest` が代入できないことを、コンパイル時に確かめます。

## 検証（第3段階）

- テストは `tests/usi_history_test.cpp`（CTest 名 `usi_history_test`）です。
- startpos と sfen の初期局面、指し手が n 手なら n+1 要素になること、末尾が現在局面と一致すること、12手の玉の往復で4回目の同一局面を `adjudicate_repetition` が Draw と判定すること、合法手でない指し手と不正なコマンドの拒否を確かめます。

## 残りの検証（後続段階）

- 4回目の同一局面を探索内で千日手として認識すること。
- 連続王手の反復で既存の Core 裁定と同じ敗者になること。
- prefix と探索 path を合わせて初めて4回目になるケース。
- 履歴の末尾と current position の不一致を、探索の入口で拒否すること（第1段階で対応済み）。
- 履歴の有無で結果が変わる固定局面（fixture）。

これらは #217 の後続段階で扱います。

## 非目標

- TT そのものの実装。
- 各 AI 独自の千日手ルールの作成。
- Runtime の canonical history を AI から変更可能にすること。
- 履歴全体を探索ノードごとにコピーすること。

## 未決事項

- メタデータの名前（`history_aware_search` 等）: 仮の名前です（#217）。
- Runtime の型名と配置: 未確定です（#217）。
- prefix と local path の参照実装の型（stack と cache の形）: 未確定です（#217）。
