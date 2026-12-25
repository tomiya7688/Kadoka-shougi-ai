#include "kadoka/population/telemetry.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/population/population.hpp"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace kadoka::population {

namespace {

/* {
  "責務": "TraceView: 失敗分類の判定に使う、対局記録の列の値を1か所に集めて保持する",
  "フィールド": {
    "pop": "各手の前の自軍の個体数",
    "opp": "各手の前の相手の個体数",
    "mat": "各手の前の駒価値の差（手番側の視点）",
    "hand": "各手の前の持ち駒の数",
    "cap": "各手が捕獲か",
    "king": "各手の前に玉が王手されているか"
  }
} */
struct TraceView {
    std::vector<int> pop;
    std::vector<int> opp;
    std::vector<int> mat;
    std::vector<int> hand;
    std::vector<bool> cap;
    std::vector<bool> king;
};

/* {
  "責務": "make_view: 対局記録の列から判定用の値の列を作る",
  "処理": ["1: 各記録から個体数・駒価値・捕獲・玉の王手を取り出す"],
  "引数": {"trace": "1人の手番側の手の記録"},
  "戻り値": "判定用の値の列",
  "副作用": "なし",
  "エラー": "なし"
} */
TraceView make_view(const std::vector<TraceStep>& trace) {
    TraceView view;
    for (const auto& step : trace) {
        view.pop.push_back(step.telemetry.total_own_population);
        view.opp.push_back(step.telemetry.opponent_population);
        view.mat.push_back(step.material_margin);
        view.hand.push_back(step.telemetry.hand_own_count);
        view.cap.push_back(step.captured_by_own);
        view.king.push_back(step.own_king_in_check);
    }
    return view;
}

/* {
  "責務": "has_collapse: 1手で自軍の個体数が閾値以上減った箇所があるかを判定する",
  "処理": ["1: 連続する2つの記録の個体数の減りを見る", "2: kCollapseDropPieces 以上の減りが1つでもあれば真"],
  "引数": {"view": "判定用の値の列"},
  "戻り値": "崩壊があれば true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool has_collapse(const TraceView& view) {
    for (std::size_t i = 0; i + 1 < view.pop.size(); ++i) {
        if (view.pop[i] - view.pop[i + 1] >= kCollapseDropPieces)
            return true;
    }
    return false;
}

/* {
  "責務": "has_drunk_capture: 捕獲の後に個体数が増えず、駒価値も減った箇所があるかを判定する",
  "処理": ["1: 捕獲の手ごとに次の記録を見る", "2: 個体数が増えず駒価値が減っていれば真"],
  "引数": {"view": "判定用の値の列"},
  "戻り値": "該当があれば true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool has_drunk_capture(const TraceView& view) {
    for (std::size_t i = 0; i + 1 < view.pop.size(); ++i) {
        if (view.cap[i] && view.pop[i + 1] <= view.pop[i] && view.mat[i + 1] < view.mat[i])
            return true;
    }
    return false;
}

/* {
  "責務": "has_bad_trade: 捕獲の2手後に個体数が捕獲前を上回らない箇所があるかを判定する",
  "処理": ["1: 捕獲の手ごとに2手後の記録を見る", "2: 個体数が捕獲前以下なら真"],
  "引数": {"view": "判定用の値の列"},
  "戻り値": "該当があれば true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool has_bad_trade(const TraceView& view) {
    for (std::size_t i = 0; i + 2 < view.pop.size(); ++i) {
        if (view.cap[i] && view.pop[i + 2] <= view.pop[i])
            return true;
    }
    return false;
}

/* {
  "責務": "has_king_neglect: 玉が王手されている局面で捕獲した箇所があるかを判定する",
  "処理": ["1: 各記録で捕獲と王手の両方があるかを見る"],
  "引数": {"view": "判定用の値の列"},
  "戻り値": "該当があれば true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool has_king_neglect(const TraceView& view) {
    for (std::size_t i = 0; i < view.cap.size(); ++i) {
        if (view.cap[i] && view.king[i])
            return true;
    }
    return false;
}

/* {
  "責務": "has_hoarding: 持ち駒を多く抱えたまま、増やすだけで減らさない区間が閾値以上続くかを判定する",
  "処理": ["1: 持ち駒が kHoardingMinHand 以上で、減らずに続く区間の長さを数える", "2: kHoardingWindow 以上なら真"],
  "引数": {"view": "判定用の値の列"},
  "戻り値": "該当があれば true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool has_hoarding(const TraceView& view) {
    std::size_t run = 0;
    for (std::size_t i = 0; i < view.hand.size(); ++i) {
        const bool holds = view.hand[i] >= kHoardingMinHand;
        const bool not_decreasing = i == 0 || view.hand[i] >= view.hand[i - 1];
        run = holds && not_decreasing ? run + 1 : 0;
        if (run >= kHoardingWindow)
            return true;
    }
    return false;
}

/* {
  "責務": "has_false_growth: 個体数が増えた後、2手以内に増えた分が消えた箇所があるかを判定する",
  "処理": ["1: 増加の手ごとに2手後と3手後の記録を見る", "2: 増加前以下に戻っていれば真"],
  "引数": {"view": "判定用の値の列"},
  "戻り値": "該当があれば true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool has_false_growth(const TraceView& view) {
    const std::size_t n = view.pop.size();
    for (std::size_t i = 0; i + 1 < n; ++i) {
        if (view.pop[i + 1] <= view.pop[i])
            continue;
        for (std::size_t k = i + 2; k <= i + 3 && k < n; ++k) {
            if (view.pop[k] <= view.pop[i])
                return true;
        }
    }
    return false;
}

/* {
  "責務": "has_value_blindness: 個体数で先行しながら駒価値で大きく負けている箇所があるかを判定する",
  "処理": ["1: 個体数の差が kAheadMarginPieces 以上の記録を探す", "2: その記録の駒価値の差が -kValueBlindnessMaterial 以下なら真"],
  "引数": {"view": "判定用の値の列"},
  "戻り値": "該当があれば true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool has_value_blindness(const TraceView& view) {
    for (std::size_t i = 0; i < view.pop.size(); ++i) {
        const bool ahead = view.pop[i] - view.opp[i] >= kAheadMarginPieces;
        if (ahead && view.mat[i] <= -kValueBlindnessMaterial)
            return true;
    }
    return false;
}

/* {
  "責務": "has_stagnation: 捕獲が無いまま kStagnationWindow 手以上続いたかを判定する",
  "処理": ["1: 記録が kStagnationWindow 以上あるか確かめる", "2: 末尾の kStagnationWindow 手に捕獲が無ければ真"],
  "引数": {"view": "判定用の値の列"},
  "戻り値": "停滞していれば true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool has_stagnation(const TraceView& view) {
    const std::size_t n = view.cap.size();
    if (n < kStagnationWindow)
        return false;
    for (std::size_t i = n - kStagnationWindow; i < n; ++i) {
        if (view.cap[i])
            return false;
    }
    return true;
}

/* {
  "責務": "population_margin: 個体数の先行の判定に使う、記録の個体数の差を求める",
  "処理": ["1: 自軍と相手の個体数の差を返す"],
  "引数": {"step": "1手分の記録"},
  "戻り値": "個体数の差（自軍 − 相手）",
  "副作用": "なし",
  "エラー": "なし"
} */
int population_margin(const TraceStep& step) {
    return step.telemetry.total_own_population - step.telemetry.opponent_population;
}

} // namespace

/* {
  "責務": "make_telemetry: 局面1つの個体数の記録を作る",
  "処理": ["1: 手番側と相手側の個体数を数える", "2: 増減は 0 として記録する"],
  "引数": {"position": "記録する局面（変更しない）"},
  "戻り値": "個体数の記録",
  "副作用": "なし",
  "エラー": "なし"
} */
PopulationTelemetry make_telemetry(const shogi::Position& position) {
    const shogi::Color own = position.side_to_move();
    const PopulationBreakdown own_count = count_side_population(position, own);
    const PopulationBreakdown opponent_count = count_side_population(position, shogi::opposite(own));
    PopulationTelemetry telemetry;
    telemetry.board_own_count = own_count.board_count;
    telemetry.hand_own_count = own_count.hand_count;
    telemetry.total_own_population = own_count.total;
    telemetry.opponent_population = opponent_count.total;
    telemetry.population_delta = 0;
    return telemetry;
}

/* {
  "責務": "make_trace_step: 着手前の局面と（任意の）着手から、1手分の対局記録を作る",
  "処理": ["1: 着手前の個体数を記録する", "2: 着手があれば捕獲と個体数の増減を分析する", "3: 駒価値の差と玉の王手を記録する"],
  "引数": {"before": "着手前の局面（変更しない）", "move": "指す手。空なら局面だけを記録する"},
  "戻り値": "1手分の対局記録",
  "副作用": "なし",
  "エラー": "着手が合法手でない場合は std::invalid_argument"
} */
TraceStep make_trace_step(const shogi::Position& before, const std::optional<shogi::Move>& move) {
    TraceStep step;
    step.telemetry = make_telemetry(before);
    if (move) {
        const CaptureAnalysis analysis = analyze_move(before, *move);
        step.telemetry.population_delta = analysis.own_population_delta;
        step.captured_by_own = analysis.is_capture;
    }
    const alpha_beta::MaterialEvaluator material{};
    step.material_margin = material.evaluate(before);
    step.own_king_in_check = shogi::is_in_check(before, before.side_to_move());
    return step;
}

/* {
  "責務": "failure_kind_name: 失敗分類の名前（DRUNK_CAPTURE など）を返す",
  "処理": ["1: 種類から名前を選ぶ"],
  "引数": {"kind": "失敗分類"},
  "戻り値": "英大文字の名前",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string_view failure_kind_name(FailureKind kind) {
    switch (kind) {
    case FailureKind::DrunkCapture:
        return "DRUNK_CAPTURE";
    case FailureKind::PopulationCollapse:
        return "POPULATION_COLLAPSE";
    case FailureKind::BadTrade:
        return "BAD_TRADE";
    case FailureKind::KingNeglect:
        return "KING_NEGLECT";
    case FailureKind::Hoarding:
        return "HOARDING";
    case FailureKind::FalseGrowth:
        return "FALSE_GROWTH";
    case FailureKind::ValueBlindness:
        return "VALUE_BLINDNESS";
    case FailureKind::GrowthStagnation:
        return "GROWTH_STAGNATION";
    }
    return "UNKNOWN";
}

/* {
  "責務": "classify_failures: 1人の手番側の対局記録の列から、該当する失敗分類を列挙する",
  "処理": ["1: 個体数・捕獲・玉の危険・駒価値を順に読む", "2: 各分類の条件を判定する", "3: 種類の順に重複なく並べる"],
  "引数": {"trace": "1人の手番側の手の記録（時系列順）"},
  "戻り値": "該当する失敗分類（重複なし、列挙順）",
  "副作用": "なし",
  "エラー": "なし。空の列は空の結果"
} */
std::vector<FailureKind> classify_failures(const std::vector<TraceStep>& trace) {
    std::vector<FailureKind> result;
    if (trace.empty())
        return result;

    const TraceView view = make_view(trace);
    const std::pair<FailureKind, bool> checks[] = {
        {FailureKind::DrunkCapture, has_drunk_capture(view)},
        {FailureKind::PopulationCollapse, has_collapse(view)},
        {FailureKind::BadTrade, has_bad_trade(view)},
        {FailureKind::KingNeglect, has_king_neglect(view)},
        {FailureKind::Hoarding, has_hoarding(view)},
        {FailureKind::FalseGrowth, has_false_growth(view)},
        {FailureKind::ValueBlindness, has_value_blindness(view)},
        {FailureKind::GrowthStagnation, has_stagnation(view)},
    };
    for (const auto& [kind, hit] : checks) {
        if (hit)
            result.push_back(kind);
    }
    return result;
}

/* {
  "責務": "summarize_trace: 1人の手番側の対局記録の列から要約を求める",
  "処理": ["1: 平均・最大・最後の値を求める", "2: 捕獲の数と取り返されなかった割合を数える", "3: 100手あたりの増減を求める"],
  "引数": {"trace": "1人の手番側の手の記録（時系列順、1件以上）"},
  "戻り値": "要約",
  "副作用": "なし",
  "エラー": "空の列は std::invalid_argument"
} */
PopulationSummary summarize_trace(const std::vector<TraceStep>& trace) {
    if (trace.empty())
        throw std::invalid_argument("trace must not be empty");

    const TraceView view = make_view(trace);
    const std::size_t n = view.pop.size();
    PopulationSummary summary;

    long long sum = 0;
    for (const int value : view.pop) {
        sum += value;
        summary.peak_own_population = std::max(summary.peak_own_population, value);
    }
    summary.average_own_population = static_cast<double>(sum) / static_cast<double>(n);
    summary.final_own_population = view.pop.back();
    summary.final_population_advantage = view.pop.back() - view.opp.back();

    int with_next = 0;
    int retained = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (!view.cap[i])
            continue;
        ++summary.captures;
        if (i + 1 < n) {
            ++with_next;
            if (view.pop[i + 1] > view.pop[i])
                ++retained;
        }
    }
    if (with_next > 0)
        summary.retained_after_capture_ratio = static_cast<double>(retained) / static_cast<double>(with_next);

    if (n >= 2) {
        const double moves = static_cast<double>(n - 1);
        summary.population_gained_per_100_moves =
            static_cast<double>(view.pop.back() - view.pop.front()) * 100.0 / moves;
    }
    return summary;
}

/* {
  "責務": "is_lost_while_population_ahead: 個体数で先行しながら負けた対局かを判定する（失敗の可視化）",
  "処理": ["1: 先行（個体数の差が kAheadMarginPieces 以上）の記録が1つでもあるか調べる", "2: 負けと先行が両方あれば真とする"],
  "引数": {"trace": "1人の手番側の手の記録（時系列順）", "own_lost": "この手番側が負けたか"},
  "戻り値": "個体数で先行しながら負けたら true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool is_lost_while_population_ahead(const std::vector<TraceStep>& trace, bool own_lost) {
    if (!own_lost)
        return false;
    return std::any_of(trace.begin(), trace.end(),
                       [](const TraceStep& step) { return population_margin(step) >= kAheadMarginPieces; });
}

} // namespace kadoka::population
