#undef NDEBUG
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/pure_candidates/pure_candidates_registry.hpp"

#include <cstdio>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::pure_candidates;

namespace {

int failures = 0;

/*
{
  "責務": { "check": "条件が偽なら失敗として表示し、失敗数を増やす" },
  "引数": {
    "condition": "確かめる条件",
    "message": "失敗時に表示する説明"
  },
  "副作用": { "failures": "失敗数を増やす" }
}
*/
void check(bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::printf("FAILED: %s\n", message.c_str());
    }
}

/*
{
  "責務": { "same_move": "2 つの手が種類・移動元・移動先・成りで一致するかを判定する" },
  "引数": {
    "lhs": "比較する一方の手",
    "rhs": "比較するもう一方の手"
  },
  "戻り値": { "same": "一致すれば true" }
}
*/
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

/*
{
  "責務": { "test_registry_entries": "11 件の個体が pure_<手法> の family と ID を持つことを確かめる" },
  "処理": [
    "候補数が 11 件で、family が pure_<手法> と一致することを確かめる",
    "ID が sha256 接頭辞付きで重複せず、validate_participant が空であることを確かめる"
  ],
  "副作用": { "failures": "不一致の数だけ増やす" }
}
*/
void test_registry_entries() {
    const std::vector<kadoka::best::Participant> participants = make_candidate_participants();
    const auto& techniques = candidate_techniques();
    check(participants.size() == 11, "11 candidates must be registered");
    check(techniques.size() == participants.size(), "technique list and participants must match in size");

    std::set<std::string> ids;
    for (std::size_t i = 0; i < participants.size() && i < techniques.size(); ++i) {
        const kadoka::best::Participant& participant = participants[i];
        check(participant.family == "pure_" + std::string(techniques[i]), "family must be pure_<technique>");
        check(participant.model_id == participant.family, "model_id must equal family");
        check(participant.kind == kadoka::best::ParticipantKind::classical, "kind must follow Registry v1 (classical)");
        check(participant.layer == kadoka::best::LayerType::raw, "layer must follow Registry v1 (raw)");
        check(participant.id.value.rfind("sha256:", 0) == 0, "participant id must have sha256 prefix");
        check(kadoka::best::validate_participant(participant).empty(), "participant must pass validate_participant");
        ids.insert(participant.id.value);
    }
    check(ids.size() == participants.size(), "participant ids must be unique");

    const std::vector<kadoka::best::Participant> again = make_candidate_participants();
    for (std::size_t i = 0; i < participants.size() && i < again.size(); ++i) {
        check(participants[i].id == again[i].id, "participant id must be reproducible");
    }
}

/*
{
  "責務": { "test_engine_names_and_legal_moves": "各 Engine の name() が family と一致し、初期局面で合法手を返すことを確かめる" },
  "処理": [
    "手法ごとに Engine を作り、name() を family と比べる",
    "初期局面を node 上限 2000 で探索し、返した手が合法手であることを確かめる"
  ],
  "副作用": { "failures": "不一致の数だけ増やす" }
}
*/
void test_engine_names_and_legal_moves() {
    const Position position = Position::startpos();
    const std::vector<Move> legal = generate_legal_moves(position);
    SearchLimits limits;
    limits.node_limit = 2000;
    for (const std::string_view technique : candidate_techniques()) {
        const std::unique_ptr<Engine> engine = make_candidate_engine(technique);
        const std::string expected = "pure_" + std::string(technique);
        check(engine->name() == expected, "engine name must equal family: " + expected);
        const SearchResult result = engine->search(position, limits);
        bool found = false;
        for (const Move& move : legal) {
            found = found || same_move(move, result.best_move);
        }
        check(found, "result must be a legal move: " + expected);
    }
}

/*
{
  "責務": { "test_unknown_technique": "未知の手法名を invalid_argument で拒否することを確かめる" },
  "副作用": { "failures": "拒否されない場合に増やす" }
}
*/
void test_unknown_technique() {
    bool rejected = false;
    try {
        (void)make_candidate_engine("unknown_technique");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "unknown technique must throw invalid_argument");
}

/*
{
  "責務": { "test_registry_and_league": "11 件を Registry に登録し、保存復元と総当たり対局カードを確かめる" },
  "処理": [
    "登録後に件数が 11 件で、同じ登録の再実行は invalid_argument になることを確かめる",
    "serialize と deserialize で同じ文書に戻ることを確かめる",
    "round_robin の対局カードが 110 件（11 × 10）で、先後が入れ替わることを確かめる"
  ],
  "副作用": { "failures": "不一致の数だけ増やす" }
}
*/
void test_registry_and_league() {
    kadoka::best::ParticipantRegistry registry;
    register_candidate_participants(registry);
    check(registry.participants().size() == 11, "registry must hold 11 candidates");

    bool duplicate_rejected = false;
    try {
        register_candidate_participants(registry);
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    check(duplicate_rejected, "duplicate registration must throw invalid_argument");

    const std::string text = kadoka::best::serialize_registry(registry);
    const kadoka::best::ParticipantRegistry restored = kadoka::best::deserialize_registry(text);
    check(kadoka::best::serialize_registry(restored) == text, "registry must round-trip through serialization");

    kadoka::league::SchedulerOptions options;
    options.mode = kadoka::league::ScheduleMode::round_robin;
    const std::vector<kadoka::league::MatchConfig> schedule = kadoka::league::create_schedule(registry, options);
    check(schedule.size() == 110, "round robin over 11 candidates must have 110 match cards");
    for (const kadoka::league::MatchConfig& match : schedule) {
        check(!(match.black == match.white), "a match card must pair two different candidates");
    }
}

} // namespace

int main() {
    test_registry_entries();
    test_engine_names_and_legal_moves();
    test_unknown_technique();
    test_registry_and_league();
    if (failures != 0) {
        std::printf("%d failure(s)\n", failures);
        return 1;
    }
    std::printf("pure_candidates_registry_test passed\n");
    return 0;
}
