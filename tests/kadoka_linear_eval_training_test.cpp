#include "kadoka/linear_eval/training.hpp"
#include "kadoka/movegen.hpp"

#include <cmath>
#include <filesystem>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::linear_eval;
using kadoka::shogi::Position;

/* {
  "責務": ["require: 条件が偽なら失敗させる"],
  "引数": ["condition: 期待条件", "message: 理由"],
  "エラー": ["偽なら runtime_error"]
} */
void require(const bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": ["random_weights: 検査用の乱数の重みを作る"],
  "引数": ["spec: 特徴の指定"],
  "戻り値": ["重み"]
} */
LinearEvaluator random_weights(const FeatureSpec& spec) {
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> value(-10.0, 10.0);
    std::vector<double> weights(feature_count(spec));
    for (double& w : weights) {
        w = value(rng);
    }
    return LinearEvaluator(std::move(weights));
}

/* {
  "責務": ["test_features: 先後反転で符号が反転し、乱数対局で差分と全計算が一致することを検査する"]
} */
void test_features() {
    const std::string black = "4k4/9/9/9/9/9/2P6/9/4K4 b G 1";
    const std::string mirrored = "4k4/9/6p2/9/9/9/9/9/4K4 w g 1";
    for (const FeatureSet set : {FeatureSet::material, FeatureSet::material_kkp, FeatureSet::material_kkp_kpp}) {
        const FeatureSpec spec{set, 4096};
        const LinearEvaluator weights = random_weights(spec);
        const double a = weights.evaluate(extract_features(Position::from_sfen(black), spec));
        const double b = weights.evaluate(extract_features(Position::from_sfen(mirrored), spec));
        require(std::fabs(a + b) < 1e-9, "先後反転で符号が反転する");
        std::mt19937 rng(11);
        Position position = Position::startpos();
        IncrementalPositionScore score(weights, spec, position);
        for (int ply = 0; ply < 120; ++ply) {
            const auto moves = kadoka::shogi::generate_legal_moves(position);
            if (moves.empty()) {
                break;
            }
            position = position.after_move(moves[rng() % moves.size()]);
            score.update(position);
            require(std::fabs(score.score() - weights.evaluate(extract_features(position, spec))) < 1e-6,
                    "差分更新は全計算と一致する");
        }
    }
    const LinearEvaluator material = material_weights({});
    require(std::fabs(material.evaluate(extract_features(Position::from_sfen(black), {})) - 700.0) < 1e-9,
            "駒価値は歩100と持ち駒の金600");
}

/* {
  "責務": ["teacher_text: 検査用の教師棋譜を作る"],
  "戻り値": ["5局（うち1行は不合法手）"]
} */
std::string teacher_text() {
    const char* lines[] = {"startpos moves 7g7f 3c3d 2g2f", "startpos moves 2g2f 8c8d 2f2e",
                           "startpos moves 5g5f 5c5d 2h5h", "startpos moves 7g7f 8c8d 6i7h",
                           "startpos moves 1g1f 9c9d 1f1e"};
    std::string text = "# comment\n";
    for (int i = 0; i < 5; ++i) {
        text += "g" + std::to_string(i) + "\ttest\tself-made\tunknown\t1.0\t" + lines[i] + "\n";
    }
    return text + "bad\ttest\tself-made\tunknown\t1.0\tstartpos moves 1a1b\n";
}

/* {
  "責務": ["test_training: 読み込み、分割、PV抽出、学習、checkpoint再開、ablationを検査する"]
} */
void test_training() {
    std::istringstream input(teacher_text());
    const TeacherLoad load = load_teacher_games(input);
    require(load.games.size() == 5 && load.errors.size() == 1, "不合法手の行だけ除く");

    TrainerConfig config;
    config.extraction.depth = 1;
    config.ratios = {0.6, 0.2, 0.2};
    config.spec = {FeatureSet::material_kkp, 1024};
    const DataSplit split = split_positions(load.games, config.split_seed, config.ratios);
    require(!split.train.empty() && !split.holdout.empty() && split.duplicates_removed > 0,
            "分割し、初期局面の重複を除く");

    const std::vector<Position> history{load.games[0].positions[0]};
    const TrainingSample sample =
        extract_sample(material_weights(config.spec), config.spec, history, load.games[0].moves[0], {2, 100000, 4});
    require(sample.excluded == ExclusionReason::none && sample.alternatives.size() == 4 &&
                sample.legal_alternatives == 29,
            "代替手を4個に絞り、合法手数を記録する");
    require(extract_sample(material_weights(config.spec), config.spec, history, load.games[0].moves[0], {2, 1, 4})
                    .excluded == ExclusionReason::incomplete,
            "局面数の上限は未完了として除く");

    Trainer trainer(load.games, config);
    const DatasetMetrics initial = trainer.evaluate_split(trainer.split().train);
    const GenerationReport report = trainer.run_generation();
    require(report.generation == 1 && report.update_norm > 0.0, "重みが更新される");
    require(report.train.mean_loss < initial.mean_loss, "学習集合の損失が下がる");

    const std::filesystem::path path = std::filesystem::current_path() / "kadoka_linear_eval_test.ckpt";
    std::filesystem::remove(path);
    trainer.save(path);
    Trainer resumed(load.games, config);
    resumed.load(path);
    require(resumed.weights().weights() == trainer.weights().weights(), "checkpoint から重みを復元する");
    require(resumed.run_generation().generation == 2, "世代を引き継ぐ");
    TrainerConfig other = config;
    other.tau = 100.0;
    bool rejected = false;
    try {
        Trainer(load.games, other).load(path);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    std::filesystem::remove(path);
    require(rejected, "設定が違う checkpoint は拒否する");

    config.epochs = 1;
    require(run_ablation(load.games, config, 1).size() == 3, "3段階を比べる");
}

/* {
  "責務": ["test_engine_and_champion: 合法手を返す Engine、Registry 登録、昇格と rollback を検査する"]
} */
void test_engine_and_champion() {
    const FeatureSpec spec{};
    KirikawaEngine engine(material_weights(spec), spec, 2);
    kadoka::shogi::SearchLimits limits;
    limits.node_limit = 1;
    const auto result = engine.search(Position::startpos(), limits);
    require(result.action == kadoka::shogi::EngineAction::Move && result.best_move.to.valid() &&
                result.info == "stopped_by_limit",
            "上限が小さくても合法手を返す");
    kadoka::best::ParticipantRegistry registry;
    registry.register_participant(make_kirikawa_participant(spec, "g1", 2));
    require(registry.participants().size() == 1, "Registry へ登録できる");

    ChampionLineage lineage("g0");
    kadoka::best::GateInput gate;
    gate.champion.model = {"kirikawa-g0", "g0"};
    gate.candidate.model = {"kirikawa-g1", "g1"};
    gate.champion.games = gate.candidate.games = 10;
    gate.champion.wins = 4;
    gate.champion.losses = 6;
    gate.candidate.wins = 8;
    gate.candidate.losses = 2;
    gate.candidate.rating = 1600.0;
    gate.thresholds.min_games_champion = gate.thresholds.min_games_candidate = 10;
    gate.thresholds.min_score_rate = 0.55;
    gate.policy.require_safety_metrics = false;
    require(!lineage.try_promote(gate, 0.5, 0.5, 0.01), "holdout が改善しなければ昇格しない");
    require(lineage.try_promote(gate, 0.5, 0.6, 0.01) && lineage.champion() == "g1", "条件を満たせば昇格する");
    require(ChampionLineage::deserialize(lineage.serialize()).champion() == "g1", "系譜を復元する");
    require(lineage.rollback() && lineage.champion() == "g0" && !lineage.rollback(), "rollback できる");
}

} /* namespace */

/* {
  "責務": ["main: 全検査を実行する"],
  "戻り値": ["成功は0、失敗は1"]
} */
int main() {
    try {
        test_features();
        test_training();
        test_engine_and_champion();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
