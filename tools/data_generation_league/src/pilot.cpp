#include "kadoka/datagen/pilot.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/datagen/league_quality_report.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <set>
#include <stdexcept>

namespace kadoka::datagen {
namespace {

/* {
  "責務": "kBlunderLoss: 独立検査で悪手とする駒差の低下（歩の単位）を保持する",
  "補足": "仮値 #500"
} */
constexpr double kBlunderLoss = 3.0; // 仮値 #500

/* {
  "責務": "kEndgamePlies: 終盤に到達したとみなす手数を保持する",
  "補足": "仮値 #500"
} */
constexpr std::size_t kEndgamePlies = 80; // 仮値 #500

/* {
  "責務": "ratio_or: 割り算をし、分母が0なら代わりの値を返す",
  "引数": "value: 分子 / denominator: 分母 / fallback: 代わりの値",
  "戻り値": "比または fallback",
  "処理": "分母を確かめてから割る"
} */
double ratio_or(double value, double denominator, double fallback) {
    return denominator > 0.0 ? value / denominator : fallback;
}

} // namespace

/* {
  "責務": "judge_move: 1手を独立した浅い検査で判定する",
  "引数": "before: 着手前の局面 / move: 合法手",
  "戻り値": "判定",
  "処理": "相手の全合法手の詰みと、駒取り後の取り返しまでの駒差を調べる"
} */
MoveVerdict judge_move(const shogi::Position& before, const shogi::Move& move) {
    const auto mover = before.side_to_move();
    const auto after = before.after_move(move);
    const auto replies = shogi::generate_legal_moves(after);
    if (replies.empty())
        return MoveVerdict::ok;
    const double base = material_balance(before, mover);
    double worst = material_balance(after, mover);
    for (const auto& reply : replies) {
        const auto next = after.after_move(reply);
        if (shogi::is_in_check(next, mover) && shogi::generate_legal_moves(next).empty())
            return MoveVerdict::allows_mate;
        if (reply.is_drop() || after.at(reply.to).empty())
            continue;
        double value = material_balance(next, mover);
        for (const auto& recapture : shogi::generate_legal_moves(next))
            if (!recapture.is_drop() && recapture.to.file == reply.to.file && recapture.to.rank == reply.to.rank)
                value = std::max(value, material_balance(next.after_move(recapture), mover));
        worst = std::min(worst, value);
    }
    return base - worst >= kBlunderLoss ? MoveVerdict::material_blunder : MoveVerdict::ok;
}

/* {
  "責務": "measure_pilot: 生成局の列から指標を作る",
  "引数": "games: 生成局の列",
  "戻り値": "PilotMetrics",
  "処理": "局ごとに合法再生し、局面・判定・重複を数える"
} */
PilotMetrics measure_pilot(const std::vector<GeneratedGame>& games) {
    PilotMetrics metrics;
    std::set<std::vector<std::string>> seen_games;
    std::set<std::string> positions;
    std::set<std::string> useful;
    std::vector<std::string> cells;
    for (const auto& game : games) {
        ++metrics.games;
        if (game.record.termination == Termination::abnormal)
            ++metrics.abnormal_games;
        if (game.record.termination == Termination::budget_cutoff)
            ++metrics.budget_cutoff_games;
        if (!seen_games.insert(game.usi_moves).second)
            ++metrics.duplicate_games;
        if (game.usi_moves.size() >= kEndgamePlies)
            ++metrics.endgame_games;
        metrics.cpu_seconds += game.record.cpu_seconds.value_or(0.0);
        cells.insert(cells.end(), game.cells.begin(), game.cells.end());

        auto position = shogi::Position::startpos();
        bool replayed = true;
        for (const auto& usi : game.usi_moves) {
            const auto legal = shogi::generate_legal_moves(position);
            const auto found = std::find_if(legal.begin(), legal.end(),
                                            [&](const auto& move) { return shogi::move_to_usi(move) == usi; });
            if (found == legal.end()) {
                replayed = false;
                break;
            }
            ++metrics.moves;
            const std::string sfen = position.to_sfen();
            const std::string key = sfen.substr(0, sfen.rfind(' '));
            positions.insert(key);
            switch (judge_move(position, *found)) {
            case MoveVerdict::ok:
                useful.insert(key);
                break;
            case MoveVerdict::material_blunder:
                ++metrics.material_blunders;
                break;
            case MoveVerdict::allows_mate:
                ++metrics.allowed_mates;
                break;
            }
            position = position.after_move(*found);
        }
        if (replayed)
            ++metrics.replayed_games;
    }
    metrics.unique_positions = positions.size();
    metrics.useful_positions = useful.size();
    metrics.cell_entropy = cell_entropy_bits(cells);
    return metrics;
}

/* {
  "責務": "judge_pilot: 対照と比べて閾値の合否を返す",
  "引数": "league / uniform / greedy: 各群の指標 / thresholds: 閾値",
  "戻り値": "判定の列",
  "処理": "軸ごとに値と閾値を比べる"
} */
std::vector<ThresholdCheck> judge_pilot(const PilotMetrics& league, const PilotMetrics& uniform,
                                        const PilotMetrics& greedy, const PilotThresholds& thresholds) {
    std::vector<ThresholdCheck> checks;
    const auto at_least = [&](const char* name, double value, double limit) {
        checks.push_back({name, value, limit, value >= limit});
    };
    const auto at_most = [&](const char* name, double value, double limit) {
        checks.push_back({name, value, limit, value <= limit});
    };
    const auto bad_rate = [](const PilotMetrics& m) {
        return ratio_or(static_cast<double>(m.material_blunders + m.allowed_mates), static_cast<double>(m.moves), 0.0);
    };
    const auto useful_rate = [](const PilotMetrics& m) {
        return ratio_or(static_cast<double>(m.useful_positions), m.cpu_seconds, 0.0);
    };
    at_least("min_games", static_cast<double>(std::min({league.games, uniform.games, greedy.games})),
             static_cast<double>(thresholds.min_games));
    at_least("replay_rate",
             ratio_or(static_cast<double>(league.replayed_games), static_cast<double>(league.games), 0.0), 1.0);
    at_most("abnormal_games", static_cast<double>(league.abnormal_games), 0.0);
    at_most("duplicate_rate",
            ratio_or(static_cast<double>(league.duplicate_games), static_cast<double>(league.games), 1.0),
            thresholds.max_duplicate_rate);
    // 対照の値が0の比は比較できないので、不合格になる値を代わりに使う
    at_most("bad_move_ratio", ratio_or(bad_rate(league), bad_rate(uniform), thresholds.max_bad_move_ratio + 1.0),
            thresholds.max_bad_move_ratio);
    at_least("entropy_ratio", ratio_or(league.cell_entropy, uniform.cell_entropy, 0.0), thresholds.min_entropy_ratio);
    at_least("useful_per_cpu_ratio", ratio_or(useful_rate(league), useful_rate(greedy), 0.0),
             thresholds.min_useful_ratio);
    return checks;
}

/* {
  "責務": "allocate_games: 最低 quota 付きの比例配分をする",
  "引数": "deficits: 不足 / total: 局数 / min_quota: 最低局数",
  "戻り値": "配分",
  "処理": "比例配分と最大剰余",
  "エラー": "不正な入力は std::invalid_argument"
} */
std::vector<std::size_t> allocate_games(const std::vector<double>& deficits, std::size_t total, std::size_t min_quota) {
    if (deficits.empty() || total / deficits.size() < min_quota)
        throw std::invalid_argument("allocation cannot satisfy the minimum quota");
    for (const double deficit : deficits)
        if (!std::isfinite(deficit) || deficit < 0.0)
            throw std::invalid_argument("deficit must be finite and non-negative");
    const double sum = std::accumulate(deficits.begin(), deficits.end(), 0.0);
    const std::size_t rest = total - min_quota * deficits.size();
    std::vector<std::size_t> games(deficits.size(), min_quota);
    std::vector<double> remainders(deficits.size());
    std::size_t assigned = 0;
    for (std::size_t index = 0; index < deficits.size(); ++index) {
        const double weight = sum > 0.0 ? deficits[index] / sum : 1.0 / static_cast<double>(deficits.size());
        const double share = weight * static_cast<double>(rest);
        const auto whole = std::min(static_cast<std::size_t>(share), rest - assigned);
        games[index] += whole;
        assigned += whole;
        remainders[index] = share - static_cast<double>(whole);
    }
    std::vector<std::size_t> order(deficits.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return remainders[a] > remainders[b]; });
    for (std::size_t rank = 0; assigned < rest; ++rank, ++assigned)
        ++games[order[rank % order.size()]];
    return games;
}

/* {
  "責務": "measure_contributions: グループ別の寄与を測る",
  "引数": "games: 生成局の列 / group_of: 参加者 ID からグループ名への対応",
  "戻り値": "グループ名の昇順の寄与",
  "処理": "合法再生しながら手番のグループへ加算し、最後に局面の供給元が1つだけのものを数える",
  "エラー": "対応の無い参加者 ID は std::invalid_argument"
} */
std::vector<GroupContribution> measure_contributions(const std::vector<GeneratedGame>& games,
                                                     const std::map<std::string, std::string>& group_of) {
    std::map<std::string, GroupContribution> groups;
    std::map<std::string, std::set<std::string>> suppliers;
    for (const auto& game : games) {
        const auto black = group_of.find(game.record.black_id);
        const auto white = group_of.find(game.record.white_id);
        if (black == group_of.end() || white == group_of.end())
            throw std::invalid_argument("participant has no contribution group");
        for (const auto& name : std::set<std::string>{black->second, white->second}) {
            auto& group = groups[name];
            ++group.games;
            group.game_cpu_seconds += game.record.cpu_seconds.value_or(0.0);
        }

        auto position = shogi::Position::startpos();
        for (const auto& usi : game.usi_moves) {
            const auto legal = shogi::generate_legal_moves(position);
            const auto found = std::find_if(legal.begin(), legal.end(),
                                            [&](const auto& move) { return shogi::move_to_usi(move) == usi; });
            if (found == legal.end())
                break;
            const auto& name = position.side_to_move() == shogi::Color::Black ? black->second : white->second;
            auto& group = groups[name];
            ++group.moves;
            const std::string sfen = position.to_sfen();
            switch (judge_move(position, *found)) {
            case MoveVerdict::ok:
                suppliers[sfen.substr(0, sfen.rfind(' '))].insert(name);
                break;
            case MoveVerdict::material_blunder:
                ++group.material_blunders;
                break;
            case MoveVerdict::allows_mate:
                ++group.allowed_mates;
                break;
            }
            position = position.after_move(*found);
        }
    }
    for (const auto& [key, names] : suppliers) {
        static_cast<void>(key);
        for (const auto& name : names) {
            ++groups[name].useful_positions;
            if (names.size() == 1)
                ++groups[name].exclusive_useful_positions;
        }
    }
    std::vector<GroupContribution> result;
    for (auto& [name, group] : groups) {
        group.group = name;
        result.push_back(group);
    }
    return result;
}

} // namespace kadoka::datagen
