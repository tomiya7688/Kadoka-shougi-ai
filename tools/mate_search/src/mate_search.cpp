#include "kadoka/mate_search/mate_search.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/repetition.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace kadoka::mate_search {

namespace {

using shogi::Move;
using shogi::Position;
using shogi::RepetitionStatus;

/* 設定を検証する。max_plies は1以上の奇数、node_limit は1以上 */
void validate_options(const MateSearchOptions& options) {
    if (options.max_plies == 0 || options.max_plies % 2 == 0) {
        throw std::invalid_argument("max_plies は1以上の奇数である必要があります");
    }
    if (options.node_limit == 0) {
        throw std::invalid_argument("node_limit は1以上である必要があります");
    }
}

/* 局面で攻め側が指せる合法な王手だけを、生成順に返す */
std::vector<Move> generate_checking_moves(const Position& position) {
    std::vector<Move> checks;
    for (const Move& move : shogi::generate_legal_moves(position)) {
        const Position after = position.after_move(move);
        if (shogi::is_in_check(after, after.side_to_move())) {
            checks.push_back(move);
        }
    }
    return checks;
}

/* 2つの手の着手内容（移動元・移動先・打ち駒・成り）が同じか */
bool same_move(const Move& left, const Move& right) {
    return left.from == right.from && left.to == right.to && left.drop_piece == right.drop_piece &&
           left.promote == right.promote;
}

/* 証明木の手数を求める。受け側の応手がない節は1手、応手がある節は応手と次の王手で2手を足す */
std::uint32_t proof_plies(const MateProofNode& node) {
    if (node.children.empty()) {
        return 1;
    }
    std::uint32_t deepest = 0;
    for (const MateProofNode& child : node.children) {
        deepest = std::max(deepest, proof_plies(child));
    }
    return 2 + deepest;
}

/* 1回の探索の状態。履歴（根から現在の局面まで）と計数を持つ */
struct Searcher {
    std::uint64_t node_limit{0};     /* 攻め側の節の展開上限 */
    std::uint64_t nodes{0};          /* 展開した攻め側の節の数 */
    bool depth_cut{false};           /* 深さ制限による打ち切りがあったか */
    bool history_cut{false};         /* 千日手などの調停で結論を出せない手があったか */
    bool budget_exhausted{false};    /* 予算切れになったか */
    std::vector<Position> history{}; /* 根から現在までの局面（千日手の判定に使う） */

    /* 根の局面から詰みを探す。履歴の先頭は根の局面とする */
    std::optional<MateProofNode> prove_root(const Position& root, std::uint32_t max_plies) {
        history.push_back(root);
        std::optional<MateProofNode> proof = prove_attacker(root, max_plies);
        history.pop_back();
        return proof;
    }

    /* 攻め側の局面で、残り手数 plies の範囲で王手による詰みを証明する。証明できれば節を返す */
    std::optional<MateProofNode> prove_attacker(const Position& position, std::uint32_t plies) {
        if (budget_exhausted || nodes >= node_limit) {
            budget_exhausted = true;
            return std::nullopt;
        }
        ++nodes;
        for (const Move& attack : generate_checking_moves(position)) {
            if (budget_exhausted) {
                return std::nullopt;
            }
            const Position after = position.after_move(attack);
            if (!enter_history(after)) {
                continue;
            }
            MateProofNode node;
            node.attacker_move = attack;
            const bool proven = prove_replies(after, plies, node);
            history.pop_back();
            if (proven) {
                return node;
            }
        }
        return std::nullopt;
    }

    /* 王手の後の局面で、受け側の全合法応手について詰みを証明する。応手がなければ詰み */
    bool prove_replies(const Position& after, std::uint32_t plies, MateProofNode& node) {
        const std::vector<Move> replies = shogi::generate_legal_moves(after);
        if (replies.empty()) {
            return true;
        }
        if (plies < 3) {
            depth_cut = true;
            return false;
        }
        node.defender_replies = replies;
        for (const Move& reply : replies) {
            const Position next = after.after_move(reply);
            if (!enter_history(next)) {
                return false;
            }
            std::optional<MateProofNode> child = prove_attacker(next, plies - 2);
            history.pop_back();
            if (!child) {
                return false;
            }
            node.children.push_back(std::move(*child));
        }
        return true;
    }

    /* 局面を履歴に積む。千日手などの調停で結論が出る局面なら積まずに false を返す */
    bool enter_history(const Position& position) {
        history.push_back(position);
        if (shogi::adjudicate_repetition(history).status != RepetitionStatus::None) {
            history_cut = true;
            history.pop_back();
            return false;
        }
        return true;
    }
};

/* 詰み証明の1節を、残り手数 plies と履歴 history のもとで検証する。after 系の検証は verify_after_attack に任せる */
bool verify_node(const Position& position, const MateProofNode& node, std::uint32_t plies,
                 std::vector<Position>& history);

/* 王手の後の局面 after で、受け側の全合法応手の子節を検証する。応手の集合が合法応手と一致しなければ false */
bool verify_after_attack(const Position& after, const MateProofNode& node, std::uint32_t plies,
                         std::vector<Position>& history) {
    if (shogi::adjudicate_repetition(history).status != RepetitionStatus::None) {
        return false;
    }
    const std::vector<Move> replies = shogi::generate_legal_moves(after);
    if (replies.empty()) {
        return node.defender_replies.empty() && node.children.empty();
    }
    if (plies < 3) {
        return false;
    }
    if (node.defender_replies.size() != replies.size() || node.children.size() != replies.size()) {
        return false;
    }
    std::vector<bool> used(node.defender_replies.size(), false);
    for (const Move& reply : replies) {
        std::size_t index = 0;
        while (index < node.defender_replies.size() &&
               (used[index] || !same_move(node.defender_replies[index], reply))) {
            ++index;
        }
        if (index == node.defender_replies.size()) {
            return false;
        }
        used[index] = true;
        const Position next = after.after_move(reply);
        history.push_back(next);
        const bool ok = verify_node(next, node.children[index], plies - 2, history);
        history.pop_back();
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool verify_node(const Position& position, const MateProofNode& node, std::uint32_t plies,
                 std::vector<Position>& history) {
    if (plies == 0 || !node.attacker_move.has_value()) {
        return false;
    }
    const Move& attack = *node.attacker_move;
    const std::vector<Move> legal = shogi::generate_legal_moves(position);
    const bool legal_attack =
        std::any_of(legal.begin(), legal.end(), [&](const Move& move) { return same_move(move, attack); });
    if (!legal_attack) {
        return false;
    }
    const Position after = position.after_move(attack);
    if (!shogi::is_in_check(after, after.side_to_move())) {
        return false;
    }
    history.push_back(after);
    const bool ok = verify_after_attack(after, node, plies, history);
    history.pop_back();
    return ok;
}

/* clang-format off */
} /* namespace（無名） */
/* clang-format on */

MateSearchResult search_checkmate_by_checks(const Position& root, const MateSearchOptions& options) {
    validate_options(options);
    const auto started = std::chrono::steady_clock::now();

    Searcher searcher{};
    searcher.node_limit = options.node_limit;
    std::optional<MateProofNode> proof = searcher.prove_root(root, options.max_plies);

    MateSearchResult result;
    result.nodes = searcher.nodes;
    result.depth_cut = searcher.depth_cut;
    result.history_cut = searcher.history_cut;
    result.budget_exhausted = searcher.budget_exhausted;
    if (proof) {
        result.status = MateSearchStatus::ProvenMate;
        result.proven_plies = proof_plies(*proof);
        result.proof = std::move(proof);
    } else if (searcher.budget_exhausted || searcher.history_cut) {
        result.status = MateSearchStatus::Unknown;
    } else if (searcher.depth_cut) {
        result.status = MateSearchStatus::NoMateWithinDepth;
    } else {
        result.status = MateSearchStatus::DisprovenInChecks;
    }
    result.elapsed_ns = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count());
    return result;
}

MateSearchResult search_shortest_checkmate_by_checks(const Position& root, std::uint32_t max_plies_limit,
                                                     std::uint64_t node_limit) {
    MateSearchOptions limit_check;
    limit_check.max_plies = max_plies_limit;
    limit_check.node_limit = node_limit;
    validate_options(limit_check);
    const auto started = std::chrono::steady_clock::now();

    std::uint64_t total_nodes = 0;
    MateSearchResult last;
    for (std::uint32_t plies = 1; plies <= max_plies_limit; plies += 2) {
        const std::uint64_t remaining = node_limit - total_nodes;
        if (remaining == 0) {
            last = MateSearchResult{};
            last.status = MateSearchStatus::Unknown;
            last.budget_exhausted = true;
            break;
        }
        MateSearchOptions options;
        options.max_plies = plies;
        options.node_limit = remaining;
        MateSearchResult result = search_checkmate_by_checks(root, options);
        total_nodes += result.nodes;
        last = std::move(result);
        if (last.status != MateSearchStatus::NoMateWithinDepth) {
            break;
        }
    }
    last.nodes = total_nodes;
    last.elapsed_ns = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count());
    return last;
}

bool verify_checkmate_proof(const Position& root, const MateProofNode& proof, std::uint32_t max_plies) {
    std::vector<Position> history{root};
    return verify_node(root, proof, max_plies, history);
}

/* clang-format off */
} /* namespace kadoka::mate_search */
/* clang-format on */
