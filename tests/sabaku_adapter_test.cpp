#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/sabaku/sabaku_engine.hpp"
#include "kadoka/sabaku/sabaku_participant.hpp"
#include "kadoka/usi.hpp"

#include <cstdint>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::best::Participant;
using kadoka::best::ParticipantRegistry;
using kadoka::sabaku::make_sabaku_participant;
using kadoka::sabaku::register_sabaku_participant;
using kadoka::sabaku::SabakuEngine;
using kadoka::sabaku::SabakuEngineConfig;
using kadoka::sabaku::SabakuParticipantConfig;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::SearchLimits;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件が偽なら runtime_error]
// }
void require(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [expect_throw: 指定の例外型で処理が失敗することを確かめる],
//   処理: [1: 関数を呼ぶ] [2: 例外型が一致すれば成功とする] [3: 例外が出なければ失敗とする],
//   引数: [action: 試す処理] [message: 失敗理由],
//   戻り値: [],
//   副作用: [action を呼ぶ],
//   エラー: [例外が出なければ runtime_error]
// }
template <typename Exception, typename Action> void expect_throw(Action action, const char* message) {
    bool thrown = false;
    try {
        action();
    } catch (const Exception&) {
        thrown = true;
    }
    require(thrown, message);
}

// {
//   責務: [test_selects_best_scored_move: 評価が最も高い合法手を選び、同じ入力では同じ手を返すことを検査する],
//   処理: [1: 7g7f だけを高く評価する] [2: 選んだ手が 7g7f であることを確かめる] [3: 2回目も同じ手であることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_selects_best_scored_move() {
    SabakuEngineConfig config;
    config.seed = 7;
    config.score = [](const Position&, const Move& move) -> std::optional<double> {
        return kadoka::shogi::move_to_usi(move) == "7g7f" ? 100.0 : 0.0;
    };
    SabakuEngine engine(config);
    const Position position = Position::startpos();
    const auto first = engine.search(position, SearchLimits{});
    require(kadoka::shogi::move_to_usi(first.best_move) == "7g7f", "the highest scored move must be chosen");
    require(first.score_cp == 100, "the score must be reported in centipawns");
    require(first.action == kadoka::shogi::EngineAction::Move, "a scored position must return a move");
    const auto second = engine.search(position, SearchLimits{});
    require(kadoka::shogi::move_to_usi(second.best_move) == "7g7f", "the same input must give the same move");
}

// {
//   責務: [test_tie_choice_is_legal: 全手が同点でも合法手の中から選び、履歴つき search が互換アダプタで動くことを検査する],
//   処理: [1: 全手を同点にして合法手の1つが返ることを確かめる] [2: 末尾が一致する履歴の SearchRequest で同じ結果になることを確かめる]
//         [3: history_aware が false であることを確かめる],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_tie_choice_is_legal() {
    SabakuEngineConfig config;
    config.seed = 3;
    config.score = [](const Position&, const Move&) -> std::optional<double> { return 0.0; };
    SabakuEngine engine(config);
    const Position position = Position::startpos();
    const auto legal = kadoka::shogi::generate_legal_moves(position);
    const auto result = engine.search(position, SearchLimits{});
    bool found = false;
    for (const Move& move : legal) {
        if (kadoka::shogi::move_to_usi(move) == kadoka::shogi::move_to_usi(result.best_move))
            found = true;
    }
    require(found, "a tied move must be one of the legal moves");

    const std::vector<Position> history{position};
    const kadoka::shogi::SearchRequest request{position, SearchLimits{}, kadoka::shogi::SearchHistoryView{history}};
    const auto via_request = engine.search(request);
    require(kadoka::shogi::move_to_usi(via_request.best_move) == kadoka::shogi::move_to_usi(result.best_move),
            "the history adapter must return the same move");
    require(!engine.history_aware(), "the stage 2 adapter must not claim history awareness");
}

// {
//   責務: [test_rejects_invalid_inputs: 評価関数が空・非有限・全手が評価なしの場合を拒否することを検査する],
//   処理: [1: 評価関数が空なら構築を拒否する] [2: 非有限の評価は invalid_argument にする] [3: 全手が評価なしなら runtime_error にする],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければ runtime_error]
// }
void test_rejects_invalid_inputs() {
    expect_throw<std::invalid_argument>([] { SabakuEngine engine(SabakuEngineConfig{}); },
                                        "an empty score function must be rejected");

    SabakuEngineConfig nan_config;
    nan_config.score = [](const Position&, const Move&) -> std::optional<double> { return 0.0 / 0.0; };
    expect_throw<std::invalid_argument>(
        [&nan_config] {
            SabakuEngine engine(nan_config);
            static_cast<void>(engine.search(Position::startpos(), SearchLimits{}));
        },
        "a non-finite score must be rejected");

    SabakuEngineConfig unscored;
    unscored.score = [](const Position&, const Move&) -> std::optional<double> { return std::nullopt; };
    SabakuEngine unscored_engine(unscored);
    expect_throw<std::runtime_error>(
        [&unscored_engine] { static_cast<void>(unscored_engine.search(Position::startpos(), SearchLimits{})); },
        "a position without any scored move must be rejected");
}

// {
//   責務: [test_participant_registration: 個体を作って Registry に登録し、同じ設定の再登録は重複として拒否することを検査する],
//   処理: [1: 個体の kind・family・layer と ID の形式を確かめる] [2: 登録して ID で引けることを確かめる] [3: 同じ個体の再登録を拒否する],
//   引数: [],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致なら runtime_error]
// }
void test_participant_registration() {
    SabakuParticipantConfig config;
    config.model_id = "sabaku-stage2";
    config.model_version = "1";
    config.search_config = {{"candidate", "guided"}};
    config.orchestrator_config = {{"mode", "league"}};
    config.time_control_config = {{"node_limit", "1"}};

    const Participant participant = make_sabaku_participant(config);
    require(participant.family == "sabaku", "family must be sabaku");
    require(participant.id.value.rfind("sha256:", 0) == 0, "the participant ID must be a sha256 identifier");

    ParticipantRegistry registry;
    register_sabaku_participant(registry, config);
    require(registry.find(participant.id) != nullptr, "the registered participant must be findable by ID");
    expect_throw<std::invalid_argument>([&registry, &config] { register_sabaku_participant(registry, config); },
                                        "a duplicate participant must be rejected");
}

} // namespace

int main() {
    try {
        test_selects_best_scored_move();
        test_tie_choice_is_legal();
        test_rejects_invalid_inputs();
        test_participant_registration();
    } catch (const std::exception& error) {
        std::cerr << "sabaku adapter test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "sabaku adapter test passed\n";
    return 0;
}
