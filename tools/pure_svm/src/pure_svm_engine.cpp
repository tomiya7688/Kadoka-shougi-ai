#include "kadoka/svm/pure_svm_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::svm {

namespace {

// {
//   責務: [order_indices: 0からn-1の添字を seed で決まる順に並べ替える],
//   処理: [1: 添字を昇順に並べる] [2: seed から作る決定的な乱数で Fisher-Yates 法により並べ替える],
//   引数: [count: 添字の個数] [seed: 並べ替えの seed],
//   戻り値: [order: 並べ替えた添字の列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<std::size_t> order_indices(std::size_t count, std::uint64_t seed) {
    std::vector<std::size_t> order(count);
    for (std::size_t index = 0; index < count; ++index) {
        order[index] = index;
    }
    std::uint64_t state = seed ^ 0x2545F4914F6CDD1DULL;
    for (std::size_t index = count; index > 1; --index) {
        state += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state;
        z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
        z ^= z >> 31U;
        std::swap(order[index - 1], order[z % index]);
    }
    return order;
}

// {
//   責務: [child_root_score: 合法後継の根手側の評価（cp）を求める],
//   処理: [1: 後継が終局なら勝敗から詰み相当の値を返す] [2: 終局でなければ特徴量を作り SVM で後継の手番側の値を求める] [3: 符号を反転して根手側の値にする],
//   引数: [child: 根手を指した後の局面] [model: 学習済みモデル],
//   戻り値: [score: 根手側の評価値（cp）],
//   副作用: [なし],
//   エラー: [なし]
// }
int child_root_score(const shogi::Position& child, const SvmModel& model) {
    const shogi::TerminalPositionResult terminal = shogi::adjudicate_terminal_position(child);
    if (terminal.status != shogi::TerminalPositionStatus::Ongoing) {
        // 後継の手番側が負けなら根手側の勝ち。その逆なら根手側の負け
        if (terminal.loser && *terminal.loser == child.side_to_move()) {
            return alpha_beta::kMateScore - 1;
        }
        return -alpha_beta::kMateScore + 1;
    }
    const double child_value = predict_value_cp(model, board_features(child));
    const double limit = static_cast<double>(alpha_beta::kMateScore) - 2.0;
    return static_cast<int>(std::clamp(-child_value, -limit, limit));
}

// {
//   責務: [make_info: 探索の結果を人間向けの1行の説明にする],
//   処理: [1: カーネル・特徴量数・支持ベクター数・seed・評価数・停止理由を連結する],
//   引数: [model: 学習済みモデル] [options: 探索の設定] [evaluations: 評価した後継の数] [stop: 停止理由],
//   戻り値: [info: 1行の説明],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string make_info(const SvmModel& model, const PureSvmOptions& options, std::uint64_t evaluations,
                      const std::string& stop) {
    const std::string kernel = model.kernel == SvmKernel::Linear ? "linear" : "rbf";
    const std::size_t support = model.kernel == SvmKernel::Linear ? 0 : model.support_vectors.size();
    return std::string("pure_svm kernel=") + kernel + " features=" + std::to_string(kSvmFeatureCount) +
           " support=" + std::to_string(support) + " seed=" + std::to_string(options.seed) +
           " evaluations=" + std::to_string(evaluations) + " stop=" + stop;
}

} // namespace

// {
//   責務: [PureSvmEngine: 学習済みモデルと探索設定を保持する],
//   引数: [model: 固定の学習済みモデル] [options: 探索の設定],
//   戻り値: [engine: 作った Engine],
//   副作用: [なし],
//   エラー: [default_node_limit が1未満、または特徴量の次元がモデルと合わない場合 std::invalid_argument]
// }
PureSvmEngine::PureSvmEngine(SvmModel model, PureSvmOptions options) : model_(std::move(model)), options_(options) {
    if (options_.default_node_limit < 1) {
        throw std::invalid_argument("default_node_limit must be at least 1");
    }
    if (model_.feature_mean.size() != kSvmFeatureCount || model_.feature_scale.size() != kSvmFeatureCount) {
        throw std::invalid_argument("svm model feature statistics must match kSvmFeatureCount");
    }
}

// {
//   責務: [name: Engine の表示名（Registry ID）を返す],
//   戻り値: [name: "pure_svm"],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string PureSvmEngine::name() const {
    return kPureSvmId;
}

// {
//   責務: [search: 合法後継を SVM で評価し、最も良い根手を選ぶ],
//   処理: [1: 合法手を生成する] [2: 評価順を seed で並べる] [3: 時間と評価数の上限を確かめながら後継を評価する] [4: 完了した評価の中で最良の手を返す（同点は合法手の順序が先）],
//   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限],
//   戻り値: [result: 合法手・評価値・評価数・深さ1・説明],
//   副作用: [なし（局面は変更しない）],
//   エラー: [なし]
// }
shogi::SearchResult PureSvmEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    shogi::SearchResult out;
    const std::vector<shogi::Move> root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = "pure_svm no_legal_moves";
        return out;
    }

    const auto node_limit =
        limits.node_limit ? *limits.node_limit : static_cast<std::uint64_t>(options_.default_node_limit);
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    if (limits.time_limit) {
        deadline = std::chrono::steady_clock::now() + *limits.time_limit;
    }

    std::optional<std::size_t> best_index{};
    int best_score = 0;
    std::uint64_t evaluations = 0;
    std::string stop = "all_evaluated";
    for (const std::size_t index : order_indices(root_moves.size(), options_.seed)) {
        if (evaluations >= node_limit) {
            stop = "node_budget";
            break;
        }
        if (deadline && std::chrono::steady_clock::now() >= *deadline) {
            stop = "time_budget";
            break;
        }
        const shogi::Position child = position.after_move(root_moves[index]);
        const int score = child_root_score(child, model_);
        ++evaluations;
        // 同点は合法手の列で先の手を残す（評価順に依らず決定的にする）
        if (!best_index || score > best_score || (score == best_score && index < *best_index)) {
            best_index = index;
            best_score = score;
        }
    }

    out.nodes = evaluations;
    out.depth = 1;
    if (best_index) {
        out.best_move = root_moves[*best_index];
        out.score_cp = best_score;
        out.info = make_info(model_, options_, evaluations, stop);
    } else {
        // 1つも評価が終わらなかった時は、合法手の先頭を返す（合法fallback）
        out.best_move = root_moves.front();
        out.score_cp = 0;
        out.info = make_info(model_, options_, evaluations, "fallback");
    }
    return out;
}

// {
//   責務: [make_pure_svm_participant: Registry に登録する pure_svm の競技個体を作る],
//   処理: [1: family・層・種別・モデル参照を設定する] [2: 探索設定と学習設定を compute_config_hash で入れる] [3: 個体の ID を計算する],
//   引数: [options: 探索の設定] [train: 学習の設定],
//   戻り値: [participant: 設定 hash と ID を設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
kadoka::best::Participant make_pure_svm_participant(const PureSvmOptions& options, const SvmTrainConfig& train) {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = kPureSvmId;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = kPureSvmId;
    participant.model_version = "v1";
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"seed", std::to_string(options.seed)},
        {"default_node_limit", std::to_string(options.default_node_limit)},
        {"features", std::to_string(kSvmFeatureCount)},
        {"kernel", train.svr.kernel == SvmKernel::Linear ? "linear" : "rbf"},
        {"c", std::to_string(train.svr.c)},
        {"epsilon", std::to_string(train.svr.epsilon)},
        {"gamma", std::to_string(train.svr.gamma)},
        {"target_scale_cp", std::to_string(train.target_scale_cp)},
        {"train_seed", std::to_string(train.seed)},
        {"games", std::to_string(train.games)},
        {"train_games", std::to_string(train.train_games)},
        {"max_plies", std::to_string(train.max_plies)},
        {"max_sweeps", std::to_string(train.svr.max_sweeps)},
        {"tolerance", std::to_string(train.svr.tolerance)},
        {"max_support_vectors", std::to_string(train.svr.max_support_vectors)},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::svm
