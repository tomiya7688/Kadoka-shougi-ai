// 迷宮の入口（#326）の試験。安全条件・勝勢条件・選択・記憶・予測器の学習・時間区分の上限を確かめる。
#include "kadoka/maze/maze_entrance.hpp"
#include "kadoka/movegen.hpp"

#include <cmath>
#include <cstdio>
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
    if (failures != 0) {
        std::fprintf(stderr, "maze_entrance_test: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("maze_entrance_test: all passed\n");
    return 0;
}
