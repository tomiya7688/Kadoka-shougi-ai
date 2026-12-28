#include "kadoka/human_policy/human_policy.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace kadoka::human_policy;
using kadoka::shogi::Position;

namespace {

// 合成棋譜の区切り。実データの境界ではない試験専用の値。
const BandConfig kBands{"synthetic", "synthetic_rating", {1000, 1500, 2000}};
const SplitConfig kAllTraining{1, 100, 0};

/*
{
  "責務": {"require": "条件が偽なら試験を失敗させる"},
  "引数": {"condition": "条件", "message": "失敗時の表示"}
}
*/
void require(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "failed: " << message << '\n';
        std::exit(1);
    }
}

/*
{
  "責務": {"make_game": "合成棋譜を作る"},
  "引数": {"id": "対局ID", "black": "先手の棋力", "white": "後手の棋力", "first": "初手"},
  "戻り値": {"game": "2手の棋譜"}
}
*/
HumanGame make_game(const std::string& id, int black, int white, const std::string& first) {
    HumanGame game;
    game.source = kBands.source;
    game.strength_system = kBands.strength_system;
    game.game_id_hash = id;
    game.sente = {"black-" + id, black};
    game.gote = {"white-" + id, white};
    game.moves = {first, "3c3d"};
    game.human_verified = true;
    return game;
}

/*
{
  "責務": {"probability_of": "分布から指定手の確率を取り出す"},
  "引数": {"distribution": "分布", "move": "USI着手"},
  "戻り値": {"probability": "確率。無ければ -1"}
}
*/
double probability_of(const PolicyDistribution& distribution, const std::string& move) {
    for (const auto& entry : distribution.moves) {
        if (entry.move_usi == move) {
            return entry.probability;
        }
    }
    return -1.0;
}

/*
{
  "責務": {"test_bands": "区切り値の帯分けと、着手者本人の棋力で帯が決まることを確かめる"}
}
*/
void test_bands() {
    require(level_of(999, kBands) == Level::Lv1, "999 is Lv1");
    require(level_of(1000, kBands) == Level::Lv2, "1000 is Lv2");
    require(level_of(1999, kBands) == Level::Lv3, "1999 is Lv3");
    require(level_of(2000, kBands) == Level::Lv4, "2000 is Lv4");

    HumanPolicyBuilder builder(kBands, kAllTraining);
    require(builder.add_game(make_game("g1", 500, 2500, "7g7f")) == AddStatus::Added, "added");
    require(builder.sample_count(Level::Lv1, Split::Training) == 1, "black move goes to Lv1");
    require(builder.sample_count(Level::Lv4, Split::Training) == 1, "white move goes to Lv4");
    require(builder.sample_count(Level::Lv2, Split::Training) == 0, "Lv2 untouched");
    const auto& lv1 = builder.counts(Level::Lv1, Split::Training);
    require(lv1.size() == 1 && lv1.begin()->first == position_key(Position::startpos()), "start position key");

    auto unrated = make_game("g2", 500, 500, "7g7f");
    unrated.gote.rating.reset();
    require(builder.add_game(unrated) == AddStatus::Added, "one unrated side accepted");
    require(builder.sample_count(Level::Lv1, Split::Training) == 2, "only rated side counted");
}

/*
{
  "責務": {"test_policy": "帯ごとに分布が分かれ、合法手全体で和が1になることを確かめる"}
}
*/
void test_policy() {
    HumanPolicyBuilder builder(kBands, kAllTraining);
    for (int i = 0; i < 3; ++i) {
        builder.add_game(make_game("low" + std::to_string(i), 500, 500, "7g7f"));
    }
    builder.add_game(make_game("low3", 500, 500, "2g2f"));
    builder.add_game(make_game("high", 2500, 2500, "2g2f"));

    const auto low = builder.make_policy(Level::Lv1, 0.0).distribution(Position::startpos());
    require(low.observed && low.moves.size() == 30, "30 legal moves at start");
    require(std::abs(probability_of(low, "7g7f") - 0.75) < 1e-12, "Lv1 7g7f ratio");
    require(std::abs(probability_of(low, "2g2f") - 0.25) < 1e-12, "Lv1 2g2f ratio");

    const auto high = builder.make_policy(Level::Lv4, 1.0).distribution(Position::startpos());
    require(std::abs(probability_of(high, "2g2f") - 2.0 / 31.0) < 1e-12, "Lv4 smoothing");
    require(std::abs(probability_of(high, "7g7f") - 1.0 / 31.0) < 1e-12, "Lv4 has no Lv1 counts");
    double sum = 0.0;
    for (const auto& move : high.moves) {
        sum += move.probability;
    }
    require(std::abs(sum - 1.0) < 1e-12, "sum is 1");

    const auto unseen = builder.make_policy(Level::Lv2, 0.0).distribution(Position::startpos());
    require(!unseen.observed && std::abs(probability_of(unseen, "7g7f") - 1.0 / 30.0) < 1e-12, "unseen uniform");
}

/*
{
  "責務": {"test_filter": "人間棋譜以外と壊れた棋譜を拒否し、集計を変えないことを確かめる"}
}
*/
void test_filter() {
    HumanPolicyBuilder builder(kBands, kAllTraining);
    const auto base = make_game("g1", 500, 500, "7g7f");

    auto game = base;
    game.human_verified = false;
    require(builder.add_game(game) == AddStatus::NotHumanVerified, "not human");
    game = base;
    game.source = "floodgate";
    require(builder.add_game(game) == AddStatus::SourceMismatch, "other source");
    game = base;
    game.strength_system = "other";
    require(builder.add_game(game) == AddStatus::StrengthSystemMismatch, "other system");
    game = base;
    game.sente.player_key.clear();
    require(builder.add_game(game) == AddStatus::MissingIdentifier, "no player key");
    game = base;
    game.moves.clear();
    require(builder.add_game(game) == AddStatus::NoMoves, "no moves");
    game = base;
    game.sente.rating.reset();
    game.gote.rating.reset();
    require(builder.add_game(game) == AddStatus::NoStrength, "no strength");
    game = base;
    game.moves = {"7g7f", "7g7f"};
    require(builder.add_game(game) == AddStatus::IllegalMove, "illegal move");
    require(builder.sample_count(Level::Lv1, Split::Training) == 0, "rejected games are not counted");

    require(builder.add_game(base) == AddStatus::Added, "added");
    require(builder.add_game(base) == AddStatus::DuplicateGame, "duplicate");
    require(builder.sample_count(Level::Lv1, Split::Training) == 2, "duplicate not counted");

    for (const auto& bands :
         {BandConfig{"floodgate", "r", {1, 2, 3}}, BandConfig{"s", "r", {1, 1, 3}}, BandConfig{"", "r", {1, 2, 3}}}) {
        bool thrown = false;
        try {
            HumanPolicyBuilder invalid(bands, kAllTraining);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        require(thrown, "invalid bands rejected");
    }
}

/*
{
  "責務": {"test_split": "対局者も対局も区分をまたがないことを確かめる"}
}
*/
void test_split() {
    const SplitConfig split{7, 60, 20};
    std::string by_split[kSplitCount];
    for (int i = 0; by_split[0].empty() || by_split[1].empty() || by_split[2].empty(); ++i) {
        const std::string key = "p" + std::to_string(i);
        by_split[static_cast<std::size_t>(split_of_player(key, split))] = key;
        require(i < 1000, "every split is reachable");
    }

    // 学習側の対局者とテスト側の対局者の局は、テスト側の手だけをテストへ数える。
    HumanPolicyBuilder builder(kBands, split);
    auto game = make_game("mixed", 500, 500, "7g7f");
    game.sente.player_key = by_split[0];
    game.gote.player_key = by_split[2];
    require(builder.add_game(game) == AddStatus::Added, "added");
    require(builder.sample_count(Level::Lv1, Split::Training) == 0, "no training move from a test game");
    require(builder.sample_count(Level::Lv1, Split::Test) == 1, "test player's move only");
    require(builder.counts(Level::Lv1, Split::Test).begin()->first != position_key(Position::startpos()),
            "white move position");
}

} // namespace

/*
{
  "責務": {"main": "全試験を実行する"},
  "戻り値": {"code": "成功なら0"}
}
*/
int main() {
    test_bands();
    test_policy();
    test_filter();
    test_split();
    std::cout << "human_policy tests passed\n";
    return 0;
}
