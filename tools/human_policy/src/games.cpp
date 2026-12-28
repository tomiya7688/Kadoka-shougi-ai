#include "kadoka/human_policy/games.hpp"

#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace kadoka::human_policy {
namespace {

/* {
  "責務": { "hash_text": "実装に依存しない FNV-1a 64bit ハッシュを作る" },
  "引数": { "text": "対象", "seed": "初期値へ混ぜる値" },
  "戻り値": { "hash": "64bit値" }
} */
std::uint64_t hash_text(const std::string& text, const std::uint64_t seed) {
    std::uint64_t hash = 14695981039346656037ULL ^ seed;
    for (const char c : text) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ULL;
    }
    // 末尾の数文字だけが違うキーも上位ビットへ散らす。
    hash ^= hash >> 33;
    hash *= 0xff51afd7ed558ccdULL;
    return hash ^ (hash >> 33);
}

/* {
  "責務": { "player_split": "プレイヤーの分割を seed とキーだけで決める" },
  "引数": { "key": "取得元を含むプレイヤーのキー", "spec": "seed と比率" },
  "戻り値": { "split": "分割" }
} */
dataset::SplitName player_split(const std::string& key, const DatasetSpec& spec) {
    const double unit = static_cast<double>(hash_text(key, spec.seed) >> 11) * (1.0 / 9007199254740992.0);
    if (unit < spec.ratios.training)
        return dataset::SplitName::training;
    if (unit < spec.ratios.training + spec.ratios.validation)
        return dataset::SplitName::validation;
    return dataset::SplitName::test;
}

/* {
  "責務": { "legal_replay": "平手初期局面から全ての指し手が合法かを確かめる" },
  "引数": { "moves": "USI の指し手" },
  "戻り値": { "legal": "全て合法なら true" }
} */
bool legal_replay(const std::vector<std::string>& moves) {
    auto position = shogi::Position::startpos();
    for (const auto& text : moves) {
        const auto move = shogi::move_from_usi(position, text);
        if (!move)
            return false;
        position = position.after_move(*move);
    }
    return true;
}

/* {
  "責務": { "system_ratings": "1つの尺度の有限な Rating を昇順で集める" },
  "引数": { "games": "抽出済みの棋譜", "system": "尺度名" },
  "戻り値": { "ratings": "昇順の観測" }
} */
std::vector<double> system_ratings(const FilteredGames& games, const std::string& system) {
    std::vector<double> ratings;
    for (const auto& game : games.games()) {
        if (game.strength_system != system)
            continue;
        for (const double rating : {game.strength_sente, game.strength_gote}) {
            if (std::isfinite(rating))
                ratings.push_back(rating);
        }
    }
    std::sort(ratings.begin(), ratings.end());
    return ratings;
}

} // namespace

FilteredGames filter_human_games(std::span<const HumanGame> games, const std::set<std::string>& allowed_sources) {
    static const std::set<std::string> kNeverHuman{"selfplay", "self_play", "engine", "floodgate"};
    FilteredGames result;
    std::set<std::pair<std::string, std::string>> seen;
    for (const auto& game : games) {
        const auto reject = [&result](const RejectReason reason) { ++result.rejected_[reason]; };
        if (!allowed_sources.contains(game.source) || kNeverHuman.contains(game.source))
            reject(RejectReason::source_not_allowed);
        else if (!game.human_verified)
            reject(RejectReason::not_human);
        else if (game.game_id_hash.empty() || game.sente_player_hash.empty() || game.gote_player_hash.empty())
            reject(RejectReason::missing_identity);
        else if (seen.contains({game.source, game.game_id_hash}))
            reject(RejectReason::duplicate);
        else if (game.moves.empty())
            reject(RejectReason::no_moves);
        else if (!legal_replay(game.moves))
            reject(RejectReason::illegal_move);
        else {
            seen.emplace(game.source, game.game_id_hash);
            result.games_.push_back(game);
        }
    }
    return result;
}

std::map<std::string, RatingDistribution> summarize_ratings(const FilteredGames& games) {
    std::map<std::string, RatingDistribution> result;
    std::set<std::string> systems;
    for (const auto& game : games.games()) {
        if (!game.strength_system.empty())
            systems.insert(game.strength_system);
    }
    for (const auto& system : systems) {
        const auto ratings = system_ratings(games, system);
        if (ratings.empty())
            continue;
        const std::size_t n = ratings.size();
        result[system] = {n, ratings.front(), ratings[n / 4], ratings[n / 2], ratings[n * 3 / 4], ratings.back()};
    }
    return result;
}

std::optional<BoundaryProposal> propose_boundaries(const FilteredGames& games, const std::string& strength_system,
                                                   const std::size_t min_per_level) {
    if (min_per_level == 0)
        throw std::invalid_argument("min_per_level must be at least 1");
    const auto ratings = system_ratings(games, strength_system);
    if (ratings.size() < kLevelCount)
        return std::nullopt;
    BoundaryProposal proposal;
    for (std::size_t k = 1; k < kLevelCount; ++k) {
        const double boundary = ratings[ratings.size() * k / kLevelCount];
        // 同じ値が集中して帯が作れない分布では、案を出さない。
        if (!proposal.boundaries.empty() && !(proposal.boundaries.back() < boundary))
            return std::nullopt;
        proposal.boundaries.push_back(boundary);
    }
    for (const double rating : ratings)
        ++proposal.counts[*assign_strength_level(rating, proposal.boundaries)];
    for (const std::size_t count : proposal.counts) {
        if (count < min_per_level)
            return std::nullopt;
    }
    return proposal;
}

DatasetBuild build_level_datasets(const FilteredGames& games, const DatasetSpec& spec) {
    const auto& r = spec.ratios;
    if (spec.strength_system.empty())
        throw std::invalid_argument("strength_system must not be empty");
    if (!(r.training >= 0.0 && r.validation >= 0.0 && r.test >= 0.0) ||
        !(std::abs(r.training + r.validation + r.test - 1.0) <= kProbabilitySumTolerance))
        throw std::invalid_argument("split ratios must be non-negative and sum to 1");
    // 境界の不正は棋譜が0件でも拒否する。
    static_cast<void>(assign_strength_level(0.0, spec.boundaries));

    DatasetBuild build;
    std::vector<PlayerSplitEntry> players;
    for (const auto& game : games.games()) {
        if (game.strength_system != spec.strength_system) {
            ++build.other_system_games;
            continue;
        }
        const std::string sente = game.source + "/" + game.sente_player_hash;
        const std::string gote = game.source + "/" + game.gote_player_hash;
        const auto split = player_split(sente, spec);
        if (player_split(gote, spec) != split) {
            ++build.cross_split_games;
            continue;
        }
        players.push_back({sente, split});
        players.push_back({gote, split});
        auto position = shogi::Position::startpos();
        for (std::size_t ply = 0; ply < game.moves.size(); ++ply) {
            const auto level = assign_mover_level(position.side_to_move() == shogi::Color::Black, game.strength_sente,
                                                  game.strength_gote, spec.boundaries);
            if (level)
                build.levels[*level].samples_.push_back(
                    {game.game_id_hash, ply, position.to_sfen(), game.moves[ply], split});
            else
                ++build.unrated_moves;
            position = position.after_move(*shogi::move_from_usi(position, game.moves[ply]));
        }
    }
    validate_player_isolation(players);

    for (std::size_t level = 0; level < kLevelCount; ++level) {
        auto& data = build.levels[level];
        data.level_ = level;
        data.strength_system_ = spec.strength_system;
        std::uint64_t hash = hash_text(spec.strength_system + "/" + std::to_string(level), spec.seed);
        for (const double boundary : spec.boundaries)
            hash = hash_text(std::to_string(boundary), hash);
        for (const auto& sample : data.samples_)
            hash = hash_text(sample.game_id_hash + "|" + sample.position_sfen + "|" + sample.move_usi + "|" +
                                 std::to_string(static_cast<int>(sample.split)),
                             hash);
        char text[17];
        std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(hash));
        data.version_ = text;
    }
    return build;
}

} // namespace kadoka::human_policy
