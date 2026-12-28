#include "kadoka/linear_eval/league.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <filesystem>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::linear_eval;
using kadoka::shogi::Position;
namespace best = kadoka::best;

/* {
  "責務": ["require: 条件が偽なら失敗にする"],
  "引数": ["condition: 期待条件", "message: 理由"],
  "戻り値": ["なし"],
  "エラー": ["runtime_error"]
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": ["kAll: 全特徴群"]
} */
constexpr FeatureGroups kAll{true, true, true, true};

/* {
  "責務": ["test_features: 先後対称性、差分更新と全再計算の一致、保存と量子化を検証する"],
  "引数": ["なし"],
  "戻り値": ["なし"]
} */
void test_features() {
    // 先後を入れ替えて180度回した2局面は、手番側視点の値と特徴が一致または反転する。
    const Position a = Position::from_sfen("4k4/9/9/9/9/2P6/9/9/4K3R b G 1");
    const Position b = Position::from_sfen("r3k4/9/9/6p2/9/9/9/9/4K4 w g 1");
    const KeyedFeatures fa = extract_features(a, kAll);
    KeyedFeatures fb = extract_features(b, kAll);
    for (auto& entry : fb)
        entry.second = -entry.second;
    require(!fa.empty() && fa == fb, "先後対称性が崩れています");
    require(extract_features(Position::startpos(), kAll).empty(), "初期局面の特徴は相殺されます");

    LinearModel model = LinearModel::material_baseline(kAll);
    std::mt19937 rng(7);
    Position position = Position::startpos();
    KeyedFeatures features = extract_features(position, model.groups());
    double score = 0.0;
    for (int ply = 0; ply < 80; ++ply) {
        const auto moves = kadoka::shogi::generate_legal_moves(position);
        if (moves.empty())
            break;
        position = position.after_move(moves[rng() % moves.size()]);
        const KeyedFeatures next = extract_features(position, model.groups());
        const KeyedFeatures delta = diff_features(features, next);
        for (const auto& [key, value] : delta) {
            if (model.weight(key) == 0.0 && key != material_key(kadoka::shogi::PieceType::Pawn))
                model.set_weight(key, static_cast<double>(rng() % 9) - 4.0);
        }
        features = next;
        score = model.value_of(features);
        double incremental = model.value_of(extract_features(position, model.groups()));
        require(std::fabs(score - incremental) < 1e-9, "全再計算が一致しません");
        const double stm = position.side_to_move() == kadoka::shogi::Color::Black ? score : -score;
        require(std::fabs(stm - model.evaluate(position)) < 1e-9, "高速経路と集約経路が一致しません");
    }
    // 固定した重みで、差分の積み上げが全再計算と一致する。
    Position walk = Position::startpos();
    KeyedFeatures before = extract_features(walk, model.groups());
    double running = model.value_of(before);
    for (int ply = 0; ply < 40; ++ply) {
        const auto moves = kadoka::shogi::generate_legal_moves(walk);
        if (moves.empty())
            break;
        walk = walk.after_move(moves[rng() % moves.size()]);
        const KeyedFeatures next = extract_features(walk, model.groups());
        running += model.value_of(diff_features(before, next));
        before = next;
        require(std::fabs(running - model.value_of(before)) < 1e-6, "差分更新が一致しません");
    }
    const LinearModel restored = LinearModel::deserialize(model.serialize());
    require(restored.weights() == model.weights() && restored.keys() == model.keys(), "保存と復元が一致しません");
    require(std::fabs(model.quantize(1.0).evaluate(walk) - model.evaluate(walk)) < 1e-9, "整数重みの量子化で値が変化");

    KirikawaEngine engine(LinearModel::material_baseline(), 2, 5000);
    const auto result = engine.search(Position::startpos(), kadoka::shogi::SearchLimits{});
    require(
        kadoka::shogi::move_from_usi(Position::startpos(), kadoka::shogi::move_to_usi(result.best_move)).has_value(),
        "Engine が合法手を返しません");
}

/* {
  "責務": ["games: 短い教師棋譜を作る"],
  "引数": ["なし"],
  "戻り値": ["棋譜"]
} */
std::vector<TeacherGame> games() {
    const TeacherSource source{"selfplay", "test-fixture", "CC0", "fixture", 0, 1.0};
    const char* lines[] = {"position startpos moves 7g7f 3c3d 2g2f", "position startpos moves 2g2f 8c8d",
                           "position startpos moves 5g5f 3c3d", "position startpos moves 7g7f 8c8d"};
    std::vector<TeacherGame> result;
    for (int i = 0; i < 4; ++i)
        result.push_back(parse_usi_position_line("g" + std::to_string(i), lines[i], source));
    return result;
}

/* {
  "責務": ["test_learning: 抽出、損失の減少、分割、checkpoint 再開を検証する"],
  "引数": ["なし"],
  "戻り値": ["なし"]
} */
void test_learning() {
    RunnerOptions options;
    options.extraction.search = {1, 2, 100000};
    options.extraction.hard_alternatives = 3;
    options.extraction.random_alternatives = 1;
    options.train.epochs = 3;
    options.train.learning_rate = 1000.0;

    LinearModel model = LinearModel::material_baseline();
    const auto extracted = extract_samples(model, games(), options.extraction, 0);
    require(extracted.samples.size() == 9 && extracted.exclusions.empty(), "抽出件数が違います");
    const auto before = evaluate_samples(model, extracted.samples, options.train.tau);
    train_fixed_pv(model, extracted.samples, options.train);
    const auto after = evaluate_samples(model, extracted.samples, options.train.tau);
    require(after.loss < before.loss, "損失が減りません");

    auto bad = games();
    bad[0].moves = {"7g7e"};
    const auto rejected = extract_samples(model, {bad[0]}, options.extraction, 0);
    require(rejected.samples.empty() && rejected.exclusions.at(0).reason == "illegal_teacher",
            "不合法手を除外しません");
    require(remove_seen_positions(extracted.samples, extracted.samples).empty(), "重複局面が残ります");

    const DataSplit split = split_games(games(), 3, {0.5, 0.25, 0.25});
    require(split.training.size() == 2 && split.validation.size() == 1 && split.holdout.size() == 1, "分割が違います");

    const auto dir = std::filesystem::current_path() / "kirikawa_test_ckpt";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    options.checkpoint_dir = dir;
    options.generations = 2;
    LinearModel full = LinearModel::material_baseline();
    require(run_training(full, split, options).size() == 2, "世代数が違います");
    ResumeState resumed = resume_training_state(dir / "gen-1.ckpt", options, LinearModel::material_baseline());
    require(resumed.generation == 1, "世代が復元されません");
    options.checkpoint_dir.clear();
    run_training(resumed.model, split, options, resumed.generation);
    for (const auto key : full.keys())
        require(std::fabs(full.weight(key) - resumed.model.weight(key)) < 1e-9, "再開結果が一致しません");
    auto other = options;
    other.dataset_version = "other";
    bool thrown = false;
    try {
        static_cast<void>(resume_training_state(dir / "gen-1.ckpt", other, LinearModel::material_baseline()));
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    require(thrown, "データ版の不一致を拒否しません");
    std::filesystem::remove_all(dir);

    const auto rows = run_ablation({{true, false, false, false}, {true, true, true, true}}, split, options);
    require(rows.size() == 2 && rows[1].speed.parameters > rows[0].speed.parameters &&
                rows[0].speed.evaluations_per_second > 0.0,
            "ablation の結果が不正です");
}

/* {
  "責務": ["test_league: 対局、昇格、据え置き、rollback、リーグ登録を検証する"],
  "引数": ["なし"],
  "戻り値": ["なし"]
} */
void test_league() {
    const LinearModel champion = LinearModel::material_baseline();
    LinearModel candidate = champion;
    candidate.set_weight(material_key(kadoka::shogi::PieceType::Pawn), 120.0);
    const MatchOptions options{1, 2000, {}, 6};
    const std::vector<std::string> openings{Position::startpos().to_sfen()};

    ChampionLineage lineage("v1", champion);
    best::ParticipantRegistry registry;
    best::GateThresholds thresholds;
    thresholds.min_games_champion = 100;
    thresholds.min_games_candidate = 100;
    best::GatePolicy policy;
    policy.require_safety_metrics = false;
    const auto short_run =
        evaluate_and_promote(lineage, registry, candidate, "v2", openings, options, thresholds, policy);
    require(short_run.evaluation.decision.has_value() && !short_run.promoted && lineage.current().version == "v1",
            "対局不足で昇格しました");
    require(registry.participants().size() == 2, "リーグ登録がありません");

    // 6手では引き分けになるので、得点率 0.5 と rating 差 -1 以上を条件にすると昇格する。
    thresholds.min_games_champion = 2;
    thresholds.min_games_candidate = 2;
    thresholds.min_score_rate = 0.5;
    thresholds.min_rating_margin = -1.0;
    const auto promoted =
        evaluate_and_promote(lineage, registry, candidate, "v2", openings, options, thresholds, policy);
    require(promoted.promoted && lineage.current().version == "v2", "昇格しません");
    require(lineage.rollback() && lineage.current().version == "v1" && !lineage.rollback(), "rollback が不正です");
}

} /* namespace */

/* {
  "責務": ["main: 全試験を実行する"],
  "引数": ["なし"],
  "戻り値": ["成功は0、失敗は1"]
} */
int main() {
    try {
        test_features();
        test_learning();
        test_league();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
