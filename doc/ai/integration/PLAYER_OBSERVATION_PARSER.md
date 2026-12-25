# AI Package PlayerObservation Parser

- 状態: v1 仕様
- 最終確認日: 2026-12-25

## 目的

Kadoka Shougi の通常Player APIが出力する `PlayerObservation` JSONを、
AI Packageが自分の内部盤面へ変換できるreference経路を提供する。

JSONは観測入力形式の1つであり、AI探索内部の盤面形式ではない。

## 層

```text
Kadoka PlayerObservation JSON
            ↓
JsonPlayerObservationParser
            ↓
ObservedGameState
            ↓
InternalBoardConverter
        ├─ ReferenceInternalBoard
        └─ AI固有高速盤面
            ↓
          Search
```

将来の画面認識入力も、認識完了後に同じ `ObservedGameState` を生成すれば、
`InternalBoardConverter` 以降を再利用できる。

```text
Player JSON ─────────┐
                     ├→ ObservedGameState → AI internal board → Search
Screen recognition ─┘
```

## ObservedGameState

```cpp
struct ObservedGameState {
    std::string sfen;
    Color side_to_move;
    runtime::PlayerClock clock;
};
```

含む情報は通常プレイヤーから見える情報だけ。

- board / hands: SFEN内
- side-to-move
- visible clock

含めない情報:

- legal move list
- check flag
- repetition history
- search depth / nodes
- policy/value/Q
- game_id / match_id
- dataset metadata

## JSON parser

```cpp
JsonPlayerObservationParser parser;

ObservedGameState state = parser.parse(json);
```

内部では #84 の正本codec
`runtime::deserialize_player_observation()`
を利用する。

したがってschema/version、必須field、SFEN、時間値、
SFENとside-to-moveの整合性はPlayer APIと同一ルールで検証する。

未知optional fieldはPlayer API v1のforward compatibility方針に従って無視する。

## InternalBoardConverter

```cpp
class InternalBoardConverter {
public:
    virtual ~InternalBoardConverter() = default;

    virtual void assign_observed_state(
        const ObservedGameState& state
    ) = 0;
};
```

AI Packageはこのinterfaceを実装し、SFEN等から任意の内部表現へ変換できる。

例えば:

- bitboard
- piece-list
- NN入力tensor
- incremental board
- 独自hash付き盤面

JSONを探索ループまで持ち込む必要はない。

## reference internal board

```cpp
ReferenceInternalBoard board =
    parser.parse_reference(json);

const Position& position = board.position();
```

reference実装はプロジェクトの `Position` をAI内部盤面として再利用する。

これはreferenceであり、全AIへ `Position` の採用を強制しない。

SFENには持ち駒も含まれるため、board / hands / side-to-moveを
一度の変換で復元する。

## parse_into

```cpp
MyFastBoard converter;
parser.parse_into(json, converter);
```

`parse_into()` は:

1. JSONをPlayerObservationとして検証
2. `ObservedGameState` へ正規化
3. `InternalBoardConverter` へ渡す

という処理を行う。

## error

JSON、schema/version、SFEN、必須field、内部変換に失敗した場合、
public parser APIは `PlayerObservationParseError` を返す。

AI Packageはこの例外を、対局transportやUIとは独立して処理できる。

## 画面認識との接続

#86 の画面認識AdapterはJSON parserを経由する必要はない。

画面から得た:

- board
- hands
- side-to-move
- visible clock

を正規化して `ObservedGameState` を生成し、
同じ `InternalBoardConverter` へ渡す。

これによりAPI経路だけに最適化されたAIを作らず、
他の将棋ソフトへも持ち出しやすい構造にする。

## 完了条件と検証 (#88)

| 完了条件 | 実装 | 試験 |
| --- | --- | --- |
| reference JSON parser (#88) | `JsonPlayerObservationParser::parse` / `parse_reference` | `ai_package_json_observation_parser_test` の正常系 |
| version validation (#88) | runtime codec (#84) の schema・version 検証へ委譲 | version 0 / -1 / 1.0 / true / 欠損、schema 不一致、`other` の拒否 |
| internal board conversion (#88) | `InternalBoardConverter` と `ReferenceInternalBoard` | 持ち駒・手番・時間の復元、`parse_into` の converter 未呼び出し |
| tests (#88) | 不正 JSON・欠損項目・未知 version・値の不備 | 末尾の余計な文字、途中で切れた JSON、`[]`、`null`、不正な手番・時間 |

依存で未実装の部分はない。画面認識 Adapter (#86) からの入力、AI 固有の高速盤面への変換、
学習・評価の経路は、本 parser の対象外（#88 の非対象）であり、この仕様は変更しない。
既定値は持たない。未知の optional field は無視し、既知の必須項目の欠損は拒否する (#88)。

## Package配置

実装:

```text
ai_package/
  include/kadoka/ai_package/
    observation.hpp
    json_player_observation_parser.hpp
  src/
    observation.cpp
    json_player_observation_parser.cpp
```

CMake target:

```text
kadoka_shogi_ai_package
```

依存方向:

```text
ai_package → runtime → engine/core
```

逆依存は禁止する。
