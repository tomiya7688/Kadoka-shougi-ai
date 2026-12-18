#undef NDEBUG
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/tsume.hpp"

#include <algorithm>
#include <cassert>

using namespace kadoka::shogi;
using namespace kadoka::shogi::tsume;

namespace {

// 後手玉 1a、先手の金 1c・3b、先手の桂馬 3e。3e→2c（桂）と 3b→2b（金）の二通りで詰む一手詰め局面。
constexpr const char* kMateInOneSfen = "8k/6G2/8G/9/6N2/9/9/9/9 b - 1";

// 先手が王手で詰ませる手が無い、平手の初期局面。
constexpr const char* kStartposSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";

} // namespace

int main() {
    // 一手詰めを見つけ、その手を指すと詰みになることを確かめる。
    {
        const Position position = Position::from_sfen(kMateInOneSfen);
        const TsumeProofResult result = prove_checkmate(position, Color::Black, TsumeLimits{3, 100000});
        assert(result.status == TsumeStatus::Mate);
        assert(result.attacker_moves == 1);
        assert(result.first_move.has_value());
        const Move& move = *result.first_move;
        assert(!move.is_drop());

        // 桂 3e→2c と金 3b→2b のどちらも詰みなので、手の種類は問わず詰みであることを確かめる。
        const Position after = position.after_move(move);
        const TerminalPositionResult terminal = adjudicate_terminal_position(after);
        assert(terminal.status == TerminalPositionStatus::Checkmate ||
               terminal.status == TerminalPositionStatus::NoLegalMoves);
        assert(result.nodes > 0);
        assert(result.trace.find("status=mate") != std::string::npos);
    }

    // 手番が攻め方でなければ入力不正として扱い、探索しない。
    {
        const Position position = Position::from_sfen(kMateInOneSfen);
        const TsumeProofResult result = prove_checkmate(position, Color::White, TsumeLimits{3, 100000});
        assert(result.status == TsumeStatus::InvalidInput);
        assert(!result.first_move.has_value());
        assert(result.nodes == 0);
    }

    // 予算が尽きたら結論を出さず BudgetExhausted にする（unknown。Mate と誤認しない）。
    {
        const Position position = Position::from_sfen(kMateInOneSfen);
        const TsumeProofResult result = prove_checkmate(position, Color::Black, TsumeLimits{3, 1});
        assert(result.status == TsumeStatus::BudgetExhausted);
        assert(!result.first_move.has_value());
    }

    // 初期局面では手数 1 の範囲に詰みが無い。不詰の証明ではない結論を返す。
    {
        const Position position = Position::from_sfen(kStartposSfen);
        const TsumeProofResult result = prove_checkmate(position, Color::Black, TsumeLimits{1, 100000});
        assert(result.status == TsumeStatus::NoMateWithinDepth);
        assert(!result.first_move.has_value());
        assert(result.attacker_moves == 0);
    }

    // TsumeEngine は詰みを見つけた時に、その王手を best_move にする。
    {
        TsumeEngine engine{TsumeLimits{3, 100000}};
        assert(engine.name() == "tsumeru");
        const Position position = Position::from_sfen(kMateInOneSfen);
        const SearchResult result = engine.search(position, SearchLimits{});
        assert(result.best_move.from.has_value());
        const TerminalPositionResult terminal = adjudicate_terminal_position(position.after_move(result.best_move));
        assert(terminal.status == TerminalPositionStatus::Checkmate ||
               terminal.status == TerminalPositionStatus::NoLegalMoves);
        assert(result.score_cp == 30000);
        assert(result.depth == 1);
    }

    // 詰みが無い時は合法手の一つを返し、fallback の痕跡を残す（寄せ評価は #193 の未了部分）。
    {
        TsumeEngine engine{TsumeLimits{1, 100000}};
        const Position position = Position::from_sfen(kStartposSfen);
        const SearchResult result = engine.search(position, SearchLimits{});
        const std::vector<Move> legal = generate_legal_moves(position);
        assert(!legal.empty());
        assert(std::any_of(legal.begin(), legal.end(), [&](const Move& move) {
            return move.to == result.best_move.to && move.from == result.best_move.from &&
                   move.drop_piece == result.best_move.drop_piece && move.promote == result.best_move.promote;
        }));
        assert(result.info.find("fallback=first_legal_move(#193)") != std::string::npos);
    }

    // SearchLimits の node_limit が探索予算として使われる。
    {
        TsumeEngine engine{TsumeLimits{3, 100000}};
        SearchLimits limits{};
        limits.node_limit = 1;
        const Position position = Position::from_sfen(kMateInOneSfen);
        const SearchResult result = engine.search(position, limits);
        assert(result.info.find("status=budget_exhausted") != std::string::npos);
    }

    return 0;
}
