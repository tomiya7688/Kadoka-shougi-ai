#include "kadoka/tsume.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::tsume {
namespace {

/*
{
  "責務": { "ProofSearch": "反復深化の一回分で使う AND/OR 探索の作業領域を保持する" },
  "フィールド": {
    "budget": "残りノード予算を判定するための上限値",
    "nodes": "これまでに探索したノード数",
    "attacker": "攻め方の色",
    "budget_hit": "予算切れで打ち切ったかどうか"
  },
  "処理": ["or_search と and_search が nodes を加算し、予算を超えたら budget_hit を立てる"],
  "補足": ["再帰の途中で予算切れになった場合、呼び出し側は NoMate ではなく BudgetExhausted として扱う"]
}
*/
struct ProofSearch {
    std::uint64_t budget{0};
    std::uint64_t nodes{0};
    Color attacker{Color::Black};
    bool budget_hit{false};
};

/*
{
  "責務": { "SubResult": "一つの局面に対する証明の部分結果を表す" },
  "フィールド": {
    "verdict": "Mate、NoMateWithinDepth、BudgetExhausted のいずれか",
    "plies": "Mate のとき、攻め方が指す手数",
    "first_move": "攻め方節で Mate のとき、最初に指す王手"
  },
  "補足": ["verdict が Mate 以外のとき plies と first_move は意味を持たない"]
}
*/
struct SubResult {
    TsumeStatus verdict{TsumeStatus::NoMateWithinDepth};
    unsigned plies{0};
    std::optional<Move> first_move{};
};

SubResult or_search(ProofSearch& search, const Position& position, unsigned attacker_moves_left);

/*
{
  "責務": { "is_budget_exhausted": "ノード予算を使い切ったかを判定する" },
  "処理": ["nodes が budget 以上なら budget_hit を立てて true を返す"],
  "引数": { "search": "探索の作業領域" },
  "戻り値": { "exhausted": "予算切れなら true" }
}
*/
bool is_budget_exhausted(ProofSearch& search) {
    if (search.budget_hit) {
        return true;
    }
    if (search.nodes >= search.budget) {
        search.budget_hit = true;
    }
    return search.budget_hit;
}

/*
{
  "責務": { "checking_moves": "攻め方の合法手のうち、防御側に王手をかける手だけを返す" },
  "処理": [
    "generate_legal_moves で攻め方の合法手を作る",
    "指した後の局面で防御側の玉が王手されているものだけを残す"
  ],
  "引数": { "position": "攻め方の手番の局面", "attacker": "攻め方の色" },
  "戻り値": { "moves": "王手になる合法手の列" },
  "補足": ["王手以外の手は詰み証明の候補にしない（#190 の対応範囲に従う。非王手の脅威は #192）"]
}
*/
std::vector<Move> checking_moves(const Position& position, Color attacker) {
    std::vector<Move> moves;
    for (const Move& move : generate_legal_moves(position)) {
        const Position next = position.after_move(move);
        if (is_in_check(next, opposite(attacker))) {
            moves.push_back(move);
        }
    }
    return moves;
}

/*
{
  "責務": { "and_search": "防御側の全合法応手について、攻め方が残りの手数で詰ませられるかを検査する" },
  "処理": [
    "nodes を加算し、予算切れなら BudgetExhausted を返す",
    "防御側に合法手が無ければ詰みとして Mate を返す（手数 0）",
    "残り手数が 0 で合法応手が残るなら NoMateWithinDepth を返す",
    "各応手について or_search を呼び、一つでも詰まなければその結論を返す",
    "全応手が詰むなら Mate を返し、手数は最長の応手の手数に 1 を足した値にする"
  ],
  "引数": {
    "search": "探索の作業領域",
    "position": "防御側の手番の局面",
    "attacker_moves_left": "攻め方が残りに指してよい手数"
  },
  "戻り値": { "result": "防御側節の部分結果" }
}
*/
SubResult and_search(ProofSearch& search, const Position& position, unsigned attacker_moves_left) {
    ++search.nodes;
    if (is_budget_exhausted(search)) {
        return SubResult{TsumeStatus::BudgetExhausted, 0, std::nullopt};
    }

    // 防御側の全合法応手を求める。0 件なら王手を含めて詰みである。
    const std::vector<Move> replies = generate_legal_moves(position);
    if (replies.empty()) {
        return SubResult{TsumeStatus::Mate, 0, std::nullopt};
    }
    if (attacker_moves_left == 0) {
        return SubResult{TsumeStatus::NoMateWithinDepth, 0, std::nullopt};
    }

    unsigned longest = 0;
    for (const Move& reply : replies) {
        const Position next = position.after_move(reply);
        const SubResult child = or_search(search, next, attacker_moves_left);
        if (child.verdict != TsumeStatus::Mate) {
            // 一つでも詰まない応手、または予算切れがあれば、この節は詰みにならない。
            return SubResult{child.verdict, 0, std::nullopt};
        }
        if (child.plies > longest) {
            longest = child.plies;
        }
    }
    return SubResult{TsumeStatus::Mate, longest + 1, std::nullopt};
}

/*
{
  "責務": { "or_search": "攻め方の王手候補を一つずつ試し、残りの手数で詰みに至る王手があるかを検査する" },
  "処理": [
    "nodes を加算し、予算切れなら BudgetExhausted を返す",
    "残り手数が 0 なら NoMateWithinDepth を返す",
    "王手になる合法手を順に and_search へ渡し、Mate が出たら即座に返す",
    "予算切れが一つでもあれば BudgetExhausted、なければ NoMateWithinDepth を返す"
  ],
  "引数": {
    "search": "探索の作業領域",
    "position": "攻め方の手番の局面",
    "attacker_moves_left": "攻め方が残りに指してよい手数"
  },
  "戻り値": { "result": "攻め方節の部分結果。Mate のとき first_move に最初の王手を入れる" }
}
*/
SubResult or_search(ProofSearch& search, const Position& position, unsigned attacker_moves_left) {
    ++search.nodes;
    if (is_budget_exhausted(search)) {
        return SubResult{TsumeStatus::BudgetExhausted, 0, std::nullopt};
    }
    if (attacker_moves_left == 0) {
        return SubResult{TsumeStatus::NoMateWithinDepth, 0, std::nullopt};
    }

    for (const Move& check : checking_moves(position, search.attacker)) {
        const Position next = position.after_move(check);
        const SubResult child = and_search(search, next, attacker_moves_left - 1);
        if (child.verdict == TsumeStatus::Mate) {
            return SubResult{TsumeStatus::Mate, child.plies + 1, check};
        }
        if (child.verdict == TsumeStatus::BudgetExhausted) {
            return SubResult{TsumeStatus::BudgetExhausted, 0, std::nullopt};
        }
    }
    return SubResult{TsumeStatus::NoMateWithinDepth, 0, std::nullopt};
}

/*
{
  "責務": { "status_name": "TsumeStatus を痕跡用の英字名に変換する" },
  "引数": { "status": "変換する結論" },
  "戻り値": { "name": "痕跡に書く名前" }
}
*/
std::string status_name(TsumeStatus status) {
    switch (status) {
    case TsumeStatus::Mate:
        return "mate";
    case TsumeStatus::NoMateWithinDepth:
        return "no_mate_within_depth";
    case TsumeStatus::BudgetExhausted:
        return "budget_exhausted";
    case TsumeStatus::InvalidInput:
        return "invalid_input";
    }
    return "unknown";
}

} // namespace

/*
{
  "責務": { "prove_checkmate": "攻め方の王手だけを手として、防御側の全合法応手を検査する詰み証明を行う" },
  "処理": [
    "手番が attacker でなければ InvalidInput を返す",
    "攻め方手数 n を 1 から max_attacker_moves まで増やし、各 n で or_search を行う",
    "Mate が出た時点の n が最短の詰み手数である",
    "BudgetExhausted が出たら、その時点で打ち切る"
  ],
  "引数": {
    "position": "探索の起点となる局面",
    "attacker": "攻め方の色",
    "limits": "探索範囲と予算"
  },
  "戻り値": { "result": "証明の結論、最初の王手、手数、ノード数、痕跡" }
}
*/
TsumeProofResult prove_checkmate(const Position& position, Color attacker, const TsumeLimits& limits) {
    TsumeProofResult result{};
    if (position.side_to_move() != attacker) {
        result.status = TsumeStatus::InvalidInput;
        result.trace = "status=invalid_input;reason=not_attacker_turn";
        return result;
    }

    ProofSearch search{};
    search.budget = limits.node_budget;
    search.attacker = attacker;

    SubResult last{TsumeStatus::NoMateWithinDepth, 0, std::nullopt};
    unsigned depth_tried = 0;
    for (unsigned n = 1; n <= limits.max_attacker_moves; ++n) {
        depth_tried = n;
        last = or_search(search, position, n);
        if (last.verdict != TsumeStatus::NoMateWithinDepth) {
            // 詰みまたは予算切れが決まったので、反復深化を止める。
            break;
        }
    }

    result.status = last.verdict;
    result.nodes = search.nodes;
    if (result.status == TsumeStatus::Mate) {
        result.first_move = last.first_move;
        result.attacker_moves = last.plies;
    }
    result.trace = "status=" + status_name(result.status) + ";depth_tried=" + std::to_string(depth_tried) +
                   ";nodes=" + std::to_string(search.nodes);
    return result;
}

/*
{
  "責務": { "TsumeEngine": "既定の予算で詰み証明 Engine を作る" },
  "引数": { "limits": "詰み証明の探索範囲と予算" }
}
*/
TsumeEngine::TsumeEngine(TsumeLimits limits) : limits_(limits) {}

/*
{
  "責務": { "name": "Engine の表示名を返す" },
  "戻り値": { "name": "固定名 tsumeru" }
}
*/
std::string TsumeEngine::name() const {
    return "tsumeru";
}

/*
{
  "責務": { "search": "詰み証明を行い、詰みが見つかればその王手を、なければ合法手の先頭を返す" },
  "処理": [
    "node_limit があれば node_budget の代わりに使う",
    "prove_checkmate を呼ぶ",
    "Mate なら first_move を、それ以外は合法手の先頭を best_move にする",
    "合法手が無ければ best_move は既定値のままにし info に no_legal_move と書く"
  ],
  "引数": {
    "position": "現在の局面。手番側を攻め方とする",
    "limits": "SearchLimits。node_limit のみ参照する"
  },
  "戻り値": { "result": "best_move、score_cp、nodes、info を含む SearchResult" },
  "補足": ["score_cp は詰み証明の成否を表す仮の値（#190）であり、評価値ではない"]
}
*/
SearchResult TsumeEngine::search(const Position& position, const SearchLimits& limits) {
    TsumeLimits effective = limits_;
    if (limits.node_limit.has_value()) {
        effective.node_budget = *limits.node_limit;
    }

    const TsumeProofResult proof = prove_checkmate(position, position.side_to_move(), effective);

    SearchResult result{};
    result.nodes = proof.nodes;
    result.info = proof.trace;
    if (proof.status == TsumeStatus::Mate && proof.first_move.has_value()) {
        result.best_move = *proof.first_move;
        // 仮の値: 詰み証明の成功を示す大きな点数（#190）。評価値として扱わない。
        result.score_cp = 30000;
        result.depth = proof.attacker_moves;
        return result;
    }

    // 詰みが無い時の着手は寄せ評価の未了部分（#193）。合法手の先頭で代用する。
    const std::vector<Move> legal = generate_legal_moves(position);
    if (legal.empty()) {
        result.info += ";no_legal_move";
        return result;
    }
    result.best_move = legal.front();
    result.score_cp = 0;
    result.info += ";fallback=first_legal_move(#193)";
    return result;
}

} // namespace kadoka::shogi::tsume
