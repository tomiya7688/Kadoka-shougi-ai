#include "kadoka/league/league_roles.hpp"

#include <cmath>
#include <functional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

/* {
  "責務": {"expect": "失敗した契約検証を理由と共にテスト失敗へ変換する"},
  "引数": {"condition": "成立を期待する条件", "message": "失敗理由"}
} */
void expect(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"expect_throws": "指定した例外が送出されることを検証する"},
  "引数": {"action": "実行する処理", "message": "送出されなかった時の失敗理由"}
} */
template <typename Exception> void expect_throws(const std::function<void()>& action, const char* message) {
    try {
        action();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": {"make_registry": "役割テスト用に4個体を登録したRegistryを作る"},
  "戻り値": "有効な参加者4名のRegistry"
} */
kadoka::best::ParticipantRegistry make_registry() {
    kadoka::best::ParticipantRegistry registry;
    for (const std::string& family : {"alpha", "beta", "gamma", "delta"}) {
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

/* {
  "責務": {"ids_of": "Registry内の個体IDを安定順で取り出す"},
  "引数": {"registry": "対象のRegistry"},
  "戻り値": "ID順の個体ID一覧"
} */
std::vector<kadoka::best::ParticipantId> ids_of(const kadoka::best::ParticipantRegistry& registry) {
    std::vector<kadoka::best::ParticipantId> ids;
    for (const auto& [key, participant] : registry.participants()) {
        (void)key;
        ids.push_back(participant.id);
    }
    return ids;
}

/* {
  "責務": {"test_role_names": "役割名の往復変換と未知名の拒否を検証する"}
} */
void test_role_names() {
    using kadoka::league::LeagueRole;
    for (const LeagueRole role : {LeagueRole::main, LeagueRole::main_exploiter, LeagueRole::league_exploiter,
                                  LeagueRole::historical, LeagueRole::specialist_exploiter}) {
        expect(kadoka::league::parse_league_role(kadoka::league::league_role_name(role)) == role,
               "role name must round-trip");
    }
    expect_throws<std::invalid_argument>([] { (void)kadoka::league::parse_league_role("unknown"); },
                                         "unknown role name must be rejected");
}

/* {
  "責務": {"test_role_table": "登録済み個体だけに役割を割り当て、Mainの重複を拒否することを検証する"}
} */
void test_role_table() {
    using kadoka::league::LeagueRole;
    using kadoka::league::LeagueRoleTable;
    const kadoka::best::ParticipantRegistry registry = make_registry();
    const std::vector<kadoka::best::ParticipantId> ids = ids_of(registry);

    LeagueRoleTable table;
    expect(!table.main().has_value(), "new table must not have a main");
    table.assign(registry, ids[0], LeagueRole::main);
    expect(table.main().has_value() && *table.main() == ids[0], "main must be the assigned participant");
    expect_throws<std::invalid_argument>([&] { table.assign(registry, ids[1], LeagueRole::main); },
                                         "a second main must be rejected");
    table.assign(registry, ids[0], LeagueRole::main);
    expect(table.roles().size() == 1, "reassigning the same participant must not add a row");

    table.assign(registry, ids[0], LeagueRole::historical);
    table.assign(registry, ids[1], LeagueRole::main);
    expect(table.main().has_value() && *table.main() == ids[1], "main can move after the old main is demoted");

    kadoka::best::ParticipantId unknown = ids[0];
    unknown.value = "sha256:" + std::string(64, 'f');
    expect_throws<std::invalid_argument>([&] { table.assign(registry, unknown, LeagueRole::league_exploiter); },
                                         "unregistered ID must be rejected");
}

/* {
  "責務": {"test_main_promotion": "昇格で旧Mainがhistoricalへ降格し、未登録の候補では表が変わらないことを検証する"}
} */
void test_main_promotion() {
    using kadoka::league::LeagueRole;
    using kadoka::league::LeagueRoleTable;
    const kadoka::best::ParticipantRegistry registry = make_registry();
    const std::vector<kadoka::best::ParticipantId> ids = ids_of(registry);

    LeagueRoleTable table;
    table.assign(registry, ids[0], LeagueRole::main);
    table.assign(registry, ids[1], LeagueRole::main_exploiter);

    kadoka::league::promote_main(table, registry, ids[1]);
    expect(table.main().has_value() && *table.main() == ids[1], "promoted candidate must become main");
    expect(table.role_of(ids[0]) == LeagueRole::historical, "old main must be demoted to historical");

    kadoka::league::promote_main(table, registry, ids[1]);
    expect(table.main().has_value() && *table.main() == ids[1], "promoting the current main must be a no-op");

    kadoka::best::ParticipantId unknown = ids[0];
    unknown.value = "sha256:" + std::string(64, 'e');
    const LeagueRoleTable before = table;
    expect_throws<std::invalid_argument>([&] { kadoka::league::promote_main(table, registry, unknown); },
                                         "unregistered candidate must be rejected");
    expect(table.roles() == before.roles(), "a rejected promotion must leave the table unchanged");
}

/* {
  "責務": {"test_specialist_kinds": "局面種別の名前の往復変換と未知名の拒否を検証する"}
} */
void test_specialist_kinds() {
    using kadoka::league::SpecialistKind;
    for (const SpecialistKind kind :
         {SpecialistKind::opening, SpecialistKind::endgame, SpecialistKind::defense, SpecialistKind::aggression}) {
        expect(kadoka::league::parse_specialist_kind(kadoka::league::specialist_kind_name(kind)) == kind,
               "specialist kind name must round-trip");
    }
    expect_throws<std::invalid_argument>([] { (void)kadoka::league::parse_specialist_kind("tactics"); },
                                         "unknown specialist kind must be rejected");
}

/* {
  "責務": {"test_matchup_matrix": "成績の加算、視点の反転、事前分布による勝率推定を検証する"}
} */
void test_matchup_matrix() {
    using kadoka::league::GameResult;
    using kadoka::league::MatchupMatrix;
    const kadoka::best::ParticipantRegistry registry = make_registry();
    const std::vector<kadoka::best::ParticipantId> ids = ids_of(registry);

    MatchupMatrix matrix;
    expect(std::abs(matrix.win_probability(ids[0], ids[1]) - 0.5) < 1e-12, "unseen pair must be 0.5");

    matrix.record_result(ids[0], ids[1], GameResult::white_win);
    matrix.record_result(ids[1], ids[0], GameResult::black_win);
    matrix.record_result(ids[0], ids[1], GameResult::draw);
    const kadoka::league::MatchupRecord from_zero = matrix.record(ids[0], ids[1]);
    const kadoka::league::MatchupRecord from_one = matrix.record(ids[1], ids[0]);
    expect(from_zero.wins == 0 && from_zero.losses == 2 && from_zero.draws == 1, "record must count from focal view");
    expect(from_one.wins == 2 && from_one.losses == 0 && from_one.draws == 1, "record must mirror for opponent");
    expect(matrix.entries().size() == 1, "one pair must use one canonical entry");
    expect(std::abs(matrix.win_probability(ids[0], ids[1]) - (0.5 + 1.0) / 5.0) < 1e-12,
           "win probability must use draws as half wins and a 1-1 prior");

    expect_throws<std::invalid_argument>([&] { matrix.record_result(ids[0], ids[0], GameResult::draw); },
                                         "self match must be rejected");
}

/* {
  "責務": {"test_candidates_by_role": "役割ごとに対局相手候補が仕様どおりになることを検証する"}
} */
void test_candidates_by_role() {
    using kadoka::league::LeagueRole;
    using kadoka::league::LeagueRoleTable;
    const kadoka::best::ParticipantRegistry registry = make_registry();
    const std::vector<kadoka::best::ParticipantId> ids = ids_of(registry);

    LeagueRoleTable table;
    table.assign(registry, ids[0], LeagueRole::main);
    table.assign(registry, ids[1], LeagueRole::main_exploiter);
    table.assign(registry, ids[2], LeagueRole::league_exploiter);
    table.assign(registry, ids[3], LeagueRole::historical);

    expect(kadoka::league::candidate_opponents(table, ids[0]).size() == 3, "main must face every other member");
    const auto exploiter = kadoka::league::candidate_opponents(table, ids[1]);
    expect(exploiter.size() == 1 && exploiter[0] == ids[0], "main exploiter must target only main");
    expect(kadoka::league::candidate_opponents(table, ids[2]).size() == 3, "league exploiter must face the pool");
    expect(kadoka::league::candidate_opponents(table, ids[3]).empty(), "historical must not play");

    LeagueRoleTable without_main;
    without_main.assign(registry, ids[1], LeagueRole::main_exploiter);
    expect(kadoka::league::candidate_opponents(without_main, ids[1]).empty(), "exploiter without main must be empty");

    expect_throws<std::invalid_argument>(
        [&] {
            (void)kadoka::league::candidate_opponents(table,
                                                      kadoka::best::ParticipantId{"sha256:" + std::string(64, 'a')});
        },
        "focal without role must be rejected");
}

/* {
  "責務": {"test_pfsp_order": "負け越す相手が先頭になり、同重みはID順になることを検証する"}
} */
void test_pfsp_order() {
    using kadoka::league::LeagueRole;
    using kadoka::league::LeagueRoleTable;
    const kadoka::best::ParticipantRegistry registry = make_registry();
    const std::vector<kadoka::best::ParticipantId> ids = ids_of(registry);

    LeagueRoleTable table;
    table.assign(registry, ids[0], LeagueRole::main);
    table.assign(registry, ids[1], LeagueRole::league_exploiter);
    table.assign(registry, ids[2], LeagueRole::league_exploiter);
    table.assign(registry, ids[3], LeagueRole::historical);

    kadoka::league::MatchupMatrix matrix;
    using kadoka::league::GameResult;
    for (int game = 0; game < 4; ++game)
        matrix.record_result(ids[0], ids[2], GameResult::white_win);
    matrix.record_result(ids[0], ids[1], GameResult::black_win);

    const auto ranked = kadoka::league::plan_opponents(table, matrix, ids[0]);
    expect(ranked.size() == 3, "plan must contain every candidate");
    expect(ranked[0].opponent == ids[2], "the opponent that beats main most must be first");
    expect(ranked[0].win_probability < ranked[1].win_probability, "priority must follow win probability");
    expect(std::abs(ranked[0].weight - kadoka::league::pfsp_weight(ranked[0].win_probability)) < 1e-12,
           "weight must follow PFSP formula");

    kadoka::league::MatchupMatrix empty;
    const auto tied = kadoka::league::rank_opponents(empty, ids[1], {ids[0], ids[2]});
    expect(tied.size() == 2 && tied[0].weight == tied[1].weight, "unseen candidates must tie");
    expect(tied[0].opponent.value < tied[1].opponent.value, "ties must be ordered by ID");

    expect_throws<std::invalid_argument>([&] { (void)kadoka::league::rank_opponents(empty, ids[1], {ids[0], ids[0]}); },
                                         "duplicate candidates must be rejected");
    expect_throws<std::invalid_argument>([&] { (void)kadoka::league::rank_opponents(empty, ids[1], {ids[1]}); },
                                         "focal as its own opponent must be rejected");
}

/* {
  "責務": {"test_serialization": "役割表と成績表を保存して復元し、不正な文書を拒否することを検証する"}
} */
void test_serialization() {
    using kadoka::league::LeagueRole;
    using kadoka::league::LeagueRoleTable;
    const kadoka::best::ParticipantRegistry registry = make_registry();
    const std::vector<kadoka::best::ParticipantId> ids = ids_of(registry);

    LeagueRoleTable table;
    table.assign(registry, ids[0], LeagueRole::main);
    table.assign(registry, ids[2], LeagueRole::specialist_exploiter);
    const std::string roles_text = kadoka::league::serialize_league_roles(table);
    const LeagueRoleTable restored = kadoka::league::deserialize_league_roles(registry, roles_text);
    expect(kadoka::league::serialize_league_roles(restored) == roles_text, "role table must round-trip");

    expect_throws<std::runtime_error>(
        [&] { (void)kadoka::league::deserialize_league_roles(registry, "kadoka.league_roles.v0\n"); },
        "unknown role header must be rejected");
    expect_throws<std::invalid_argument>(
        [&] {
            (void)kadoka::league::deserialize_league_roles(registry, roles_text + "R\tsha256:" + std::string(64, 'e') +
                                                                         "\tleague_exploiter\n");
        },
        "unregistered role target must be rejected");
    expect_throws<std::runtime_error>(
        [&] { (void)kadoka::league::deserialize_league_roles(registry, roles_text.substr(0, roles_text.size() - 1)); },
        "document without final LF must be rejected");

    using kadoka::league::GameResult;
    using kadoka::league::MatchupMatrix;
    MatchupMatrix matrix;
    matrix.record_result(ids[0], ids[1], GameResult::black_win);
    matrix.record_result(ids[3], ids[2], GameResult::draw);
    matrix.record_result(ids[2], ids[3], GameResult::white_win);
    const std::string matrix_text = kadoka::league::serialize_matchup_matrix(matrix);
    const MatchupMatrix restored_matrix = kadoka::league::deserialize_matchup_matrix(matrix_text);
    expect(kadoka::league::serialize_matchup_matrix(restored_matrix) == matrix_text, "matrix must round-trip");
    expect(restored_matrix.record(ids[2], ids[3]).draws == 1, "restored draws must be kept");

    expect_throws<std::runtime_error>(
        [&] { (void)kadoka::league::deserialize_matchup_matrix("kadoka.matchup_matrix.v1\nM\tx\n"); },
        "short matrix record must be rejected");
    const std::string reversed = "kadoka.matchup_matrix.v1\nM\t" + ids[1].value + "\t" + ids[0].value + "\t0\t0\t1\n";
    expect_throws<std::invalid_argument>([&] { (void)kadoka::league::deserialize_matchup_matrix(reversed); },
                                         "non-canonical pair order must be rejected");
    const std::string empty_games =
        "kadoka.matchup_matrix.v1\nM\t" + ids[0].value + "\t" + ids[1].value + "\t0\t0\t0\n";
    expect_throws<std::invalid_argument>([&] { (void)kadoka::league::deserialize_matchup_matrix(empty_games); },
                                         "record without games must be rejected");
}

/* {
  "責務": {"test_history_matrix": "RatingStoreの対局履歴から成績表を再構成できることを検証する"}
} */
void test_history_matrix() {
    using kadoka::league::GameResult;
    const kadoka::best::ParticipantRegistry registry = make_registry();
    const std::vector<kadoka::best::ParticipantId> ids = ids_of(registry);

    kadoka::league::RatingStore store(registry);
    store.record_result(ids[0], ids[1], GameResult::black_win);
    store.record_result(ids[1], ids[0], GameResult::black_win);
    const kadoka::league::MatchupMatrix matrix = kadoka::league::matchup_matrix_from_history(store);
    const kadoka::league::MatchupRecord record = matrix.record(ids[0], ids[1]);
    expect(record.wins == 1 && record.losses == 1 && record.draws == 0, "history must update the matrix");
}

} /* namespace */

int main() {
    test_role_names();
    test_role_table();
    test_main_promotion();
    test_specialist_kinds();
    test_matchup_matrix();
    test_candidates_by_role();
    test_pfsp_order();
    test_serialization();
    test_history_matrix();
    return 0;
}
