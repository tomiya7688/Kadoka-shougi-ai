// 迷宮の入口（#326）の試験。安全条件・勝勢条件・選択・記憶・予測器の学習・時間区分の上限を確かめる。
#include "kadoka/maze/maze_entrance.hpp"
#include "kadoka/movegen.hpp"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <optional>
#include <vector>

namespace {

int failures = 0;

// 条件が偽なら失敗数を増やし、式を表示する
#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            ++failures;                                                                                                \
            std::fprintf(stderr, "CHECK failed: %s (line %d)\n", #cond, __LINE__);                                     \
        }                                                                                                              \
    } while (false)

// 黒の飛車（5h）が白の飛車（5e）を取れる局面。取る手が最善になる
constexpr const char* kCaptureSfen = "4k4/9/9/9/4r4/9/9/4R4/4K4 b - 1";

/*
{
  "責務": {
    "test_start_position_selects_legal_move": "平手で合法手を選び、計測値が記録されることを確かめる"
  },
  "処理": [
    "startpos で choose_maze_move を呼び、手が合法手の一つであることを確かめる",
    "legal_moves が 30 であることを確かめる"
  ],
  "引数": {},
  "戻り値": [
    "なし（失敗数を増やす）"
  ],
  "副作用": [
    "失敗数を更新する"
  ],
  "エラー": [
    "なし"
  ]
}
*/
void test_start_position_selects_legal_move() {
    const kadoka::shogi::Position start = kadoka::shogi::Position::startpos();
    const kadoka::maze::MazeResult result =
        kadoka::maze::choose_maze_move(start, kadoka::maze::config_for_time_control(kadoka::maze::TimeControl::Long));
    CHECK(result.move.has_value());
    CHECK(result.telemetry.legal_moves == 30);
    CHECK(result.telemetry.candidates_examined == 30);
    CHECK(result.telemetry.replies_examined > 0);
    CHECK(result.stop_reason.empty());
    if (result.move.has_value()) {
        bool found = false;
        for (const kadoka::shogi::Move& move : kadoka::shogi::generate_legal_moves(start)) {
            found = found || (move.to == result.move->to && move.from == result.move->from &&
                              move.is_drop() == result.move->is_drop() && move.promote == result.move->promote);
        }
        CHECK(found);
    }
}

/*
{
  "責務": {
    "test_takes_hanging_rook": "取れる飛車を取る手を選ぶことを確かめる"
  },
  "処理": [
    "kCaptureSfen で choose_maze_move を呼び、選んだ手の移動先が 5e（file 5, rank 5）であることを確かめる",
    "勝勢でない局面なので Winning Envelope が適用されないことを確かめる"
  ],
  "引数": {},
  "戻り値": [
    "なし（失敗数を増やす）"
  ],
  "副作用": [
    "失敗数を更新する"
  ],
  "エラー": [
    "なし"
  ]
}
*/
void test_takes_hanging_rook() {
    const kadoka::shogi::Position position = kadoka::shogi::Position::from_sfen(kCaptureSfen);
    const kadoka::maze::MazeResult result = kadoka::maze::choose_maze_move(position, kadoka::maze::MazeConfig{});
    CHECK(result.move.has_value());
    if (result.move.has_value()) {
        CHECK(!result.move->is_drop());
        CHECK(result.move->to.file == 5 && result.move->to.rank == 5);
    }
    CHECK(!result.winning_envelope_applied);
    CHECK(!result.survival_fallback);
}

/*
{
  "責務": {
    "test_same_position_is_deterministic": "同じ局面と設定で同じ手が選ばれることを確かめる"
  },
  "処理": [
    "startpos で2回選び、手の移動先と評価が一致することを確かめる"
  ],
  "引数": {},
  "戻り値": [
    "なし（失敗数を増やす）"
  ],
  "副作用": [
    "失敗数を更新する"
  ],
  "エラー": [
    "なし"
  ]
}
*/
void test_same_position_is_deterministic() {
    const kadoka::shogi::Position start = kadoka::shogi::Position::startpos();
    const kadoka::maze::MazeConfig config = kadoka::maze::config_for_time_control(kadoka::maze::TimeControl::Fast);
    const kadoka::maze::MazeResult first = kadoka::maze::choose_maze_move(start, config);
    const kadoka::maze::MazeResult second = kadoka::maze::choose_maze_move(start, config);
    CHECK(first.move.has_value() && second.move.has_value());
    if (first.move.has_value() && second.move.has_value()) {
        CHECK(first.move->from == second.move->from && first.move->to == second.move->to);
    }
    CHECK(first.chosen.asymmetric == second.chosen.asymmetric);
}

/*
{
  "責務": {
    "test_memory_returns_cached_result": "MazeMemory に保存した同一局面の結果が cache_hit 付きで返ることを確かめる"
  },
  "処理": [
    "memory を付けて2回選び、2回目の cache_hit が true で手が一致することを確かめる"
  ],
  "引数": {},
  "戻り値": [
    "なし（失敗数を増やす）"
  ],
  "副作用": [
    "失敗数を更新する"
  ],
  "エラー": [
    "なし"
  ]
}
*/
void test_memory_returns_cached_result() {
    const kadoka::shogi::Position position = kadoka::shogi::Position::from_sfen(kCaptureSfen);
    kadoka::maze::MazeMemory memory{};
    const kadoka::maze::MazeResult first =
        kadoka::maze::choose_maze_move(position, kadoka::maze::MazeConfig{}, &memory);
    const kadoka::maze::MazeResult second =
        kadoka::maze::choose_maze_move(position, kadoka::maze::MazeConfig{}, &memory);
    CHECK(!first.telemetry.cache_hit);
    CHECK(second.telemetry.cache_hit);
    CHECK(first.move.has_value() && second.move.has_value());
    CHECK(memory.entries.size() == 1);
}

/*
{
  "責務": {
    "test_candidate_budget_limits_examination": "時間区分の候補上限が検討数に効くことを確かめる"
  },
  "処理": [
    "UltraFast の設定で平手を選び、検討した候補手が 8 手以下で合法手数は 30 のままであることを確かめる",
    "時間区分ごとの上限が 8・16・32・0 であることを確かめる"
  ],
  "引数": {},
  "戻り値": [
    "なし（失敗数を増やす）"
  ],
  "副作用": [
    "失敗数を更新する"
  ],
  "エラー": [
    "なし"
  ]
}
*/
void test_candidate_budget_limits_examination() {
    const kadoka::shogi::Position start = kadoka::shogi::Position::startpos();
    const kadoka::maze::MazeConfig config = kadoka::maze::config_for_time_control(kadoka::maze::TimeControl::UltraFast);
    const kadoka::maze::MazeResult result = kadoka::maze::choose_maze_move(start, config);
    CHECK(result.telemetry.legal_moves == 30);
    CHECK(result.telemetry.candidates_examined == 8);
    CHECK(config.max_candidates == 8);
    CHECK(kadoka::maze::config_for_time_control(kadoka::maze::TimeControl::Fast).max_candidates == 16);
    CHECK(kadoka::maze::config_for_time_control(kadoka::maze::TimeControl::Normal).max_candidates == 32);
    CHECK(kadoka::maze::config_for_time_control(kadoka::maze::TimeControl::Long).max_candidates == 0);
}

/*
{
  "責務": {
    "test_invalid_config_is_rejected": "無効な設定では手を返さず、理由を記録することを確かめる"
  },
  "処理": [
    "tolerance を負にした設定で validate と choose を呼び、stop_reason が invalid_config であることを確かめる"
  ],
  "引数": {},
  "戻り値": [
    "なし（失敗数を増やす）"
  ],
  "副作用": [
    "失敗数を更新する"
  ],
  "エラー": [
    "なし"
  ]
}
*/
void test_invalid_config_is_rejected() {
    kadoka::maze::MazeConfig config{};
    config.tolerance = -1.0;
    CHECK(!kadoka::maze::validate_maze_config(config));
    const kadoka::maze::MazeResult result = kadoka::maze::choose_maze_move(kadoka::shogi::Position::startpos(), config);
    CHECK(!result.move.has_value());
    CHECK(result.stop_reason == "invalid_config");
}

/*
{
  "責務": {
    "test_fit_predictor_recovers_linear_target": "既知の線形関係から学習で重みが戻ることを確かめる"
  },
  "処理": [
    "目標値 = 2 * f0 - 1 * f1 の記録を作り、ridge 0 で fit_predictor を呼ぶ",
    "重みが (2, -1, 0, 0) に近いことを確かめる",
    "記録が空なら初期値の重みを返すことを確かめる"
  ],
  "引数": {},
  "戻り値": [
    "なし（失敗数を増やす）"
  ],
  "副作用": [
    "失敗数を更新する"
  ],
  "エラー": [
    "なし"
  ]
}
*/
void test_fit_predictor_recovers_linear_target() {
    std::vector<kadoka::maze::TrainingRecord> records;
    for (int i = 0; i < 12; ++i) {
        kadoka::maze::TrainingRecord record{};
        record.features = {static_cast<double>(i % 5), static_cast<double>((i * 7) % 11),
                           static_cast<double>((i * 3) % 4), static_cast<double>((i * 5) % 6) + 0.5};
        record.target = 2.0 * record.features[0] - record.features[1];
        records.push_back(record);
    }
    const kadoka::maze::ComplexityPredictor fitted = kadoka::maze::fit_predictor(records, 0.0);
    CHECK(std::fabs(fitted.weights[0] - 2.0) < 1e-6);
    CHECK(std::fabs(fitted.weights[1] + 1.0) < 1e-6);
    CHECK(std::fabs(fitted.weights[2]) < 1e-6);
    CHECK(std::fabs(fitted.weights[3]) < 1e-6);

    const kadoka::maze::ComplexityPredictor empty = kadoka::maze::fit_predictor({}, 0.1);
    CHECK(empty.weights[0] == 1.0 && empty.weights[1] == -1.0);
}

/*
{
  "責務": {
    "test_material_diff_start_position_is_even": "平手の材料差が 0 であることを確かめる"
  },
  "処理": [
    "startpos で黒と白の材料差を求め、0 であることを確かめる"
  ],
  "引数": {},
  "戻り値": [
    "なし（失敗数を増やす）"
  ],
  "副作用": [
    "失敗数を更新する"
  ],
  "エラー": [
    "なし"
  ]
}
*/
void test_material_diff_start_position_is_even() {
    const kadoka::shogi::Position start = kadoka::shogi::Position::startpos();
    CHECK(kadoka::maze::material_diff(start, kadoka::shogi::Color::Black) == 0.0);
    CHECK(kadoka::maze::material_diff(start, kadoka::shogi::Color::White) == 0.0);
}

/*
{
  "責務": {
    "make_start_observations": "平手の合法手ごとに観測を作る（相手の実測負荷は 10 * i、自分の実測負荷は i）"
  },
  "処理": [
    "startpos の合法手を順に取り、i 番目の手の観測を作る"
  ],
  "引数": {},
  "戻り値": [
    "平手の観測の一覧（30 件）"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "なし"
  ]
}
*/
std::vector<kadoka::maze::MazeObservation> make_start_observations() {
    const kadoka::shogi::Position start = kadoka::shogi::Position::startpos();
    std::vector<kadoka::maze::MazeObservation> observations;
    const std::vector<kadoka::shogi::Move> legal = kadoka::shogi::generate_legal_moves(start);
    for (std::size_t i = 0; i < legal.size(); ++i) {
        kadoka::maze::MazeObservation observation{};
        observation.position = start;
        observation.move = legal[i];
        observation.opponent_nodes = 10.0 * static_cast<double>(i);
        observation.self_nodes = static_cast<double>(i);
        observations.push_back(observation);
    }
    return observations;
}

/*
{
  "責務": {
    "test_target_is_opponent_minus_self_nodes": "学習の目標値が、相手の実測負荷から自分の実測負荷を引いた値であることを確かめる"
  },
  "処理": [
    "観測 3 番目（相手 30、自分 3）から記録を作り、目標値が 27 であることを確かめる",
    "目標値が opponent_nodes - self_nodes と一致することを確かめる"
  ],
  "引数": {},
  "戻り値": [
    "なし（失敗数を増やす）"
  ],
  "副作用": [
    "失敗数を更新する"
  ],
  "エラー": [
    "なし"
  ]
}
*/
void test_target_is_opponent_minus_self_nodes() {
    const std::vector<kadoka::maze::MazeObservation> observations = make_start_observations();
    const std::optional<kadoka::maze::TrainingRecord> record =
        kadoka::maze::build_training_record(observations[3], kadoka::maze::MazeConfig{});
    CHECK(record.has_value());
    if (record.has_value()) {
        CHECK(record->target == observations[3].opponent_nodes - observations[3].self_nodes);
        CHECK(record->target == 27.0);
    }
}

/*
{
  "責務": {
    "test_record_matches_selection_features": "観測から作った記録の特徴量が、選択で使った値と一致することを確かめる"
  },
  "処理": [
    "平手で選んだ手の観測を作り、記録の特徴量と選択結果の複雑性・評価を比べる",
    "応手数が、その手の後の合法手数と一致することを確かめる"
  ],
  "引数": {},
  "戻り値": [
    "なし（失敗数を増やす）"
  ],
  "副作用": [
    "失敗数を更新する"
  ],
  "エラー": [
    "なし"
  ]
}
*/
void test_record_matches_selection_features() {
    const kadoka::shogi::Position start = kadoka::shogi::Position::startpos();
    const kadoka::maze::MazeConfig config = kadoka::maze::config_for_time_control(kadoka::maze::TimeControl::Long);
    const kadoka::maze::MazeResult chosen = kadoka::maze::choose_maze_move(start, config);
    CHECK(chosen.move.has_value());
    if (!chosen.move.has_value()) {
        return;
    }
    kadoka::maze::MazeObservation observation{};
    observation.position = start;
    observation.move = *chosen.move;
    const std::optional<kadoka::maze::TrainingRecord> record = kadoka::maze::build_training_record(observation, config);
    CHECK(record.has_value());
    if (record.has_value()) {
        CHECK(record->features[0] == static_cast<double>(chosen.chosen.opponent_plausible));
        CHECK(record->features[1] == static_cast<double>(chosen.chosen.self_plausible));
        CHECK(record->features[2] == chosen.chosen.value);
        const std::size_t replies = kadoka::shogi::generate_legal_moves(start.after_move(*chosen.move)).size();
        CHECK(record->features[3] == static_cast<double>(replies));
    }
}

/*
{
  "責務": {
    "test_training_records_are_deterministic_and_capped": "記録の生成が決定的で、上限を超える時は seed から決まる部分集合を元の順序で返すことを確かめる"
  },
  "処理": [
    "上限 0 では 30 件すべてを作る",
    "上限 10・同じ seed で 2 回作り、件数と内容が一致することを確かめる",
    "部分集合の目標値が元の順序（増加）を保つことを確かめる"
  ],
  "引数": {},
  "戻り値": [
    "なし（失敗数を増やす）"
  ],
  "副作用": [
    "失敗数を更新する"
  ],
  "エラー": [
    "なし"
  ]
}
*/
void test_training_records_are_deterministic_and_capped() {
    const std::vector<kadoka::maze::MazeObservation> observations = make_start_observations();
    const kadoka::maze::MazeConfig config{};
    CHECK(kadoka::maze::build_training_records(observations, config, 0, 1).size() == observations.size());

    const std::vector<kadoka::maze::TrainingRecord> first =
        kadoka::maze::build_training_records(observations, config, 10, 7);
    const std::vector<kadoka::maze::TrainingRecord> second =
        kadoka::maze::build_training_records(observations, config, 10, 7);
    CHECK(first.size() == 10);
    CHECK(first.size() == second.size());
    bool same = first.size() == second.size();
    for (std::size_t i = 0; same && i < first.size(); ++i) {
        same = first[i].features == second[i].features && first[i].target == second[i].target;
    }
    CHECK(same);

    bool increasing = true;
    for (std::size_t i = 1; i < first.size(); ++i) {
        increasing = increasing && first[i - 1].target < first[i].target;
    }
    CHECK(increasing);
}

/*
{
  "責務": {
    "test_illegal_observation_is_skipped": "合法でない手の観測は記録に含めないことを確かめる"
  },
  "処理": [
    "平手で持駒にない歩の打ちを観測として作り、記録が作られないことを確かめる",
    "平手の観測 30 件に加えても、記録は 30 件のままであることを確かめる"
  ],
  "引数": {},
  "戻り値": [
    "なし（失敗数を増やす）"
  ],
  "副作用": [
    "失敗数を更新する"
  ],
  "エラー": [
    "なし"
  ]
}
*/
void test_illegal_observation_is_skipped() {
    kadoka::maze::MazeObservation illegal{};
    illegal.position = kadoka::shogi::Position::startpos();
    illegal.move.from = std::nullopt;
    illegal.move.to = kadoka::shogi::Square{5, 5};
    illegal.move.drop_piece = kadoka::shogi::PieceType::Pawn;
    CHECK(!kadoka::maze::build_training_record(illegal, kadoka::maze::MazeConfig{}).has_value());

    std::vector<kadoka::maze::MazeObservation> observations = make_start_observations();
    observations.push_back(illegal);
    CHECK(kadoka::maze::build_training_records(observations, kadoka::maze::MazeConfig{}, 0, 1).size() == 30);
}

/*
{
  "責務": {
    "test_building_records_keeps_selection_weights": "記録の生成と選択は予測器の重みを変えず、重みは fit_predictor の結果だけになることを確かめる"
  },
  "処理": [
    "記録を作って fit_predictor を呼んでも、設定の重みが初期値 (1, -1, 0, 0) のままであることを確かめる",
    "同じ設定で選択を 2 回行い、手が一致することを確かめる"
  ],
  "引数": {},
  "戻り値": [
    "なし（失敗数を増やす）"
  ],
  "副作用": [
    "失敗数を更新する"
  ],
  "エラー": [
    "なし"
  ]
}
*/
void test_building_records_keeps_selection_weights() {
    const kadoka::shogi::Position start = kadoka::shogi::Position::startpos();
    const kadoka::maze::MazeConfig config = kadoka::maze::config_for_time_control(kadoka::maze::TimeControl::Long);
    const std::vector<kadoka::maze::TrainingRecord> records =
        kadoka::maze::build_training_records(make_start_observations(), config, 0, 1);
    const kadoka::maze::ComplexityPredictor fitted = kadoka::maze::fit_predictor(records, 0.1);
    CHECK(!records.empty());
    CHECK(std::isfinite(fitted.weights[0]) && std::isfinite(fitted.weights[1]));
    CHECK(config.predictor.weights[0] == 1.0 && config.predictor.weights[1] == -1.0);
    CHECK(config.predictor.weights[2] == 0.0 && config.predictor.weights[3] == 0.0);

    const kadoka::maze::MazeResult first = kadoka::maze::choose_maze_move(start, config);
    const kadoka::maze::MazeResult second = kadoka::maze::choose_maze_move(start, config);
    CHECK(first.move.has_value() && second.move.has_value());
    if (first.move.has_value() && second.move.has_value()) {
        CHECK(first.move->from == second.move->from && first.move->to == second.move->to);
    }
}

} // namespace

int main() {
    test_start_position_selects_legal_move();
    test_takes_hanging_rook();
    test_same_position_is_deterministic();
    test_memory_returns_cached_result();
    test_candidate_budget_limits_examination();
    test_invalid_config_is_rejected();
    test_fit_predictor_recovers_linear_target();
    test_material_diff_start_position_is_even();
    test_target_is_opponent_minus_self_nodes();
    test_record_matches_selection_features();
    test_training_records_are_deterministic_and_capped();
    test_illegal_observation_is_skipped();
    test_building_records_keeps_selection_weights();
    if (failures != 0) {
        std::fprintf(stderr, "maze_entrance_test: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("maze_entrance_test: all passed\n");
    return 0;
}
