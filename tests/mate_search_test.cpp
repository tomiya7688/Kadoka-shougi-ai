#undef NDEBUG
#include "kadoka/attack.hpp"
#include "kadoka/mate_search/mate_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"

#include <cassert>
#include <cstdint>
#include <stdexcept>
#include <vector>

using namespace kadoka::mate_search;
using namespace kadoka::shogi;

namespace {

/* 独立した素朴な全探索（履歴の調停なし）。手数が11以下なら千日手は成立しないので、探索結果と比べる参照として使う */
bool plain_mate(const Position& position, int plies) {
    for (const Move& move : generate_legal_moves(position)) {
        const Position after = position.after_move(move);
        if (!is_in_check(after, after.side_to_move())) {
            continue;
        }
        const std::vector<Move> replies = generate_legal_moves(after);
        if (replies.empty()) {
            return true;
        }
        if (plies < 3) {
            continue;
        }
        bool all_mate = true;
        for (const Move& reply : replies) {
            if (!plain_mate(after.after_move(reply), plies - 2)) {
                all_mate = false;
                break;
            }
        }
        if (all_mate) {
            return true;
        }
    }
    return false;
}

/* 探索の設定を作る */
MateSearchOptions make_options(std::uint32_t plies, std::uint64_t nodes = 1000000) {
    MateSearchOptions options;
    options.max_plies = plies;
    options.node_limit = nodes;
    return options;
}

/* 1手詰。黒の飛車打ち 1c が1aの玉に王手し、1b・2a・2b を全て塞ぐ（2g の飛車が2筋を支配） */
constexpr const char* kMateInOne = "8k/9/9/9/9/9/2K4R1/3N5/9 b RN2P 1";
/* 3手詰。黒の飛車打ちから王手が続き、5手目以内の詰みではない場合は深さ1で NoMateWithinDepth になる */
constexpr const char* kMateInThree = "5k3/9/4G4/9/9/9/6K2/9/9 b RS 1";
/* 5手詰。深さ3までは詰みがなく、深さ5で詰みになる */
constexpr const char* kMateInFive = "1k7/3B5/9/2G4n1/9/9/7L1/3K5/9 b 2R2P 1";
/* 循環する王手。玉を動かさない限り王手が続き、深さ11までは千日手の調停に当たらず、深さ13で同一局面が4回目になる */
constexpr const char* kCheckCycle = "8k/9/9/9/9/9/9/9/R8 b - 1";
/* 王手のない初期局面。王手限定の範囲で不詰が確定する */
constexpr const char* kStartpos = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
/* 打ち歩詰めの局面。1b への歩打ちは合法手にならないので、詰みの証明に使えない */
constexpr const char* kUchiFuzume = "7lk/7l1/7G1/9/9/9/9/9/K8 b P 1";

/* clang-format off */
} /* namespace（無名） */
/* clang-format on */

int main() {
    /* 1. 設定の検証: 手数は1以上の奇数、節の上限は1以上 */
    {
        const Position root = Position::from_sfen(kMateInOne);
        bool rejected = false;
        try {
            static_cast<void>(search_checkmate_by_checks(root, make_options(0)));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        assert(rejected);
        rejected = false;
        try {
            static_cast<void>(search_checkmate_by_checks(root, make_options(2)));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        assert(rejected);
        rejected = false;
        try {
            static_cast<void>(search_checkmate_by_checks(root, make_options(1, 0)));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        assert(rejected);
        rejected = false;
        try {
            static_cast<void>(search_shortest_checkmate_by_checks(root, 4, 100));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        assert(rejected);
    }

    /* 2. 1手詰: 証明木が1手で閉じ、手は飛車打ち 1c、検証が通る */
    {
        const Position root = Position::from_sfen(kMateInOne);
        const MateSearchResult result = search_checkmate_by_checks(root, make_options(1));
        assert(result.status == MateSearchStatus::ProvenMate);
        assert(result.proven_plies == 1);
        assert(result.proof.has_value());
        assert(result.proof->attacker_move.has_value());
        const Move& move = *result.proof->attacker_move;
        assert(move.is_drop());
        assert(move.drop_piece == PieceType::Rook);
        assert(move.to == (Square{1, 3}));
        assert(result.proof->defender_replies.empty());
        assert(verify_checkmate_proof(root, *result.proof, 1));
        assert(!verify_checkmate_proof(root, *result.proof, 0));
    }

    /* 3. 3手詰: 深さ1では詰みを主張せず（深さ制限内の不詰）、深さ3で証明され、検証は深さ3でのみ通る */
    {
        const Position root = Position::from_sfen(kMateInThree);
        const MateSearchResult shallow = search_checkmate_by_checks(root, make_options(1));
        assert(shallow.status == MateSearchStatus::NoMateWithinDepth);
        assert(shallow.depth_cut);
        assert(!shallow.history_cut);

        const MateSearchResult result = search_checkmate_by_checks(root, make_options(3));
        assert(result.status == MateSearchStatus::ProvenMate);
        assert(result.proven_plies == 3);
        assert(result.proof.has_value());
        assert(verify_checkmate_proof(root, *result.proof, 3));
        assert(!verify_checkmate_proof(root, *result.proof, 1));

        const MateSearchResult shortest = search_shortest_checkmate_by_checks(root, 5, 1000000);
        assert(shortest.status == MateSearchStatus::ProvenMate);
        assert(shortest.proven_plies == 3);
    }

    /* 4. 5手詰: 深さ3では深さ制限内の不詰、深さ5で証明される。最短探索は3手ではなく5手を返す */
    {
        const Position root = Position::from_sfen(kMateInFive);
        const MateSearchResult three = search_checkmate_by_checks(root, make_options(3));
        assert(three.status == MateSearchStatus::NoMateWithinDepth);

        const MateSearchResult five = search_checkmate_by_checks(root, make_options(5));
        assert(five.status == MateSearchStatus::ProvenMate);
        assert(five.proven_plies == 5);
        assert(verify_checkmate_proof(root, *five.proof, 5));

        const MateSearchResult shortest = search_shortest_checkmate_by_checks(root, 5, 1000000);
        assert(shortest.status == MateSearchStatus::ProvenMate);
        assert(shortest.proven_plies == 5);
    }

    /* 5. 独立な全探索との一致: 詰みの有無は、深さごとに素朴な全探索と一致する */
    {
        const char* fixtures[] = {kMateInOne, kMateInThree, kMateInFive};
        for (const char* sfen : fixtures) {
            const Position root = Position::from_sfen(sfen);
            for (std::uint32_t plies = 1; plies <= 5; plies += 2) {
                const bool expected = plain_mate(root, static_cast<int>(plies));
                const MateSearchResult result = search_checkmate_by_checks(root, make_options(plies));
                assert((result.status == MateSearchStatus::ProvenMate) == expected);
            }
        }
    }

    /* 6. 王手限定の範囲での無制限の不詰: 王手がなければ深さ制限の打ち切りが起きず、不詰が確定する */
    {
        const Position root = Position::from_sfen(kStartpos);
        const MateSearchResult result = search_checkmate_by_checks(root, make_options(5));
        assert(result.status == MateSearchStatus::DisprovenInChecks);
        assert(!result.depth_cut);
        assert(!result.history_cut);
        assert(!result.budget_exhausted);
        assert(result.nodes == 1);
        assert(!result.proof.has_value());
    }

    /* 7. 循環（千日手の調停）: 深さ11では調停に当たらず深さ制限内の不詰。深さ13で同一局面が4回目になり、履歴依存の未確定になる */
    {
        const Position root = Position::from_sfen(kCheckCycle);
        const MateSearchResult within = search_checkmate_by_checks(root, make_options(11));
        assert(within.status == MateSearchStatus::NoMateWithinDepth);
        assert(!within.history_cut);

        const MateSearchResult repeated = search_checkmate_by_checks(root, make_options(13));
        assert(repeated.status == MateSearchStatus::Unknown);
        assert(repeated.history_cut);
        assert(!repeated.budget_exhausted);
    }

    /* 8. 予算切れは Unknown。詰みが見つかっていても、予算が尽きたら証明として返さない */
    {
        const Position root = Position::from_sfen(kMateInThree);
        const MateSearchResult result = search_checkmate_by_checks(root, make_options(3, 1));
        assert(result.status == MateSearchStatus::Unknown);
        assert(result.budget_exhausted);
        assert(!result.proof.has_value());
        assert(result.nodes <= 1);

        const MateSearchResult shortest = search_shortest_checkmate_by_checks(root, 5, 1);
        assert(shortest.status == MateSearchStatus::Unknown);
        assert(shortest.budget_exhausted);
    }

    /* 9. 打ち歩詰め: 合法手生成が歩打ちを除外するので、その歩打ちを使う詰みは証明されない */
    {
        const Position root = Position::from_sfen(kUchiFuzume);
        bool pawn_drop_is_legal = false;
        for (const Move& move : generate_legal_moves(root)) {
            if (move.is_drop() && move.drop_piece == PieceType::Pawn && move.to == (Square{1, 2})) {
                pawn_drop_is_legal = true;
            }
        }
        assert(!pawn_drop_is_legal);
        const MateSearchResult result = search_checkmate_by_checks(root, make_options(1));
        assert(result.status != MateSearchStatus::ProvenMate);
    }

    /* 10. 証明木の再検証: 改ざんした木（違法な王手、持ち駒にない駒、応手の欠落、応手の重複）は拒否する */
    {
        const Position root = Position::from_sfen(kMateInOne);
        const MateSearchResult result = search_checkmate_by_checks(root, make_options(1));
        assert(result.proof.has_value());

        MateProofNode illegal_drop = *result.proof;
        illegal_drop.attacker_move->drop_piece = PieceType::Gold;
        assert(!verify_checkmate_proof(root, illegal_drop, 1));

        MateProofNode non_check = *result.proof;
        for (const Move& move : generate_legal_moves(root)) {
            const Position after = root.after_move(move);
            if (!is_in_check(after, after.side_to_move())) {
                non_check.attacker_move = move;
                break;
            }
        }
        assert(!verify_checkmate_proof(root, non_check, 1));
    }
    {
        const Position root = Position::from_sfen(kMateInThree);
        const MateSearchResult result = search_checkmate_by_checks(root, make_options(3));
        assert(result.proof.has_value());
        assert(verify_checkmate_proof(root, *result.proof, 3));

        MateProofNode missing_reply = *result.proof;
        missing_reply.defender_replies.pop_back();
        missing_reply.children.pop_back();
        assert(!verify_checkmate_proof(root, missing_reply, 3));

        MateProofNode duplicated_reply = *result.proof;
        duplicated_reply.defender_replies[1] = duplicated_reply.defender_replies[0];
        assert(!verify_checkmate_proof(root, duplicated_reply, 3));
    }

    /* 11. ノード数の基準値: 同じ局面と手数で展開する攻め側の節の数を固定し、探索順の変更を検出する。時間は計測しない（df-pn 比較と同時に決める。doc/ai/tsumeru_yatsu/MATE_PROOF_SEARCH_V1.md） */
    {
        const MateSearchResult one = search_checkmate_by_checks(Position::from_sfen(kMateInOne), make_options(1));
        assert(one.nodes == 1);

        const Position three_root = Position::from_sfen(kMateInThree);
        const MateSearchResult three_shallow = search_checkmate_by_checks(three_root, make_options(1));
        assert(three_shallow.nodes == 1);
        const MateSearchResult three_deep = search_checkmate_by_checks(three_root, make_options(3));
        assert(three_deep.nodes == 16);
        const MateSearchResult three_shortest = search_shortest_checkmate_by_checks(three_root, 5, 1000000);
        assert(three_shortest.nodes == 1 + 16);

        const Position five_root = Position::from_sfen(kMateInFive);
        const MateSearchResult five_three = search_checkmate_by_checks(five_root, make_options(3));
        assert(five_three.nodes == 27);
        const MateSearchResult five_five = search_checkmate_by_checks(five_root, make_options(5));
        assert(five_five.nodes == 55);
        const MateSearchResult five_shortest = search_shortest_checkmate_by_checks(five_root, 5, 1000000);
        assert(five_shortest.nodes == 1 + 27 + 55);
    }

    return 0;
}
