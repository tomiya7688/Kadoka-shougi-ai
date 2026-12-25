# 履歴つき探索の共有契約 v1（#217）

- 目的: 対局の局面履歴を Runtime から Engine へ読み取り専用で渡す共有 I/F を確定し、千日手・連続王手の裁定を Core に一本化する前提を定めます。
- 状態: 設計案（第1段階の I/F、第2段階の履歴の所有者、第3段階の USI 履歴の構築、第4段階の前段の千日手の純粋関数は実装済み。探索への組み込みと Runtime の配線は未実装）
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
- 供給の経路（Runtime の型名と配置）は、後続の段階で確定します。本文書では契約だけを定めます。

### 履歴の所有者と配置（第2・第3段階の決定）

- 型名は `SearchHistory` とし、`engine/include/kadoka/search_history.hpp` に置きます（実装は `engine/src/search_history.cpp`）。
- `SearchHistory` は初期局面から現在局面までの `std::vector<Position>` を所有します。変更は `append`（合法手の結果を末尾へ足す）だけです。探索へは `view()`（`SearchHistoryView`）と `request(limits)`（`SearchRequest`）の const な形でしか渡しません。
- USI の `position ... moves ...` は `build_search_history(initial, usi_moves)` で作ります。途中に合法でない手があれば `std::nullopt` を返し、履歴も局面も更新しません。`tools/usi_engine` はこの結果を `EngineState::history` に保持します。
- 採った理由: 履歴の表し方は探索側の共有 I/F と同じ engine 層に置くと、USI（tools）も Runtime も同じ型で依存関係が閉じます。`kadoka_usi_engine` は Runtime に依存していないため、Runtime 側の型を使うと依存の向きが逆になります。
- 退けた案1: `runtime/include/kadoka/runtime/canonical_history.hpp` を新設する案。USI の adapter が Runtime ライブラリに依存することになり、tools の依存の向きが逆転するため退けました。Runtime が履歴を持つ場面は、この型をそのまま保持して使えます。
- 退けた案2: `GameHistoryRecorder`（`game_history.hpp`）を使う案。これは `BoardStateRecord`（SFEN 文字列と時計）の JSONL 記録の形式であり、探索へ `Position` の列を渡すには毎回 SFEN を読み直す必要があるため、退けました。
- 退けた案3: USI 側だけで履歴の配列を持つ案。他の tools（対局の Runtime や学習）で再利用できないため退けました。
- Runtime の配線（`GameHistoryRecorder` や対局の進行から `SearchHistory` を作って探索へ渡す箇所）は、本段階では行いません。対局の進行を持つ層の接続は #217 の後続で扱います。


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
| 2   | Runtime から Engine への canonical history の受け渡し                            | 履歴の所有者 `SearchHistory` と読み取りビューを実装済み（#217）。Runtime の配線は未実装（#217） |
| 3   | USI の moves 列から履歴を構築する adapter                                          | `build_search_history` を実装し、`tools/usi_engine` の position 処理から使用（#217）      |
| 4   | 探索の prefix と local path の参照実装、千日手・連続王手の探索統合                             | 千日手の純粋関数 `adjudicate_repetition_prefix_path` は実装済み（#217）。探索への組み込みは未実装（依存先: #16 AlphaBeta v2、#205 StrategyEngine） |
| 5   | history-aware な TT の扱い、incremental 化の計測                                 | 未実装（#217）                                                         |

## 検証（第1段階）

- テストは `tests/search_request_test.cpp`（CTest 名 `search_request_test`）です。
- 末尾が一致する履歴、手数だけが違う同一局面、3局面以上の履歴、末尾が一致しない要求（局面・手番・持ち駒の違い、逆順）、空の履歴、`history_aware()` の既定値、既存の override だけの派生クラスの動作を確かめます。
- `SearchHistoryView::positions` が `span<const Position>` であることと、`SearchRequest` が代入できないことを、コンパイル時に確かめます。

## 検証（第2・第3段階）

- テストは `tests/search_history_test.cpp`（CTest 名 `search_history_test`）です。
- 指し手が無い場合、3手の合法な指し手列（局面列の一致）、途中の不正な手（`nullopt`）、形式が不正な指し手文字列、飛車の往復3回で同一局面が4回現れる履歴、`request` の末尾一致と制限の受け渡し、レガシー search だけを持つ派生クラスへの受け渡し、`append` の挙動を確かめます。

## 検証（第4段階の前段）

- テストは `tests/repetition_test.cpp`（CTest 名 `repetition_test`）に追加しました。
- 同一局面の四回目、連続王手の反復（先手・後手）の三つの固定局面について、履歴を任意の分割点で prefix と local path に分けても、`adjudicate_repetition` と同じ状態・添字になることを確かめます。
- prefix だけでは3回しか現れず、local path の中で4回目になるケースを確かめます。
- 両方が空の入力と、入力の局面列が変わらないことを確かめます。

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
- Runtime の型名と配置: 履歴の所有者は `SearchHistory`（engine 層）に決定しました（#217）。Runtime 側の配線（対局の進行から履歴を作る箇所）は未実装です（#217）。
- prefix と local path の参照実装の型（stack と cache の形）: 未確定です（#217）。
