#include "kadoka/rinne_library/rinne_ai.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::rinne_library {
namespace {

/* {"責務": "kStableConfidence・kUnstableConfidence: 浅い最善手と一致する時・しない時の信頼度", "補足": "0.9 と 0.5 は #406 の暫定値"} */
constexpr double kStableConfidence = 0.9;
constexpr double kUnstableConfidence = 0.5;

/* {"責務": "kFactorFloor: 調査の要素が0になって積が消えないための下限", "補足": "0.1は #406 の暫定値"} */
constexpr double kFactorFloor = 0.1;

/* {"責務": "to_value: αβの評価点を -1 から 1 の値にする", "処理": ["1: tanh を取る"], "引数": {"score": "評価点"}, "戻り値": {"value": "評価値"}, "副作用": "なし", "エラー": "なし"} */
double to_value(const int score) {
    return std::tanh(static_cast<double>(score) / kValueScale);
}

/* {"責務": "board_key: 手数を除く局面の表記を作る", "処理": ["1: SFEN の末尾の手数を除く", "2: 空白を _ にする"], "引数": {"position": "局面"}, "戻り値": {"key": "表記"}, "副作用": "なし", "エラー": "なし"} */
std::string board_key(const shogi::Position& position) {
    std::string sfen = position.to_sfen();
    sfen.erase(sfen.find_last_of(' '));
    std::replace(sfen.begin(), sfen.end(), ' ', '_');
    return sfen;
}

/* {"責務": "is_checkmated: 手番側が詰まされたか（合法手が無いか）を調べる", "処理": ["1: 終局判定を使う"], "引数": {"position": "局面"}, "戻り値": {"mated": "終局なら true"}, "副作用": "なし", "エラー": "なし"} */
bool is_checkmated(const shogi::Position& position) {
    return shogi::adjudicate_terminal_position(position).status != shogi::TerminalPositionStatus::Ongoing;
}

/* {"責務": "shallow_config: 同じ設定で深さ1の設定を作る", "処理": ["1: 写して深さを1にする"], "引数": {"config": "元の設定"}, "戻り値": {"shallow": "深さ1の設定"}, "副作用": "なし", "エラー": "なし"} */
SearchConfig shallow_config(SearchConfig config) {
    config.depth = 1;
    return config;
}

} // namespace

/* {"責務": "history_key: 局面と同一局面の出現回数から局面キーを作る", "処理": ["1: 局面の表記を作る", "2: 履歴の一致を最大3まで数える"], "引数": {"position": "局面", "history": "前の局面"}, "戻り値": {"key": "局面キー"}, "副作用": "なし", "エラー": "なし"} */
std::string history_key(const shogi::Position& position, const std::vector<shogi::Position>& history) {
    const std::string key = board_key(position);
    int repeats = 0;
    for (const shogi::Position& past : history)
        repeats += board_key(past) == key;
    return key + "#r" + std::to_string(std::min(repeats, 3));
}

/* {"責務": "position_from_key: 局面キーを局面へ戻す", "処理": ["1: #r 以降を除く", "2: SFEN を読む"], "引数": {"key": "局面キー"}, "戻り値": {"position": "局面"}, "副作用": "なし", "エラー": "不正なら invalid_argument"} */
shogi::Position position_from_key(const std::string& key) {
    std::string sfen = key.substr(0, key.find('#'));
    std::replace(sfen.begin(), sfen.end(), '_', ' ');
    return shogi::Position::from_sfen(sfen + " 1");
}

/* {"責務": "config_hash: 深さとノード上限から識別子を作る", "処理": ["1: 文字列にする"], "引数": {"config": "設定"}, "戻り値": {"hash": "識別子"}, "副作用": "なし", "エラー": "なし"} */
std::string config_hash(const SearchConfig& config) {
    return "ab_d" + std::to_string(config.depth) + "_n" + std::to_string(config.node_limit);
}

/* {"責務": "extract_evidence: 合法手ごとの αβ 探索から資料を作る", "処理": ["1: 合法手を order の順に並べる", "2: 子局面を深さ depth-1 で探索する", "3: 全手を調べた時だけ資料にする", "4: 信頼度と証明を決める"], "引数": {"position": "局面", "history": "前の局面", "evaluator": "評価器", "config": "設定", "order": "先に調べる手"}, "戻り値": {"extraction": "結果"}, "副作用": "評価器を呼ぶ", "エラー": "設定が不正なら invalid_argument"} */
Extraction extract_evidence(const shogi::Position& position, const std::vector<shogi::Position>& history,
                            const alpha_beta::Evaluator& evaluator, const SearchConfig& config,
                            const std::vector<std::string>& order) {
    if (config.depth < 1 || config.node_limit < 1)
        throw std::invalid_argument("depth と node_limit は1以上である必要があります");
    Extraction result;
    std::vector<shogi::Move> moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        result.stop_reason = "terminal";
        return result;
    }
    /* {"責務": "rank_of: order 内の位置（無ければ末尾）を返す", "処理": ["1: order を探す"], "引数": {"move": "指し手"}, "戻り値": {"rank": "位置"}, "副作用": "なし", "エラー": "なし"} */
    const auto rank_of = [&order](const shogi::Move& move) {
        return std::find(order.begin(), order.end(), shogi::move_to_usi(move)) - order.begin();
    };
    std::stable_sort(moves.begin(), moves.end(),
                     [&](const shogi::Move& a, const shogi::Move& b) { return rank_of(a) < rank_of(b); });

    LibraryEntry entry;
    entry.position_key = history_key(position, history);
    entry.feature_schema = kFeatureSchema;
    entry.ruleset = kRuleset;
    entry.evaluator = config.evaluator_id;
    entry.search_config_hash = config_hash(config);
    entry.created_at = config.created_at;
    entry.depth = config.depth;

    const alpha_beta::AlphaBetaSearch search(evaluator);
    double best_value = 0.0;
    double shallow_value = 0.0;
    std::string shallow_best;
    for (const shogi::Move& move : moves) {
        if (config.is_cancelled && config.is_cancelled()) {
            result.stop_reason = "cancelled";
            return result;
        }
        const shogi::Position child = position.after_move(move);
        CandidateEvidence candidate;
        candidate.move = shogi::move_to_usi(move);
        candidate.pv = {candidate.move};
        candidate.depth = config.depth;
        candidate.terminal = is_checkmated(child);
        double static_value = 1.0;
        if (candidate.terminal) {
            candidate.score = 1.0;
            candidate.nodes = 1;
        } else {
            static_value = -to_value(evaluator.evaluate(child));
            if (config.depth == 1) {
                candidate.score = static_value;
                candidate.nodes = 1;
            } else {
                alpha_beta::SearchOptions options;
                options.max_depth = config.depth - 1;
                options.node_limit = config.node_limit;
                const alpha_beta::SearchResult found = search.search(child, options);
                candidate.score = -to_value(found.score);
                candidate.nodes = found.nodes;
                candidate.depth = 1 + found.depth_reached;
            }
        }
        entry.depth = std::min(entry.depth, candidate.depth);
        entry.nodes += candidate.nodes;
        if (result.partial_best.empty() || candidate.score > best_value) {
            best_value = candidate.score;
            result.partial_best = candidate.move;
        }
        if (shallow_best.empty() || static_value > shallow_value) {
            shallow_value = static_value;
            shallow_best = candidate.move;
        }
        result.nodes = entry.nodes;
        entry.candidates.push_back(std::move(candidate));
    }

    std::stable_sort(entry.candidates.begin(), entry.candidates.end(),
                     [](const CandidateEvidence& a, const CandidateEvidence& b) {
                         return a.score != b.score ? a.score > b.score : a.move < b.move;
                     });
    entry.best_move = entry.candidates.front().move;
    entry.value = entry.candidates.front().score;
    entry.proven = entry.candidates.front().terminal;
    entry.confidence = entry.proven                                          ? 1.0
                       : config.depth > 1 && shallow_best == entry.best_move ? kStableConfidence
                                                                             : kUnstableConfidence;
    for (std::size_t i = 0; i < entry.candidates.size(); ++i) {
        entry.candidates[i].rank = static_cast<int>(i + 1);
        entry.candidates[i].confidence = entry.confidence;
    }
    result.partial_best = entry.best_move;
    result.entry = std::move(entry);
    result.stop_reason = "completed";
    return result;
}

/* {"責務": "decide_with_library: 検索、再検証、探索の順で着手を決める", "処理": ["1: 蔵書を引く", "2: 使える資料なら合法性を確かめて使う", "3: それ以外は候補順にして探索する"], "引数": {"mode": "使い方", "position": "局面", "history": "前の局面", "evaluator": "評価器", "config": "設定", "store": "蔵書", "stats": "実績", "store_online": "収蔵するか"}, "戻り値": {"decision": "決定"}, "副作用": "stats と store を更新する", "エラー": "設定が不正なら invalid_argument"} */
Decision decide_with_library(const PlayMode mode, const shogi::Position& position,
                             const std::vector<shogi::Position>& history, const alpha_beta::Evaluator& evaluator,
                             const SearchConfig& config, LibraryStore& store, RetrievalStats& stats,
                             const bool store_online) {
    Decision decision;
    std::vector<std::string> order;
    if (mode != PlayMode::kRaw) {
        const std::string key = history_key(position, history);
        ++stats.lookups;
        const std::optional<StoredEntry> stored = store.find_exact(key, kFeatureSchema, kRuleset);
        if (stored) {
            const LibraryEntry& entry = stored->entry;
            decision.exact_hit = true;
            ++stats.exact_hits;
            ++stats.reuse_by_position[key];
            const bool trusted =
                mode == PlayMode::kLibrary || (entry.depth >= config.depth && entry.evaluator == config.evaluator_id &&
                                               entry.search_config_hash == config_hash(config));
            if (trusted && shogi::move_from_usi(position, entry.best_move)) {
                ++stats.direct_reuses;
                stats.saved_nodes += entry.nodes;
                decision.move = entry.best_move;
                decision.source = "library";
                decision.stop_reason = "reused";
                return decision;
            }
            for (const CandidateEvidence& candidate : entry.candidates)
                order.push_back(candidate.move);
        }
    }
    const SearchConfig used = mode == PlayMode::kFull ? config : shallow_config(config);
    Extraction extraction = extract_evidence(position, history, evaluator, used, order);
    decision.move = extraction.partial_best;
    decision.source = decision.move.empty() ? "none" : "search";
    decision.nodes = extraction.nodes;
    decision.stop_reason = extraction.stop_reason;
    if (store_online && mode == PlayMode::kFull && extraction.entry)
        store.put(std::move(*extraction.entry));
    return decision;
}

/* {"責務": "research_game: 対局の重要局面を再探索して収蔵する", "処理": ["1: 棋譜を再生して下調べする", "2: 優先度の上位を選ぶ", "3: 深く探索して put する"], "引数": {"start": "開始局面", "moves": "指し手", "loser": "敗者", "evaluator": "評価器", "deep": "設定", "limit": "上限", "store": "蔵書"}, "戻り値": {"report": "結果"}, "副作用": "store を更新する", "エラー": "非合法手は invalid_argument"} */
PostGameReport research_game(const shogi::Position& start, const std::vector<std::string>& moves,
                             const std::optional<shogi::Color> loser, const alpha_beta::Evaluator& evaluator,
                             const SearchConfig& deep, const std::size_t limit, LibraryStore& store) {
    std::vector<shogi::Position> positions{start};
    for (const std::string& text : moves) {
        const std::optional<shogi::Move> move = shogi::move_from_usi(positions.back(), text);
        if (!move)
            throw std::invalid_argument("棋譜に非合法手があります: " + text);
        positions.push_back(positions.back().after_move(*move));
    }

    PostGameReport report;
    std::vector<ResearchFactors> candidates;
    std::set<std::string> seen;
    for (std::size_t ply = 0; ply < positions.size(); ++ply) {
        const std::vector<shogi::Position> history(positions.begin(),
                                                   positions.begin() + static_cast<std::ptrdiff_t>(ply));
        const Extraction shallow = extract_evidence(positions[ply], history, evaluator, shallow_config(deep));
        report.nodes += shallow.nodes;
        if (shallow.stop_reason == "cancelled") {
            report.stop_reason = "cancelled";
            return report;
        }
        if (!shallow.entry || !seen.insert(shallow.entry->position_key).second)
            continue;
        ++report.examined;
        const LibraryEntry& entry = *shallow.entry;
        const double gap = entry.candidates.size() > 1 ? entry.value - entry.candidates[1].score : 1.0;
        const double static_value = to_value(evaluator.evaluate(positions[ply]));
        ResearchFactors factors;
        // position_key の欄は、順位の同点を手数順にするため固定幅の手数を前に付ける。
        factors.position_key = std::to_string(100000 + ply);
        factors.uncertainty = std::clamp(1.0 - gap, kFactorFloor, 1.0);
        factors.importance = loser && positions[ply].side_to_move() == *loser ? 1.0 : 0.5;
        factors.novelty = store.find_exact(entry.position_key, kFeatureSchema, kRuleset) ? kFactorFloor : 1.0;
        factors.expected_reuse = 1.0 / (1.0 + static_cast<double>(ply) / 20.0);
        factors.disagreement = std::clamp(std::fabs(static_value - entry.value), kFactorFloor, 1.0);
        factors.expected_compute = static_cast<double>(entry.candidates.size());
        candidates.push_back(std::move(factors));
    }

    for (const ResearchFactors& chosen : select_research_frontier(std::move(candidates), limit)) {
        const auto ply = static_cast<std::size_t>(std::stoul(chosen.position_key) - 100000);
        const std::vector<shogi::Position> history(positions.begin(),
                                                   positions.begin() + static_cast<std::ptrdiff_t>(ply));
        Extraction extraction = extract_evidence(positions[ply], history, evaluator, deep);
        report.nodes += extraction.nodes;
        if (!extraction.entry) {
            report.stop_reason = "cancelled";
            return report;
        }
        ++report.researched;
        JudgeFactors judge;
        judge.decision_importance = chosen.importance;
        judge.reuse_potential = chosen.expected_reuse;
        report.accepted += store.put(std::move(*extraction.entry), judge).accepted;
    }
    return report;
}

/* {"責務": "library_features: 駒数差の20特徴を作る", "処理": ["1: 盤上の玉以外を数える", "2: 持ち駒の差を足す"], "引数": {"position": "局面"}, "戻り値": {"features": "20個の値"}, "副作用": "なし", "エラー": "なし"} */
std::vector<double> library_features(const shogi::Position& position) {
    std::vector<double> features(20, 0.0);
    const shogi::Color side = position.side_to_move();
    for (const shogi::Piece& piece : position.board()) {
        if (piece.empty() || piece.type == shogi::PieceType::King)
            continue;
        int index = static_cast<int>(piece.type) - 1;
        if (piece.type > shogi::PieceType::King)
            --index;
        features[static_cast<std::size_t>(index)] += (piece.color == side ? 1.0 : -1.0) / 9.0;
    }
    for (int type = 0; type < 7; ++type) {
        const auto piece = static_cast<shogi::PieceType>(type + 1);
        features[static_cast<std::size_t>(13 + type)] =
            (position.hand_count(side, piece) - position.hand_count(shogi::opposite(side), piece)) / 9.0;
    }
    return features;
}

/* {"責務": "build_library_dataset: 蔵書を学習と検証に分けて特徴量にする", "処理": ["1: plan_training_samples で分ける", "2: 根と候補手後の局面を追加する"], "引数": {"store": "蔵書", "trainer_evaluator": "学習する評価器"}, "戻り値": {"dataset": "データ"}, "副作用": "なし", "エラー": "不正な資料は invalid_argument"} */
LibraryDataset build_library_dataset(const LibraryStore& store, const std::string& trainer_evaluator) {
    const std::vector<StoredEntry> entries = store.entries();
    std::vector<TrainingSample> samples;
    for (const StoredEntry& stored : entries)
        samples.push_back(
            {stored.entry.position_key, EvidenceOrigin::kSelfSearch, stored.entry.evaluator, stored.entry.proven});
    const SafeguardPlan plan = plan_training_samples(samples, trainer_evaluator);

    LibraryDataset dataset;
    dataset.excluded_entries = plan.excluded_indices.size();
    /* {"責務": "append: 資料の根と候補手後の局面を追加する", "処理": ["1: 根を足す", "2: 合法な候補手の後の局面を符号反転して足す"], "引数": {"indices": "資料の添字", "out": "追加先"}, "戻り値": {}, "副作用": "out を変える", "エラー": "局面が不正なら invalid_argument"} */
    const auto append = [&entries](const std::vector<std::size_t>& indices,
                                   std::vector<training::TrainingExample>& out) {
        for (const std::size_t index : indices) {
            const LibraryEntry& entry = entries[index].entry;
            const shogi::Position root = position_from_key(entry.position_key);
            out.push_back({library_features(root), entry.value});
            for (const CandidateEvidence& candidate : entry.candidates) {
                const std::optional<shogi::Move> move = shogi::move_from_usi(root, candidate.move);
                if (move)
                    out.push_back({library_features(root.after_move(*move)), -candidate.score});
            }
        }
    };
    append(plan.train_indices, dataset.train);
    append(plan.validation_indices, dataset.validation);
    return dataset;
}

LinearLibraryEvaluator::LinearLibraryEvaluator(training::LinearSgdTrainer trainer) : trainer_(std::move(trainer)) {}

/* {"責務": "evaluate: 線形予測を評価点にする", "処理": ["1: 予測を丸める", "2: atanh で点に戻す"], "引数": {"position": "局面"}, "戻り値": {"score": "評価点"}, "副作用": "なし", "エラー": "なし"} */
int LinearLibraryEvaluator::evaluate(const shogi::Position& position) const {
    const double value = std::clamp(trainer_.predict(library_features(position)), -0.999, 0.999);
    return static_cast<int>(std::lround(std::atanh(value) * kValueScale));
}

/* {"責務": "retrain_evaluator: 再学習して検証で採用を決める", "処理": ["1: データを作る", "2: 学習する", "3: 現行と検証損失を比べる"], "引数": {"store": "蔵書", "current_id": "現行の識別子", "current": "現行評価器", "epochs": "回数"}, "戻り値": {"result": "結果"}, "副作用": "なし", "エラー": "発散は runtime_error"} */
RetrainResult retrain_evaluator(const LibraryStore& store, const std::string& current_id,
                                const alpha_beta::Evaluator& current, const int epochs) {
    const LibraryDataset dataset = build_library_dataset(store, current_id);
    RetrainResult result;
    result.train_count = dataset.train.size();
    result.validation_count = dataset.validation.size();
    if (dataset.train.empty() || dataset.validation.empty())
        return result;

    // 学習率 0.05 と乱数の種は #406 の暫定値。
    training::LinearSgdTrainer trainer(
        {dataset.train.front().features.size(), 0.05, 406, "rinne_linear_" + store.snapshot_id(), store.snapshot_id()});
    for (int epoch = 0; epoch < epochs; ++epoch)
        trainer.train_epoch(dataset.train);

    // 現行評価器の損失は、検証と同じ資料の局面を同じ特徴量から比べる。
    const std::vector<StoredEntry> entries = store.entries();
    double baseline = 0.0;
    double trained = 0.0;
    std::size_t roots = 0;
    for (const StoredEntry& stored : entries) {
        const TrainingSample sample{stored.entry.position_key, EvidenceOrigin::kSelfSearch, stored.entry.evaluator,
                                    stored.entry.proven};
        if (!decide_training_sample(sample, current_id).validation)
            continue;
        const shogi::Position root = position_from_key(stored.entry.position_key);
        const double before = to_value(current.evaluate(root)) - stored.entry.value;
        const double after = trainer.predict(library_features(root)) - stored.entry.value;
        baseline += before * before;
        trained += after * after;
        ++roots;
    }
    result.baseline_loss = baseline / static_cast<double>(roots);
    result.trained_loss = trained / static_cast<double>(roots);
    result.adopted = result.trained_loss < result.baseline_loss;
    if (result.adopted) {
        result.evaluator_id = "rinne_linear_" + store.snapshot_id();
        result.evaluator.emplace(std::move(trainer));
    }
    return result;
}

/* {"責務": "benchmark_library_gain: 2組の対局から Rating 差を求める", "処理": ["1: 先後を入れ替えて対局する", "2: Elo 差にする"], "引数": {"openings": "開始局面", "evaluator": "評価器", "config": "設定", "store": "蔵書", "max_plies": "上限手数"}, "戻り値": {"result": "結果"}, "副作用": "なし", "エラー": "openings が空なら invalid_argument"} */
BenchmarkResult benchmark_library_gain(const std::vector<shogi::Position>& openings,
                                       const alpha_beta::Evaluator& evaluator, const SearchConfig& config,
                                       const LibraryStore& store, const std::size_t max_plies) {
    if (openings.empty())
        throw std::invalid_argument("openings が空です");
    BenchmarkResult result;
    result.games_per_pair = openings.size() * 2;
    result.snapshot_id = store.snapshot_id();
    LibraryStore frozen = store;

    /* {"責務": "match_score: challenger の base に対する得点率を返す", "処理": ["1: 各開始局面を先後で指す", "2: 詰みで勝敗、上限手数は引き分け"], "引数": {"challenger": "測る側", "base": "基準側"}, "戻り値": {"score": "得点率"}, "副作用": "result.stats を更新する", "エラー": "設定が不正なら invalid_argument"} */
    const auto match_score = [&](const PlayMode challenger, const PlayMode base) {
        double points = 0.0;
        for (const shogi::Position& opening : openings) {
            for (const shogi::Color color : {shogi::Color::Black, shogi::Color::White}) {
                shogi::Position position = opening;
                std::vector<shogi::Position> history;
                double point = 0.5;
                for (std::size_t ply = 0; ply <= max_plies; ++ply) {
                    if (is_checkmated(position)) {
                        point = position.side_to_move() == color ? 0.0 : 1.0;
                        break;
                    }
                    if (ply == max_plies)
                        break;
                    const PlayMode mode = position.side_to_move() == color ? challenger : base;
                    const Decision decision =
                        decide_with_library(mode, position, history, evaluator, config, frozen, result.stats);
                    const std::optional<shogi::Move> move = shogi::move_from_usi(position, decision.move);
                    if (!move)
                        break;
                    history.push_back(position);
                    position = position.after_move(*move);
                }
                points += point;
            }
        }
        return points / static_cast<double>(result.games_per_pair);
    };
    /* {"責務": "elo: 得点率を Elo 差にする", "処理": ["1: 端を丸める", "2: 対数で変換する"], "引数": {"score": "得点率"}, "戻り値": {"difference": "Elo 差"}, "副作用": "なし", "エラー": "なし"} */
    const auto elo = [&result](const double score) {
        const double edge = 0.5 / static_cast<double>(result.games_per_pair);
        const double clipped = std::clamp(score, edge, 1.0 - edge);
        return 400.0 * std::log10(clipped / (1.0 - clipped));
    };
    result.library_score = match_score(PlayMode::kLibrary, PlayMode::kRaw);
    result.full_score = match_score(PlayMode::kFull, PlayMode::kLibrary);
    result.ratings.library = elo(result.library_score);
    result.ratings.full = result.ratings.library + elo(result.full_score);
    result.gains = compute_mode_gains(result.ratings);
    return result;
}

} // namespace kadoka::rinne_library
