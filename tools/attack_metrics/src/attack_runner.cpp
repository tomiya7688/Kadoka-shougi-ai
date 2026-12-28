#include "kadoka/attack_metrics/attack_runner.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <set>
#include <sstream>
#include <stdexcept>

namespace kadoka::attack_metrics {
namespace {

// これ以上の評価値は詰みの発見とみなす（詰み点から手数を引いた値の下限）
constexpr int kMateThreshold = alpha_beta::kMateScore - 1000;

/* {
  "責務": "駒の大文字と小文字を入れ替える（先後の入れ替え）",
  "引数": {"ch": "SFEN の1文字"},
  "戻り値": "入れ替えた文字（英字以外はそのまま）"
} */
char swap_case(const char ch) {
    const auto value = static_cast<unsigned char>(ch);
    if (std::isupper(value))
        return static_cast<char>(std::tolower(value));
    return static_cast<char>(std::toupper(value));
}

} // namespace

/* {
  "責務": "αβ探索を使う基準探索の着手関数を作る",
  "引数": {"evaluator": "葉の評価関数", "options": "探索の上限"},
  "戻り値": "Policy"
} */
Policy make_search_policy(const alpha_beta::Evaluator& evaluator, const alpha_beta::SearchOptions& options) {
    return [&evaluator, options](const shogi::Position& position) {
        const alpha_beta::SearchResult result = alpha_beta::AlphaBetaSearch(evaluator).search(position, options);
        Decision decision;
        decision.move = result.best_move;
        decision.nodes = static_cast<std::int64_t>(result.nodes);
        if (result.depth_reached > 0 && result.score >= kMateThreshold)
            decision.claimed_mate_plies = alpha_beta::kMateScore - result.score;
        return decision;
    };
}

/* {
  "責務": "手番側が指定手数以内に相手を詰ませられるかを検査する",
  "処理": ["手番側の手を順に試す", "相手に合法手が無く王手なら詰み", "相手の全ての応手の後も詰むなら詰み"],
  "引数": {"position": "局面", "plies": "手数の上限"},
  "戻り値": "詰ませられるなら true"
} */
bool can_force_mate(const shogi::Position& position, const int plies) {
    if (plies <= 0)
        return false;
    for (const shogi::Move& move : shogi::generate_legal_moves(position)) {
        const shogi::Position child = position.after_move(move);
        const auto replies = shogi::generate_legal_moves(child);
        if (replies.empty()) {
            if (shogi::is_in_check(child, child.side_to_move()))
                return true;
            continue;
        }
        if (plies >= 3 && std::all_of(replies.begin(), replies.end(), [&](const shogi::Move& reply) {
                return can_force_mate(child.after_move(reply), plies - 2);
            }))
            return true;
    }
    return false;
}

/* {
  "責務": "SFEN を盤の180度回転と先後の入れ替えで反転する",
  "処理": ["SFEN を検査する", "盤の要素を逆順に並べて大文字小文字を入れ替える", "手番と持ち駒も入れ替える"],
  "引数": {"sfen": "元の SFEN"},
  "戻り値": "反転した SFEN"
} */
std::string mirror_sfen(const std::string_view sfen) {
    std::istringstream input(shogi::Position::from_sfen(sfen).to_sfen());
    std::string board, side, hands, ply;
    input >> board >> side >> hands >> ply;

    // 成り駒の + は直後の駒と一組で扱う
    std::vector<std::string> tokens;
    std::string prefix;
    for (const char ch : board) {
        if (ch == '+') {
            prefix = "+";
            continue;
        }
        tokens.push_back(prefix + swap_case(ch));
        prefix.clear();
    }
    std::string mirrored;
    for (auto token = tokens.rbegin(); token != tokens.rend(); ++token)
        mirrored += *token;
    if (hands != "-")
        std::transform(hands.begin(), hands.end(), hands.begin(), swap_case);
    return mirrored + (side == "b" ? " w " : " b ") + hands + " " + ply;
}

/* {
  "責務": "固定 SFEN 集合を読み込む",
  "引数": {"input": "タブ区切りの入力"},
  "戻り値": "局面の列",
  "エラー": "形式が不正なら invalid_argument"
} */
std::vector<AttackPosition> load_positions(std::istream& input) {
    std::vector<AttackPosition> positions;
    std::set<std::string> ids;
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty() || line.front() == '#')
            continue;
        std::istringstream fields(line);
        std::string id, mate, sfen;
        if (!std::getline(fields, id, '\t') || !std::getline(fields, mate, '\t') || !std::getline(fields, sfen) ||
            id.empty() || (mate != "0" && mate != "1" && mate != "3"))
            throw std::invalid_argument("固定局面の行が不正です: " + line);
        if (!ids.insert(id).second)
            throw std::invalid_argument("固定局面の id が重複しています: " + id);
        (void)shogi::Position::from_sfen(sfen);
        positions.push_back({id, mate.front() - '0', sfen});
    }
    return positions;
}

/* {
  "責務": "1局面から対局を実行し、攻撃性能の記録を1件作る",
  "処理": [
    "宣言した詰み手数を独立検査と照合する",
    "初手の詰み主張を検査上限と比べて真偽を決める",
    "詰み・千日手・打ち切りまで交互に指す"
  ],
  "引数": {"position": "局面", "attacker": "攻撃側", "defender": "守備側", "max_plies": "打ち切る手数"},
  "戻り値": "AttackRecord",
  "エラー": "検査の不一致、合法でない手、max_plies が 0 以下は invalid_argument"
} */
AttackRecord play_position(const AttackPosition& position, const Policy& attacker, const Policy& defender,
                           const int max_plies) {
    if (max_plies <= 0)
        throw std::invalid_argument("max_plies は 1 以上である必要があります");
    const shogi::Position start = shogi::Position::from_sfen(position.sfen);
    const int verified = can_force_mate(start, 1) ? 1 : can_force_mate(start, kTruthMatePlies) ? 3 : 0;
    if (verified != position.mate_plies)
        throw std::invalid_argument("詰み手数の宣言が独立検査と違います: " + position.id);

    AttackRecord record;
    record.id = position.id;
    record.known_win = verified > 0;
    record.mate_truth = verified > 0;

    const shogi::Color attack_side = start.side_to_move();
    std::vector<shogi::Position> history{start};
    for (int ply = 0; ply <= max_plies; ++ply) {
        const shogi::Position current = history.back();
        const bool attacking = current.side_to_move() == attack_side;
        const auto legal = shogi::generate_legal_moves(current);
        record.plies = ply;
        if (legal.empty()) {
            // 王手でない手詰まりは勝敗を決めず unknown のままにする
            if (shogi::is_in_check(current, current.side_to_move()))
                record.outcome = attacking ? Outcome::Loss : Outcome::Win;
            break;
        }
        const auto repetition = shogi::adjudicate_repetition(history).status;
        if (repetition != shogi::RepetitionStatus::None) {
            if (repetition == shogi::RepetitionStatus::Draw)
                record.outcome = Outcome::Draw;
            else {
                const bool black_loses = repetition == shogi::RepetitionStatus::BlackLosesPerpetualCheck;
                record.outcome = black_loses == (attack_side == shogi::Color::Black) ? Outcome::Loss : Outcome::Win;
            }
            break;
        }
        if (ply == max_plies)
            break;

        const auto before = std::chrono::steady_clock::now();
        const Decision decision = (attacking ? attacker : defender)(current);
        const auto elapsed = std::chrono::steady_clock::now() - before;
        if (attacking) {
            record.time_ms += std::chrono::duration<double, std::milli>(elapsed).count();
            record.nodes += decision.nodes;
        }
        if (ply == 0 && decision.claimed_mate_plies) {
            record.mate_claimed = true;
            // 検査上限より長い主張は、この検査では真偽を決められない
            if (verified == 0 && *decision.claimed_mate_plies > kTruthMatePlies)
                record.mate_truth = std::nullopt;
        }
        if (!decision.move)
            break;
        const std::string text = shogi::move_to_usi(*decision.move);
        if (std::none_of(legal.begin(), legal.end(),
                         [&](const shogi::Move& move) { return shogi::move_to_usi(move) == text; }))
            throw std::invalid_argument("合法でない手が返されました: " + position.id + " " + text);
        history.push_back(current.after_move(*decision.move));
    }
    return record;
}

/* {
  "責務": "集合の全局面を、そのままと先後反転の2通りで実行する",
  "引数": {"positions": "固定集合", "attacker": "攻撃側", "defender": "守備側", "max_plies": "打ち切る手数"},
  "戻り値": "記録の列"
} */
std::vector<AttackRecord> run_positions(const std::span<const AttackPosition> positions, const Policy& attacker,
                                        const Policy& defender, const int max_plies) {
    std::vector<AttackRecord> records;
    for (const AttackPosition& position : positions) {
        records.push_back(play_position(position, attacker, defender, max_plies));
        const AttackPosition mirrored{position.id + "/mirror", position.mate_plies, mirror_sfen(position.sfen)};
        records.push_back(play_position(mirrored, attacker, defender, max_plies));
    }
    return records;
}

} // namespace kadoka::attack_metrics
