#include "kadoka/position.hpp"
#include "kadoka/yukimura/expert.hpp"
#include "kadoka/yukimura/yukimura.hpp"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::shogi::Position;
using kadoka::yukimura::ChoiceResult;
using kadoka::yukimura::ExpertManifest;
using kadoka::yukimura::Network;
using kadoka::yukimura::TimeProfile;
using kadoka::yukimura::YukiExpert;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [same_move: 2つの指し手が同じ手かを比べる（Move に == が無いため）],
//   処理: [1: 移動元（打つ手は無し）・移動先・打つ駒・成りを比べる],
//   引数: [left: 比べる手] [right: 比べる手],
//   戻り値: [same: 同じ手なら true],
//   副作用: [なし],
//   エラー: [なし]
// }
bool same_move(const kadoka::shogi::Move& left, const kadoka::shogi::Move& right) {
    return left.from == right.from && left.to == right.to && left.drop_piece == right.drop_piece &&
           left.promote == right.promote;
}

// {
//   責務: [test_manifest_copies_official: ExpertManifest が公式 manifest の全フィールドを同じ値で持つことを検証する],
//   処理: [1: yukimura_manifest を複写する] [2: 各フィールドを比べる],
//   エラー: [フィールドが違えば runtime_error]
// }
void test_manifest_copies_official() {
    const auto official = kadoka::yukimura::yukimura_manifest();
    const ExpertManifest expert = kadoka::yukimura::make_expert_manifest(official);
    require(expert.id == official.id, "expert id must copy official id");
    require(expert.display_name == official.display_name, "expert display_name must copy official");
    require(expert.network_version == official.network_version, "expert network_version must copy official");
    require(expert.search == official.search, "expert search must copy official");
    require(expert.learns == official.learns, "expert learns must copy official");
    require(expert.id == kadoka::yukimura::kYukimuraId, "expert id must be yukimura #305");
    require(expert.network_version == kadoka::yukimura::kNetworkVersion, "expert version must match #305");
    require(expert.learns, "yukimura is a learning expert #305");
}

// {
//   責務: [test_manifest_method: YukiExpert::manifest が yukimura_manifest と同じ識別情報を返すことを検証する],
//   処理: [1: 重みから Expert を作る] [2: manifest と公式 manifest を比べる],
//   エラー: [違えば runtime_error]
// }
void test_manifest_method() {
    const Network network = kadoka::yukimura::make_random_network(11);
    const YukiExpert expert(network);
    const ExpertManifest manifest = expert.manifest();
    const auto official = kadoka::yukimura::yukimura_manifest();
    require(manifest.id == official.id, "manifest() id must match official");
    require(manifest.network_version == official.network_version, "manifest() version must match official");
    require(manifest.learns == official.learns, "manifest() learns must match official");
}

// {
//   責務: [test_choose_wraps_choose_move: YukiExpert::choose の結果が choose_move と一致し、合法手を返すことを検証する],
//   処理: [1: 平手と予算 500ms（short の帯）で choose する] [2: 同じ入力で choose_move を呼ぶ] [3: 手・深さ・帯を比べる],
//   補足: [深さが上限まで完了した時だけ、手と評価値を比べる（時間切れで深さが揺れる場合を避ける）],
//   エラー: [違えば runtime_error]
// }
void test_choose_wraps_choose_move() {
    const Network network = kadoka::yukimura::make_random_network(5);
    const Position position = Position::startpos();
    const std::int64_t budget_ms = 500;
    const TimeProfile time = kadoka::yukimura::profile_for_time(budget_ms);

    const YukiExpert expert(network);
    const ChoiceResult actual = expert.choose(position, time, budget_ms);
    const ChoiceResult direct = kadoka::yukimura::choose_move(network, position, budget_ms);

    require(actual.best_move.has_value(), "expert must return a legal move from startpos");
    require(actual.profile == "short", "500 ms must select the short band #305");
    require(actual.depth_reached <= time.max_depth, "depth must not exceed the band limit");
    if (actual.depth_reached == time.max_depth && direct.depth_reached == time.max_depth) {
        require(direct.best_move.has_value(), "choose_move must return a legal move from startpos");
        require(same_move(*actual.best_move, *direct.best_move), "expert move must equal choose_move");
        require(actual.score == direct.score, "expert score must equal choose_move");
    }
}

// {
//   責務: [test_rejects_invalid_budget_and_profile: 予算が 0 以下、または帯が予算と合わない入力を拒否することを検証する],
//   処理: [1: 予算 0 を拒否する] [2: 帯の深さが違うものを拒否する] [3: 帯の上限時間が予算と違うものを拒否する],
//   エラー: [拒否されなければ runtime_error]
// }
void test_rejects_invalid_budget_and_profile() {
    const Network network = kadoka::yukimura::make_random_network(3);
    const Position position = Position::startpos();
    const YukiExpert expert(network);

    bool rejected = false;
    try {
        (void)expert.choose(position, TimeProfile{"short", 0, 2}, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "budget 0 must be rejected #305");

    rejected = false;
    try {
        (void)expert.choose(position, TimeProfile{"short", 1000, 6}, 1000);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "profile with a different max_depth must be rejected #305");

    rejected = false;
    try {
        (void)expert.choose(position, kadoka::yukimura::profile_for_time(2000), 1000);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "profile of another budget must be rejected #305");
}

} // namespace

int main() {
    try {
        test_manifest_copies_official();
        test_manifest_method();
        test_choose_wraps_choose_move();
        test_rejects_invalid_budget_and_profile();
    } catch (const std::exception& error) {
        std::cerr << "yukimura_expert_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "yukimura_expert_test passed\n";
    return 0;
}
