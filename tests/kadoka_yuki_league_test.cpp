#include "kadoka/best/yuki_participant.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/league/usi_import.hpp"

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

namespace best = kadoka::best;
namespace league = kadoka::league;

// {
//   責務: [check: 条件が偽なら失敗内容を出して終了する],
//   引数: [condition: 条件] [message: 失敗内容],
//   戻り値: [なし],
//   処理: [1: 偽なら標準エラーへ書いて失敗で終了する]
// }
void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "failed: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

// {
//   責務: [rejects: 操作が invalid_argument を投げるかを返す],
//   引数: [operation: 実行する操作],
//   戻り値: [投げれば true],
//   処理: [1: 操作を実行し例外を捕まえる]
// }
template <typename Operation> bool rejects(Operation operation) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// {
//   責務: [entry_json: 合成値の pool_registry エントリを作る],
//   引数: [digit: 重み hash に使う1文字],
//   戻り値: [JSON の文字列],
//   処理: [1: 重み・設定 hash・model_version を同じ規則で並べる]
// }
std::string entry_json(char digit) {
    const std::string hex(64, digit);
    const std::string config = "\"sha256:" + std::string(64, '1') + "\"";
    return "{\"weight_sha256\":\"sha256:" + hex + "\",\"model_version\":\"sha256-" + hex +
           "\",\"search_config_hash\":" + config + ",\"orchestrator_config_hash\":" + config +
           ",\"time_control_config_hash\":" + config + "}";
}

} // namespace

// {
//   責務: [main: 登録簿の読込み、League の計画・rating の保存復元、USI 対局結果の反映を検証する（#517）],
//   引数: [なし],
//   戻り値: [成功なら 0],
//   処理: [1: 登録簿を読み個体を登録する 2: 対局計画を作る 3: 結果を反映して保存・復元する 4: 不正な入力の拒否を確かめる]
// }
int main() {
    const std::string document = "{\"schema_version\":1,\"entries\":[" + entry_json('a') + "," + entry_json('b') + "]}";
    const auto pool = best::parse_yuki_pool_registry(document);
    check(pool.size() == 2, "two entries are read");
    check(rejects([] { (void)best::parse_yuki_pool_registry("{\"schema_version\":2,\"entries\":[]}"); }),
          "unknown schema is rejected");
    check(rejects([] {
              (void)best::parse_yuki_pool_registry("{\"schema_version\":1,\"entries\":[" + entry_json('a') + "," +
                                                   entry_json('a') + "]}");
          }),
          "duplicated version is rejected");

    best::ParticipantRegistry registry;
    const auto candidate = best::register_yuki_participant(registry, pool[1]);
    const auto adopted = best::register_yuki_participant(registry, pool[0]);
    check(league::create_schedule(registry, {}).size() == 2, "both colors are scheduled");

    const auto games = league::parse_usi_games("{\"game\":0,\"a_is_black\":true,\"result\":\"a_win\"}\n"
                                               "{\"game\":1,\"a_is_black\":false,\"result\":\"a_win\"}\n");
    check(games[0].result == league::GameResult::black_win && games[1].result == league::GameResult::white_win,
          "results are converted to black view");
    const auto first = league::apply_usi_games(nullptr, registry, candidate, adopted, games);
    check(first.find(candidate)->games == 2 && first.find(candidate)->rating > first.find(adopted)->rating,
          "rating is recorded for the winner");

    const auto saved = league::serialize_rating_store(first);
    const auto restored = league::deserialize_rating_store(saved);
    check(league::serialize_rating_store(restored) == saved, "rating store is restored byte-exact");
    const auto participants = best::serialize_registry(registry);
    check(best::serialize_registry(best::deserialize_registry(participants)) == participants,
          "participants are restored byte-exact");
    const auto second = league::apply_usi_games(&restored, registry, candidate, adopted, games);
    check(second.history().size() == 4, "history is kept across imports");

    check(rejects([] { (void)league::parse_usi_games(""); }), "empty games are rejected");
    check(rejects([] { (void)league::parse_usi_games("{\"game\":0,\"a_is_black\":true,\"result\":\"x\"}\n"); }),
          "unknown result is rejected");
    check(rejects([&] { (void)league::apply_usi_games(nullptr, registry, candidate, candidate, games); }),
          "self match is rejected");
    return 0;
}
