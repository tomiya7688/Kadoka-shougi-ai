#include "kadoka/json/json_document.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/obake_maru/maru_record.hpp"
#include "kadoka/obake_maru/obake_maru.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/runtime/training_record.hpp"
#include "kadoka/runtime/turn_runner.hpp"

#include <cstdint>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace {

using kadoka::obake_maru::MaruConfig;
using kadoka::obake_maru::MaruEngine;
using kadoka::shogi::Color;
using kadoka::shogi::Position;
using kadoka::shogi::SearchLimits;
using kadoka::shogi::runtime::TurnStatus;

// 先手が歩を持ち駒にした初期局面。まるは二歩などの違法な打ちを提案し得る。
const char kPawnInHandSfen[] = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b P 1";
// Crockford base32 の26文字（canonical ULID の例）。
const char kGameId[] = "01ARZ3NDEKTSV4RRFFQ69G5FAV";

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {"責務": "test_illegal_proposals_are_rejected_and_retried: 違法な提案が IllegalMove で拒否され、局面と手番が変わらず、再試行で合法手に進むことを確かめる", "処理": ["1: 複数の seed で、拒否→report_rejection→再試行を合法手が出るまで繰り返す", "2: 拒否の時は next_position が空であることを確かめる", "3: 受理の時は手番が後手になることを確かめる", "4: 全 seed の拒否の合計が1以上（違法手の提案が実際に起きる）ことを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_illegal_proposals_are_rejected_and_retried() {
    const Position position = Position::from_sfen(kPawnInHandSfen);
    std::size_t total_illegal = 0;
    for (std::uint64_t seed = 0; seed < 20; ++seed) {
        MaruConfig config;
        config.seed = seed;
        config.distraction_enabled = false;
        MaruEngine engine(config);
        bool applied = false;
        for (std::uint32_t attempt = 0; attempt < 200 && !applied; ++attempt) {
            const auto turn = kadoka::shogi::runtime::run_engine_turn(engine, position, SearchLimits{});
            if (turn.status == TurnStatus::IllegalMove) {
                require(!turn.next_position.has_value(), "an illegal proposal must not produce a state");
                require(turn.search_result.has_value(), "the rejected proposal must be reported");
                ++total_illegal;
                engine.report_rejection(position, turn.search_result->best_move);
                continue;
            }
            require(turn.status == TurnStatus::MoveApplied, "a retry must end in a legal move");
            require(turn.next_position.has_value(), "an applied move must produce a state");
            require(turn.next_position->side_to_move() == Color::White, "the turn must pass to white");
            applied = true;
        }
        require(applied, "no legal move was produced within the retry limit");
    }
    require(total_illegal > 0, "the engine must propose at least one illegal move in this fixture");
}

/* {"責務": "test_provenance_round_trip: 受理行動の TrainingRecord と拒否 sidecar の provenance が保存・復元されることを確かめる", "処理": ["1: 受理行動から TrainingRecord を作り、JSON へ直列化して復元する", "2: 版・設定ハッシュ・source・受理行動が一致することを確かめる", "3: 拒否 sidecar の項目を確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_provenance_round_trip() {
    using namespace kadoka::obake_maru;
    const Position position = Position::from_sfen(kPawnInHandSfen);
    MaruConfig config;
    config.seed = 4;
    MaruEngine engine(config);
    const auto turn = kadoka::shogi::runtime::run_engine_turn(engine, position, SearchLimits{});
    require(turn.search_result.has_value(), "a decision must exist");
    const kadoka::shogi::Move proposed = turn.search_result->best_move;

    const auto accepted = kadoka::shogi::runtime::PlayerAction::move_action(proposed);
    const auto record = make_training_record(kGameId, 1, "self_play", config, accepted);
    const std::string json = kadoka::shogi::runtime::serialize_training_record(record);
    const auto restored = kadoka::shogi::runtime::deserialize_training_record(json);
    require(restored.game_id == kGameId, "game id must round trip");
    require(restored.ply == 1, "ply must round trip");
    require(restored.source.participant == "obake_maru", "participant must be obake_maru");
    require(restored.source.layer == "self_play", "layer must round trip");
    require(restored.provenance.model_id == std::string(kAlgorithmVersion), "model id must be the version");
    require(restored.provenance.config_hash == config_hash(config), "config hash must round trip");
    require(restored.observed_action.has_value(), "the accepted action must be kept");

    const auto rejected = make_rejected_action(kGameId, 1, proposed, 0, config);
    require(rejected.proposed.to == proposed.to, "rejected sidecar must keep the proposal");
    require(rejected.retry_index == 0, "retry index must be kept");
    require(rejected.config_hash == config_hash(config), "rejected sidecar must carry the config hash");
}

/* {"責務": "test_rejected_sidecar_serialization: 拒否 sidecar の JSON 直列化・復元と、JSONL への永続化を確かめる", "処理": ["1: 違法手（打ち・成り）を含む拒否記録を直列化して復元し、各欄が一致することを確かめる", "2: 不正な schema・欠けた欄・不正な提案手が拒否されることを確かめる", "3: JSONL に追記し、読み直して順序と内容が保たれることを確かめる", "4: 存在しないファイルは空の列になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "一時ディレクトリに JSONL を作って消す", "エラー": "不一致なら runtime_error"} */
void test_rejected_sidecar_serialization() {
    using namespace kadoka::obake_maru;
    using kadoka::shogi::Move;
    using kadoka::shogi::PieceType;
    using kadoka::shogi::Square;

    MaruConfig config;
    config.seed = 9;
    // 歩の打ち（二歩になり得る）と、成りを含む通常手。どちらも拒否記録として残せること。
    const Move drop{std::nullopt, Square{5, 5}, PieceType::Pawn, false};
    const Move promote{Square{2, 3}, Square{2, 2}, PieceType::None, true};
    const auto first = make_rejected_action(kGameId, 7, drop, 0, config);
    const auto second = make_rejected_action(kGameId, 8, promote, 2, config);

    const std::string json = serialize_rejected_action(first);
    require(json.find('\n') == std::string::npos, "a sidecar line must not contain a newline");
    const auto restored = deserialize_rejected_action(json);
    require(restored.game_id == kGameId, "game id must round trip");
    require(restored.ply == 7, "ply must round trip");
    require(!restored.proposed.from.has_value(), "a drop must stay a drop");
    require(restored.proposed.to == drop.to, "drop destination must round trip");
    require(restored.proposed.drop_piece == PieceType::Pawn, "dropped piece must round trip");
    require(restored.retry_index == 0, "retry index must round trip");
    require(restored.model_id == std::string(kAlgorithmVersion), "model id must round trip");
    require(restored.config_hash == config_hash(config), "config hash must round trip");

    const auto promoted = deserialize_rejected_action(serialize_rejected_action(second));
    require(promoted.proposed.from.has_value() && *promoted.proposed.from == Square{2, 3},
            "the source of a move must round trip");
    require(promoted.proposed.promote, "promotion must round trip");
    require(promoted.retry_index == 2, "retry index must round trip");

    bool rejected_bad_schema = false;
    try {
        deserialize_rejected_action(R"({"schema":"other","version":1})");
    } catch (const std::invalid_argument&) {
        rejected_bad_schema = true;
    }
    require(rejected_bad_schema, "a foreign schema must be rejected");

    bool rejected_missing_field = false;
    try {
        std::string broken = json;
        broken.replace(broken.find("\"ply\""), 5, "\"pli\"");
        deserialize_rejected_action(broken);
    } catch (const std::invalid_argument&) {
        rejected_missing_field = true;
    }
    require(rejected_missing_field, "a missing field must be rejected");

    bool rejected_bad_move = false;
    try {
        std::string broken = json;
        broken.replace(broken.find("P*5e"), 4, "zz");
        deserialize_rejected_action(broken);
    } catch (const std::invalid_argument&) {
        rejected_bad_move = true;
    }
    require(rejected_bad_move, "a malformed proposed move must be rejected");

    const std::filesystem::path path = std::filesystem::temp_directory_path() / "kadoka_obake_maru_sidecar_test.jsonl";
    std::error_code error;
    std::filesystem::remove(path, error);
    require(load_rejected_actions_jsonl(path.string()).empty(), "a missing sidecar file must load as empty");

    const std::vector<MaruRejectedAction> batch{first, second};
    append_rejected_actions_jsonl(path.string(), batch);
    append_rejected_actions_jsonl(path.string(), std::vector<MaruRejectedAction>{first});
    const auto loaded = load_rejected_actions_jsonl(path.string());
    std::filesystem::remove(path, error);

    require(loaded.size() == 3, "the sidecar must keep every appended record");
    require(loaded[0].ply == 7 && loaded[1].ply == 8 && loaded[2].ply == 7, "the order of records must be kept");
    require(loaded[1].proposed.promote, "a loaded promotion must keep its flag");
}

/* {"責務": "AlwaysIllegalEngine: 常に合法でない打ち（玉のある升への歩打ち）を提案するテスト用エンジン", "フィールド": {}, "補足": "まるの全候補が拒否され続ける状況を、Runtime の安全上限で止められるかを見るために使う"} */
class AlwaysIllegalEngine final : public kadoka::shogi::Engine {
  public:
    /* {"責務": "name: テスト用の名前を返す", "処理": ["1: 固定の名前を返す"], "引数": {}, "戻り値": {"name": "名前"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] std::string name() const override {
        return "always-illegal-test";
    }

    /* {"責務": "search: 5i（玉のある升）への歩打ちを返す", "処理": ["1: 合法でない打ちを best_move にする"], "引数": {"position": "局面", "limits": "制限"}, "戻り値": {"result": "探索結果"}, "副作用": "なし", "エラー": "なし"} */
    [[nodiscard]] kadoka::shogi::SearchResult search(const Position&, const SearchLimits&) override {
        kadoka::shogi::SearchResult result{};
        result.best_move =
            kadoka::shogi::Move{std::nullopt, kadoka::shogi::Square{5, 9}, kadoka::shogi::PieceType::Pawn, false};
        return result;
    }
};

/* {"責務": "test_attempt_cap_is_unresolved_not_a_loss: 違法提案が上限回数まで続いた時、Runtime は未終局として止め、違法提案だけでは敗北にしないことを確かめる", "処理": ["1: 常に違法な提案をするエンジンを headless 対局で動かす（試行上限は3）", "2: 終局が Unresolved で、理由が EngineAttemptLimit、停止した手番が先手であることを確かめる", "3: 違法出力数が上限回数であることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_attempt_cap_is_unresolved_not_a_loss() {
    AlwaysIllegalEngine illegal_engine;
    kadoka::shogi::runtime::MatchLimits limits{};
    limits.max_engine_attempts_per_turn = 3;
    AlwaysIllegalEngine white_engine;
    const Position position = Position::from_sfen(kPawnInHandSfen);
    const auto result = kadoka::shogi::runtime::run_headless_match(illegal_engine, white_engine, position, limits);
    require(result.outcome.result == kadoka::shogi::runtime::GameResult::Unresolved,
            "the attempt cap must end the game as unresolved, not as a loss");
    require(result.outcome.reason == kadoka::shogi::runtime::GameEndReason::EngineAttemptLimit,
            "the reason must be the attempt limit");
    require(result.stopped_side.has_value() && *result.stopped_side == Color::Black,
            "the side that kept proposing illegal moves must be reported");
    require(result.black_illegal_outputs == 3, "the illegal outputs must stop at the attempt limit");
}

/* {"責務": "test_thought_trace_sidecar: Thought Trace が1行の正しい JSON になることを確かめる", "処理": ["1: 果物が発火する設定で search し、受理を報告する", "2: 直列化して解析し、schema と候補と思考の名前を確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_thought_trace_sidecar() {
    using namespace kadoka::obake_maru;
    const Position position = Position::from_sfen(kPawnInHandSfen);
    MaruConfig config;
    config.distraction_percent = 100;
    MaruEngine engine(config);
    const auto result = engine.search(position, SearchLimits{});
    engine.report_acceptance(position, result.best_move);
    const std::string json = serialize_thought_trace(kGameId, 1, engine.last_trace(), config);
    require(json.find('\n') == std::string::npos, "a sidecar line must not contain a newline");
    const auto root = kadoka::shogi::json::parse(json, {});
    require(root.find("candidates") != nullptr && root.find("thoughts") != nullptr, "trace fields must exist");
    require(json.find("\"fruit.apple\"") != std::string::npos, "fruit reason code must be recorded");
    require(json.find("\"submission\":\"accepted\"") != std::string::npos, "acceptance must be recorded");
    require(json.find("capture_bonus") != std::string::npos, "feature contributions must be recorded");
}

} // namespace

int main() {
    try {
        test_illegal_proposals_are_rejected_and_retried();
        test_provenance_round_trip();
        test_rejected_sidecar_serialization();
        test_attempt_cap_is_unresolved_not_a_loss();
        test_thought_trace_sidecar();
    } catch (const std::exception& error) {
        std::cerr << "obake_maru runtime test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "obake_maru runtime tests passed\n";
    return 0;
}
