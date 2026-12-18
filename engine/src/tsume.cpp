#include "kadoka/tsume.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

namespace kadoka::shogi::tsume {
namespace {

/*
{
  "責務": { "SubResult": "一つの局面に対する証明の部分結果を表す" },
  "フィールド": {
    "verdict": "Mate、NoMateWithinDepth、BudgetExhausted のいずれか",
    "plies": "Mate のとき、攻め方が指す手数",
    "first_move": "攻め方節で Mate のとき、最初に指す手"
  },
  "補足": ["verdict が Mate 以外のとき plies と first_move は意味を持たない"]
}
*/
struct SubResult {
    TsumeStatus verdict{TsumeStatus::NoMateWithinDepth};
    unsigned plies{0};
    std::optional<Move> first_move{};
};

/*
{
  "責務": { "ProofSearch": "一回の詰み証明の作業領域（予算、置換表、探索経路、計数）を保持する" },
  "フィールド": {
    "budget": "ノード予算の上限",
    "nodes": "これまでに探索したノード数",
    "attacker": "攻め方の色",
    "checks_only": "攻め方の候補を王手だけにするか",
    "budget_hit": "予算切れで打ち切ったかどうか",
    "table": "防御側節の結論。キーは局面と残り手数",
    "path": "現在の防御側節の経路（循環検出用の局面キー）",
    "tt_hits": "置換表の再利用回数",
    "cycle_hits": "経路上の循環の検出回数"
  },
  "処理": ["or_search と and_search が nodes を加算し、置換表と経路を更新する"],
  "補足": ["置換表に入れるのは Mate と NoMateWithinDepth だけ。予算切れの結論は保存しない"]
}
*/
struct ProofSearch {
    std::uint64_t budget{0};
    std::uint64_t nodes{0};
    Color attacker{Color::Black};
    bool checks_only{true};
    bool budget_hit{false};
    std::unordered_map<std::string, SubResult> table{};
    std::vector<std::string> path{};
    std::uint64_t tt_hits{0};
    std::uint64_t cycle_hits{0};
};

SubResult or_search(ProofSearch& search, const Position& position, unsigned attacker_moves_left);

/*
{
  "責務": { "is_budget_exhausted": "ノード予算を使い切ったかを判定する" },
  "処理": ["nodes が budget 以上なら budget_hit を立てる", "budget_hit の値を返す"],
  "引数": { "search": "探索の作業領域" },
  "戻り値": { "exhausted": "予算切れなら true" }
}
*/
bool is_budget_exhausted(ProofSearch& search) {
    if (search.nodes >= search.budget) {
        search.budget_hit = true;
    }
    return search.budget_hit;
}

/*
{
  "責務": { "attacker_candidates": "攻め方の合法手を、checks_only の指定に従って候補にする" },
  "処理": [
    "generate_legal_moves で攻め方の合法手を作る",
    "checks_only なら指した後に防御側の玉が王手されている手だけを残す"
  ],
  "引数": {
    "position": "攻め方の手番の局面",
    "attacker": "攻め方の色",
    "checks_only": "王手だけに絞るか"
  },
  "戻り値": { "moves": "候補手の列（生成順）" }
}
*/
std::vector<Move> attacker_candidates(const Position& position, Color attacker, bool checks_only) {
    std::vector<Move> moves;
    for (const Move& move : generate_legal_moves(position)) {
        if (!checks_only) {
            moves.push_back(move);
            continue;
        }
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
    "局面と残り手数で置換表を引き、結論があれば再利用する",
    "経路上に同じ局面があれば cycle_hits を増やす",
    "防御側に合法手が無ければ詰みとして Mate を返す（手数 0）",
    "残り手数が 0 で合法応手が残るなら NoMateWithinDepth を返す",
    "各応手について or_search を呼び、一つでも詰まなければその結論を返す",
    "全応手が詰むなら Mate を返し、手数は応手ごとの攻め方の手数の最大値とする",
    "Mate と NoMateWithinDepth の結論は置換表へ保存する"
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

    const std::string key = position.to_sfen() + "#" + std::to_string(attacker_moves_left);
    const auto cached = search.table.find(key);
    if (cached != search.table.end()) {
        ++search.tt_hits;
        return cached->second;
    }
    if (std::find(search.path.begin(), search.path.end(), key) != search.path.end()) {
        // 同じ局面・同じ残り手数が経路上にある。深さ有限なので停止は保たれるため、数だけ数える。
        ++search.cycle_hits;
    }

    SubResult result{TsumeStatus::NoMateWithinDepth, 0, std::nullopt};
    const std::vector<Move> replies = generate_legal_moves(position);
    if (replies.empty()) {
        // 防御側に合法手が無ければ詰みである。
        result = SubResult{TsumeStatus::Mate, 0, std::nullopt};
    } else if (attacker_moves_left == 0) {
        result = SubResult{TsumeStatus::NoMateWithinDepth, 0, std::nullopt};
    } else {
        search.path.push_back(key);
        unsigned longest = 0;
        for (const Move& reply : replies) {
            const Position next = position.after_move(reply);
            const SubResult child = or_search(search, next, attacker_moves_left);
            if (child.verdict != TsumeStatus::Mate) {
                // 詰まない応手、または予算切れがあれば、この節は詰みにならない。
                result = SubResult{child.verdict, 0, std::nullopt};
                longest = 0;
                break;
            }
            longest = std::max(longest, child.plies);
            // 防御側節の手数は、応手ごとの攻め方の手数の最大値（防御側の手は数えない）。
            result = SubResult{TsumeStatus::Mate, longest, std::nullopt};
        }
        search.path.pop_back();
    }

    if (result.verdict != TsumeStatus::BudgetExhausted) {
        search.table[key] = result;
    }
    return result;
}

/*
{
  "責務": { "or_search": "攻め方の候補手を一つずつ試し、残りの手数で詰みに至る手があるかを検査する" },
  "処理": [
    "nodes を加算し、予算切れなら BudgetExhausted を返す",
    "残り手数が 0 なら NoMateWithinDepth を返す",
    "候補手を順に and_search へ渡し、Mate が出たら即座に返す",
    "予算切れが出たら BudgetExhausted を返す。なければ NoMateWithinDepth を返す"
  ],
  "引数": {
    "search": "探索の作業領域",
    "position": "攻め方の手番の局面",
    "attacker_moves_left": "攻め方が残りに指してよい手数"
  },
  "戻り値": { "result": "攻め方節の部分結果。Mate のとき first_move に最初の手を入れる" }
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

    for (const Move& candidate : attacker_candidates(position, search.attacker, search.checks_only)) {
        const Position next = position.after_move(candidate);
        const SubResult child = and_search(search, next, attacker_moves_left - 1);
        if (child.verdict == TsumeStatus::Mate) {
            return SubResult{TsumeStatus::Mate, child.plies + 1, candidate};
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

/*
{
  "責務": { "with_side_to_move": "局面の手番だけを入れ替えた仮想局面を作る（パスの近似に使う）" },
  "処理": ["to_sfen の手番の欄を書き換える", "from_sfen で局面に戻す"],
  "引数": { "position": "元の局面", "side": "新しい手番" },
  "戻り値": { "position": "手番を入れ替えた局面" }
}
*/
Position with_side_to_move(const Position& position, Color side) {
    const std::string sfen = position.to_sfen();
    const std::size_t first = sfen.find(' ');
    const std::size_t second = sfen.find(' ', first + 1);
    const std::string side_text = side == Color::Black ? "b" : "w";
    return Position::from_sfen(sfen.substr(0, first + 1) + side_text + sfen.substr(second));
}

/*
{
  "責務": { "king_square": "指定した色の玉の位置を探す" },
  "引数": { "position": "局面", "color": "玉の色" },
  "戻り値": { "square": "見つかった玉の位置。無ければ空" }
}
*/
std::optional<Square> king_square(const Position& position, Color color) {
    for (std::uint8_t rank = 1; rank <= 9; ++rank) {
        for (std::uint8_t file = 1; file <= 9; ++file) {
            const Piece& piece = position.at(Square{file, rank});
            if (piece.type == PieceType::King && piece.color == color) {
                return Square{file, rank};
            }
        }
    }
    return std::nullopt;
}

} // namespace

/*
{
  "責務": { "prove_checkmate": "攻め方の候補手から、防御側の全合法応手を検査する詰み証明を行う" },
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
  "戻り値": { "result": "証明の結論、最初の手、手数、ノード数、置換表と循環の数、痕跡" }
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
    search.checks_only = limits.checks_only;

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
    result.tt_hits = search.tt_hits;
    result.cycle_hits = search.cycle_hits;
    if (result.status == TsumeStatus::Mate) {
        result.first_move = last.first_move;
        result.attacker_moves = last.plies;
    }
    result.trace = "status=" + status_name(result.status) + ";depth_tried=" + std::to_string(depth_tried) +
                   ";nodes=" + std::to_string(search.nodes) + ";tt_hits=" + std::to_string(search.tt_hits) +
                   ";cycle_hits=" + std::to_string(search.cycle_hits);
    return result;
}

/*
{
  "責務": { "prove_hissi": "防御側が手番の局面で、全応手の後に攻め方が詰ませられるかを判定する（必至、#192）" },
  "処理": [
    "手番が attacker なら InvalidInput を返す",
    "防御側の合法手が無ければ Hissi を返す",
    "各応手の後で、非王手を含む候補で詰み証明を行い、一つでも詰まなければ NotHissi とする",
    "予算切れが出たら Unknown とする。全応手で一つの予算を共有する"
  ],
  "引数": {
    "position": "防御側の手番の局面",
    "attacker": "攻め方の色",
    "limits": "手数と予算。checks_only は false として扱う"
  },
  "戻り値": { "result": "判定結論と痕跡" }
}
*/
HissiResult prove_hissi(const Position& position, Color attacker, const TsumeLimits& limits) {
    HissiResult result{};
    if (position.side_to_move() == attacker) {
        result.status = HissiStatus::InvalidInput;
        result.trace = "status=invalid_input;reason=not_defender_turn";
        return result;
    }

    ProofSearch search{};
    search.budget = limits.node_budget;
    search.attacker = attacker;
    search.checks_only = false;

    const std::vector<Move> replies = generate_legal_moves(position);
    result.status = HissiStatus::Hissi;
    for (const Move& reply : replies) {
        const Position next = position.after_move(reply);
        // 攻め方の手番で、この応手の後に指定手数内の詰みがあるかを反復深化で調べる。
        SubResult verdict{TsumeStatus::NoMateWithinDepth, 0, std::nullopt};
        for (unsigned n = 1; n <= limits.max_attacker_moves; ++n) {
            verdict = or_search(search, next, n);
            if (verdict.verdict != TsumeStatus::NoMateWithinDepth) {
                break;
            }
        }
        if (verdict.verdict == TsumeStatus::BudgetExhausted) {
            result.status = HissiStatus::Unknown;
            break;
        }
        if (verdict.verdict != TsumeStatus::Mate) {
            result.status = HissiStatus::NotHissi;
            break;
        }
    }

    result.nodes = search.nodes;
    result.trace = "status=" +
                   std::string(result.status == HissiStatus::Hissi      ? "hissi"
                               : result.status == HissiStatus::NotHissi ? "not_hissi"
                                                                        : "unknown") +
                   ";replies=" + std::to_string(replies.size()) + ";nodes=" + std::to_string(search.nodes);
    return result;
}

/*
{
  "責務": { "prove_mate_threat": "防御側が一手パスしたとき攻め方が詰ませられるかを判定する（詰めろ、#192）" },
  "処理": [
    "手番が attacker なら InvalidInput を返す",
    "手番を attacker に入れ替えた仮想局面で prove_checkmate を行う",
    "結論と手数をそのまま返す"
  ],
  "引数": {
    "position": "防御側の手番の局面",
    "attacker": "攻め方の色",
    "limits": "探索範囲と予算"
  },
  "戻り値": { "result": "仮想局面での詰み証明の結論。Mate なら詰めろ" }
}
*/
TsumeProofResult prove_mate_threat(const Position& position, Color attacker, const TsumeLimits& limits) {
    if (position.side_to_move() == attacker) {
        TsumeProofResult result{};
        result.status = TsumeStatus::InvalidInput;
        result.trace = "status=invalid_input;reason=not_defender_turn";
        return result;
    }
    return prove_checkmate(with_side_to_move(position, attacker), attacker, limits);
}

/*
{
  "責務": { "score_attack_move": "攻め方の合法手を寄せの観点で点数化する（寄せ評価、#193）" },
  "処理": [
    "指した後の防御側の合法手数を数える。0 なら詰みとして最大点にする",
    "王手になる手に加点する",
    "防御側玉との距離が近い手ほど加点する",
    "防御側の合法手が少ないほど加点する"
  ],
  "引数": {
    "position": "攻め方の手番の局面",
    "move": "点数を付ける攻め方の合法手",
    "attacker": "攻め方の色"
  },
  "戻り値": { "score": "寄せの点数。大きいほど寄せに近い" }
}
*/
std::int32_t score_attack_move(const Position& position, const Move& move, Color attacker) {
    // 仮の値: 以下の係数は寄せ評価の初期値（#193）。実測で調整する。
    constexpr std::int32_t kMateScore = 1000000;
    constexpr std::int32_t kCheckBonus = 1000;
    constexpr std::int32_t kKingDistanceWeight = 20;
    constexpr std::int32_t kReplyWeight = 10;
    constexpr std::int32_t kReplyCap = 100;

    const Position next = position.after_move(move);
    const Color defender = opposite(attacker);
    const std::vector<Move> replies = generate_legal_moves(next);
    if (replies.empty()) {
        return kMateScore;
    }

    std::int32_t score = 0;
    if (is_in_check(next, defender)) {
        score += kCheckBonus;
    }
    const auto king = king_square(next, defender);
    if (king.has_value()) {
        // 指した駒の行き先と防御側玉のチェビシェフ距離（#193 の仮の寄せ距離）。
        const int df = std::abs(static_cast<int>(move.to.file) - static_cast<int>(king->file));
        const int dr = std::abs(static_cast<int>(move.to.rank) - static_cast<int>(king->rank));
        const int distance = std::max(df, dr);
        score += (9 - distance) * kKingDistanceWeight;
    }
    // 防御側の逃げ道が少ないほど寄せに近いとみなす。
    const std::int32_t reply_count = static_cast<std::int32_t>(std::min<std::size_t>(replies.size(), kReplyCap));
    score += (kReplyCap - reply_count) * kReplyWeight;
    return score;
}

/*
{
  "責務": { "select_attack_move": "攻め方の合法手から寄せ評価が最大の手を選ぶ（着手選択、#193）" },
  "処理": [
    "詰み証明（王手候補、予算つき）で Mate なら、その最初の手を返す",
    "それ以外は合法手を score_attack_move で点数化し、最大の手を選ぶ",
    "同点は合法手の生成順で先に出た手を選ぶ"
  ],
  "引数": {
    "position": "攻め方の手番の局面",
    "attacker": "攻め方の色",
    "limits": "詰み証明の探索範囲と予算"
  },
  "戻り値": { "move": "選んだ手。合法手が無ければ空", "score": "選んだ手の点数", "trace": "選択の痕跡" }
}
*/
AttackChoice select_attack_move(const Position& position, Color attacker, const TsumeLimits& limits) {
    AttackChoice choice{};
    const TsumeProofResult proof = prove_checkmate(position, attacker, limits);
    choice.trace = "proof=" + proof.trace;
    if (proof.status == TsumeStatus::Mate && proof.first_move.has_value()) {
        choice.move = proof.first_move;
        choice.score = score_attack_move(position, *proof.first_move, attacker);
        choice.trace += ";select=mate";
        return choice;
    }

    const std::vector<Move> legal = generate_legal_moves(position);
    if (legal.empty()) {
        choice.trace += ";select=no_legal_move";
        return choice;
    }
    bool first = true;
    for (const Move& move : legal) {
        const std::int32_t score = score_attack_move(position, move, attacker);
        if (first || score > choice.score) {
            choice.move = move;
            choice.score = score;
            first = false;
        }
    }
    choice.trace += ";select=attack_score(#193)";
    return choice;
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
  "責務": { "search": "攻め方として寄せ評価を含む着手選択を行う" },
  "処理": [
    "node_limit があれば node_budget の代わりに使う",
    "select_attack_move を呼ぶ",
    "選んだ手を best_move にし、痕跡を info に書く"
  ],
  "引数": {
    "position": "現在の局面。手番側を攻め方とする",
    "limits": "SearchLimits。node_limit のみ参照する"
  },
  "戻り値": { "result": "best_move、score_cp、nodes、info を含む SearchResult" },
  "補足": ["score_cp は寄せ点数であり、評価値の単位ではない（#193）"]
}
*/
SearchResult TsumeEngine::search(const Position& position, const SearchLimits& limits) {
    TsumeLimits effective = limits_;
    if (limits.node_limit.has_value()) {
        effective.node_budget = *limits.node_limit;
    }

    const AttackChoice choice = select_attack_move(position, position.side_to_move(), effective);
    SearchResult result{};
    result.info = choice.trace;
    if (!choice.move.has_value()) {
        result.info += ";no_legal_move";
        return result;
    }
    result.best_move = *choice.move;
    result.score_cp = choice.score;
    return result;
}

} // namespace kadoka::shogi::tsume
