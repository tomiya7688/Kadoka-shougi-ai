#include "kadoka/league/rating_store.hpp"

#include <cmath>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する]
//   引数: [condition: 成立を期待する条件] [message: 失敗理由]
// }
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_registry: 3参加者を持つRatingテスト用Registryを作る]
//   戻り値: [有効な参加者3名のRegistry]
// }
kadoka::best::ParticipantRegistry make_registry() {
    kadoka::best::ParticipantRegistry registry;
    for (const std::string& family : {"alpha", "beta", "gamma"}) {
        kadoka::best::Participant participant;
        participant.family = family;
        participant.model_id = family + ".model";
        participant.model_version = "1.0.0";
        participant.search_config_hash = kadoka::best::compute_config_hash({{"depth", "8"}});
        participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "usi"}});
        participant.time_control_config_hash = kadoka::best::compute_config_hash({{"byoyomi_ms", "1000"}});
        participant.id = kadoka::best::participant_id(participant);
        registry.register_participant(std::move(participant));
    }
    return registry;
}

} // namespace

// {
//   責務: [main: Glicko結果更新、不確実性、履歴、再生復元、入力拒否を検証する]
//   戻り値: [全検証成功時0]
// }
int main() {
    const auto registry = make_registry();
    const auto first = registry.participants().begin()->second.id;
    const auto second = std::next(registry.participants().begin())->second.id;
    const auto third = std::next(std::next(registry.participants().begin()))->second.id;
    kadoka::league::RatingStore store(registry);

    const auto* initial_first = store.find(first);
    const auto* initial_second = store.find(second);
    expect(initial_first != nullptr && initial_second != nullptr,
           "Registry participants should start in the RatingStore");
    expect(initial_first->rating == 1500.0 && initial_first->uncertainty == 350.0 && initial_first->games == 0,
           "new participants should use documented Glicko defaults");

    store.record_result(first, second, kadoka::league::GameResult::black_win);
    const auto* after_first_win = store.find(first);
    const auto* after_second_loss = store.find(second);
    expect(std::abs(after_first_win->rating - 1662.2120014703455) < 1e-8 &&
               std::abs(after_first_win->uncertainty - 290.23050778223865) < 1e-8,
           "single-game update should match independently calculated Glicko-1 values");
    expect(after_first_win->rating > 1500.0, "winner rating should increase");
    expect(after_second_loss->rating < 1500.0, "loser rating should decrease");
    expect(after_first_win->uncertainty < 350.0 && after_second_loss->uncertainty < 350.0,
           "a rated game should reduce both rating deviations");
    expect(after_first_win->games == 1 && after_second_loss->games == 1, "both game counts should advance");
    expect(store.history().size() == 1 && store.history().front().sequence == 1,
           "each result should append a contiguous history entry");

    store.record_result(second, third, kadoka::league::GameResult::draw);
    expect(store.find(second)->games == 2 && store.find(third)->games == 1,
           "later results should update only the participating players' game counts");
    const std::string serialized = kadoka::league::serialize_rating_store(store);
    const auto restored = kadoka::league::deserialize_rating_store(serialized);
    expect(kadoka::league::serialize_rating_store(restored) == serialized, "rating history replay should be stable");
    expect(restored.history().size() == 2, "rating history should survive serialization");
    expect(restored.find(first)->rating == store.find(first)->rating, "replay should reproduce the current rating");
    expect(restored.find(second)->uncertainty == store.find(second)->uncertainty,
           "replay should reproduce rating uncertainty");

    kadoka::league::RatingStore white_win_store(registry);
    white_win_store.record_result(first, second, kadoka::league::GameResult::white_win);
    expect(std::abs(white_win_store.find(second)->rating - 1662.2120014703455) < 1e-8 &&
               std::abs(white_win_store.find(first)->rating - (3000.0 - 1662.2120014703455)) < 1e-8,
           "white win should increase white rating and decrease black rating");

    kadoka::league::RatingStore draw_store(registry);
    draw_store.record_result(first, second, kadoka::league::GameResult::draw);
    expect(draw_store.find(first)->rating == 1500.0 && draw_store.find(second)->rating == 1500.0,
           "equal initial ratings should remain equal after a draw");

    bool unknown_rejected = false;
    try {
        draw_store.record_result(first, {"sha256:0000000000000000000000000000000000000000000000000000000000000000"},
                                 kadoka::league::GameResult::black_win);
    } catch (const std::invalid_argument&) {
        unknown_rejected = true;
    }
    expect(unknown_rejected, "unknown participants should be rejected");

    bool self_match_rejected = false;
    try {
        draw_store.record_result(first, first, kadoka::league::GameResult::draw);
    } catch (const std::invalid_argument&) {
        self_match_rejected = true;
    }
    expect(self_match_rejected, "self-play rating updates should be rejected");

    bool bad_result_rejected = false;
    try {
        draw_store.record_result(first, second, static_cast<kadoka::league::GameResult>(99));
    } catch (const std::invalid_argument&) {
        bad_result_rejected = true;
    }
    expect(bad_result_rejected, "unknown result values should be rejected");

    std::string corrupted = serialized;
    const std::size_t result_position = corrupted.find("black_win");
    expect(result_position != std::string::npos, "serialized winner result should be present");
    corrupted.replace(result_position, std::string("black_win").size(), "unknown");
    bool corruption_rejected = false;
    try {
        (void)kadoka::league::deserialize_rating_store(corrupted);
    } catch (const std::runtime_error&) {
        corruption_rejected = true;
    }
    expect(corruption_rejected, "unknown persisted results should be rejected");

    bool extra_fields_rejected = false;
    try {
        (void)kadoka::league::deserialize_rating_store(serialized + "G\t1\t2\t3\t4\t5\t6\t7\t8\t9\n");
    } catch (const std::runtime_error&) {
        extra_fields_rejected = true;
    }
    expect(extra_fields_rejected, "excessive fields should be rejected");

    const std::string header = "kadoka.rating_store.v1\n";
    const std::string first_record = "P\t" + first.value + "\n";
    const std::string second_record = "P\t" + second.value + "\n";
    const std::string unknown_id = "sha256:" + std::string(64, '0');
    for (const auto& invalid :
         {header + first_record + first_record,
          header + first_record + second_record + "G\t1\t" + first.value + "\t" + unknown_id +
              "\tdraw\t1500\t350\t1500\t350\n",
          header + first_record + "G\t1\t" + first.value + "\t" + first.value + "\tdraw\t1500\t350\t1500\t350\n"}) {
        bool rejected = false;
        try {
            (void)kadoka::league::deserialize_rating_store(invalid);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        expect(rejected, "invalid stored participants or games should throw runtime_error");
    }

    std::string record_crlf = serialized;
    const std::size_t first_record_end = record_crlf.find('\n', record_crlf.find('\n') + 1);
    record_crlf.insert(first_record_end, 1, '\r');
    expect(kadoka::league::deserialize_rating_store(record_crlf).history().size() == 2,
           "record CRLF should be accepted");
    for (const auto& invalid :
         {serialized.substr(0, serialized.size() - 1), serialized + "\n", std::string("kadoka.rating_store.v1\r\n")}) {
        bool rejected = false;
        try {
            (void)kadoka::league::deserialize_rating_store(invalid);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        expect(rejected, "invalid line endings or empty records should be rejected");
    }

    using kadoka::league::CommitStatus;
    using kadoka::league::GameKey;
    kadoka::league::RatingCommitLedger ledger;
    const GameKey game{"pool.a", "match-00000001"};
    const GameKey other_match{"pool.a", "match-00000002"};
    const GameKey other_pool{"pool.b", "match-00000001"};
    expect(ledger.commit(game, first, second, kadoka::league::GameResult::black_win, "attempt-1") ==
               CommitStatus::accepted,
           "a new game key should be accepted once");
    expect(ledger.commit(game, first, second, kadoka::league::GameResult::black_win, "attempt-2") ==
               CommitStatus::duplicate,
           "a resend of the same result should be a duplicate");
    expect(ledger.commit(game, first, second, kadoka::league::GameResult::draw, "attempt-3") == CommitStatus::conflict,
           "a different result for the same game key should be rejected");
    expect(ledger.commit(game, second, first, kadoka::league::GameResult::black_win, "attempt-4") ==
               CommitStatus::conflict,
           "swapping colors for the same game key should be rejected as a conflict");
    expect(ledger.commit(other_match, first, second, kadoka::league::GameResult::black_win, "attempt-5") ==
               CommitStatus::accepted,
           "a different match id should be a different game");
    expect(ledger.commit(other_pool, first, second, kadoka::league::GameResult::black_win, "attempt-6") ==
               CommitStatus::accepted,
           "a different pool key should be a different game");
    expect(ledger.size() == 3, "rejected and duplicate commits should not add keys");

    const std::string hash_black =
        kadoka::league::compute_result_hash(game, first, second, kadoka::league::GameResult::black_win);
    expect(hash_black ==
               kadoka::league::compute_result_hash(game, first, second, kadoka::league::GameResult::black_win),
           "result hash should be deterministic");
    expect(hash_black != kadoka::league::compute_result_hash(game, first, second, kadoka::league::GameResult::draw),
           "result hash should depend on the result");
    expect(hash_black !=
               kadoka::league::compute_result_hash(other_pool, first, second, kadoka::league::GameResult::black_win),
           "result hash should depend on the pool key");
    expect(hash_black.size() == 71 && hash_black.substr(0, 7) == "sha256:",
           "result hash should use the sha256 identifier form");

    bool empty_key_rejected = false;
    try {
        (void)ledger.commit({"", "match-00000009"}, first, second, kadoka::league::GameResult::draw, "attempt-7");
    } catch (const std::invalid_argument&) {
        empty_key_rejected = true;
    }
    expect(empty_key_rejected && ledger.size() == 3, "an empty pool key should be rejected without changes");

    bool control_key_rejected = false;
    try {
        (void)ledger.commit({"pool.a", "match\t1"}, first, second, kadoka::league::GameResult::draw, "attempt-8");
    } catch (const std::invalid_argument&) {
        control_key_rejected = true;
    }
    expect(control_key_rejected && ledger.size() == 3, "control characters in the match id should be rejected");

    bool bad_attempt_rejected = false;
    try {
        (void)ledger.commit({"pool.a", "match-00000009"}, first, second, kadoka::league::GameResult::draw, "");
    } catch (const std::invalid_argument&) {
        bad_attempt_rejected = true;
    }
    expect(bad_attempt_rejected && ledger.size() == 3, "an empty attempt id should be rejected");

    bool self_commit_rejected = false;
    try {
        (void)ledger.commit({"pool.a", "match-00000009"}, first, first, kadoka::league::GameResult::draw, "attempt-9");
    } catch (const std::invalid_argument&) {
        self_commit_rejected = true;
    }
    expect(self_commit_rejected && ledger.size() == 3, "self-play commits should be rejected");

    kadoka::league::RatingCommitLedger integration_ledger;
    const GameKey resent_game{"pool.a", "match-00000100"};
    kadoka::league::RatingStore committed_store(registry);
    if (integration_ledger.commit(resent_game, first, second, kadoka::league::GameResult::black_win, "attempt-10") ==
        CommitStatus::accepted)
        committed_store.record_result(first, second, kadoka::league::GameResult::black_win);
    if (integration_ledger.commit(resent_game, first, second, kadoka::league::GameResult::black_win, "attempt-11") ==
        CommitStatus::accepted)
        committed_store.record_result(first, second, kadoka::league::GameResult::black_win);
    expect(committed_store.history().size() == 1 && committed_store.find(first)->games == 1,
           "a resent game should update ratings only once when the caller follows the commit status");
}
