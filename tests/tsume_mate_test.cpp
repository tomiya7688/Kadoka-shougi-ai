#undef NDEBUG
#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/tsume.hpp"

#include <algorithm>
#include <cassert>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::tsume;

namespace {

// 後手玉 1a、先手の金 1c・3b、先手の桂馬 3e。3e→2c（桂）と 3b→2b（金）の二通りで詰む一手詰め局面。
constexpr const char* kMateInOneSfen = "8k/6G2/8G/9/6N2/9/9/9/9 b - 1";

// 後手玉 1a、先手の飛車 3c・金 3e・桂馬 1c（必要な手数は 2）。最短の詰みは 2 手。
constexpr const char* kMateInTwoSfen = "8k/9/4R4/4G3N/9/9/9/9/9 b - 1";

// 先手が王手で詰ませる手が無い、平手の初期局面。
constexpr const char* kStartposSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";

/*
{
  "責務": { "naive_mate": "置換表・反復深化を使わない素朴な詰み判定で、試験の参照値を作る" },
  "処理": [
    "防御側の手番で合法手が無ければ詰みとする",
    "攻め方の手番では王手になる手だけを試し、残り手数を減らして再帰する",
    "防御側の全応手が詰めば真を返す"
  ],
  "引数": { "p": "局面", "att": "攻め方の色", "n": "攻め方が残りに指してよい手数" },
  "戻り値": { "mated": "指定手数内に詰むなら真" },
  "補足": ["solver と同じ王手限定の条件で比べるための参照実装。遅いので小さい局面にだけ使う"]
}
*/
bool naive_mate(const Position& p, Color att, int n) {
    const auto replies = generate_legal_moves(p);
    if (p.side_to_move() != att) {
        if (replies.empty()) {
            return true;
        }
        if (n == 0) {
            return false;
        }
        for (const Move& r : replies) {
            if (!naive_mate(p.after_move(r), att, n)) {
                return false;
            }
        }
        return true;
    }
    if (n == 0) {
        return false;
    }
    for (const Move& m : replies) {
        const Position q = p.after_move(m);
        if (!is_in_check(q, opposite(att))) {
            continue;
        }
        const auto rs = generate_legal_moves(q);
        if (rs.empty()) {
            return true;
        }
        bool ok = true;
        for (const Move& r : rs) {
            if (!naive_mate(q.after_move(r), att, n - 1)) {
                ok = false;
                break;
            }
        }
        if (ok) {
            return true;
        }
    }
    return false;
}

bool is_terminal_mate(const Position& position) {
    const TerminalPositionResult terminal = adjudicate_terminal_position(position);
    return terminal.status == TerminalPositionStatus::Checkmate ||
           terminal.status == TerminalPositionStatus::NoLegalMoves;
}

} // namespace

int main() {
    // 一手詰めを見つけ、その手を指すと詰みになることを確かめる。
    {
        const Position position = Position::from_sfen(kMateInOneSfen);
        const TsumeProofResult result = prove_checkmate(position, Color::Black, TsumeLimits{3, 100000});
        assert(result.status == TsumeStatus::Mate);
        assert(result.attacker_moves == 1);
        assert(result.first_move.has_value());
        assert(!result.first_move->is_drop());
        assert(is_terminal_mate(position.after_move(*result.first_move)));
        assert(result.nodes > 0);
        assert(result.trace.find("status=mate") != std::string::npos);
    }

    // 二手詰め: 反復深化で最短の 2 手を返し、初手は王手で、どの応手にも一手詰めがある。
    {
        const Position position = Position::from_sfen(kMateInTwoSfen);
        const TsumeProofResult result = prove_checkmate(position, Color::Black, TsumeLimits{3, 2000000});
        assert(result.status == TsumeStatus::Mate);
        assert(result.attacker_moves == 2);
        assert(result.first_move.has_value());
        const Position after = position.after_move(*result.first_move);
        assert(is_in_check(after, Color::White));
        for (const Move& reply : generate_legal_moves(after)) {
            const TsumeProofResult next =
                prove_checkmate(after.after_move(reply), Color::Black, TsumeLimits{1, 100000});
            assert(next.status == TsumeStatus::Mate);
        }
        // 上限 1 手では見つからず、NoMateWithinDepth になる。
        const TsumeProofResult shallow = prove_checkmate(position, Color::Black, TsumeLimits{1, 100000});
        assert(shallow.status == TsumeStatus::NoMateWithinDepth);
    }

    // 参照実装（置換表なし）と結論が一致する。小さい局面の集合で確かめる。
    {
        const char* sfens[] = {
            kMateInOneSfen,
            kMateInTwoSfen,
            "8k/9/8G/9/6N2/9/9/9/9 b - 1",
            "8k/6G2/9/9/6N2/9/9/9/9 b - 1",
        };
        for (const char* sfen : sfens) {
            const Position position = Position::from_sfen(sfen);
            const TsumeProofResult result = prove_checkmate(position, Color::Black, TsumeLimits{2, 2000000});
            const bool reference = naive_mate(position, Color::Black, 2);
            assert((result.status == TsumeStatus::Mate) == reference);
        }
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

    // 必至: 防御側が玉を取られる手番で、全応手の後に詰みがあれば Hissi。
    {
        const Position mated =
            Position::from_sfen(kMateInOneSfen)
                .after_move(*prove_checkmate(Position::from_sfen(kMateInOneSfen), Color::Black, TsumeLimits{1, 100000})
                                 .first_move);
        // 防御側に合法手が無い局面は既に詰んでいるので必至。
        const HissiResult hissi = prove_hissi(mated, Color::Black, TsumeLimits{1, 100000});
        assert(hissi.status == HissiStatus::Hissi);
    }
    {
        const Position position =
            Position::from_sfen("lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL w - 1");
        const HissiResult hissi = prove_hissi(position, Color::Black, TsumeLimits{1, 100000});
        assert(hissi.status == HissiStatus::NotHissi);
        const HissiResult wrong_turn =
            prove_hissi(Position::from_sfen(kStartposSfen), Color::Black, TsumeLimits{1, 100000});
        assert(wrong_turn.status == HissiStatus::InvalidInput);
    }

    // 詰めろ: 防御側が手番で、パスしたら攻め方が詰ませる局面（手番を入れ替えた仮想局面で判定）。
    {
        const Position defender_to_move = Position::from_sfen("8k/6G2/8G/9/6N2/9/9/9/9 w - 1");
        const TsumeProofResult threat = prove_mate_threat(defender_to_move, Color::Black, TsumeLimits{1, 100000});
        assert(threat.status == TsumeStatus::Mate);
        assert(threat.attacker_moves == 1);
        const TsumeProofResult wrong =
            prove_mate_threat(Position::from_sfen(kMateInOneSfen), Color::Black, TsumeLimits{1, 100000});
        assert(wrong.status == TsumeStatus::InvalidInput);
    }

    // 寄せ評価: 詰みの手は最大点、詰みの無い局面でも合法手から一つ選ぶ（fallback を使わない、#193）。
    {
        const Position position = Position::from_sfen(kMateInOneSfen);
        const AttackChoice choice = select_attack_move(position, Color::Black, TsumeLimits{3, 100000});
        assert(choice.move.has_value());
        assert(is_terminal_mate(position.after_move(*choice.move)));
        assert(choice.trace.find("select=mate") != std::string::npos);
    }
    {
        const Position position = Position::from_sfen(kStartposSfen);
        const AttackChoice choice = select_attack_move(position, Color::Black, TsumeLimits{1, 100000});
        assert(choice.move.has_value());
        const std::vector<Move> legal = generate_legal_moves(position);
        assert(std::any_of(legal.begin(), legal.end(), [&](const Move& move) {
            return move.to == choice.move->to && move.from == choice.move->from &&
                   move.drop_piece == choice.move->drop_piece && move.promote == choice.move->promote;
        }));
        assert(choice.trace.find("select=attack_score(#193)") != std::string::npos);
    }

    // TsumeEngine は詰みを見つけた時に、その手を best_move にする。
    {
        TsumeEngine engine{TsumeLimits{3, 100000}};
        assert(engine.name() == "tsumeru");
        const Position position = Position::from_sfen(kMateInOneSfen);
        const SearchResult result = engine.search(position, SearchLimits{});
        assert(is_terminal_mate(position.after_move(result.best_move)));
        assert(result.info.find("select=mate") != std::string::npos);
    }

    // SearchLimits の node_limit が探索予算として使われ、予算切れは痕跡に残る。
    {
        TsumeEngine engine{TsumeLimits{3, 100000}};
        SearchLimits limits{};
        limits.node_limit = 1;
        const Position position = Position::from_sfen(kMateInOneSfen);
        const SearchResult result = engine.search(position, limits);
        assert(result.info.find("status=budget_exhausted") != std::string::npos);
        assert(result.info.find("select=attack_score(#193)") != std::string::npos);
    }

    return 0;
}
