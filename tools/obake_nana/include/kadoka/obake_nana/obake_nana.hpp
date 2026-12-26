#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::obake_nana {

/*
{
  "責務": { "Phase": "昼夜の位相を表す。夜は外出（前進・住処から離れる）、昼は帰宅（住処へ戻る）を優先する" },
  "値": {
    "Night": "外出の位相",
    "Day": "帰宅の位相"
  }
}
*/
enum class Phase : std::uint8_t {
    Night,
    Day,
};

/*
{
  "責務": { "MoveReason": "着手を選んだ理由を表す。実際の行動と表示（台詞・trace）を一致させるための記録値" },
  "値": {
    "Excursion": "夜に、前進または住処から離れる合法手を選んだ",
    "Return": "昼に、住処への距離を縮める合法手を選んだ",
    "CannotReturn": "昼に、住処へ戻れない駒しか住処から離れておらず、戻れない駒以外の合法手へ fallback した",
    "NoExcursion": "夜に、外出につながる合法手が無く、合法 fallback した",
    "NoReturn": "昼に、住処への距離を縮める合法手が無く、合法 fallback した",
    "WinOpportunity": "勝利機会優先の設定で、勝ちになる合法手を選んだ",
    "NoLegalMoves": "合法手が無いため指す手が無い（終局）"
  }
}
*/
enum class MoveReason : std::uint8_t {
    Excursion,
    Return,
    CannotReturn,
    NoExcursion,
    NoReturn,
    WinOpportunity,
    NoLegalMoves,
};

/*
{
  "責務": { "ObakeNanaConfig": "夜のおばけ なな の周期・初期位相・同点 seed・勝利機会優先の設定を保持する" },
  "フィールド": {
    "seed": "同点の合法手を選ぶ乱数の種。同じ履歴・seed なら同じ手を返す。既定値 1 は仮の値（#467）",
    "period": "夜と昼が切り替わる自分の着手数。0 は不可。初期値 5 は暫定 preset（#498）",
    "initial_phase": "自分の 0 手目の位相。既定は夜（初期夜）",
    "prefer_win_opportunity": "勝ちになる合法手を昼夜の行動より優先するか。既定は無効で、基本版の昼夜行動を比較するため別設定にする（#467）"
  },
  "補足": ["周期と初期位相は未確定の提案のため、設定値として外出しする（#467）"]
}
*/
struct ObakeNanaConfig {
    std::uint64_t seed{1};
    std::uint32_t period{5};
    Phase initial_phase{Phase::Night};
    bool prefer_win_opportunity{false};
};

/*
{
  "責務": { "TrackedPiece": "自分の駒 1 つの追跡情報（ID・住処・現在升・種類・追跡中か）を保持する" },
  "フィールド": {
    "id": "駒 ID。1 から始まり、初期駒と打ちごとに新しく振る。0 は未割当",
    "home": "住処。初期駒は出発升、打った駒は打った升を指す",
    "current": "現在の升。履歴の着手差分から更新する",
    "type": "現在の駒種。成りの後は成った駒種で、移動能力の判定に使う",
    "active": "追跡中なら true。捕獲された駒は false にして追跡を終える"
  }
}
*/
struct TrackedPiece {
    std::uint32_t id{0};
    Square home{};
    Square current{};
    PieceType type{PieceType::None};
    bool active{true};
};

/*
{
  "責務": { "EpisodeState": "対局の履歴から再構成する、探索に使わない対局内の状態を保持する" },
  "フィールド": {
    "own": "自分の手番（探索対象の局面の手番）",
    "own_turn": "自分の既着手数。昼夜の周期の判定に使う",
    "phase": "own_turn から決まる現在の位相",
    "pieces": "追跡中の自分の駒（玉を除く）。捕獲された駒も active=false で残す",
    "next_id": "次に割り当てる駒 ID"
  },
  "補足": [
    "局面と履歴から毎回作り直すため、対局ごとの状態は自動的にリセットされる",
    "探索中はこの状態をコピーして使い、元の状態は変更しない"
  ]
}
*/
struct EpisodeState {
    Color own{Color::Black};
    std::uint32_t own_turn{0};
    Phase phase{Phase::Night};
    std::vector<TrackedPiece> pieces;
    std::uint32_t next_id{1};
};

/*
{
  "責務": { "ExcursionRecord": "1 手の選択を、行動ログ（台詞と理由を含む）として残す" },
  "フィールド": {
    "own_turn": "その手を指す時点の自分の既着手数",
    "phase": "その手の時点の位相",
    "piece_id": "動かした追跡駒の ID。打ちと追跡外の駒（玉など）は 0",
    "reason": "選んだ理由",
    "line": "台詞。夜「おそとにいくの」、昼「おうちにかえるの」、戻れない場合「かえれない……」（未確定案、#467）"
  }
}
*/
struct ExcursionRecord {
    std::uint32_t own_turn{0};
    Phase phase{Phase::Night};
    std::uint32_t piece_id{0};
    MoveReason reason{MoveReason::NoLegalMoves};
    std::string line{};
};

/*
{
  "責務": { "ObakeNanaDecision": "1 手の選択結果（手・理由・行動ログ・trace）を保持する" },
  "フィールド": {
    "move": "選んだ合法手。合法手が無い場合は既定値",
    "reason": "選んだ理由",
    "record": "行動ログの 1 件",
    "trace": "固有 trace。位相・理由・駒 ID・候補数を含む"
  }
}
*/
struct ObakeNanaDecision {
    Move move{};
    MoveReason reason{MoveReason::NoLegalMoves};
    ExcursionRecord record{};
    std::string trace{};
};

/*
{
  "責務": { "phase_of": "自分の既着手数から、設定された周期と初期位相で昼夜の位相を決める" },
  "処理": [
    "period が 0 なら std::invalid_argument を投げる",
    "own_turn を period で割った区間番号を求める",
    "区間番号の偶奇と初期位相から夜か昼かを決める"
  ],
  "引数": {
    "own_turn": "自分の既着手数",
    "config": "周期と初期位相を含む設定"
  },
  "戻り値": { "phase": "その時点の位相" },
  "副作用": { "なし": "状態を変更しない" },
  "エラー": { "std::invalid_argument": "config.period が 0" }
}
*/
[[nodiscard]] Phase phase_of(std::uint32_t own_turn, const ObakeNanaConfig& config);

/*
{
  "責務": { "reason_name": "着手理由の識別名を返す（trace とログに使う）" },
  "引数": { "reason": "着手理由" },
  "戻り値": { "name": "ASCII の識別名" }
}
*/
[[nodiscard]] std::string_view reason_name(MoveReason reason);

/*
{
  "責務": { "build_episode_state": "履歴の着手差分から、自分の駒の ID・住処・捕獲・打ち・成りを追跡して対局状態を再構成する" },
  "処理": [
    "履歴の先頭局面にある自分の駒（玉を除く）へ ID を振り、出発升を住処にする",
    "連続する 2 局面の間で、履歴の着手を合法手の列挙から1つに決める",
    "自分の打ちは新しい ID と打った升を住処として追加する",
    "自分の駒の移動は現在升と駒種を更新し、成りも現在の駒種へ反映する",
    "相手の着手で捕獲された自分の駒は active を false にする",
    "自分の既着手数から位相を決める"
  ],
  "引数": {
    "history": "初期局面から探索対象の局面までの時系列の履歴。末尾の手番を自分とみなす",
    "config": "周期と初期位相を含む設定"
  },
  "戻り値": { "state": "再構成した対局状態" },
  "副作用": { "なし": "履歴は変更しない" },
  "エラー": {
    "std::invalid_argument": "履歴が空、または連続する 2 局面の間に合法手で結ばれる着手が無い"
  },
  "補足": ["履歴の先頭が途中局面の場合、その局面の駒は住処の起点として扱う（#467）"]
}
*/
[[nodiscard]] EpisodeState build_episode_state(std::span<const Position> history, const ObakeNanaConfig& config);

/*
{
  "責務": { "choose_move": "対局状態と局面から、昼夜の目的に合う合法手を1つ選ぶ" },
  "処理": [
    "Core の generate_legal_moves の合法手だけを候補にする",
    "勝利機会優先が有効なら、Core の終端判定で自分の勝ちになる手を先に選ぶ",
    "夜は前進と住処からの離脱を、昼は住処への距離の縮小を点数化する",
    "戻れない駒（歩・香・桂で住処が後方のもの）は昼の帰宅候補から外す",
    "住処が他の自駒で占有されていれば、その近傍の空き升を帰宅先とみなす",
    "最高点の候補が目的を満たさなければ、合法手全体から fallback して理由を記録する",
    "同点の候補は seed と局面の手数から決まる乱数で選ぶ"
  ],
  "引数": {
    "position": "探索対象の局面。手番が自分の手番",
    "state": "build_episode_state が作った対局状態。state.own は position の手番と一致すること",
    "config": "seed・勝利機会優先の設定"
  },
  "戻り値": { "decision": "選んだ手・理由・行動ログ・trace" },
  "副作用": { "なし": "局面と状態は変更しない" },
  "エラー": { "std::invalid_argument": "state.own と position の手番が一致しない" },
  "補足": ["千日手・王手回避は Core の合法手列挙に含まれるため、候補から外さない"]
}
*/
[[nodiscard]] ObakeNanaDecision choose_move(const Position& position, const EpisodeState& state,
                                            const ObakeNanaConfig& config);

/*
{
  "責務": { "ObakeNanaEngine": "夜のおばけ なな の昼夜行動を Engine として提供する。履歴つき探索で駒の追跡を行う" },
  "処理": [
    "search(SearchRequest) は履歴から対局状態を再構成し、choose_move で 1 手選ぶ",
    "search(Position, SearchLimits) は履歴を局面 1 つとみなして探索する",
    "探索器は木を作らず、対局ごとの状態を保持しない"
  ],
  "フィールド": {
    "config_": "周期・初期位相・seed・勝利機会優先の設定",
    "last_decision_": "直前の選択結果（行動ログの取得に使う）"
  },
  "補足": ["limits は使わない。合法手の列挙は Core の結果だけを使う（#217）"]
}
*/
class ObakeNanaEngine final : public Engine {
  public:
    /*
    {
      "責務": { "ObakeNanaEngine": "設定を受けて Engine を作る" },
      "引数": { "config": "昼夜と乱数の設定。既定値は暫定 preset（#467）" },
      "エラー": { "std::invalid_argument": "config.period が 0" }
    }
    */
    explicit ObakeNanaEngine(ObakeNanaConfig config = {});

    /*
    {
      "責務": { "name": "Registry ID と同じ個体名を返す" },
      "戻り値": { "name": "obake_nana" }
    }
    */
    [[nodiscard]] std::string name() const override;

    /*
    {
      "責務": { "search": "履歴なしの探索。局面 1 つを履歴とみなし、自分の既着手数は 0 として扱う" },
      "引数": { "position": "探索対象の局面", "limits": "探索の上限（使わない）" },
      "戻り値": { "result": "選んだ手と trace を含む探索結果" }
    }
    */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    using Engine::search;

    /*
    {
      "責務": { "history_aware": "履歴から駒の追跡を行うため true を返す" },
      "戻り値": { "aware": "true" }
    }
    */
    [[nodiscard]] bool history_aware() const override;

    /*
    {
      "責務": { "search": "履歴つき探索。履歴から対局状態を再構成して 1 手選ぶ" },
      "処理": [
        "履歴が空なら std::invalid_argument を投げる",
        "履歴の末尾と request.position が一致しなければ std::invalid_argument を投げる",
        "build_episode_state と choose_move で手を選ぶ",
        "選択結果を last_decision_ へ保存する"
      ],
      "引数": { "request": "探索対象の局面と履歴" },
      "戻り値": { "result": "選んだ手と trace を含む探索結果" },
      "副作用": { "last_decision_": "直前の選択結果を上書きする" },
      "エラー": { "std::invalid_argument": "履歴が空、または履歴の末尾と局面が不一致、または履歴に合法手で結ばれない着手がある" }
    }
    */
    [[nodiscard]] SearchResult search(const SearchRequest& request) override;

    /*
    {
      "責務": { "last_decision": "直前の選択結果を返す（行動ログと台詞の取得に使う）" },
      "戻り値": { "decision": "直前の選択結果。まだ選んでいない場合は既定値" }
    }
    */
    [[nodiscard]] const ObakeNanaDecision& last_decision() const noexcept;

  private:
    ObakeNanaConfig config_{};
    ObakeNanaDecision last_decision_{};
};

} // namespace kadoka::shogi::obake_nana
