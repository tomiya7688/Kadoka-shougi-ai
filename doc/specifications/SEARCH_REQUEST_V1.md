# 探索要求 Search Request v1

- 目的: 対局の局面履歴を読み取り専用で `Engine` に渡す契約と、既存のレガシー `search` への互換アダプタを定めます。
- 状態: 現行（第1段階）
- 最終確認日: 2026-12-15
- 関連: [Engine Runtime Contract](ENGINE_RUNTIME.ja.md)、[千日手の裁定](REPETITION_ADJUDICATION.md)、[対局結果契約](GAME_OUTCOME.md)

> **この文書は日本語正本（canonical document）です。** 探索要求の仕様については、この日本語版を正として扱います。

## 要約

現在の `Engine::search(const Position&, const SearchLimits&)` は、対局の履歴を受け取れません。そのため、千日手や連続王手を探索の中で判定できません。この文書は、履歴を読み取り専用で渡す `SearchRequest` と、履歴つきの `Engine::search(const SearchRequest&)` を定めます。

今回の第1段階で扱うのは、契約（値の型と既定の振る舞い）と、レガシー `search` への互換アダプタだけです。探索の中身は変えません。千日手判定と探索への統合は後続の段階で扱います。既存の `search(position, limits)` は変更しません。

## 値の構造

```cpp
struct SearchHistoryView {
    std::span<const Position> positions;
};

struct SearchRequest {
    const Position& position;
    SearchLimits limits;
    SearchHistoryView history;
};
```

### `SearchHistoryView`

- `positions` は、初期局面から現在局面までの時系列の局面列です。
- 末尾の要素は、探索対象の局面（`SearchRequest::position`）と一致しなければなりません。
- 履歴は読み取り専用です。探索側は書き換えません。
- `positions` は借用です。寿命は呼び出し側が保証します。

### `SearchRequest`

- `position` は探索対象の局面です。寿命は呼び出し側が保証します。
- `limits` は既存の `SearchLimits`（時間・ノード・深さ）と同じ意味です。
- `history` は履歴の読み取り専用ビューです。
- 参照メンバを持つため、代入はできません。

## 局面の一致

履歴の末尾と探索対象の局面が「同一」かは、盤面・持ち駒・手番で判定します。

- 手数（ply）は比べません。
- `Position` には等値比較が無いため、判定は `engine.hpp` 内の `detail::same_position` が行います。
- 盤面は81マスの種類と色を1つずつ比べます。

## Engine の契約

| メンバ                                            | 既定の振る舞い                                                                    | 派生クラスでの扱い                                            |
| ---------------------------------------------- | -------------------------------------------------------------------------- | ---------------------------------------------------- |
| `history_aware()`                              | `false` を返します。                                                             | 履歴を使う実装だけが `true` を返します。                             |
| `search(const SearchRequest&)`                 | 履歴を検証し、一致すれば `search(request.position, request.limits)` を呼びます（レガシー互換アダプタ）。 | 履歴を使う実装は override し、`history_aware()` を `true` にします。 |
| `search(const Position&, const SearchLimits&)` | 純粋仮想関数です。変更しません。                                                           | 既存の派生クラスはこの関数だけを override できます。                      |

### 既定の `search(request)` の処理

1. 履歴が空なら `std::invalid_argument` を投げます。
2. 履歴の末尾と `request.position` が一致しなければ `std::invalid_argument` を投げます。
3. 一致すれば `search(request.position, request.limits)` を呼び、その結果を返します。

既存の派生クラスは、`search(position, limits)` だけを override していれば、変更なしで新しい `search(request)` を通して動きます。

## 第1段階の範囲

- 含むもの: `SearchHistoryView`、`SearchRequest`、`history_aware()`、既定の `search(request)`（互換アダプタ）、局面の一致判定。
- 含まないもの: 千日手・連続王手の判定、探索器の内部での履歴の利用、USI エンジンや対局 Runtime からの履歴の供給。これらは後続の段階で扱います。

## 検証

テストは `tests/search_request_test.cpp`（CTest 名 `search_request_test`）で行います。次を確かめます。

- 末尾が一致する履歴で、レガシー `search` が呼ばれて結果が返ること。手数だけが違う同一局面も一致として扱うこと。
- 末尾が一致しない履歴（局面・手番・持ち駒の違い）は `std::invalid_argument` になり、レガシー `search` は呼ばれないこと。
- 空の履歴は `std::invalid_argument` になること。
- `history_aware()` の既定値が `false` であること。
- 既存の `search(position, limits)` だけを override した派生クラスが、`Engine` 経由の `search(request)` で動くこと。
