#include "kadoka/tadashi/benchmark.hpp"
#include "kadoka/tadashi/feedback_training.hpp"
#include "kadoka/tadashi/legality_network.hpp"

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::tadashi;

namespace {

// {
//   責務: [print_confusion: 対応表の指標を1行に出す],
//   引数: [label: 行の名前] [counts: 対応表]
// }
void print_confusion(const std::string& label, const ConfusionCounts& counts) {
    std::cout << label << " precision=" << counts.precision() << " recall=" << counts.recall()
              << " illegal_rejection=" << counts.illegal_rejection()
              << " n=" << (counts.tp + counts.fp + counts.fn + counts.tn) << "\n";
}

// {
//   責務: [print_evaluation: 評価報告を見出しつきで出す（盤面分布ごと）],
//   引数: [label: 分布の名前] [report: 評価報告]
// }
void print_evaluation(const std::string& label, const EvaluationReport& report) {
    std::cout << "== " << label << " positions=" << report.positions << "\n";
    print_confusion("  overall", report.overall);
    std::cout << "  raw_proposal_legality_rate=" << report.proposal_legality_rate << " draws=" << report.proposal_draws
              << " ece=" << report.expected_calibration_error << "\n";
    for (const auto& [category, counts] : report.by_category) {
        print_confusion("  category " + category, counts);
    }
}

} // namespace

// {
//   責務: [main: 段階学習・未学習分布の評価・反事実・規則被覆・チェックポイント往復を1回の実験として実行する],
//   引数: [argv: 隠れ層の幅、1段階あたりの局面数、チェックポイントの出力先、合法の損失重み、探索率（後ろ3つは省略可）],
//   戻り値: [終了コード]
// }
int main(int argc, char** argv) {
    const std::size_t hidden = argc > 1 ? std::strtoul(argv[1], nullptr, 10) : 64;
    const std::size_t per_stage = argc > 2 ? std::strtoul(argv[2], nullptr, 10) : 200;
    const std::string checkpoint_path = argc > 3 ? argv[3] : "";
    const float legal_weight = argc > 4 ? std::strtof(argv[4], nullptr) : 50.0f; // Issue #318: 既定を 1 から 50 へ変更
    const float exploration = argc > 5 ? std::strtof(argv[5], nullptr) : 0.5f; // Issue #318: 既定を 0.1 から 0.5 へ変更

    // 学習は局面の分布だけを変える（段階順）。OOD は学習に使わない段階で評価する。
    const std::vector<CurriculumStage> training_stages{CurriculumStage::Sparse,  CurriculumStage::SinglePiece,
                                                       CurriculumStage::Capture, CurriculumStage::Promotion,
                                                       CurriculumStage::Drop,    CurriculumStage::PawnRestriction};
    const std::vector<CurriculumStage> ood_stages{CurriculumStage::Check, CurriculumStage::RareEdge,
                                                  CurriculumStage::FullGame};

    LegalityNetwork network(NetworkConfig{hidden, 1, 0.1f});
    FeedbackConfig config;
    config.seed = 17;
    config.exploration_rate = exploration;
    config.legal_loss_weight = legal_weight;
    FeedbackTrainer trainer(network, config);
    std::size_t stage_index = 0;
    for (CurriculumStage stage : training_stages) {
        const std::vector<Position> positions = generate_positions(stage, per_stage, 100 + stage_index++);
        const TrainingReport report = trainer.train(positions);
        std::cout << "train stage=" << static_cast<int>(stage) << " positions=" << report.positions
                  << " proposals=" << report.proposals << " legal=" << report.legal_proposals
                  << " exhausted=" << report.exhausted_positions << " baseline=" << report.final_baseline << "\n";
    }

    std::vector<Position> heldout;
    for (CurriculumStage stage : training_stages) {
        const std::vector<Position> part =
            generate_positions(stage, per_stage / 4 + 1, 5000 + static_cast<std::uint64_t>(stage));
        heldout.insert(heldout.end(), part.begin(), part.end());
    }
    print_evaluation("in-distribution held-out", evaluate_legality(network, heldout, 20, 9, 1.0f));

    std::vector<Position> ood;
    for (CurriculumStage stage : ood_stages) {
        const std::vector<Position> part =
            generate_positions(stage, per_stage / 4 + 1, 9000 + static_cast<std::uint64_t>(stage));
        ood.insert(ood.end(), part.begin(), part.end());
    }
    print_evaluation("OOD procedural", evaluate_legality(network, ood, 20, 10, 1.0f));

    const CounterfactualReport counterfactual = counterfactual_suite(network, heldout, 12);
    std::cout << "counterfactual pairs=" << counterfactual.pairs << " flipped=" << counterfactual.flipped_actions
              << " accuracy=" << counterfactual.accuracy << "\n";
    const RareRuleCoverage coverage = rare_rule_coverage(ood);
    for (const auto& [rule, count] : coverage.counts) {
        std::cout << "rare_rule " << rule << " positions=" << count << "\n";
    }
    std::cout << "rare_rule covered=" << coverage.covered << " of " << coverage.total << "\n";

    if (!checkpoint_path.empty()) {
        const std::string text = network.serialize();
        std::ofstream(checkpoint_path) << text;
        const LegalityNetwork restored = LegalityNetwork::deserialize(text);
        std::cout << "checkpoint bytes=" << text.size() << " roundtrip_exact=" << (restored.serialize() == text)
                  << "\n";
    }
    return 0;
}
