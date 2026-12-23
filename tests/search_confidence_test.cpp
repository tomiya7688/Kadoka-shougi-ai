#include "kadoka/search_confidence/search_confidence.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::search_confidence;
using kadoka::shogi::Move;
using kadoka::shogi::Square;

/* {
  "責務": "[require: 条件が偽なら失敗理由つきで例外を送出する]",
  "引数": "[condition: 期待条件] [message: 失敗理由]",
  "戻り値": "[なし]",
  "エラー": "[期待条件が偽なら runtime_error]"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[near: 2つの値がほぼ等しいかを判定する]",
  "引数": "[a: 値] [b: 値]",
  "戻り値": "[equal: 差が1e-9未満ならtrue]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool near(const double a, const double b) {
    return std::fabs(a - b) < 1e-9;
}

/* {
  "責務": "[make_move: 盤上の移動の指し手を作る]",
  "引数": "[from_file: 移動元の筋] [from_rank: 移動元の段] [to_file: 移動先の筋] [to_rank: 移動先の段]",
  "戻り値": "[move: 作った指し手]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
Move make_move(const int from_file, const int from_rank, const int to_file, const int to_rank) {
    Move move;
    move.from = Square{static_cast<std::uint8_t>(from_file), static_cast<std::uint8_t>(from_rank)};
    move.to = Square{static_cast<std::uint8_t>(to_file), static_cast<std::uint8_t>(to_rank)};
    return move;
}

/* {
  "責務": "[observation: 1 iteration の観測を作る]",
  "引数": "[depth: 深さ] [best: 最善手] [best_score: 最善手の評価値] [second_score: 次点の評価値（空可）] [pv: 読み筋]",
  "戻り値": "[observation: 作った観測]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
IterationObservation observation(const int depth, const Move& best, const int best_score,
                                 std::optional<int> second_score, const std::vector<Move>& pv) {
    IterationObservation result;
    result.depth = depth;
    result.best_move = best;
    result.best_score = best_score;
    result.second_score = second_score;
    result.pv = pv;
    return result;
}

/* {
  "責務": "[test_single_observation: 観測が1件だけなら根の差と深さの成分だけで信頼度を出すことを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致なら runtime_error]"
} */
void test_single_observation() {
    const Move best = make_move(7, 7, 7, 6);
    const std::vector<IterationObservation> observations = {observation(4, best, 300, 200, {best})};
    const auto result = score_search_confidence(observations, SearchConfidenceConfig{});
    require(result.components.root_margin.has_value() && near(*result.components.root_margin, 100.0 / 200.0),
            "根の差は差 / (差 + 基準) である");
    require(result.components.completed_depth.has_value() && near(*result.components.completed_depth, 4.0 / 12.0),
            "完了深さは depth / (depth + 8) である");
    require(!result.components.best_move_stability.has_value(), "観測1件では最善手の安定度は空");
    require(!result.components.score_stability.has_value(), "観測1件では評価値の安定度は空");
    require(!result.components.pv_stability.has_value(), "観測1件では PV の安定度は空");
    require(result.evidence_count == 2, "寄与した成分は2つ");
    require(near(result.confidence, (0.5 + 4.0 / 12.0) / 2.0), "信頼度は利用した成分の平均");
}

/* {
  "責務": "[test_single_candidate: 次点が無い時は根の差を1として扱うことを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致なら runtime_error]"
} */
void test_single_candidate() {
    const Move best = make_move(7, 7, 7, 6);
    const std::vector<IterationObservation> observations = {observation(1, best, 0, std::nullopt, {})};
    const auto result = score_search_confidence(observations, SearchConfidenceConfig{});
    require(result.components.root_margin.has_value() && near(*result.components.root_margin, 1.0),
            "次点が無い時の根の差は1");
    require(!result.components.pv_stability.has_value(), "PV が空なら PV の安定度は空");
}

/* {
  "責務": "[test_stable_iterations: 最善手・評価値・PV が変わらない観測で安定度が最大になることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致なら runtime_error]"
} */
void test_stable_iterations() {
    const Move best = make_move(7, 7, 7, 6);
    const Move reply = make_move(3, 3, 3, 4);
    const std::vector<Move> pv = {best, reply};
    const std::vector<IterationObservation> observations = {
        observation(3, best, 100, 0, pv),
        observation(4, best, 100, 0, pv),
        observation(5, best, 100, 0, pv),
    };
    const auto result = score_search_confidence(observations, SearchConfidenceConfig{});
    require(near(*result.components.best_move_stability, 1.0), "最善手が変わらなければ安定度は1");
    require(near(*result.components.score_stability, 1.0), "評価値が変わらなければ安定度は1");
    require(near(*result.components.pv_stability, 1.0), "PV が一致すれば安定度は1");
    require(result.evidence_count == 5, "全成分が寄与する");
    require(result.confidence > 0.0 && result.confidence <= 1.0, "信頼度は0より大きく1以下");
}

/* {
  "責務": "[test_best_move_change: 直近の範囲で最善手が変わった回数を安定度に反映することを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致なら runtime_error]"
} */
void test_best_move_change() {
    const Move first = make_move(7, 7, 7, 6);
    const Move second = make_move(2, 7, 2, 6);
    const std::vector<IterationObservation> observations = {
        observation(3, first, 100, 0, {first}),
        observation(4, second, 100, 0, {second}),
        observation(5, second, 100, 0, {second}),
    };
    const auto result = score_search_confidence(observations, SearchConfidenceConfig{});
    require(near(*result.components.best_move_stability, 1.0 - 1.0 / 2.0), "2組中1回変化なら安定度は0.5");
    require(near(*result.components.pv_stability, 1.0), "直近2件の PV は同じなので一致率は1");
}

/* {
  "責務": "[test_window_limits_range: window より前の観測は安定度に使わないことを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致なら runtime_error]"
} */
void test_window_limits_range() {
    const Move first = make_move(7, 7, 7, 6);
    const Move second = make_move(2, 7, 2, 6);
    const std::vector<IterationObservation> observations = {
        observation(3, first, 100, 0, {first}),
        observation(4, second, 100, 0, {second}),
        observation(5, second, 100, 0, {second}),
    };
    SearchConfidenceConfig config;
    config.window = 2;
    const auto result = score_search_confidence(observations, config);
    require(near(*result.components.best_move_stability, 1.0), "window=2 では直近2件だけを見る");
}

/* {
  "責務": "[test_score_variation: 評価値の平均変動が大きいほど評価値の安定度が下がることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致なら runtime_error]"
} */
void test_score_variation() {
    const Move best = make_move(7, 7, 7, 6);
    const std::vector<IterationObservation> observations = {
        observation(3, best, 0, 0, {best}),
        observation(4, best, 100, 0, {best}),
    };
    const auto result = score_search_confidence(observations, SearchConfidenceConfig{});
    require(near(*result.components.score_stability, 100.0 / 200.0), "平均変動100cpは基準100cpで0.5");
}

/* {
  "責務": "[test_deterministic: 同じ観測と設定から同じ結果が出ることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致なら runtime_error]"
} */
void test_deterministic() {
    const Move first = make_move(7, 7, 7, 6);
    const Move second = make_move(2, 7, 2, 6);
    const std::vector<IterationObservation> observations = {
        observation(3, first, 120, 40, {first, second}),
        observation(4, second, 90, 60, {second, first}),
    };
    const auto a = score_search_confidence(observations, SearchConfidenceConfig{});
    const auto b = score_search_confidence(observations, SearchConfidenceConfig{});
    require(a.confidence == b.confidence && a.evidence_count == b.evidence_count, "同じ入力は同じ結果");
}

/* {
  "責務": "[test_rejects_invalid_input: 不正な観測と設定を invalid_argument で拒否することを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[拒否されない場合は runtime_error]"
} */
void test_rejects_invalid_input() {
    const Move best = make_move(7, 7, 7, 6);
    const std::vector<IterationObservation> valid = {observation(3, best, 100, 0, {best})};
    const SearchConfidenceConfig config;

    bool rejected = false;
    try {
        (void)score_search_confidence({}, config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "空の観測は拒否する");

    rejected = false;
    try {
        const std::vector<IterationObservation> descending = {observation(4, best, 0, 0, {best}),
                                                              observation(3, best, 0, 0, {best})};
        (void)score_search_confidence(descending, config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "深さが昇順でなければ拒否する");

    rejected = false;
    try {
        std::vector<IterationObservation> bad_second = {observation(3, best, 0, 10, {best})};
        bad_second[0].second_score = 50;
        (void)score_search_confidence(bad_second, config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "次点が最善手より高ければ拒否する");

    rejected = false;
    try {
        IterationObservation no_move = observation(3, best, 0, 0, {});
        no_move.best_move.reset();
        (void)score_search_confidence({no_move}, config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "最善手が無ければ拒否する");

    rejected = false;
    try {
        SearchConfidenceConfig bad = config;
        bad.window = 1;
        (void)score_search_confidence(valid, bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "window が1未満なら拒否する");

    rejected = false;
    try {
        SearchConfidenceConfig bad = config;
        bad.margin_scale_cp = 0.0;
        (void)score_search_confidence(valid, bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "正規化の基準が0以下なら拒否する");

    rejected = false;
    try {
        SearchConfidenceConfig bad = config;
        bad.weight_root_margin = 0.0;
        bad.weight_best_move_stability = 0.0;
        bad.weight_score_stability = 0.0;
        bad.weight_pv_stability = 0.0;
        bad.weight_completed_depth = 0.0;
        (void)score_search_confidence(valid, bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "重みの合計が0なら拒否する");
}

} /* namespace */

int main() {
    try {
        test_single_observation();
        test_single_candidate();
        test_stable_iterations();
        test_best_move_change();
        test_window_limits_range();
        test_score_variation();
        test_deterministic();
        test_rejects_invalid_input();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
