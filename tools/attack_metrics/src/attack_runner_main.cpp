#include "kadoka/attack_metrics/attack_runner.hpp"

#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

namespace attack = kadoka::attack_metrics;
namespace ab = kadoka::alpha_beta;

/* {
  "責務": "値が無ければ n/a、あれば数値の文字列にする",
  "引数": {"value": "指標の値"},
  "戻り値": "表示用の文字列"
} */
std::string text(const std::optional<double>& value) {
    return value ? std::to_string(*value) : "n/a";
}

/* {
  "責務": "基準と候補の指標を、指標名・基準・候補のタブ区切りで出力する",
  "引数": {"base": "基準探索の集計", "candidate": "候補の集計"},
  "戻り値": "なし",
  "副作用": "標準出力へ書く"
} */
void print(const attack::AttackMetrics& base, const attack::AttackMetrics& candidate) {
    const auto row = [](const std::string& name, const std::string& left, const std::string& right) {
        std::cout << name << '\t' << left << '\t' << right << '\n';
    };
    row("metric", "baseline", "candidate");
    row("n_records", std::to_string(base.n_records), std::to_string(candidate.n_records));
    row("win_count", std::to_string(base.win_count), std::to_string(candidate.win_count));
    row("unknown_count", std::to_string(base.unknown_count), std::to_string(candidate.unknown_count));
    row("known_win_count", std::to_string(base.known_win_count), std::to_string(candidate.known_win_count));
    row("known_win_unknown_count", std::to_string(base.known_win_unknown_count),
        std::to_string(candidate.known_win_unknown_count));
    row("win_conversion_rate", text(base.win_conversion_rate), text(candidate.win_conversion_rate));
    const auto interval = [](const std::optional<attack::Interval>& value) {
        return value ? std::to_string(value->low) + ".." + std::to_string(value->high) : std::string("n/a");
    };
    row("win_conversion_ci95", interval(base.win_conversion_ci95), interval(candidate.win_conversion_ci95));
    row("mate_detection_rate", text(base.mate_detection_rate), text(candidate.mate_detection_rate));
    row("mate_accuracy", text(base.mate_accuracy), text(candidate.mate_accuracy));
    row("false_proof_rate", text(base.false_proof_rate), text(candidate.false_proof_rate));
    row("attack_failure_rate", text(base.attack_failure_rate), text(candidate.attack_failure_rate));
    row("mean_win_plies", text(base.mean_win_plies), text(candidate.mean_win_plies));
    row("mean_nodes", text(base.mean_nodes), text(candidate.mean_nodes));
    row("mean_time_ms", text(base.mean_time_ms), text(candidate.mean_time_ms));
}

} // namespace

/* {
  "責務": "固定 SFEN 集合で基準探索と候補を実行し、指標を比べて出力する",
  "引数": {"argv": "局面ファイル、続いて任意の --candidate-depth N と --candidate-evaluator material|king-safety"},
  "戻り値": "成功は 0、引数や入力の誤りは 2",
  "副作用": "標準出力と標準エラーへ書く"
} */
int main(const int argc, char** argv) {
    try {
        if (argc < 2 || argc % 2 != 0)
            throw std::invalid_argument("使い方: kadoka_attack_metrics_runner <局面.tsv> [--candidate-depth N] "
                                        "[--candidate-evaluator material|king-safety]");
        std::map<std::string, std::string> options{{"--candidate-depth", "1"}, {"--candidate-evaluator", "material"}};
        for (int i = 2; i + 1 < argc; i += 2) {
            if (!options.contains(argv[i]))
                throw std::invalid_argument(std::string("不明な引数です: ") + argv[i]);
            options[argv[i]] = argv[i + 1];
        }
        const std::string& evaluator_name = options["--candidate-evaluator"];
        if (evaluator_name != "material" && evaluator_name != "king-safety")
            throw std::invalid_argument("不明な評価関数です: " + evaluator_name);

        std::ifstream file(argv[1]);
        if (!file)
            throw std::invalid_argument(std::string("局面ファイルを開けません: ") + argv[1]);
        const auto positions = attack::load_positions(file);

        const ab::MaterialEvaluator material;
        const ab::KingSafetyEvaluator king_safety;
        const ab::Evaluator& candidate_evaluator =
            evaluator_name == "material" ? static_cast<const ab::Evaluator&>(material) : king_safety;

        // 基準探索は深さ3、守備側は深さ2の固定条件。時間上限は使わず再現できるようにする
        ab::SearchOptions base_options;
        ab::SearchOptions candidate_options;
        candidate_options.max_depth = std::stoi(options["--candidate-depth"]);
        ab::SearchOptions defender_options;
        defender_options.max_depth = 2;
        constexpr int kMaxPlies = 32;

        const auto defender = attack::make_search_policy(material, defender_options);
        const auto base =
            attack::run_positions(positions, attack::make_search_policy(material, base_options), defender, kMaxPlies);
        const auto candidate = attack::run_positions(
            positions, attack::make_search_policy(candidate_evaluator, candidate_options), defender, kMaxPlies);
        print(attack::compute_attack_metrics(base), attack::compute_attack_metrics(candidate));
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
    return 0;
}
