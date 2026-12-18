#include "kadoka/katai/katai_profile.hpp"

#include "kadoka/usi.hpp"

#include <sstream>
#include <stdexcept>

namespace kadoka::katai {

namespace {

// 壊滅とみなす悪化の倍率（unsafe_loss の何倍悪化したら壊滅とするか）。仮の値 #201（実測で定める）。
constexpr double kCatastrophicFactor = 2.0;

// {
//   責務: [gate_verdict_name: 判定の名前を表示用の文字列にする],
//   処理: [1: 判定ごとの名前を返す],
//   引数: [verdict: 判定],
//   戻り値: [name: 名前],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string gate_verdict_name(const GateVerdict verdict) {
    switch (verdict) {
    case GateVerdict::promote:
        return "promote";
    case GateVerdict::keep_champion:
        return "keep_champion";
    case GateVerdict::needs_more_cases:
        return "needs_more_cases";
    }
    return "unknown";
}

} // namespace

// {
//   責務: [default_benchmark_set: 固定の benchmark 局面の一覧を返す（形式は BenchmarkCase）],
//   処理: [1: 種類ごとの固定の局面を並べる],
//   引数: [なし],
//   戻り値: [cases: benchmark 局面の一覧],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<BenchmarkCase> default_benchmark_set() {
    return {
        {"mate_drop", "勝ち変換（詰ませる打ち）", "8k/9/7L1/9/9/9/9/9/K8 b G 1"},
        {"free_piece", "駒得", "k8/9/9/9/4R4/9/9/4b4/K8 b - 1"},
        {"only_reply", "受けの一手（合法手が1つ）", "8k/7G1/9/9/9/9/9/9/K8 w - 1"},
        {"mated", "全候補が悪い（合法手なし）", "8k/7G1/7L1/9/9/9/9/9/K8 w - 1"},
        {"opening", "通常局面（平手）", "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"},
    };
}

// {
//   責務: [measure_profile: benchmark 局面で選択を行い、防御指標を集計する],
//   処理: [1: 各局面で choose_move を行う] [2: 選んだ手の報告から危険・壊滅・強制勝ちを数える] [3: 割合にする],
//   引数: [cases: benchmark 局面] [evaluator: 評価関数] [config: 選択の設定],
//   戻り値: [metrics: 集計した指標],
//   副作用: [なし],
//   エラー: [局面が不正なら std::invalid_argument、設定が不正なら std::invalid_argument]
// }
ProfileMetrics measure_profile(const std::vector<BenchmarkCase>& cases, const alpha_beta::Evaluator& evaluator,
                               const KataiConfig& config) {
    validate_config(config);
    ProfileMetrics metrics;
    std::uint64_t blunders = 0;
    std::uint64_t catastrophes = 0;
    std::uint64_t forced = 0;
    for (const BenchmarkCase& benchmark : cases) {
        const shogi::Position position = shogi::Position::from_sfen(benchmark.sfen);
        ++metrics.cases;
        const KataiDecision decision = choose_move(position, evaluator, config);
        if (!decision.move.has_value())
            continue;
        ++metrics.measured;
        // 候補の報告が無い（合法手が1つだけ）なら、評価していないので危険とも壊滅ともしない。
        const std::string chosen = shogi::move_to_usi(*decision.move);
        const double root_value = static_cast<double>(evaluator.evaluate(position));
        for (const CandidateReport& report : decision.candidates) {
            if (shogi::move_to_usi(report.move) != chosen)
                continue;
            if (report.unsafe)
                ++blunders;
            if (report.risk < root_value - kCatastrophicFactor * config.unsafe_loss)
                ++catastrophes;
            if (report.forced_win)
                ++forced;
            break;
        }
    }
    if (metrics.measured > 0) {
        const double measured = static_cast<double>(metrics.measured);
        metrics.major_blunder_rate = static_cast<double>(blunders) / measured;
        metrics.catastrophic_rate = static_cast<double>(catastrophes) / measured;
        metrics.forced_win_rate = static_cast<double>(forced) / measured;
    }
    return metrics;
}

// {
//   責務: [judge_candidate: 候補を Champion と比べ、重大悪手が増えない候補だけを昇格させる（安全を先に見る）],
//   処理: [1: 両者の局面数が min_cases 未満なら needs_more_cases] [2: 危険手率・壊滅率が Champion より悪ければ keep_champion]
//         [3: 強制勝ち率が Champion より高ければ promote、同じか低ければ keep_champion],
//   引数: [champion: 現在の Champion の指標] [candidate: 候補の指標] [min_cases: 判定に必要な最少の測定数（仮の値 #201）],
//   戻り値: [result: 判定と理由],
//   副作用: [なし],
//   エラー: [なし]
// }
GateResult judge_candidate(const ProfileMetrics& champion, const ProfileMetrics& candidate,
                           const std::uint64_t min_cases) {
    GateResult result;
    if (champion.measured < min_cases || candidate.measured < min_cases) {
        result.verdict = GateVerdict::needs_more_cases;
        result.reasons.push_back("測定数が最少の " + std::to_string(min_cases) + " 件に届かない（#201）");
        return result;
    }
    if (candidate.major_blunder_rate > champion.major_blunder_rate) {
        result.verdict = GateVerdict::keep_champion;
        result.reasons.push_back("危険手率が Champion より悪化した");
        return result;
    }
    if (candidate.catastrophic_rate > champion.catastrophic_rate) {
        result.verdict = GateVerdict::keep_champion;
        result.reasons.push_back("壊滅率が Champion より悪化した");
        return result;
    }
    if (candidate.forced_win_rate > champion.forced_win_rate) {
        result.verdict = GateVerdict::promote;
        result.reasons.push_back("安全指標は悪化せず、強制勝ち率が改善した");
        return result;
    }
    result.verdict = GateVerdict::keep_champion;
    result.reasons.push_back("安全指標は悪化しないが、強制勝ち率が改善しない");
    return result;
}

// {
//   責務: [regression_report: Champion と候補の指標と判定を、人間が読む表にする],
//   処理: [1: 指標の値を並べる] [2: 判定と理由を続ける],
//   引数: [champion: Champion の指標] [candidate: 候補の指標] [result: 判定],
//   戻り値: [report: 表の文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string regression_report(const ProfileMetrics& champion, const ProfileMetrics& candidate,
                              const GateResult& result) {
    std::ostringstream out;
    out << "指標\tChampion\tCandidate\n";
    out << "測定数\t" << champion.measured << "\t" << candidate.measured << "\n";
    out << "危険手率\t" << champion.major_blunder_rate << "\t" << candidate.major_blunder_rate << "\n";
    out << "壊滅率\t" << champion.catastrophic_rate << "\t" << candidate.catastrophic_rate << "\n";
    out << "強制勝ち率\t" << champion.forced_win_rate << "\t" << candidate.forced_win_rate << "\n";
    out << "判定: " << gate_verdict_name(result.verdict) << "\n";
    for (const std::string& reason : result.reasons)
        out << "理由: " << reason << "\n";
    return out.str();
}

} // namespace kadoka::katai
