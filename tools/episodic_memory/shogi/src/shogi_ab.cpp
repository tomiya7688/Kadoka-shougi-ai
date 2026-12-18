#include "kadoka/episodic/shogi_ab.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/episodic/episodic_memory.hpp"
#include "kadoka/episodic/shogi_memory.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#include <stdexcept>
#include <vector>

namespace kadoka::episodic::shogi {

namespace {

// {
//   責務: [make_opening: seed から決まる序盤の局面を作る],
//   処理: [1: 開始局面から乱数で合法手を指す] [2: 終局したら止める],
//   引数: [seed: 乱数の種] [plies: 指す手数],
//   戻り値: [開始局面],
//   副作用: [なし]
// }
kadoka::shogi::Position make_opening(std::uint64_t seed, std::size_t plies) {
    std::mt19937_64 rng(seed);
    kadoka::shogi::Position position = kadoka::shogi::Position::startpos();
    for (std::size_t i = 0; i < plies; ++i) {
        const auto terminal = kadoka::shogi::adjudicate_terminal_position(position);
        if (terminal.status != kadoka::shogi::TerminalPositionStatus::Ongoing) {
            break;
        }
        const auto moves = kadoka::shogi::generate_legal_moves(position);
        if (moves.empty()) {
            break;
        }
        std::uniform_int_distribution<std::size_t> pick(0, moves.size() - 1);
        position = position.after_move(moves[pick(rng)]);
    }
    return position;
}

// {
//   責務: [wilson_interval: 比率の 95% Wilson 区間を求める],
//   処理: [1: 得点率と試行数から中心と幅を求める],
//   引数: [score: 得点率 [0, 1]] [trials: 試行数],
//   戻り値: [下限と上限],
//   副作用: [なし]
// }
std::pair<double, double> wilson_interval(double score, double trials) {
    if (trials <= 0.0) {
        return {0.0, 0.0};
    }
    const double z = 1.959963984540054;
    const double denom = 1.0 + z * z / trials;
    const double center = (score + z * z / (2.0 * trials)) / denom;
    const double half = z * std::sqrt(score * (1.0 - score) / trials + z * z / (4.0 * trials * trials)) / denom;
    return {std::max(0.0, center - half), std::min(1.0, center + half)};
}

// {
//   責務: [advisor_config: AbConfig から助言器の設定を作る],
//   処理: [1: 検索件数・分割数・閾値・延長・締切を写す],
//   引数: [config: 条件],
//   戻り値: [助言器の設定],
//   副作用: [なし]
// }
AdvisorConfig advisor_config(const AbConfig& config) {
    AdvisorConfig advisor;
    advisor.top_k = config.top_k;
    advisor.nprobe = config.nprobe;
    advisor.current_model_version = 1;
    advisor.validator.min_similarity = config.min_similarity;
    advisor.extension_plies = config.extension_plies;
    advisor.budget.deadline_ms = config.deadline_ms;
    return advisor;
}

// {
//   責務: [build_memory: 基本 AI の自己対局から記憶を作り、統合して近似索引を作る],
//   処理: [
//     1: 自己対局を指し、各局を親棋譜として Memory Writer で書く,
//     2: 記憶を統合し、近似索引を作る
//   ],
//   引数: [config: 条件] [store: 書き込み先],
//   戻り値: [統合で消した件数],
//   副作用: [store を変更する]
// }
std::size_t build_memory(const AbConfig& config, EpisodicMemoryStore& store) {
    const SelfPlayer base_player{nullptr, config.node_limit, config.max_depth};
    for (std::size_t g = 0; g < config.train_games; ++g) {
        const auto opening = make_opening(config.seed * 7919 + g, config.opening_plies);
        const GameRecord game = play_game(opening, base_player, base_player, config.max_plies);
        write_memory(store, game, static_cast<std::uint64_t>(g + 1), 1, config.keep_threshold);
    }
    std::size_t merged = 0;
    if (store.size() > 0) {
        const std::size_t before = store.size();
        store.merge_redundant(config.merge_cosine);
        merged = before - store.size();
        store.build_ann_index(std::min(config.ann_lists, store.size()), config.seed, 8);
    }
    return merged;
}

} // namespace

// {
//   責務: [run_shogi_ab: 基本 AI の自己対局から記憶を作り、同一計算量で記憶あり・なしを対局させ、エントリごとの有害を監視する],
//   処理: [
//     1: 設定を検証する,
//     2: 記憶を作る,
//     3: 評価局ごとに色を入れ替えて対局させ、記憶あり側の手を集計する,
//     4: 記憶あり側が指した手と一致した採用経験に、その局の結果を記録する,
//     5: 有害率と検出数、Wilson 区間を求める
//   ],
//   引数: [config: 条件],
//   戻り値: [結果],
//   副作用: [なし],
//   エラー: [設定が不正なら std::invalid_argument]
// }
AbReport run_shogi_ab(const AbConfig& config) {
    if (config.node_limit < 1 || config.max_depth < 1 || config.top_k < 1 || config.nprobe < 1 ||
        config.ann_lists < 1 || config.extension_plies < 0 || !(config.deadline_ms >= 0.0)) {
        throw std::invalid_argument("A/B の設定が不正です");
    }

    AbReport report;
    EpisodicMemoryStore store(kShogiEmbeddingDim);
    report.merged = build_memory(config, store);
    report.memory_entries = store.size();

    const SelfPlayer base_player{nullptr, config.node_limit, config.max_depth};
    for (std::size_t t = 0; t < config.test_games; ++t) {
        const auto opening = make_opening(config.seed * 7919 + 1000003 + t, config.opening_plies);
        const bool memory_is_black = t % 2 == 0;
        const MemoryRootAdvisor advisor(store, advisor_config(config));
        const SelfPlayer memory_player{&advisor, config.node_limit, config.max_depth};

        const SelfPlayer black = memory_is_black ? memory_player : base_player;
        const SelfPlayer white = memory_is_black ? base_player : memory_player;
        const GameRecord game = play_game(opening, black, white, config.max_plies);
        const kadoka::shogi::Color memory_color =
            memory_is_black ? kadoka::shogi::Color::Black : kadoka::shogi::Color::White;

        report.games += 1;
        if (!game.winner) {
            report.draws += 1;
        } else if (*game.winner == memory_color) {
            report.memory_wins += 1;
        } else {
            report.base_wins += 1;
        }

        bool game_used_memory = false;
        for (const PlayedMove& played : game.plies) {
            if (played.mover != memory_color) {
                report.base_moves += 1;
                report.base_nodes += played.nodes;
                continue;
            }
            report.memory_moves += 1;
            report.memory_nodes += played.nodes;
            if (played.hits > 0) {
                report.hit_decisions += 1;
            }
            if (played.accepted > 0) {
                report.accepted_decisions += 1;
            }
            if (!played.used_memory) {
                continue;
            }
            report.memory_decisions += 1;
            game_used_memory = true;
            // 記憶あり側が実際に指した手と同じ着手を勧めた採用経験だけ、その局の結果で記録する。
            const std::uint32_t played_id = action_id(played.move);
            const int outcome = !game.winner ? 0 : (*game.winner == memory_color ? 1 : 2);
            for (const auto& [entry_id, action] : played.accepted_entries) {
                if (action == played_id) {
                    store.record_outcome(entry_id, outcome);
                    report.recorded_outcomes += 1;
                }
            }
        }
        if (game_used_memory) {
            report.games_with_memory += 1;
            if (game.winner && *game.winner != memory_color) {
                report.losses_with_memory += 1;
            }
        }
    }

    report.harmful_rate = store.harmful_rate();
    report.flagged_entries = store.flagged_entries(0.5, 3).size();
    if (report.games > 0) {
        const double games = static_cast<double>(report.games);
        report.memory_score =
            (static_cast<double>(report.memory_wins) + 0.5 * static_cast<double>(report.draws)) / games;
        const auto [low, high] = wilson_interval(report.memory_score, games);
        report.score_low = low;
        report.score_high = high;
    }
    return report;
}

// {
//   責務: [run_calibration: 検証用の局面で、類似度閾値・延長の手数・締切を測って決める],
//   処理: [
//     1: 記憶を作り、検証用の自己対局から局面を等間隔に取る,
//     2: 各局面で助言の時間、基本探索、基準探索（深さ+1、ノード4倍）、候補の検証を行う,
//     3: 閾値ごとの精度（基本AIの手との一致）と被覆を集計し、被覆が下限以上で精度最大の閾値を選ぶ,
//     4: 選んだ閾値で記憶を使った局面について、延長 0・1・2 を基準との一致で比べる,
//     5: 助言の時間の p99 の2倍を締切の推奨値にする
//   ],
//   引数: [config: 条件],
//   戻り値: [測定値と決めた値],
//   副作用: [なし],
//   エラー: [設定が不正なら std::invalid_argument]
// }
CalibrationReport run_calibration(const CalibrationConfig& config) {
    const AbConfig& base = config.base;
    if (config.thresholds.empty() || config.max_positions == 0 || config.calibration_games == 0 ||
        !(config.min_coverage >= 0.0 && config.min_coverage <= 1.0)) {
        throw std::invalid_argument("キャリブレーションの設定が不正です");
    }
    for (const double t : config.thresholds) {
        if (!(t >= -1.0 && t < 1.0)) {
            throw std::invalid_argument("閾値の候補は [-1, 1) の範囲");
        }
    }

    EpisodicMemoryStore store(kShogiEmbeddingDim);
    build_memory(base, store);
    CalibrationReport report;
    report.memory_entries = store.size();

    // 検証用の局面は、評価局とは別の乱数の自己対局から取る。
    const SelfPlayer base_player{nullptr, base.node_limit, base.max_depth};
    std::vector<kadoka::shogi::Position> all;
    for (std::size_t g = 0; g < config.calibration_games; ++g) {
        const auto opening = make_opening(base.seed * 7919 + 5000000 + g, base.opening_plies);
        const GameRecord game = play_game(opening, base_player, base_player, base.max_plies);
        for (const PlayedMove& played : game.plies) {
            all.push_back(played.before);
        }
    }
    const std::size_t stride = std::max<std::size_t>(1, all.size() / config.max_positions);
    std::vector<kadoka::shogi::Position> positions;
    for (std::size_t i = 0; i < all.size(); i += stride) {
        positions.push_back(all[i]);
    }
    report.positions = positions.size();

    const kadoka::alpha_beta::KingSafetyEvaluator evaluator;
    const kadoka::alpha_beta::AlphaBetaSearch search(evaluator);
    const MemoryRootAdvisor default_advisor(store, advisor_config(base));

    const std::size_t thresholds = config.thresholds.size();
    std::vector<std::size_t> accepted_total(thresholds, 0);
    std::vector<std::size_t> agree_total(thresholds, 0);
    std::vector<std::size_t> covered(thresholds, 0);
    std::vector<double> advise_ms;
    std::vector<double> search_ms;
    double similarity_sum = 0.0;
    std::size_t similarity_count = 0;
    std::vector<std::uint32_t> base_moves(positions.size(), 0);
    std::vector<std::uint32_t> ref_moves(positions.size(), 0);

    for (std::size_t p = 0; p < positions.size(); ++p) {
        const kadoka::shogi::Position& pos = positions[p];

        const auto t0 = std::chrono::steady_clock::now();
        (void)default_advisor.advise(pos);
        const auto t1 = std::chrono::steady_clock::now();
        advise_ms.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());

        kadoka::alpha_beta::SearchOptions options;
        options.max_depth = base.max_depth;
        options.node_limit = base.node_limit;
        const auto s0 = std::chrono::steady_clock::now();
        const auto base_result = search.search(pos, options);
        const auto s1 = std::chrono::steady_clock::now();
        search_ms.push_back(std::chrono::duration<double, std::milli>(s1 - s0).count());
        if (!base_result.best_move) {
            base_moves[p] = 0;
            ref_moves[p] = 0;
            continue;
        }
        base_moves[p] = action_id(*base_result.best_move);

        kadoka::alpha_beta::SearchOptions reference_options;
        reference_options.max_depth = base.max_depth + 1;
        reference_options.node_limit = base.node_limit * 4;
        const auto ref_result = search.search(pos, reference_options);
        ref_moves[p] = ref_result.best_move ? action_id(*ref_result.best_move) : 0;

        const std::vector<std::uint32_t> legal = legal_action_ids(pos);
        const auto hits = store.semantic_search_ann(encode_position(pos), base.top_k, RetrievalFilter{}, base.nprobe);
        if (!hits.empty()) {
            similarity_sum += hits.front().similarity;
            similarity_count += 1;
        }
        for (std::size_t ti = 0; ti < thresholds; ++ti) {
            ValidatorConfig validator;
            validator.min_similarity = config.thresholds[ti];
            bool any = false;
            for (const SearchHit& hit : hits) {
                const MemoryEntry* entry = store.find(hit.id);
                if (entry == nullptr) {
                    continue;
                }
                const ValidationResult verdict = validate_retrieval(*entry, hit.similarity, legal, 1, validator);
                if (!verdict.accepted) {
                    continue;
                }
                any = true;
                accepted_total[ti] += 1;
                if (entry->played_action == base_moves[p]) {
                    agree_total[ti] += 1;
                }
            }
            if (any) {
                covered[ti] += 1;
            }
        }
    }

    for (std::size_t ti = 0; ti < thresholds; ++ti) {
        ThresholdPoint point;
        point.threshold = config.thresholds[ti];
        point.accepted_total = accepted_total[ti];
        point.agree_total = agree_total[ti];
        point.precision = accepted_total[ti] == 0
                              ? 0.0
                              : static_cast<double>(agree_total[ti]) / static_cast<double>(accepted_total[ti]);
        point.coverage =
            positions.empty() ? 0.0 : static_cast<double>(covered[ti]) / static_cast<double>(positions.size());
        report.thresholds.push_back(point);
    }

    // 被覆が下限以上の閾値のうち、精度が最大のものを選ぶ（同点は閾値の小さい方）。
    report.chosen_threshold = base.min_similarity;
    double best_precision = -1.0;
    for (const ThresholdPoint& point : report.thresholds) {
        if (point.accepted_total > 0 && point.coverage >= config.min_coverage && point.precision > best_precision) {
            best_precision = point.precision;
            report.chosen_threshold = point.threshold;
        }
    }

    // 選んだ閾値で記憶を使う局面について、延長 0（基本）・1・2 を基準探索との一致で比べる。
    ValidatorConfig chosen_validator;
    chosen_validator.min_similarity = report.chosen_threshold;
    std::vector<std::size_t> used_positions(3, 0);
    std::vector<std::size_t> agree_positions(3, 0);
    for (std::size_t p = 0; p < positions.size(); ++p) {
        if (base_moves[p] == 0) {
            continue;
        }
        AdvisorConfig advisor_cfg = advisor_config(base);
        advisor_cfg.validator.min_similarity = report.chosen_threshold;
        advisor_cfg.extension_plies = 1;
        const MemoryRootAdvisor advisor(store, advisor_cfg);
        const RootAdvice advice = advisor.advise(positions[p]);
        if (!advice.used_memory) {
            continue;
        }
        used_positions[0] += 1;
        agree_positions[0] += base_moves[p] == ref_moves[p] ? 1 : 0;
        for (int plies = 1; plies <= 2; ++plies) {
            AdvisorConfig extended_cfg = advisor_cfg;
            extended_cfg.extension_plies = plies;
            const MemoryRootAdvisor extended(store, extended_cfg);
            const RootAdvice extended_advice = extended.advise(positions[p]);
            kadoka::alpha_beta::SearchOptions options;
            options.max_depth = base.max_depth;
            options.node_limit = base.node_limit;
            options.root_extension = extended_advice.root_extension;
            const auto result = search.search(positions[p], options);
            const std::uint32_t move = result.best_move ? action_id(*result.best_move) : 0;
            used_positions[static_cast<std::size_t>(plies)] += 1;
            agree_positions[static_cast<std::size_t>(plies)] += move == ref_moves[p] ? 1 : 0;
        }
    }
    report.chosen_extension = base.extension_plies;
    std::size_t best_agree = 0;
    bool any_used = used_positions[0] > 0;
    for (int plies = 0; plies <= 2 && any_used; ++plies) {
        const auto idx = static_cast<std::size_t>(plies);
        report.extensions.push_back(ExtensionPoint{plies, used_positions[idx], agree_positions[idx]});
        if (used_positions[idx] > 0 && agree_positions[idx] > best_agree) {
            best_agree = agree_positions[idx];
            report.chosen_extension = plies;
        }
    }

    if (!advise_ms.empty()) {
        std::vector<double> sorted = advise_ms;
        std::sort(sorted.begin(), sorted.end());
        const auto rank = static_cast<std::size_t>(std::ceil(0.99 * static_cast<double>(sorted.size())));
        report.advise_ms_p99 = sorted[std::min(sorted.size(), std::max<std::size_t>(1, rank)) - 1];
        double sum = 0.0;
        for (const double v : advise_ms) {
            sum += v;
        }
        report.advise_ms_mean = sum / static_cast<double>(advise_ms.size());
        report.recommended_deadline_ms = std::max(1.0, 2.0 * report.advise_ms_p99);
    }
    if (!search_ms.empty()) {
        double sum = 0.0;
        for (const double v : search_ms) {
            sum += v;
        }
        report.search_ms_mean = sum / static_cast<double>(search_ms.size());
    }
    report.top1_similarity_mean = similarity_count == 0 ? 0.0 : similarity_sum / static_cast<double>(similarity_count);
    return report;
}

} // namespace kadoka::episodic::shogi
