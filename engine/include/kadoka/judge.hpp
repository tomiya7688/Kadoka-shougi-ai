#pragma once

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::shogi {

// { "責務": "着手の取り消しに必要な着手前の局面と着手を保持する", "フィールド": { "before": "着手前の局面", "move": "適用した着手" } }
struct UndoRecord {
    Position before;
    Move move;
};

// { "責務": "終局判定の分類", "補足": "Ongoing以外は対局が終わっている。ImpasseReplayは指し直し" }
enum class JudgeStatus : std::uint8_t {
    Ongoing,
    Checkmate,
    NoLegalMoves,
    RepetitionDraw,
    PerpetualCheckLoss,
    Resignation,
    ImpasseReplay,
    DeclarationWin,
    DeclarationLoss,
};

// { "責務": "終局判定の結果", "フィールド": { "status": "分類", "winner": "勝者。引き分け・指し直し・継続中は空", "loser": "敗者。同上" } }
struct JudgeResult {
    JudgeStatus status{JudgeStatus::Ongoing};
    std::optional<Color> winner{};
    std::optional<Color> loser{};
};

// { "責務": "局面の一意な識別子(盤・持ち駒・手番。手数は無視)を64bitで返す", "引数": { "position": "対象局面" }, "戻り値": "FNV-1a 64bit値" }
[[nodiscard]] std::uint64_t position_id(const Position& position);

// { "責務": "局面の識別文字列(SFENから手数を除いたもの)を返す", "引数": { "position": "対象局面" }, "戻り値": "盤 手番 持ち駒" }
[[nodiscard]] std::string position_key(const Position& position);

// { "責務": "着手が局面の合法手に含まれるかを返す", "引数": { "position": "対象局面", "move": "着手" }, "戻り値": "合法ならtrue" }
[[nodiscard]] bool is_legal_move(const Position& position, const Move& move);

// { "責務": "合法手を検査して適用し、取り消し用の記録を返す", "処理": ["合法手でなければ例外", "positionを更新する"], "引数": { "position": "更新する局面", "move": "着手" }, "戻り値": "UndoRecord", "エラー": "非合法手はstd::invalid_argument" }
UndoRecord apply_legal_move(Position& position, const Move& move);

// { "責務": "着手を取り消して着手前の局面へ戻す", "引数": { "position": "戻す局面", "record": "apply_legal_moveの戻り値" }, "戻り値": "なし" }
void unmake_move(Position& position, const UndoRecord& record);

// { "責務": "履歴から終局を判定する", "処理": ["詰み・合法手なし", "千日手・連続王手", "500手持将棋の順に判定"], "引数": { "history": "初期局面から現局面までの局面列(空不可)" }, "戻り値": "JudgeResult" }
[[nodiscard]] JudgeResult judge_history(const std::vector<Position>& history);

// { "責務": "合法手の適用・取り消し・終局判定・投了・入玉宣言を一つの履歴で管理する" }
class GameJudge {
public:
    // { "責務": "初期局面から開始する" }
    GameJudge();
    // { "責務": "指定局面から開始する", "引数": { "start": "開始局面" } }
    explicit GameJudge(const Position& start);

    // { "責務": "現在局面を返す", "戻り値": "履歴の末尾" }
    [[nodiscard]] const Position& current() const noexcept { return history_.back(); }
    // { "責務": "局面履歴を返す", "戻り値": "初期局面から現局面まで" }
    [[nodiscard]] const std::vector<Position>& history() const noexcept { return history_; }
    // { "責務": "現在局面の合法手を返す", "戻り値": "合法手の列" }
    [[nodiscard]] std::vector<Move> legal_moves() const;
    // { "責務": "合法手を適用して履歴へ追加する", "引数": { "move": "着手" }, "エラー": "非合法手・終局後はstd::invalid_argument" }
    void apply(const Move& move);
    // { "責務": "直前の着手を取り消す", "戻り値": "取り消せたらtrue(初期局面ではfalse)" }
    bool unmake();
    // { "責務": "手番側が投了する", "引数": { "color": "投了する側" } }
    void resign(Color color);
    // { "責務": "手番側が入玉宣言をする", "処理": ["勝ち・指し直し・負けを記録する"], "引数": { "declarer": "宣言する側" } }
    void declare_entering_king(Color declarer);
    // { "責務": "現在の終局判定を返す", "戻り値": "JudgeResult" }
    [[nodiscard]] JudgeResult judge() const;

private:
    std::vector<Position> history_;
    std::vector<UndoRecord> undo_;
    std::optional<JudgeResult> forced_{};
};

} // namespace kadoka::shogi
