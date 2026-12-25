# 履歴つき探索の共有契約 v1（#217）

- 目的: 対局の局面履歴を Runtime から Engine へ読み取り専用で渡す共有 I/F を確定し、千日手・連続王手の裁定を Core に一本化する前提を定めます。
- 状態: 設計案（第1段階の I/F、第2段階の記録器の局面列、第3段階の USI 履歴の構築、第4段階の前段の千日手の純粋関数は実装済み。後続の接続は未実装）
- 最終確認日: 2026-12-25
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
- 探索木の prefix（探索開始前の履歴）と local path（探索中の子局面）は、連結せずに裁定します。純粋関数 `adjudicate_repetition_prefix_path(prefix, local_path)` が、論理的に `prefix + local_path` を同じ規則で裁定します（#217）。戻り値の添字は連結後の位置です。
- 裁定の中身は `adjudicate_repetition` と共通の処理（テンプレートの `adjudicate_latest`）にまとめました。履歴の表し方（単一の span か、prefix と local path の二つの span か）だけが違います。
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
- USI の `position ... moves ...` は履歴を復元できます。USI の adapter は、現在局面だけに潰さず、canonical history を構築して `SearchRequest` へ渡します。
- 実装（第3段階、#217）: `build_usi_history(base, moves)`（`engine/include/kadoka/usi.hpp`）が、初期局面と指し手列から履歴（先頭が初期局面、末尾が現局面）を作ります。合法でない手が一つでもあれば `nullopt` を返し、途中までの履歴は返しません。`tools/usi_engine` は、この履歴を `EngineState::history` に保持し、局面の正本は履歴の末尾とします。
- 既定値: 履歴は `moves` の各手を `move_from_usi` で合法手にして得た局面だけからなります。手数（ply）の扱いは `Position::after_move` に従います。
- 仮の値（#217）: `tools/usi_engine` の探索へ履歴を渡す接続（`Engine::search(SearchRequest)` の利用）は、#16 の探索器が履歴を使うようになるまで行いません。現在は履歴を保持するだけです。
- 実装（第2段階、#217）: `runtime/include/kadoka/runtime/game_history.hpp` の `GameHistoryRecorder` は、受理された手ごとに局面を1つ `history_positions()` に追加します。初期局面は先頭に入ります。`search_history_view(recorder)` は、その列を `SearchHistoryView` として返します。返す view は、記録器の寿命と、次の `apply_and_record` までの間だけ有効です。不正な手（`Illegal`）では列は増えません。
- 仮の値（#217）: `SearchRequest` を組み立てて `Engine::search` へ渡す呼び出し側の接続は、探索の接続（#16）の後に行います。

## API の利用例

```cpp
// 履歴つきの探索要求を作る（履歴の寿命は search の呼び出しの間）
std::vector<Position> history = {start, after_first_move};
SearchRequest request{history.back(), limits, SearchHistoryView{history}};
SearchResult result = engine.search(request);
```

- 履歴を使わない呼び出し側は、従来どおり `engine.search(position, limits)` を使えます。ただし、この呼び出しは現在局面だけの履歴として扱われ、千日手は判定できません。

## 段階

| 段階  | 内容                                                                      | 状態                                                                |
| --- | ----------------------------------------------------------------------- | ----------------------------------------------------------------- |
| 1   | `SearchHistoryView`、`SearchRequest`、`history_aware()`、既定の互換アダプタ、末尾の一致検査 | 実装済み（[SEARCH_REQUEST_V1](../specifications/SEARCH_REQUEST_V1.md)） |
| 2   | Runtime から Engine への canonical history の受け渡し                            | 記録器の局面列と `search_history_view` は実装済み（#217）。`SearchRequest` への組み立ては未実装（依存先: #16） |
| 3   | USI の moves 列から履歴を構築する adapter                                          | 履歴の構築 `build_usi_history` と保持は実装済み（#217）。探索への接続は未実装（依存先: #16）                                                        |
| 4   | 探索の prefix と local path の参照実装、千日手・連続王手の探索統合                             | 千日手の純粋関数 `adjudicate_repetition_prefix_path` は実装済み（#217）。探索への組み込みは未実装（依存先: #16 AlphaBeta v2、#205 StrategyEngine） |
| 5   | history-aware な TT の扱い、incremental 化の計測                                 | 未実装（#217）                                                         |

## 検証（第1段階）

- テストは `tests/search_request_test.cpp`（CTest 名 `search_request_test`）です。
- 末尾が一致する履歴、手数だけが違う同一局面、3局面以上の履歴、末尾が一致しない要求（局面・手番・持ち駒の違い、逆順）、空の履歴、`history_aware()` の既定値、既存の override だけの派生クラスの動作を確かめます。
- `SearchHistoryView::positions` が `span<const Position>` であることと、`SearchRequest` が代入できないことを、コンパイル時に確かめます。

## 検証（第4段階の前段）

- テストは `tests/repetition_test.cpp`（CTest 名 `repetition_test`）に追加しました。
- 同一局面の四回目、連続王手の反復（先手・後手）の三つの固定局面について、履歴を任意の分割点で prefix と local path に分けても、`adjudicate_repetition` と同じ状態・添字になることを確かめます。
- prefix だけでは3回しか現れず、local path の中で4回目になるケースを確かめます。
- 両方が空の入力と、入力の局面列が変わらないことを確かめます。

## 検証（第3段階）

- テストは `tests/usi_history_test.cpp`（CTest 名 `usi_history_test`）に置きました。
- 手が無ければ初期局面だけの履歴になること、手の列の順に局面が並び末尾が現局面になることを確かめます。
- 合法でない手が一つでもあれば `nullopt` になり、途中までの履歴を返さないことを確かめます。
- USI の moves から作った履歴を `adjudicate_repetition` に渡すと、同一局面の四回目で引き分けになり、三回目までは裁定されないことを確かめます。
- `tools/usi_engine` の既存の試験（`usi_engine_test`）は引き続き通ります。

## 検証（第2段階）

- テストは `tests/game_history_test.cpp`（CTest 名 `game_history_test`）に追加しました。
- 初期局面だけの記録器の view は1要素で、その要素が初期局面と一致することを確かめます。
- 不正な手（`Illegal`）の後も view の要素数が変わらないことを確かめます。
- 受理された三手の後、view の要素数が `ply + 1`、先頭が初期局面、末尾が現局面と一致し、手番の順が正しいことを確かめます。

## 既定値と退けた案

- 既定値: 千日手の裁定は Core の `adjudicate_repetition` の規則に一本化します（AI ごとの規則は作りません）。新しい裁定の規則は加えていません。
- 採った案: prefix と local path を span の組として受け取り、添字の対応で読みます。ノードごとに履歴を複製しないため、探索木の各ノードでの計算量の増加は、比較の回数だけです。
- 退けた案1: 毎回 `prefix + local_path` を `std::vector` にコピーしてから裁定する案。ノードごとに履歴全体をコピーするため、非目標に反します。
- 退けた案2: 探索の中で千日手の結果を TT に盤面だけで保存する案。履歴に依存する結果を盤面だけで正本化するため、契約に反します。
- 仮の値（#217）: 能力のメタデータ名 `history_aware_search` と、prefix と local path の参照実装の型（stack と cache の形）は、#217 の後続段階で確定します。

## 残りの検証（後続段階）

- 4回目の同一局面を探索内で千日手として認識すること（依存先: #16、#205）。
- 連続王手の反復で既存の Core 裁定と同じ敗者になること（探索内での統合。依存先: #16、#205）。
- prefix と探索 path を合わせて初めて4回目になるケースの探索結果（裁定関数の検証は済み。探索への組み込みは未実装）。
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
- Runtime の型名と配置: 未確定です（#217）。対局の進行を持つ層の確定が前提のため、未実装です（#217）。
- prefix と local path の参照実装の型（stack と cache の形）: 未確定です（#217）。
