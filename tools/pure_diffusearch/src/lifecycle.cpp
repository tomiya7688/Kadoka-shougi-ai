#include "kadoka/diffusearch/lifecycle.hpp"

#include "kadoka/ai_package/manifest_permissions.hpp"
#include "kadoka/movegen.hpp"

#include <fstream>
#include <iterator>
#include <memory>
#include <numeric>
#include <sstream>
#include <stdexcept>

namespace kadoka::shogi::diffusearch {

namespace {

/*
{
  "責務": { "make_openings": "開始局面から seed 付きで無作為に指した局面を作る" },
  "引数": { "count": "数", "plies": "手数", "seed": "seed" },
  "戻り値": { "openings": "局面。合法手が尽きたらそこで止める" }
}
*/
std::vector<Position> make_openings(std::uint32_t count, std::uint32_t plies, std::uint64_t seed) {
    std::vector<Position> openings;
    std::uint64_t state = seed;
    for (std::uint32_t index = 0; index < count; ++index) {
        Position position = Position::startpos();
        for (std::uint32_t ply = 0; ply < plies; ++ply) {
            const std::vector<Move> legal = generate_legal_moves(position);
            if (legal.empty()) {
                break;
            }
            state = state * 6364136223846793005ULL + 1442695040888963407ULL;
            position = position.after_move(legal[static_cast<std::size_t>((state >> 33) % legal.size())]);
        }
        openings.push_back(position);
    }
    return openings;
}

/*
{
  "責務": { "write_file": "文字列を 1 ファイルへ書く" },
  "引数": { "path": "保存先", "text": "内容" },
  "エラー": { "std::runtime_error": "書き込めない" }
}
*/
void write_file(const std::filesystem::path& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
    out.close();
    if (!out) {
        throw std::runtime_error("diffusearch package file cannot be written: " + path.string());
    }
}

/*
{
  "責務": { "read_file": "1 ファイルを読む" },
  "引数": { "path": "読む先" },
  "戻り値": { "text": "内容" },
  "エラー": { "std::runtime_error": "読めない" }
}
*/
std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("diffusearch package file cannot be read: " + path.string());
    }
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

} // namespace

/*
{
  "責務": { "records_from_game": "1 局の棋譜から各手番局面の学習系列を作る" },
  "引数": { "start": "開始局面", "moves": "棋譜", "layout": "配置", "meta": "出典情報" },
  "戻り値": { "records": "系列" }
}
*/
std::vector<SequenceRecord> records_from_game(const Position& start, std::span<const Move> moves,
                                              const FutureLayout& layout, const SequenceRecord& meta) {
    std::vector<SequenceRecord> records;
    Position position = start;
    for (std::size_t ply = 0; ply < moves.size(); ++ply) {
        SequenceRecord record = build_record_from_moves(position, moves.subspan(ply), layout, meta);
        record.ply = static_cast<std::uint32_t>(ply);
        records.push_back(std::move(record));
        position = position.after_move(moves[ply]);
    }
    return records;
}

/*
{
  "責務": { "run_self_play_cycle": "自己対局・候補学習・昇格判定を 1 周行う" },
  "引数": { "champion": "現行モデル", "extra": "追加系列", "config": "設定" },
  "戻り値": { "result": "結果" },
  "エラー": { "std::invalid_argument": "設定または学習系列が不正" }
}
*/
CycleResult run_self_play_cycle(const DiffusionModel& champion, std::span<const SequenceRecord> extra,
                                const CycleConfig& config) {
    if (config.self_play_games == 0 || config.gate_openings == 0 || config.max_plies == 0) {
        throw std::invalid_argument("diffusearch cycle needs self-play games, gate openings and plies");
    }
    const auto champion_model = std::make_shared<const DiffusionModel>(champion);
    DiffuSearchEngine champion_engine(champion_model, config.inference);
    runtime::MatchLimits limits;
    limits.max_plies = config.max_plies;
    CycleResult result{{}, champion, {}, false};

    const std::vector<Position> self_openings =
        make_openings(config.self_play_games, config.opening_plies, config.seed);
    for (std::size_t game = 0; game < self_openings.size(); ++game) {
        const runtime::MatchResult played =
            runtime::run_headless_match(champion_engine, champion_engine, self_openings[game], limits);
        SequenceRecord meta;
        meta.game_id = "selfplay-" + std::to_string(config.seed) + "-" + std::to_string(game);
        meta.source = DataSource::SelfPlay;
        meta.teacher_id = champion.fingerprint();
        meta.teacher_budget = "passes=" + std::to_string(config.inference.passes) +
                              " samples=" + std::to_string(config.inference.samples);
        meta.synthetic = true;
        for (SequenceRecord& record :
             records_from_game(self_openings[game], played.accepted_moves, champion.config().layout, meta)) {
            result.records.push_back(std::move(record));
        }
    }

    std::vector<SequenceRecord> training = result.records;
    training.insert(training.end(), extra.begin(), extra.end());
    std::vector<std::size_t> indices(training.size());
    std::iota(indices.begin(), indices.end(), std::size_t{0});
    (void)train_model(result.candidate, training, indices, config.train);

    DiffuSearchEngine candidate_engine(std::make_shared<const DiffusionModel>(result.candidate), config.inference);
    std::vector<best::MatchOutcome> candidate_outcomes;
    std::vector<best::MatchOutcome> champion_outcomes;
    double candidate_illegal = 0.0;
    double champion_illegal = 0.0;
    // 学習に使った開始局面と重ならないよう、判定は別の seed で開始局面を作る
    for (const Position& opening : make_openings(config.gate_openings, config.opening_plies, ~config.seed)) {
        for (const bool candidate_black : {true, false}) {
            Engine& black = candidate_black ? candidate_engine : champion_engine;
            Engine& white = candidate_black ? champion_engine : candidate_engine;
            const runtime::MatchResult played = runtime::run_headless_match(black, white, opening, limits);
            const league::GameResult outcome =
                played.outcome.result == runtime::GameResult::BlackWin   ? league::GameResult::black_win
                : played.outcome.result == runtime::GameResult::WhiteWin ? league::GameResult::white_win
                                                                         : league::GameResult::draw;
            candidate_outcomes.push_back({candidate_black, outcome});
            champion_outcomes.push_back({!candidate_black, outcome});
            candidate_illegal += candidate_black ? played.black_illegal_outputs : played.white_illegal_outputs;
            champion_illegal += candidate_black ? played.white_illegal_outputs : played.black_illegal_outputs;
        }
    }

    best::GateInput gate;
    // gate は公式と候補のモデル ID が同じ入力を拒否するため、役割を付けて区別する
    const std::string id(kDiffuSearchRegistryId);
    gate.champion = best::tally_match_results({id + "-champion", champion.fingerprint()}, champion_outcomes, 1500.0,
                                              {{"illegal_outputs", champion_illegal}});
    gate.candidate = best::tally_match_results({id + "-candidate", result.candidate.fingerprint()}, candidate_outcomes,
                                               1500.0, {{"illegal_outputs", candidate_illegal}});
    gate.thresholds.min_games_champion = static_cast<std::uint64_t>(config.gate_openings) * 2U;
    gate.thresholds.min_games_candidate = gate.thresholds.min_games_champion;
    gate.thresholds.min_score_rate = config.min_score_rate;
    gate.thresholds.safety_rules.push_back({"illegal_outputs", best::MetricDirection::lower_is_better, 0.0});
    gate.policy.rule = best::PromotionRule::score_rate;
    const best::GateEvaluation evaluation = best::evaluate_champion_gate(gate);
    if (!evaluation.decision) {
        throw std::invalid_argument("diffusearch champion gate rejected its input");
    }
    result.decision = *evaluation.decision;
    result.promoted = result.decision.decision == best::GateDecisionKind::promote;
    return result;
}

/*
{
  "責務": { "run_ablation_sweep": "H・幅・順伝播回数・条件の組を同じ保留系列で比べる" },
  "引数": { "teacher": "教師", "config": "範囲" },
  "戻り値": { "rows": "指標" },
  "エラー": { "std::invalid_argument": "候補が空、または保留が空" }
}
*/
std::vector<SweepRow> run_ablation_sweep(const MoveTeacher& teacher, const SweepConfig& config) {
    if (config.horizons.empty() || config.hidden_widths.empty() || config.passes.empty()) {
        throw std::invalid_argument("diffusearch sweep needs horizons, widths and passes");
    }
    struct Arm {
        const char* name;
        InferenceConfig inference;
    };
    std::vector<Arm> arms(6);
    arms[0].name = "baseline";
    arms[1].name = "block_future";
    arms[1].inference.ablation = FutureAblation::BlockFuture;
    arms[2].name = "shuffle_future";
    arms[2].inference.ablation = FutureAblation::ShuffleFuture;
    arms[3].name = "autoregressive";
    arms[3].inference.decode_order = DecodeOrder::LeftToRight;
    arms[4].name = "replay_constrained";
    arms[4].inference.consistency = FutureConsistency::ReplayConstrained;
    arms[5].name = "replay_rerank";
    arms[5].inference.samples = 4;
    arms[5].inference.sample_selection = SampleSelection::ReplayRerank;

    std::vector<SweepRow> rows;
    for (const std::uint32_t horizon : config.horizons) {
        TeacherDatasetOptions options = config.teacher;
        options.layout = FutureLayout{config.variant, horizon};
        const std::vector<SequenceRecord> records = generate_teacher_dataset(teacher, options);
        const DatasetSplit split = split_by_game(records, 0, config.holdout_percent, options.seed);
        if (split.train.empty() || split.holdout.empty()) {
            throw std::invalid_argument("diffusearch sweep split has an empty side");
        }
        for (const std::uint32_t hidden : config.hidden_widths) {
            DiffusionModel model({options.layout, hidden, options.seed, config.mixing});
            (void)train_model(model, records, split.train, config.train);
            for (const std::uint32_t passes : config.passes) {
                for (const Arm& arm : arms) {
                    InferenceConfig inference = arm.inference;
                    inference.passes = passes;
                    rows.push_back({horizon, hidden, passes, arm.name,
                                    evaluate_records(model, records, split.holdout, inference)});
                }
            }
        }
    }
    return rows;
}

/*
{
  "責務": { "format_sweep": "結果を TSV にする" },
  "引数": { "rows": "結果" },
  "戻り値": { "text": "TSV" }
}
*/
std::string format_sweep(std::span<const SweepRow> rows) {
    std::ostringstream out;
    out << "horizon\thidden\tpasses\tarm\tsamples\ttop1\treplay_prefix\tfull_replay\tstate_mismatch\tp95_us\n";
    for (const SweepRow& row : rows) {
        const EvalMetrics& m = row.metrics;
        out << row.horizon << '\t' << row.hidden << '\t' << row.passes << '\t' << row.arm << '\t' << m.samples << '\t'
            << m.root_top1 << '\t' << m.mean_legal_prefix_ratio << '\t' << m.full_replay_rate << '\t'
            << m.state_mismatch_rate << '\t' << m.p95_latency_us << '\n';
    }
    return out.str();
}

/*
{
  "責務": { "save_model_package": "モデルをパッケージのディレクトリへ保存する" },
  "引数": { "directory": "保存先", "model": "モデル" },
  "エラー": { "std::runtime_error": "書き込めない" }
}
*/
void save_model_package(const std::filesystem::path& directory, const DiffusionModel& model) {
    std::filesystem::create_directories(directory);
    ai_package::ManifestPermissions manifest;
    manifest.resources.push_back({ai_package::ResourceKind::cpu_cores, 1, "", "推論を 1 スレッドで実行するため"});
    // 重みの読み込みと attention の作業領域の上限の暫定値（#444）
    manifest.resources.push_back({ai_package::ResourceKind::ram_mb, 512, "", "重みと順伝播の作業領域のため"});
    write_file(directory / "model.kdsm", model.serialize());
    write_file(directory / "fingerprint.txt", model.fingerprint() + "\n");
    write_file(directory / "permissions.json", ai_package::serialize_manifest_permissions(manifest));
}

/*
{
  "責務": { "load_model_package": "パッケージからモデルを読み指紋を照合する" },
  "引数": { "directory": "パッケージ" },
  "戻り値": { "model": "モデル" },
  "エラー": { "std::runtime_error": "読めない、または指紋が一致しない" }
}
*/
DiffusionModel load_model_package(const std::filesystem::path& directory) {
    DiffusionModel model = DiffusionModel::deserialize(read_file(directory / "model.kdsm"));
    if (read_file(directory / "fingerprint.txt") != model.fingerprint() + "\n") {
        throw std::runtime_error("diffusearch package fingerprint does not match");
    }
    (void)ai_package::deserialize_manifest_permissions(read_file(directory / "permissions.json"));
    return model;
}

/*
{
  "責務": { "export_future_features": "推論結果から合法な特徴を取り出す" },
  "引数": { "outcome": "推論結果" },
  "戻り値": { "features": "特徴" }
}
*/
FutureFeatures export_future_features(const DenoiseOutcome& outcome) {
    FutureFeatures features{outcome.legal_moves, outcome.root_probs, {}, false};
    if (outcome.replay_valid) {
        features.predicted_line = outcome.replay.moves;
        features.complete = outcome.replay.failure == ReplayFailure::None;
    }
    return features;
}

} // namespace kadoka::shogi::diffusearch
