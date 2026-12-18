#include "kadoka/katai/katai_profile.hpp"

#include "kadoka/repetition.hpp"
#include "kadoka/usi.hpp"

#include <chrono>
#include <cmath>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::katai {

namespace {

// 壊滅とみなす悪化の倍率（unsafe_loss の何倍悪化したら壊滅とするか）。仮の値 #201（実測で定める）。
constexpr double kCatastrophicFactor = 2.0;

// {
//   責務: [elo_text: 任意の値を表示用にする（測っていなければ「未測定」）],
//   処理: [1: 値があれば数値を文字列にする] [2: 無ければ未測定と書く],
//   引数: [value: 値（空の可能性あり）],
//   戻り値: [text: 表示用の文字列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string elo_text(const std::optional<double>& value) {
    if (!value.has_value())
        return "未測定";
    std::ostringstream out;
    out << *value;
    return out.str();
}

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
        // 検証: 王手をかける合法手が5件あり、詰みは無い（既存の合法手判定と王手判定で確認）
        {"king_checks", "王手が続く（王手をかけ続けられる局面）", "8k/6R2/9/9/9/9/9/9/K8 b - 1"},
        // 検証: 自分の手の直後だけ見ると最大の手（5h5e）が危険で、安全な手（5h4h）を選ぶ（応手の危険度で確認）
        {"refuted_look", "一見安全だが反駁がある（自分の手だけ見て最大の手が危険）", "4r3k/9/9/9/4g4/9/9/4R4/K8 b - 1"},
        // 検証: 先手が持ち駒の飛車で勝勢。最大の手（5h5e）が危険で、安全な手（5h4h）を選ぶ（応手の危険度で確認）
        {"winning_push", "勝勢だが踏み込みに危険（持ち駒の飛車で勝勢。最大の手が危険）",
         "4r3k/9/9/9/4g4/9/9/4R4/K8 b R 1"},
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
    std::uint64_t over_defense = 0;
    std::uint64_t undetermined = 0;
    double total_ms = 0.0;
    for (const BenchmarkCase& benchmark : cases) {
        const shogi::Position position = shogi::Position::from_sfen(benchmark.sfen);
        ++metrics.cases;
        const auto started = std::chrono::steady_clock::now();
        const KataiDecision decision = choose_move(position, evaluator, config);
        const auto finished = std::chrono::steady_clock::now();
        if (!decision.move.has_value())
            continue;
        ++metrics.measured;
        total_ms += std::chrono::duration<double, std::milli>(finished - started).count();
        // 候補の報告が無い（合法手が1つだけ）なら、評価していないので危険・壊滅・過剰防御は数えない。
        const std::string chosen = shogi::move_to_usi(*decision.move);
        const double root_value = static_cast<double>(evaluator.evaluate(position));
        bool any_forced = false;
        for (const CandidateReport& report : decision.candidates) {
            any_forced = any_forced || report.forced_win;
            if (report.win_budget_exceeded)
                ++undetermined;
        }
        for (const CandidateReport& report : decision.candidates) {
            if (shogi::move_to_usi(report.move) != chosen)
                continue;
            if (report.unsafe)
                ++blunders;
            if (report.risk < root_value - kCatastrophicFactor * config.unsafe_loss)
                ++catastrophes;
            if (report.forced_win)
                ++forced;
            if (any_forced && !report.forced_win)
                ++over_defense;
            break;
        }
    }
    metrics.over_defense_cases = over_defense;
    metrics.win_undetermined = undetermined;
    if (metrics.measured > 0) {
        const double measured = static_cast<double>(metrics.measured);
        metrics.major_blunder_rate = static_cast<double>(blunders) / measured;
        metrics.catastrophic_rate = static_cast<double>(catastrophes) / measured;
        metrics.forced_win_rate = static_cast<double>(forced) / measured;
        metrics.over_defense_rate = static_cast<double>(over_defense) / measured;
        metrics.mean_inference_ms = total_ms / measured;
    }
    return metrics;
}

// {
//   責務: [elo_from_tally: 対局結果から Elo 差を求める（得点率 = (勝ち + 引き分け/2) / 対局数）],
//   処理: [1: 対局数が0なら未測定（空）] [2: 得点率が0または1なら差が定まらないので未測定] [3: 得点率から Elo 差を求める],
//   引数: [tally: 対局結果の内訳],
//   戻り値: [elo: Elo 差。測定できなければ空],
//   副作用: [なし],
//   エラー: [なし]
// }
std::optional<double> elo_from_tally(const MatchTally& tally) {
    const std::uint64_t games = tally.wins + tally.losses + tally.draws;
    if (games == 0)
        return std::nullopt;
    const double score =
        (static_cast<double>(tally.wins) + 0.5 * static_cast<double>(tally.draws)) / static_cast<double>(games);
    if (score <= 0.0 || score >= 1.0)
        return std::nullopt;
    return -400.0 * std::log10(1.0 / score - 1.0);
}

// {
//   責務: [attach_match_results: 対局結果の内訳を指標へ書き込む（Elo のみ。生存手数と千日手は GameRecord から attach_game_records で入れる）],
//   処理: [1: elo_from_tally で Elo を求める] [2: 指標の elo に入れる],
//   引数: [metrics: 書き込む指標] [tally: 対局結果],
//   戻り値: [なし],
//   副作用: [metrics を書き換える],
//   エラー: [なし]
// }
void attach_match_results(ProfileMetrics& metrics, const MatchTally& tally) {
    metrics.elo = elo_from_tally(tally);
}

// {
//   責務: [digest_game: 1局を合法手で再生し、指し手数と千日手の有無を求める],
//   処理: [1: 開始局面を作る（空なら平手）] [2: 指し手を合法手の中から探して進め、各局面を履歴に積む（見つからなければ拒否）]
//         [3: 指し手数を数える] [4: shogi::adjudicate_repetition で終局局面の千日手を判定する],
//   引数: [record: 1局の記録],
//   戻り値: [digest: 指し手数と千日手の有無],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 開始局面が不正、または非合法手を含むとき]
// }
GameDigest digest_game(const GameRecord& record) {
    shogi::Position position =
        record.start_sfen.empty() ? shogi::Position::startpos() : shogi::Position::from_sfen(record.start_sfen);
    std::vector<shogi::Position> history{position};
    for (const std::string& text : record.usi_moves) {
        const std::optional<shogi::Move> move = shogi::move_from_usi(position, text);
        if (!move.has_value())
            throw std::invalid_argument("illegal move in game record: " + text);
        position = position.after_move(*move);
        history.push_back(position);
    }
    GameDigest digest;
    digest.plies = static_cast<std::uint64_t>(record.usi_moves.size());
    digest.repetition = shogi::adjudicate_repetition(history).status != shogi::RepetitionStatus::None;
    return digest;
}

// {
//   責務: [tally_game_records: 評価対象の視点で対局結果の内訳を数える],
//   処理: [1: 引き分けは draws に数える] [2: 先手の勝ちを評価対象の視点へ直す] [3: 勝ち・負けを数える],
//   引数: [records: 対局記録の一覧],
//   戻り値: [tally: 評価対象の勝ち・負け・引き分け],
//   副作用: [なし],
//   エラー: [なし]
// }
MatchTally tally_game_records(const std::vector<GameRecord>& records) {
    MatchTally tally;
    for (const GameRecord& record : records) {
        if (record.result == league::GameResult::draw) {
            ++tally.draws;
            continue;
        }
        const bool black_won = record.result == league::GameResult::black_win;
        const bool model_won = record.model_played_black ? black_won : !black_won;
        if (model_won)
            ++tally.wins;
        else
            ++tally.losses;
    }
    return tally;
}

// {
//   責務: [attach_game_records: 対局記録から Elo・生存手数・千日手率を指標へ書き込む（記録が無ければ生存手数と千日手率は未測定）],
//   処理: [1: tally_game_records で内訳を求め、Elo を入れる] [2: 記録が無ければ生存手数と千日手率を空にする]
//         [3: digest_game で各対局の指し手数と千日手を求め、平均（生存手数）と割合（千日手率）にする],
//   引数: [metrics: 書き込む指標] [records: 対局記録の一覧（評価対象の視点）],
//   戻り値: [なし],
//   副作用: [metrics を書き換える],
//   エラー: [digest_game と同じ]
// }
void attach_game_records(ProfileMetrics& metrics, const std::vector<GameRecord>& records) {
    attach_match_results(metrics, tally_game_records(records));
    if (records.empty()) {
        metrics.survival_moves.reset();
        metrics.repetition_rate.reset();
        return;
    }
    std::uint64_t total_plies = 0;
    std::uint64_t repeated = 0;
    for (const GameRecord& record : records) {
        const GameDigest digest = digest_game(record);
        total_plies += digest.plies;
        if (digest.repetition)
            ++repeated;
    }
    const double games = static_cast<double>(records.size());
    // 生存手数は、記録した全対局の指し手数の平均（単純平均。勝ち負けで分けない）
    metrics.survival_moves = static_cast<double>(total_plies) / games;
    metrics.repetition_rate = static_cast<double>(repeated) / games;
}

// {
//   責務: [to_evaluation_summary: 防御 Profile と対局結果から、昇格ゲートの EvaluationSummary を作る],
//   処理: [1: 対局結果の内訳から対局数を入れる] [2: 測定済みの指標だけを metrics へ入れる（未測定の指標は入れない）] [3: rating を入れる],
//   引数: [model: 評価対象の ID と version] [metrics: 防御 Profile] [tally: 評価対象の対局結果] [rating: 評価対象の rating（呼び出し側が与える）],
//   戻り値: [summary: ゲート用の集計],
//   副作用: [なし],
//   エラー: [なし]
// }
kadoka::best::EvaluationSummary to_evaluation_summary(const kadoka::best::ArtifactReference& model,
                                                      const ProfileMetrics& metrics, const MatchTally& tally,
                                                      const double rating) {
    kadoka::best::EvaluationSummary summary;
    summary.model = model;
    summary.wins = tally.wins;
    summary.losses = tally.losses;
    summary.draws = tally.draws;
    summary.games = tally.wins + tally.losses + tally.draws;
    summary.rating = rating;
    if (metrics.measured > 0) {
        summary.metrics["major_blunder_rate"] = metrics.major_blunder_rate;
        summary.metrics["catastrophic_rate"] = metrics.catastrophic_rate;
        summary.metrics["over_defense_rate"] = metrics.over_defense_rate;
        summary.metrics["forced_win_rate"] = metrics.forced_win_rate;
    }
    if (metrics.repetition_rate.has_value())
        summary.metrics["repetition_rate"] = *metrics.repetition_rate;
    return summary;
}

// {
//   責務: [make_katai_gate_input: かたいやつの昇格ゲートの入力を作る（得点率を主、重大悪手の悪化を禁止する安全条件）],
//   処理: [1: 対局数の下限を両者に入れる] [2: 得点率で昇格を決める方針にする] [3: 危険手率・壊滅率は悪化を許さない安全指標にする],
//   引数: [champion: 公式の集計] [candidate: 候補の集計] [min_games: 両者に要求する最少の対局数（1以上）],
//   戻り値: [input: 昇格ゲートへの入力],
//   副作用: [なし],
//   エラー: [なし（不正な値は evaluate_champion_gate の検証で報告する）]
// }
kadoka::best::GateInput make_katai_gate_input(const kadoka::best::EvaluationSummary& champion,
                                              const kadoka::best::EvaluationSummary& candidate,
                                              const std::uint64_t min_games) {
    kadoka::best::GateInput input;
    input.champion = champion;
    input.candidate = candidate;
    input.thresholds.min_games_champion = min_games;
    input.thresholds.min_games_candidate = min_games;
    input.thresholds.min_score_rate = 0.5; // 仮の値 #201（実測後に定める）
    input.thresholds.min_rating_margin = 0.0;
    // 悪化を許さない指標。過剰防御率と千日手率の上限は、ゲートが絶対値の条件を持たないため未了（#201）
    input.thresholds.safety_rules = {
        {"major_blunder_rate", kadoka::best::MetricDirection::lower_is_better, 0.0},
        {"catastrophic_rate", kadoka::best::MetricDirection::lower_is_better, 0.0},
    };
    input.policy.rule = kadoka::best::PromotionRule::score_rate;
    input.policy.require_safety_metrics = true;
    return input;
}

// {
//   責務: [evaluate_katai_gate: 防御 Profile と対局結果から作った集計を、汎用の昇格ゲートで判定する],
//   処理: [1: make_katai_gate_input で入力を作る] [2: evaluate_champion_gate で判定する],
//   引数: [champion: 公式の集計] [candidate: 候補の集計] [min_games: 最少の対局数],
//   戻り値: [evaluation: 入力の問題点と、問題が無ければ決定],
//   副作用: [なし],
//   エラー: [なし]
// }
kadoka::best::GateEvaluation evaluate_katai_gate(const kadoka::best::EvaluationSummary& champion,
                                                 const kadoka::best::EvaluationSummary& candidate,
                                                 const std::uint64_t min_games) {
    return kadoka::best::evaluate_champion_gate(make_katai_gate_input(champion, candidate, min_games));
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
    if (candidate.over_defense_rate > champion.over_defense_rate) {
        result.verdict = GateVerdict::keep_champion;
        result.reasons.push_back("過剰防御率が Champion より悪化した");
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
    out << "過剰防御率\t" << champion.over_defense_rate << "\t" << candidate.over_defense_rate << "\n";
    out << "予算超過の未検出数\t" << champion.win_undetermined << "\t" << candidate.win_undetermined << "\n";
    out << "平均選択時間(ms)\t" << champion.mean_inference_ms << "\t" << candidate.mean_inference_ms << "\n";
    out << "Elo\t" << elo_text(champion.elo) << "\t" << elo_text(candidate.elo) << "\n";
    out << "生存手数\t" << elo_text(champion.survival_moves) << "\t" << elo_text(candidate.survival_moves) << "\n";
    out << "千日手率\t" << elo_text(champion.repetition_rate) << "\t" << elo_text(candidate.repetition_rate) << "\n";
    out << "判定: " << gate_verdict_name(result.verdict) << "\n";
    for (const std::string& reason : result.reasons)
        out << "理由: " << reason << "\n";
    return out.str();
}

} // namespace kadoka::katai
