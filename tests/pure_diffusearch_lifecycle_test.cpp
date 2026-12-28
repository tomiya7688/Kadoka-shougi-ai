#include "kadoka/diffusearch/lifecycle.hpp"
#include "kadoka/diffusearch/usi_session.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <filesystem>
#include <memory>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::diffusearch;

namespace {

// {
//   責務: [infer: 開始局面だけの履歴で推論する],
//   引数: [model: モデル] [config: 推論の設定],
//   戻り値: [outcome: 開始局面の推論結果]
// }
DenoiseOutcome infer(const DiffusionModel& model, const InferenceConfig& config) {
    const Position root = Position::startpos();
    const Position single[1] = {root};
    const std::atomic<bool> never{false};
    return run_denoise(model, root, single, SearchLimits{}, config, never);
}

// {
//   責務: [test_attention_gradient: attention の逆伝播が数値微分と一致し、保存形式の往復で同じ重みになることを確かめる]
// }
void test_attention_gradient() {
    DiffusionModel model({FutureLayout{SequenceVariant::ActionOnly, 2}, 4, 3, MixingKind::Attention});
    const std::array<Token, kStateTokens> root = encode_state(Position::startpos());
    const std::vector<Move> moves = {*move_from_usi(Position::startpos(), "7g7f")};
    const SequenceRecord record =
        build_record_from_moves(Position::startpos(), moves, model.config().layout, SequenceRecord{});
    std::vector<Token> noisy = record.future;
    noisy[0] = noisy[4] = kMaskToken;
    const std::vector<float> weight(noisy.size(), 1.0F);
    ForwardCache cache;
    std::vector<float> grad(model.parameters().size(), 0.0F);
    (void)model.accumulate_gradient(root, noisy, record.future, weight, cache, grad);
    const auto loss = [&] {
        std::vector<float> scratch(grad.size(), 0.0F);
        return model.accumulate_gradient(root, noisy, record.future, weight, cache, scratch);
    };
    std::size_t checked = 0;
    for (std::size_t p = 0; p < grad.size(); ++p) {
        if (std::fabs(grad[p]) < 0.02F) {
            continue;
        }
        const float kept = model.parameters()[p];
        model.parameters()[p] = kept + 0.002F;
        const double up = loss();
        model.parameters()[p] = kept - 0.002F;
        const double down = loss();
        model.parameters()[p] = kept;
        assert(std::fabs((up - down) / 0.004 - grad[p]) < 0.02 + 0.05 * std::fabs(grad[p]));
        ++checked;
    }
    assert(checked > 20);
    const DiffusionModel restored = DiffusionModel::deserialize(model.serialize());
    assert(restored.config().mixing == MixingKind::Attention && restored.fingerprint() == model.fingerprint());
}

// {
//   責務: [test_history_tokens: 履歴の符号化、履歴つきモデルの勾配・保存・推論、既定（履歴なし）の不変を確かめる]
// }
void test_history_tokens() {
    const Position root = Position::startpos();
    const Move first = *move_from_usi(root, "7g7f");
    const Position next = root.after_move(first);
    const Position path[2] = {root, next};
    const HistoryTokens tokens = encode_history(path);
    const std::array<Token, kMoveTokens> encoded = encode_move(first);
    assert(std::equal(encoded.begin(), encoded.end(), tokens.begin()));
    assert(tokens[kMoveTokens] == kPadToken && tokens.back() == kCountBase + 1);
    // 往復して開始局面へ戻ると出現回数が増える
    std::vector<Position> loop{root};
    for (const char* text : {"2h3h", "8b7b", "3h2h", "7b8b"}) {
        loop.push_back(loop.back().after_move(*move_from_usi(loop.back(), text)));
    }
    assert(encode_history(loop).back() == kCountBase + 2);

    DiffusionModel model({FutureLayout{SequenceVariant::ActionOnly, 2}, 4, 3, MixingKind::Mean, 2});
    const FutureLayout layout = model.config().layout;
    const std::vector<Move> moves = {*move_from_usi(next, "3c3d")};
    SequenceRecord meta;
    meta.history = tokens;
    const SequenceRecord record = build_record_from_moves(next, moves, layout, meta);
    std::vector<Token> noisy(record.future.size(), kMaskToken);
    const std::vector<float> weight(noisy.size(), 1.0F);
    ForwardCache cache;
    ForwardCache other;
    model.forward(record.root, noisy, cache, record.history);
    model.forward(record.root, noisy, other);
    assert(cache.context != other.context);
    std::vector<float> grad(model.parameters().size(), 0.0F);
    (void)model.accumulate_gradient(record.root, noisy, record.future, weight, cache, grad, record.history);
    // 直前の着手の出発トークンの行（履歴の表は末尾にある）の勾配を数値微分と比べる
    const std::size_t rows = 2 * kMoveTokens + 1;
    const std::size_t p = grad.size() - rows * kVocabSize * 4 + static_cast<std::size_t>(tokens[0]) * 4;
    const auto loss = [&] {
        std::vector<float> scratch(grad.size(), 0.0F);
        return model.accumulate_gradient(record.root, noisy, record.future, weight, cache, scratch, record.history);
    };
    const float kept = model.parameters()[p];
    model.parameters()[p] = kept + 0.002F;
    const double up = loss();
    model.parameters()[p] = kept - 0.002F;
    const double down = loss();
    model.parameters()[p] = kept;
    assert(std::fabs((up - down) / 0.004 - grad[p]) < 0.02 + 0.05 * std::fabs(grad[p]));

    const DiffusionModel restored = DiffusionModel::deserialize(model.serialize());
    assert(restored.config().history_moves == 2 && restored.fingerprint() == model.fingerprint());
    const std::atomic<bool> never{false};
    const DenoiseOutcome outcome = run_denoise(model, next, path, SearchLimits{}, InferenceConfig{}, never);
    assert(!outcome.legal_moves.empty() && outcome.passes_done > 0);
}

// {
//   責務: [test_legality_loss: 整合性 loss の勾配が数値微分と一致し、学習で合法手の確率の和が増えることを確かめる]
// }
void test_legality_loss() {
    DiffusionModel model({FutureLayout{SequenceVariant::ActionOnly, 2}, 4, 3});
    const FutureLayout layout = model.config().layout;
    const Position root = Position::startpos();
    const std::vector<Move> moves = {*move_from_usi(root, "7g7f")};
    const SequenceRecord record = build_record_from_moves(root, moves, layout, SequenceRecord{});
    LegalityTarget target = build_legality_target(record, layout);
    target.weight = 1.0F;
    assert(target.plies.size() == 2 && target.plies[0].size() == 30 && target.plies[1].empty());
    // 復元損失の重みを 0 にして整合性 loss だけを取り出す。成りは見せて条件つきの和も通す
    std::vector<Token> noisy(record.future.size(), kMaskToken);
    noisy[2] = record.future[2];
    const std::vector<float> weight(noisy.size(), 0.0F);
    ForwardCache cache;
    std::vector<float> grad(model.parameters().size(), 0.0F);
    const double before =
        model.accumulate_gradient(record.root, noisy, record.future, weight, cache, grad, {}, &target);
    assert(before > 0.0);
    const auto loss = [&] {
        std::vector<float> scratch(grad.size(), 0.0F);
        return model.accumulate_gradient(record.root, noisy, record.future, weight, cache, scratch, {}, &target);
    };
    std::size_t checked = 0;
    for (std::size_t p = 0; p < grad.size(); ++p) {
        if (std::fabs(grad[p]) < 0.02F) {
            continue;
        }
        const float kept = model.parameters()[p];
        model.parameters()[p] = kept + 0.002F;
        const double up = loss();
        model.parameters()[p] = kept - 0.002F;
        const double down = loss();
        model.parameters()[p] = kept;
        assert(std::fabs((up - down) / 0.004 - grad[p]) < 0.02 + 0.05 * std::fabs(grad[p]));
        ++checked;
    }
    assert(checked > 10);
    TrainConfig train;
    train.epochs = 40;
    train.workers = 1;
    train.legality_weight = 8.0F;
    const std::vector<SequenceRecord> records{record};
    const std::size_t index[1] = {0};
    (void)train_model(model, records, index, train);
    assert(loss() < before);
}

// {
//   責務: [test_consistency_arms: 制約つき復元が不整合を出さず、再順位付けと左から右の確定も合法な分布を返すことを確かめる]
// }
void test_consistency_arms() {
    const DiffusionModel model({FutureLayout{SequenceVariant::StateAction, 4}, 8, 5});
    InferenceConfig config;
    config.consistency = FutureConsistency::ReplayConstrained;
    DenoiseOutcome outcome = infer(model, config);
    assert(outcome.replay_valid && outcome.replay.failure == ReplayFailure::None);
    assert(outcome.replay.legal_prefix == 4 && outcome.replay.state_mismatch == 0);
    const FutureFeatures features = export_future_features(outcome);
    assert(features.complete && features.predicted_line.size() == 4 && features.policy.size() == 30);

    InferenceConfig rerank;
    rerank.samples = 3;
    rerank.sample_selection = SampleSelection::ReplayRerank;
    InferenceConfig ordered;
    ordered.decode_order = DecodeOrder::LeftToRight;
    for (const InferenceConfig& arm : {rerank, ordered}) {
        outcome = infer(model, arm);
        const double total = std::accumulate(outcome.root_probs.begin(), outcome.root_probs.end(), 0.0);
        assert(std::fabs(total - 1.0) < 1e-6 && outcome.stop == "completed");
    }
}

// {
//   責務: [test_records_and_cycle: 棋譜の取り込み、自己対局からの学習と昇格判定、パッケージの保存と復元を確かめる]
// }
void test_records_and_cycle() {
    const FutureLayout layout{SequenceVariant::ActionOnly, 2};
    const Position root = Position::startpos();
    const Move first = *move_from_usi(root, "7g7f");
    const std::vector<Move> moves = {first, *move_from_usi(root.after_move(first), "3c3d")};
    SequenceRecord meta;
    meta.source = DataSource::OtherAiGame;
    const std::vector<SequenceRecord> records = records_from_game(root, moves, layout, meta);
    assert(records.size() == 2 && records[1].ply == 1 && records[1].source == DataSource::OtherAiGame);

    const DiffusionModel champion({layout, 4, 2});
    CycleConfig config;
    config.self_play_games = 1;
    config.gate_openings = 1;
    config.max_plies = 12;
    config.train.epochs = 1;
    config.train.workers = 1;
    const std::string before = champion.fingerprint();
    const CycleResult result = run_self_play_cycle(champion, records, config);
    assert(!result.records.empty() && result.records.front().source == DataSource::SelfPlay);
    assert(result.records.front().synthetic && champion.fingerprint() == before);
    assert(result.candidate.fingerprint() != before && result.decision.candidate.games == 2);
    assert(result.candidate_deadline_overruns == 0 && result.champion_deadline_overruns == 0);
    assert(result.promoted == (result.decision.decision == kadoka::best::GateDecisionKind::promote));

    // 期限 0・許容 0 では全ての手が超過になり、得点に依らず昇格しない
    CycleConfig strict = config;
    strict.move_time_limit = std::chrono::milliseconds{0};
    strict.deadline_grace = std::chrono::milliseconds{0};
    strict.min_score_rate = 0.0;
    const CycleResult late = run_self_play_cycle(champion, records, strict);
    assert(late.candidate_deadline_overruns > 0 && late.champion_deadline_overruns > 0 && !late.promoted);

    const std::filesystem::path directory = std::filesystem::current_path() / "diffusearch_package_test";
    save_model_package(directory, result.candidate);
    assert(load_model_package(directory).fingerprint() == result.candidate.fingerprint());
    std::filesystem::remove_all(directory);
}

// {
//   責務: [test_usi_session: USI の応答・合法手・stop・不正な局面の扱いを確かめる]
// }
void test_usi_session() {
    std::istringstream in("usi\nisready\nposition startpos moves 7g7f\ngo nodes 2\nposition nonsense\n"
                          "go movetime 1000\nstop\ngo mate 100\nquit\n");
    std::ostringstream out;
    run_usi_session(in, out);
    const std::string text = out.str();
    assert(text.find("usiok") != std::string::npos && text.find("readyok") != std::string::npos);
    assert(text.find("invalid position") != std::string::npos);
    assert(text.find("checkmate notimplemented") != std::string::npos);
    const Position after = Position::startpos().after_move(*move_from_usi(Position::startpos(), "7g7f"));
    std::istringstream lines(text);
    std::size_t answers = 0;
    for (std::string line; std::getline(lines, line);) {
        if (line.rfind("bestmove ", 0) == 0) {
            assert(move_from_usi(after, line.substr(9)).has_value());
            ++answers;
        }
    }
    assert(answers == 2);
}

// {
//   責務: [test_sweep: ablation が全条件の行を出すことを確かめる]
// }
void test_sweep() {
    const MaterialTeacher teacher(1, 100);
    SweepConfig config;
    config.horizons = {2};
    config.hidden_widths = {4};
    config.passes = {2};
    config.variant = SequenceVariant::ActionOnly;
    config.teacher.games = 6;
    config.teacher.plies_per_game = 3;
    config.holdout_percent = 50;
    config.train.epochs = 1;
    config.train.workers = 1;
    const std::vector<SweepRow> rows = run_ablation_sweep(teacher, config);
    assert(rows.size() == 7 && rows.front().metrics.samples > 0);
    assert(format_sweep(rows).find("legality_loss") != std::string::npos);
    assert(format_sweep(rows).find("replay_constrained") != std::string::npos);
}

} // namespace

// {
//   責務: [main: 拡張の試験を順に実行する],
//   戻り値: [exit_code: 成功は 0]
// }
int main() {
    test_attention_gradient();
    test_history_tokens();
    test_legality_loss();
    test_consistency_arms();
    test_records_and_cycle();
    test_usi_session();
    test_sweep();
    return 0;
}
