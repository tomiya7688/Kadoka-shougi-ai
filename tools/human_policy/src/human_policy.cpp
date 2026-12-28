#include "kadoka/human_policy/human_policy.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::human_policy {
namespace {

// 人間以外の手が入る取得元。区切り設定の取得元名として受け付けない。
constexpr std::array<std::string_view, 3> kNonHumanSources{"self_play", "engine", "floodgate"};

/*
{
  "責務": {"Ply": "再生した1手の局面キー・着手・手番を保持する"},
  "フィールド": {"key": "着手前の局面キー", "move_usi": "USI着手", "mover": "手番"}
}
*/
struct Ply {
    std::string key;
    std::string move_usi;
    kadoka::shogi::Color mover;
};

} // namespace

/*
{
  "責務": {"level_of": "棋力値を帯へ割り当てる"},
  "引数": {"rating": "棋力値", "bands": "帯の設定"},
  "戻り値": {"level": "棋力帯"}
}
*/
Level level_of(std::int32_t rating, const BandConfig& bands) {
    std::size_t index = 0;
    while (index < bands.boundaries.size() && rating >= bands.boundaries[index]) {
        ++index;
    }
    return static_cast<Level>(index);
}

/*
{
  "責務": {"split_of_player": "対局者を区分へ再現可能に割り当てる"},
  "処理": ["seedの8バイトと対局者キーをFNV-1aで畳み込み、上位を混ぜて100で割る"],
  "引数": {"player_key": "ハッシュ化した対局者キー", "split": "分割の設定"},
  "戻り値": {"split": "区分"}
}
*/
Split split_of_player(std::string_view player_key, const SplitConfig& split) {
    std::uint64_t hash = 14695981039346656037ULL;
    constexpr std::uint64_t prime = 1099511628211ULL;
    for (unsigned shift = 0; shift < 64; shift += 8) {
        hash = (hash ^ ((split.seed >> shift) & 0xFFU)) * prime;
    }
    for (const char ch : player_key) {
        hash = (hash ^ static_cast<unsigned char>(ch)) * prime;
    }
    // 下位ビットの偏りを避けるため、最後に上位ビットを混ぜる。
    hash ^= hash >> 32U;
    const auto bucket = static_cast<std::uint32_t>(hash % 100U);
    if (bucket < split.training_percent) {
        return Split::Training;
    }
    if (bucket < split.training_percent + split.validation_percent) {
        return Split::Validation;
    }
    return Split::Test;
}

/*
{
  "責務": {"position_key": "手数を除いたSFENを返す"},
  "引数": {"position": "局面"},
  "戻り値": {"key": "局面キー"}
}
*/
std::string position_key(const kadoka::shogi::Position& position) {
    const std::string sfen = position.to_sfen();
    return sfen.substr(0, sfen.rfind(' '));
}

/*
{
  "責務": {"BandPolicy": "回数と平滑化の値を保持する"},
  "引数": {"level": "棋力帯", "bands": "帯の設定", "counts": "着手回数", "alpha": "平滑化の擬似回数"},
  "エラー": {"std::invalid_argument": "alphaが負または非有限の場合"}
}
*/
BandPolicy::BandPolicy(Level level, BandConfig bands, MoveCounts counts, double alpha)
    : level_(level), bands_(std::move(bands)), counts_(std::move(counts)), alpha_(alpha) {
    if (!std::isfinite(alpha_) || alpha_ < 0.0) {
        throw std::invalid_argument("alpha must be finite and non-negative");
    }
}

/*
{
  "責務": {"distribution": "局面の全合法手に確率を割り当てる"},
  "引数": {"position": "局面"},
  "戻り値": {"distribution": "合法手上の分布"}
}
*/
PolicyDistribution BandPolicy::distribution(const kadoka::shogi::Position& position) const {
    PolicyDistribution result;
    for (const auto& move : kadoka::shogi::generate_legal_moves(position)) {
        result.moves.push_back(MoveProbability{kadoka::shogi::move_to_usi(move), 0.0, 0});
    }
    std::sort(result.moves.begin(), result.moves.end(),
              [](const MoveProbability& lhs, const MoveProbability& rhs) { return lhs.move_usi < rhs.move_usi; });
    if (result.moves.empty()) {
        return result;
    }

    std::uint64_t total = 0;
    const auto found = counts_.find(position_key(position));
    if (found != counts_.end()) {
        for (auto& move : result.moves) {
            const auto count = found->second.find(move.move_usi);
            if (count != found->second.end()) {
                move.count = count->second;
                total += move.count;
            }
        }
    }
    result.observed = total > 0;

    const auto size = static_cast<double>(result.moves.size());
    const double denominator = static_cast<double>(total) + alpha_ * size;
    for (auto& move : result.moves) {
        move.probability = result.observed ? (static_cast<double>(move.count) + alpha_) / denominator : 1.0 / size;
    }
    return result;
}

/*
{
  "責務": {"HumanPolicyBuilder": "設定を検査して空の集計器を作る"},
  "引数": {"bands": "帯の設定", "split": "分割の設定"},
  "エラー": {"std::invalid_argument": "設定が不正な場合"}
}
*/
HumanPolicyBuilder::HumanPolicyBuilder(BandConfig bands, SplitConfig split) : bands_(std::move(bands)), split_(split) {
    if (bands_.source.empty() || bands_.strength_system.empty()) {
        throw std::invalid_argument("source and strength_system are required");
    }
    if (std::find(kNonHumanSources.begin(), kNonHumanSources.end(), bands_.source) != kNonHumanSources.end()) {
        throw std::invalid_argument("non-human source is not allowed");
    }
    if (std::adjacent_find(bands_.boundaries.begin(), bands_.boundaries.end(),
                           [](std::int32_t lhs, std::int32_t rhs) { return lhs >= rhs; }) != bands_.boundaries.end()) {
        throw std::invalid_argument("band boundaries must be strictly ascending");
    }
    if (split_.training_percent > 100 || split_.validation_percent > 100 - split_.training_percent) {
        throw std::invalid_argument("split percentages exceed 100");
    }
}

/*
{
  "責務": {"add_game": "人間棋譜1局を検査し、採用する手を帯と区分へ数える"},
  "処理": ["全手を検査してから数えるため、拒否時は集計を変えない"],
  "引数": {"game": "人間棋譜"},
  "戻り値": {"status": "採用または拒否理由"}
}
*/
AddStatus HumanPolicyBuilder::add_game(const HumanGame& game) {
    if (!game.human_verified) {
        return AddStatus::NotHumanVerified;
    }
    if (game.source != bands_.source) {
        return AddStatus::SourceMismatch;
    }
    if (game.strength_system != bands_.strength_system) {
        return AddStatus::StrengthSystemMismatch;
    }
    if (game.game_id_hash.empty() || game.sente.player_key.empty() || game.gote.player_key.empty()) {
        return AddStatus::MissingIdentifier;
    }
    if (seen_games_.contains(game.game_id_hash)) {
        return AddStatus::DuplicateGame;
    }
    if (game.moves.empty()) {
        return AddStatus::NoMoves;
    }
    if (!game.sente.rating && !game.gote.rating) {
        return AddStatus::NoStrength;
    }

    std::vector<Ply> plies;
    plies.reserve(game.moves.size());
    auto position = kadoka::shogi::Position::startpos();
    for (const auto& text : game.moves) {
        const auto move = kadoka::shogi::move_from_usi(position, text);
        if (!move) {
            return AddStatus::IllegalMove;
        }
        plies.push_back(Ply{position_key(position), text, position.side_to_move()});
        position = position.after_move(*move);
    }

    const Split sente_split = split_of_player(game.sente.player_key, split_);
    const Split gote_split = split_of_player(game.gote.player_key, split_);
    const Split game_split = std::max(sente_split, gote_split);
    for (const auto& ply : plies) {
        const bool black = ply.mover == kadoka::shogi::Color::Black;
        const HumanSide& side = black ? game.sente : game.gote;
        if (!side.rating || (black ? sente_split : gote_split) != game_split) {
            continue;
        }
        const auto level = static_cast<std::size_t>(level_of(*side.rating, bands_));
        const auto split = static_cast<std::size_t>(game_split);
        ++counts_[level][split][ply.key][ply.move_usi];
        ++samples_[level][split];
    }
    seen_games_.insert(game.game_id_hash);
    return AddStatus::Added;
}

/*
{
  "責務": {"counts": "帯と区分の着手回数を返す"},
  "引数": {"level": "棋力帯", "split": "区分"},
  "戻り値": {"counts": "着手回数"}
}
*/
const MoveCounts& HumanPolicyBuilder::counts(Level level, Split split) const {
    return counts_.at(static_cast<std::size_t>(level)).at(static_cast<std::size_t>(split));
}

/*
{
  "責務": {"sample_count": "帯と区分の着手数を返す"},
  "引数": {"level": "棋力帯", "split": "区分"},
  "戻り値": {"count": "着手数"}
}
*/
std::uint64_t HumanPolicyBuilder::sample_count(Level level, Split split) const {
    return samples_.at(static_cast<std::size_t>(level)).at(static_cast<std::size_t>(split));
}

/*
{
  "責務": {"make_policy": "指定した帯の学習区分だけからPolicyを作る"},
  "引数": {"level": "棋力帯", "alpha": "平滑化の擬似回数"},
  "戻り値": {"policy": "帯のPolicy"}
}
*/
BandPolicy HumanPolicyBuilder::make_policy(Level level, double alpha) const {
    return BandPolicy(level, bands_, counts(level, Split::Training), alpha);
}

} // namespace kadoka::human_policy
