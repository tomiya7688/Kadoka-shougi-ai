#include "kadoka/best/participant_registry.hpp"
#include "kadoka/random_family/random_family.hpp"
#include "kadoka/random_family/random_family_registry.hpp"

#include <cstddef>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::best::ParticipantRegistry;
using kadoka::random_family::Family;
using kadoka::random_family::RandomFamilyConfig;

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "config_for: 方式ごとの既定設定を作る（探索は深さ1で速くする）", "処理": ["1: 方式を入れ、child_depth を1にする"], "引数": {"family": "方式"}, "戻り値": {"config": "設定"}, "副作用": "なし", "エラー": "なし"} */
RandomFamilyConfig config_for(Family family) {
    RandomFamilyConfig config;
    config.family = family;
    config.child_depth = 1;
    return config;
}

/* {"責務": "register_all: R0〜R12 の既定設定を全て Registry へ登録する", "処理": ["1: 方式ごとに登録する"], "引数": {"registry": "登録先"}, "戻り値": {"ids": "登録した個体IDの列（方式の順）"}, "副作用": "registry に個体が追加される", "エラー": "重複や不正な設定があれば invalid_argument"} */
std::vector<std::string> register_all(ParticipantRegistry& registry) {
    std::vector<std::string> ids;
    for (const Family family : kadoka::random_family::registrable_families())
        ids.push_back(kadoka::random_family::register_random_family_participant(registry, config_for(family)).id.value);
    return ids;
}

/* {"責務": "test_all_families_registered: R0〜R12 の13方式が全て登録でき、IDが一意で方式名と対応することを検査する", "処理": ["1: 13方式を登録し、件数を確認する", "2: ID と方式の機械名の重複が無いか確認する", "3: 各個体の family・kind・layer を検査する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "検査が失敗すると runtime_error"} */
void test_all_families_registered() {
    ParticipantRegistry registry;
    const std::vector<std::string> ids = register_all(registry);
    require(ids.size() == 13, "R0 to R12 must register 13 participants");
    require(registry.participants().size() == 13, "registry must hold 13 unique participants");

    const std::set<std::string> unique_ids(ids.begin(), ids.end());
    require(unique_ids.size() == 13, "participant IDs must be unique");

    std::set<std::string> families;
    for (const Family family : kadoka::random_family::registrable_families()) {
        const auto participant = kadoka::random_family::make_random_family_participant(config_for(family));
        families.insert(participant.family);
        require(participant.family == std::string(kadoka::random_family::family_name(family)),
                "family must equal the Pure family name");
        require(participant.model_id == participant.family, "model_id must equal the family name");
        require(participant.kind == kadoka::best::ParticipantKind::classical, "kind must be classical");
        require(participant.layer == kadoka::best::LayerType::raw, "layer must be raw");
    }
    require(families.size() == 13, "family names must be unique per method");
}

/* {"責務": "test_id_reproducibility: 同じ設定は同じIDになり、対局ごとの識別子は個体IDに入らず、パラメータを変えると別IDになることを検査する", "処理": ["1: 同じ設定を2回作ってIDを比べる", "2: participant_id と game_id だけを変えてIDが同じか比べる", "3: global_seed と epsilon を変えてIDが変わるか比べる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "検査が失敗すると runtime_error"} */
void test_id_reproducibility() {
    const RandomFamilyConfig base = config_for(Family::EpsilonGreedy);
    const auto first = kadoka::random_family::make_random_family_participant(base);
    const auto second = kadoka::random_family::make_random_family_participant(base);
    require(first.id == second.id, "same config must give the same ID");
    require(first.search_config_hash == second.search_config_hash, "same config must give the same config hash");

    RandomFamilyConfig per_game = base;
    per_game.participant_id = 7;
    per_game.game_id = 11;
    require(kadoka::random_family::make_random_family_participant(per_game).id == first.id,
            "participant_id and game_id must not change the ID");

    RandomFamilyConfig other_seed = base;
    other_seed.global_seed = 99;
    require(kadoka::random_family::make_random_family_participant(other_seed).id != first.id,
            "global_seed must change the ID");

    RandomFamilyConfig other_epsilon = base;
    other_epsilon.epsilon = 0.25;
    require(kadoka::random_family::make_random_family_participant(other_epsilon).id != first.id,
            "epsilon must change the ID");
}

/* {"責務": "test_registry_text_reproducibility: 同じ登録順の Registry は同じ保存形式になり、復元するとIDが一致することを検査する", "処理": ["1: 2つの Registry に同じ13方式を登録し、保存形式を比べる", "2: 保存形式を復元し、全IDが見つかり保存形式が一致するか確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "検査が失敗すると runtime_error"} */
void test_registry_text_reproducibility() {
    ParticipantRegistry first;
    ParticipantRegistry second;
    const std::vector<std::string> ids = register_all(first);
    register_all(second);
    const std::string text = kadoka::best::serialize_registry(first);
    require(text == kadoka::best::serialize_registry(second), "same registration must give the same text");

    const ParticipantRegistry restored = kadoka::best::deserialize_registry(text);
    require(kadoka::best::serialize_registry(restored) == text, "restored registry must serialize identically");
    for (const std::string& id : ids)
        require(restored.find(kadoka::best::ParticipantId{id}) != nullptr, "every registered ID must be found");
}

/* {"責務": "test_duplicate_and_invalid_rejected: 同じ設定の二重登録と範囲外の設定を拒否することを検査する", "処理": ["1: 同じ設定を2回登録し、2回目が invalid_argument になるか確認する", "2: epsilon を範囲外にし、登録が invalid_argument になるか確認する"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "検査が失敗すると runtime_error"} */
void test_duplicate_and_invalid_rejected() {
    ParticipantRegistry registry;
    const RandomFamilyConfig config = config_for(Family::Softmax);
    kadoka::random_family::register_random_family_participant(registry, config);
    bool duplicate_rejected = false;
    try {
        kadoka::random_family::register_random_family_participant(registry, config);
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    require(duplicate_rejected, "duplicate registration must be rejected");
    require(registry.participants().size() == 1, "rejected duplicate must not change the registry");

    RandomFamilyConfig bad = config_for(Family::EpsilonGreedy);
    bad.epsilon = 2.0;
    bool invalid_rejected = false;
    try {
        kadoka::random_family::register_random_family_participant(registry, bad);
    } catch (const std::invalid_argument&) {
        invalid_rejected = true;
    }
    require(invalid_rejected, "out-of-range config must be rejected");
}

} /* namespace */

/* {"責務": "main: Random Family の Registry 登録の検査を実行し、失敗があれば終了コードを1にする", "処理": ["1: 各検査を順に実行する", "2: 失敗を標準エラーに出す"], "引数": {}, "戻り値": {"exit_code": "0なら全て通過"}, "副作用": "標準出力・標準エラーへ結果を書く", "エラー": "検査が失敗すると1"} */
int main() {
    try {
        test_all_families_registered();
        test_id_reproducibility();
        test_registry_text_reproducibility();
        test_duplicate_and_invalid_rejected();
    } catch (const std::exception& error) {
        std::cerr << "random_family_registry_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "random_family_registry_test passed\n";
    return 0;
}
