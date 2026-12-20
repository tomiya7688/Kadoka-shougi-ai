#include "kadoka/kani_kani/yuuyake_kani_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/kani_kani/crab_analysis.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::kanikani {

namespace {

// 時間上限を確認する間隔（ノード数）。時刻の取得を毎ノードでは行わない
constexpr std::uint64_t kClockCheckInterval = 256;

// 仮の値 #341: 専門手の加点の重みを下げる境界域（信頼度が high 未満）の倍率
constexpr double kBoundaryWeight = 0.5;

// {
//   責務: [SearchBudget: 1回の根手探索で使うノード数と時間の上限を保持する],
//   フィールド: [node_limit: ノード数の上限] [nodes: 使ったノード数] [deadline: 時間上限の時刻（空なら時間制限なし）] [exhausted: 上限に達したか]
// }
struct SearchBudget {
    std::uint64_t node_limit = 0;
    std::uint64_t nodes = 0;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    bool exhausted = false;
};

// {
//   責務: [negamax: 固定深さのminimaxで局面の手番側の評価を求める（αβ剪定なし）],
//   処理: [1: 上限に達していれば打ち切る] [2: ノードを数える] [3: 合法手が無ければ詰み点] [4: 深さ0なら評価関数の値] [5: 子の値の最大を返す],
//   引数: [position: 局面] [depth: 残りの深さ] [ply: 根からの手数] [evaluator: 評価関数] [budget: 探索の予算],
//   戻り値: [score: 手番側の視点の評価値。予算切れの時は budget.exhausted を見る],
//   副作用: [budget.nodes と budget.exhausted を書き換える],
//   エラー: [なし]
// }
int negamax(const shogi::Position& position, int depth, int ply, const alpha_beta::Evaluator& evaluator,
            SearchBudget& budget) {
    if (budget.exhausted) {
        return 0;
    }
    if (budget.nodes >= budget.node_limit) {
        budget.exhausted = true;
        return 0;
    }
    ++budget.nodes;
    if (budget.deadline && budget.nodes % kClockCheckInterval == 0 &&
        std::chrono::steady_clock::now() >= *budget.deadline) {
        budget.exhausted = true;
        return 0;
    }

    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        return -alpha_beta::kMateScore + ply;
    }
    if (depth <= 0) {
        return evaluator.evaluate(position);
    }

    int best = -alpha_beta::kMateScore - 1;
    for (const auto& move : moves) {
        const shogi::Position child = position.after_move(move);
        const int score = -negamax(child, depth - 1, ply + 1, evaluator, budget);
        if (budget.exhausted) {
            return 0;
        }
        if (score > best) {
            best = score;
        }
    }
    return best;
}

// {
//   責務: [fixed2: 小数2桁の文字列を作る（info の表示用）],
//   引数: [value: 値],
//   戻り値: [text: 小数2桁の文字列],
//   処理: [1: 固定小数点形式で書く],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string fixed2(double value) {
    std::ostringstream stream;
    stream.setf(std::ios::fixed);
    stream.precision(2);
    stream << value;
    return stream.str();
}

// {
//   責務: [first_legal: 合法手が空でない時に、最初の合法手を返す（合法fallback）],
//   引数: [moves: 合法手の一覧（空でないこと）],
//   戻り値: [move: 先頭の合法手],
//   処理: [1: 先頭を返す],
//   副作用: [なし],
//   エラー: [なし]
// }
shogi::Move first_legal(const std::vector<shogi::Move>& moves) {
    return moves.front();
}

// {
//   責務: [cache_key: 局面と探索条件から結果キャッシュの鍵を作る],
//   引数: [position: 局面] [depth: 探索の深さ] [node_limit: ノード数の上限] [mode: 探索の方式] [origin: カニカニ銀の系譜フラグ],
//   戻り値: [key: 鍵],
//   処理: [1: SFEN と探索条件を連結する],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string cache_key(const shogi::Position& position, int depth, std::uint64_t node_limit, KaniMode mode,
                      bool origin) {
    return position.to_sfen() + "|d" + std::to_string(depth) + "|n" + std::to_string(node_limit) + "|m" +
           std::to_string(static_cast<int>(mode)) + "|o" + (origin ? "1" : "0");
}

// {
//   責務: [make_config: 個体のhashに使う設定の対応表を作る],
//   引数: [options: 夕焼けガニの設定] [mode: 探索の方式],
//   戻り値: [config: 設定の対応表],
//   処理: [1: 閾値・深さ・ノード上限・加点の重みを文字列にして並べる],
//   副作用: [なし],
//   エラー: [なし]
// }
std::map<std::string, std::string> make_config(const YuuyakeKaniOptions& options, KaniMode mode) {
    return {
        {"mode", mode == KaniMode::Specialist ? "specialist" : "general_reference"},
        {"high", fixed2(options.thresholds.high)},
        {"low", fixed2(options.thresholds.low)},
        {"stall_high", fixed2(options.thresholds.stall_high)},
        {"entry_tolerance_cp", std::to_string(options.thresholds.entry_tolerance_cp)},
        {"minimax_depth", std::to_string(options.minimax_depth)},
        {"default_node_limit", std::to_string(options.default_node_limit)},
        {"crab_weight_cp", std::to_string(options.crab_weight_cp)},
    };
}

} // namespace

// {
//   責務: [YuuyakeKaniEngine: 設定を保持して探索器を作る],
//   引数: [options: 夕焼けガニの設定],
//   戻り値: [engine: 作った探索器],
//   副作用: [なし],
//   エラー: [minimax_depth が1未満、default_node_limit が1未満、crab_weight_cp が負ならinvalid_argument]
// }
YuuyakeKaniEngine::YuuyakeKaniEngine(YuuyakeKaniOptions options) : options_(options) {
    if (options_.minimax_depth < 1) {
        throw std::invalid_argument("minimax_depth must be at least 1");
    }
    if (options_.default_node_limit < 1) {
        throw std::invalid_argument("default_node_limit must be at least 1");
    }
    if (options_.crab_weight_cp < 0) {
        throw std::invalid_argument("crab_weight_cp must not be negative");
    }
}

// {
//   責務: [name: Engineの表示名（Registry ID）を返す],
//   戻り値: [name: 方式に応じて "yuuyake_kani" または汎用基準の登録ID],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string YuuyakeKaniEngine::name() const {
    return options_.mode == KaniMode::Specialist ? kYuuyakeKaniId : kPureKaniGeneralReferenceId;
}

// {
//   責務: [cache_hits: キャッシュの命中数を返す（検査と telemetry 用）],
//   戻り値: [hits: 命中数],
//   副作用: [なし],
//   エラー: [なし]
// }
std::size_t YuuyakeKaniEngine::cache_hits() const noexcept {
    return cache_hits_;
}

// {
//   責務: [search: 局面の根手を専門判定と汎用探索で選ぶ],
//   処理: [1: 合法手を生成する] [2: キャッシュを確かめる] [3: 専門の信頼度で汎用 fallback か専門選択かを決める] [4: 結果を覚える],
//   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限],
//   戻り値: [result: 合法手・評価値・ノード数・深さ・説明],
//   副作用: [キャッシュに結果を覚える（時間制限が無い時だけ）],
//   エラー: [なし]
// }
shogi::SearchResult YuuyakeKaniEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    shogi::SearchResult out;
    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = name() + " no_legal_moves";
        return out;
    }

    const int depth = limits.depth_limit ? static_cast<int>(*limits.depth_limit) : options_.minimax_depth;
    const std::uint64_t node_limit =
        limits.node_limit ? *limits.node_limit : static_cast<std::uint64_t>(options_.default_node_limit);
    const bool cacheable = !limits.time_limit.has_value() && options_.cache_capacity > 0;

    std::string key;
    if (cacheable) {
        key = cache_key(position, depth, node_limit, options_.mode, options_.kani_origin);
        const auto found = cache_.find(key);
        if (found != cache_.end()) {
            ++cache_hits_;
            shogi::SearchResult hit = found->second;
            hit.info += " cache=hit";
            return hit;
        }
    }

    const shogi::Color mover = position.side_to_move();
    const CrabAnalysis root = analyze_crab(position, mover, options_.kani_origin, options_.thresholds);
    const alpha_beta::MaterialEvaluator evaluator;
    const bool use_general =
        options_.mode == KaniMode::GeneralReference || territory_is_low(root.affinity, options_.thresholds);

    if (use_general) {
        // 専門外・比較用の基準は汎用探索（αβ）に任せる。合法手だけを返す
        alpha_beta::SearchOptions ab_options;
        ab_options.max_depth = depth;
        ab_options.node_limit = static_cast<std::int64_t>(node_limit);
        if (limits.time_limit) {
            ab_options.time_limit_ms = static_cast<std::int64_t>(limits.time_limit->count());
        }
        const alpha_beta::AlphaBetaSearch search(evaluator);
        const alpha_beta::SearchResult ab = search.search(position, ab_options);
        out.best_move = ab.best_move ? *ab.best_move : first_legal(root_moves);
        out.score_cp = ab.best_move ? ab.score : 0;
        out.nodes = ab.nodes;
        out.depth = static_cast<unsigned>(ab.depth_reached);
        out.info = name() + " mode=" + (options_.mode == KaniMode::Specialist ? "specialist" : "general_reference") +
                   " state=" + state_name(root.state) + " affinity=" + fixed2(root.affinity) +
                   " route=general_fallback";
    } else {
        // 専門領域内: 各根手を固定深さのminimaxで評価し、完了した根手の中から選ぶ
        SearchBudget budget;
        budget.node_limit = node_limit;
        if (limits.time_limit) {
            budget.deadline = std::chrono::steady_clock::now() + *limits.time_limit;
        }

        std::vector<std::size_t> done;
        std::vector<int> general;
        std::vector<double> utility;
        for (std::size_t index = 0; index < root_moves.size(); ++index) {
            const shogi::Position child = position.after_move(root_moves[index]);
            const int value = -negamax(child, depth - 1, 1, evaluator, budget);
            if (budget.exhausted) {
                break;
            }
            done.push_back(index);
            general.push_back(value);
            utility.push_back(analyze_crab(child, mover, options_.kani_origin, options_.thresholds).utility);
        }

        out.nodes = budget.nodes;
        out.depth = static_cast<unsigned>(depth);
        const std::string coverage = std::to_string(done.size()) + "/" + std::to_string(root_moves.size());

        if (done.empty()) {
            // 1手も評価が終わらなかった時は合法手の先頭を返す（合法fallback）
            out.best_move = first_legal(root_moves);
            out.score_cp = 0;
            out.info = name() + " mode=specialist state=" + state_name(root.state) +
                       " affinity=" + fixed2(root.affinity) + " route=fallback coverage=" + coverage;
        } else {
            // 専門加点は信頼度が high 未満なら半分にする（専門と汎用の境界域）
            const double weight = root.affinity >= options_.thresholds.high ? 1.0 : kBoundaryWeight;
            std::size_t best_general = 0;
            std::size_t best_special = 0;
            double best_special_score = 0.0;
            for (std::size_t k = 0; k < done.size(); ++k) {
                if (general[k] > general[best_general]) {
                    best_general = k;
                }
                const double special = static_cast<double>(general[k]) +
                                       weight * static_cast<double>(options_.crab_weight_cp) * utility[k];
                if (k == 0 || special > best_special_score) {
                    best_special_score = special;
                    best_special = k;
                }
            }

            // 評価損が許容値以下なら専門手、超えるなら汎用の最善手を選ぶ
            const int eval_loss = general[best_general] - general[best_special];
            const bool choose_special = eval_loss <= options_.thresholds.entry_tolerance_cp;
            const std::size_t chosen = choose_special ? best_special : best_general;
            out.best_move = root_moves[done[chosen]];
            out.score_cp = general[chosen];
            out.info =
                name() + " mode=specialist state=" + state_name(root.state) + " affinity=" + fixed2(root.affinity) +
                " utility=" + fixed2(root.utility) + " eval_loss=" + std::to_string(eval_loss) +
                " chosen=" + (choose_special ? "specialist" : "general") + " route=specialist coverage=" + coverage +
                (budget.exhausted ? " stop=budget_exhausted" : " stop=complete");
        }
    }

    if (cacheable) {
        out.info += " cache=miss";
        if (cache_.size() < options_.cache_capacity) {
            cache_.emplace(key, out);
        }
    }
    return out;
}

// {
//   責務: [make_yuuyake_kani_participant: Registryに登録する夕焼けガニの競技個体を作る],
//   処理: [1: family・層・種別・モデル参照を設定する] [2: 既定設定の各hashを compute_config_hash で作る] [3: 個体のIDを計算する],
//   引数: [なし],
//   戻り値: [participant: 設定hashとIDを設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
kadoka::best::Participant make_yuuyake_kani_participant() {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = kYuuyakeKaniId;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = kYuuyakeKaniId;
    participant.model_version = "v1";
    const YuuyakeKaniOptions defaults;
    participant.search_config_hash = kadoka::best::compute_config_hash(make_config(defaults, KaniMode::Specialist));
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_limit_only"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

// {
//   責務: [make_kani_general_reference_participant: 比較用の汎用基準（専門判定なし）の競技個体を作る],
//   処理: [1: family・層・種別・モデル参照を設定する] [2: 汎用基準の設定hashを作る] [3: 個体のIDを計算する],
//   引数: [なし],
//   戻り値: [participant: 汎用基準の設定hashとIDを設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
kadoka::best::Participant make_kani_general_reference_participant() {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = kPureKaniGeneralReferenceId;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = kPureKaniGeneralReferenceId;
    participant.model_version = "v1";
    const YuuyakeKaniOptions defaults;
    participant.search_config_hash =
        kadoka::best::compute_config_hash(make_config(defaults, KaniMode::GeneralReference));
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_limit_only"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::kanikani
