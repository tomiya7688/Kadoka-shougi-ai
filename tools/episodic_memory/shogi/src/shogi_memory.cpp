#include "kadoka/episodic/shogi_memory.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::episodic::shogi {

namespace {

using kadoka::shogi::Color;
using kadoka::shogi::Move;
using kadoka::shogi::PieceType;
using kadoka::shogi::Position;

// {
//   責務: [square_index: マスを 0 から 80 の番号にする（局面の埋め込みと着手番号で共通に使う）],
//   処理: [1: 筋と段を 9 進数の位置にする],
//   引数: [square: マス（筋・段とも 1 から 9）],
//   戻り値: [0 から 80 の番号],
//   副作用: [なし]
// }
std::uint32_t square_index(const kadoka::shogi::Square& square) {
    return static_cast<std::uint32_t>((square.file - 1) * 9 + (square.rank - 1));
}

// {
//   責務: [require: 条件が偽なら形式違反として例外を投げる],
//   処理: [1: 条件を確認する] [2: 偽なら std::invalid_argument を投げる],
//   引数: [condition: 検証条件] [message: 失敗理由],
//   戻り値: [なし],
//   エラー: [条件が偽なら std::invalid_argument]
// }
void require(bool condition, const char* message) {
    if (!condition) {
        throw std::invalid_argument(message);
    }
}

// {
//   責務: [color_index: 手番の色を 0（先手）か 1（後手）にする],
//   処理: [1: 先手なら 0、後手なら 1 を返す],
//   引数: [color: 色],
//   戻り値: [0 または 1],
//   副作用: [なし]
// }
std::size_t color_index(Color color) {
    return color == Color::Black ? 0 : 1;
}

// {
//   責務: [opposite: 手番の反対の色を返す],
//   処理: [1: 先手と後手を入れ替える],
//   引数: [color: 色],
//   戻り値: [反対の色],
//   副作用: [なし]
// }
Color other_color(Color color) {
    return color == Color::Black ? Color::White : Color::Black;
}

} // namespace

// {
//   責務: [encode_position: 将棋局面を、未正規化の手作り埋め込みへ変換する],
//   処理: [
//     1: 盤の各マスの色別占有を、0 から 161 へ置く,
//     2: 持ち駒（歩から飛まで）の数を、色と種類の順に 162 から 175 へ置く,
//     3: 盤上の駒種を色ごとに数え、176 から 203 へ置く,
//     4: 手番が先手なら 204 を 1 にする
//   ],
//   引数: [position: 局面（変更しない）],
//   戻り値: [埋め込み（次元 kShogiEmbeddingDim）],
//   副作用: [なし]
// }
std::vector<float> encode_position(const Position& position) {
    std::vector<float> v(kShogiEmbeddingDim, 0.0f);
    const auto& board = position.board();
    for (std::size_t i = 0; i < board.size(); ++i) {
        const auto& piece = board[i];
        if (piece.empty()) {
            continue;
        }
        const std::size_t color = color_index(piece.color);
        v[color * 81 + i] = 1.0f;
        v[176 + color * 14 + (static_cast<std::size_t>(piece.type) - 1)] += 1.0f;
    }
    for (const Color color : {Color::Black, Color::White}) {
        for (std::size_t t = 0; t < 7; ++t) {
            const auto count = position.hand_count(color, static_cast<PieceType>(t + 1));
            v[162 + color_index(color) * 7 + t] = static_cast<float>(count);
        }
    }
    v[204] = position.side_to_move() == Color::Black ? 1.0f : 0.0f;
    return v;
}

// {
//   責務: [position_key: 局面の完全一致用ハッシュ（FNV-1a、SFEN 文字列）を返す],
//   処理: [1: SFEN を作る] [2: FNV-1a の 64 ビットハッシュを求める],
//   引数: [position: 局面],
//   戻り値: [局面ハッシュ],
//   副作用: [なし]
// }
std::uint64_t position_key(const Position& position) {
    const std::string sfen = position.to_sfen();
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char c : sfen) {
        hash ^= static_cast<std::uint8_t>(c);
        hash *= 1099511628211ULL;
    }
    return hash;
}

// {
//   責務: [action_id: 着手を一意な整数へ変換する],
//   処理: [1: 移動元（打ちは 81）・移動先・成りの有無・打つ駒を混ぜて1つの数にする],
//   引数: [move: 着手],
//   戻り値: [着手番号],
//   副作用: [なし]
// }
std::uint32_t action_id(const Move& move) {
    const std::uint32_t from_code = move.from ? square_index(*move.from) : 81u;
    const std::uint32_t to_code = square_index(move.to);
    const std::uint32_t promote = move.promote ? 1u : 0u;
    const auto drop = static_cast<std::uint32_t>(move.drop_piece);
    return ((from_code * 81u + to_code) * 2u + promote) * 16u + drop;
}

// {
//   責務: [legal_action_ids: 局面の合法手を、昇順・重複なしの着手番号で返す],
//   処理: [1: 合法手を生成する] [2: 着手番号へ変換して並べ、重複を除く],
//   引数: [position: 局面],
//   戻り値: [着手番号の一覧],
//   副作用: [なし]
// }
std::vector<std::uint32_t> legal_action_ids(const Position& position) {
    std::vector<std::uint32_t> ids;
    for (const Move& move : kadoka::shogi::generate_legal_moves(position)) {
        ids.push_back(action_id(move));
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}

// {
//   責務: [make_memory_entry: 局面と指された手と結果から、経験の下書きを作る],
//   処理: [
//     1: 指された手が合法手であることを確かめる,
//     2: 埋め込み・局面ハッシュ・合法手・着手番号を求める,
//     3: 結果を手番側の視点で設定する（重要度は Writer が決める）
//   ],
//   引数: [position: 指される前の局面] [played: 指された手] [result: 手番側の結果] [parent_game_id: 親棋譜] [model_version: 作った版],
//   戻り値: [経験（id は未設定）],
//   副作用: [なし],
//   エラー: [合法手に無い着手は std::invalid_argument]
// }
MemoryEntry make_memory_entry(const Position& position, const Move& played, double result, std::uint64_t parent_game_id,
                              std::uint32_t model_version) {
    const auto legal = legal_action_ids(position);
    const std::uint32_t played_id = action_id(played);
    require(std::binary_search(legal.begin(), legal.end(), played_id), "着手が合法手ではありません");

    MemoryEntry entry;
    entry.game = "shogi";
    entry.state_key = position_key(position);
    entry.parent_game_id = parent_game_id;
    entry.embedding = encode_position(position);
    entry.legal_actions = legal;
    entry.played_action = played_id;
    entry.result = result;
    entry.confidence = 1.0;
    entry.importance = 0.0;
    entry.model_version = model_version;
    entry.schema_version = 1;
    entry.visibility = Visibility::DeployAccessible;
    return entry;
}

// {
//   責務: [MemoryRootAdvisor: 記憶と設定を受け取って助言器を作る],
//   処理: [1: 参照と設定を保存する],
//   引数: [store: 参照する記憶] [config: 設定],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [なし]
// }
MemoryRootAdvisor::MemoryRootAdvisor(const EpisodicMemoryStore& store, AdvisorConfig config)
    : store_(store), config_(std::move(config)) {}

// {
//   責務: [advise: 局面に対する根の助言を作る],
//   処理: [
//     1: 予算から検索の計画を決める（省略なら理由つきで空の助言）,
//     2: 局面の埋め込みで、索引（無ければ全件走査）から近傍の経験を取る,
//     3: 各経験を現局面で検証し、採用されたものを融合する,
//     4: 融合で確率が基本（一様）より上がった合法手に根の延長を1手与える
//   ],
//   引数: [position: 局面],
//   戻り値: [助言],
//   副作用: [なし],
//   エラー: [形式違反は std::invalid_argument]
// }
RootAdvice MemoryRootAdvisor::advise(const Position& position) const {
    RootAdvice advice;
    const RetrievalPlan plan = plan_retrieval(config_.budget, config_.top_k);
    if (config_.extension_plies < 0) {
        throw std::invalid_argument("延長の手数は0以上");
    }
    if (!plan.run) {
        advice.reason = plan.reason;
        return advice;
    }

    const std::vector<std::uint32_t> legal = legal_action_ids(position);
    const std::vector<float> query = encode_position(position);
    const auto hits = store_.semantic_search_ann(query, plan.top_k, config_.filter, config_.nprobe);

    std::vector<AcceptedMemory> accepted;
    for (const SearchHit& hit : hits) {
        const MemoryEntry* entry = store_.find(hit.id);
        if (entry == nullptr) {
            continue;
        }
        const ValidationResult verdict =
            validate_retrieval(*entry, hit.similarity, legal, config_.current_model_version, config_.validator);
        if (verdict.accepted) {
            accepted.push_back(AcceptedMemory{entry->played_action, verdict.applicability, entry->result});
            advice.accepted_entries.emplace_back(entry->id, entry->played_action);
        }
    }
    advice.accepted = accepted.size();
    advice.hits = hits.size();

    BaseEvaluation base;
    base.legal_actions = legal;
    base.policy.assign(legal.size(), legal.empty() ? 0.0 : 1.0 / static_cast<double>(legal.size()));
    base.value = 0.0;
    const FusionOutcome fused = fuse_memory(base, accepted, config_.fusion);
    if (!fused.used_memory) {
        advice.reason = fused.fallback_reason;
        return advice;
    }

    std::vector<std::uint32_t> extended;
    for (std::size_t i = 0; i < legal.size(); ++i) {
        if (fused.policy[i] > base.policy[i] + 1e-12) {
            extended.push_back(legal[i]);
        }
    }
    advice.used_memory = true;
    advice.extended_moves = extended;
    const int plies = config_.extension_plies;
    advice.root_extension = [extended, plies](const Move& move) {
        return std::binary_search(extended.begin(), extended.end(), action_id(move)) ? plies : 0;
    };
    return advice;
}

// {
//   責務: [play_game: 開始局面から、2人の対局者で1局を指し切る],
//   処理: [
//     1: 手番側の設定で探索する（記憶の助言があれば根の延長に使う）,
//     2: 詰み・指す手が無い・千日手・手数上限で終局を判定する,
//     3: 指した手を記録し、局面を進める
//   ],
//   引数: [start: 開始局面] [black: 先手] [white: 後手] [max_plies: 手数上限],
//   戻り値: [対局記録],
//   副作用: [なし],
//   エラー: [探索の設定が不正なら std::invalid_argument]
// }
GameRecord play_game(const Position& start, const SelfPlayer& black, const SelfPlayer& white, std::size_t max_plies) {
    GameRecord record;
    const kadoka::alpha_beta::KingSafetyEvaluator evaluator;
    const kadoka::alpha_beta::AlphaBetaSearch search(evaluator);

    Position position = start;
    std::vector<Position> history{position};
    for (std::size_t ply = 0; ply < max_plies; ++ply) {
        const auto terminal = kadoka::shogi::adjudicate_terminal_position(position);
        if (terminal.status != kadoka::shogi::TerminalPositionStatus::Ongoing) {
            record.winner = terminal.winner;
            record.reason =
                terminal.status == kadoka::shogi::TerminalPositionStatus::Checkmate ? "checkmate" : "no_legal_moves";
            return record;
        }
        const auto repetition = kadoka::shogi::adjudicate_repetition(history);
        if (repetition.status != kadoka::shogi::RepetitionStatus::None) {
            if (repetition.status == kadoka::shogi::RepetitionStatus::Draw) {
                record.reason = "repetition_draw";
            } else if (repetition.status == kadoka::shogi::RepetitionStatus::BlackLosesPerpetualCheck) {
                record.winner = Color::White;
                record.reason = "perpetual_check";
            } else {
                record.winner = Color::Black;
                record.reason = "perpetual_check";
            }
            return record;
        }

        const SelfPlayer& side = position.side_to_move() == Color::Black ? black : white;
        kadoka::alpha_beta::SearchOptions options;
        options.max_depth = side.max_depth;
        options.node_limit = side.node_limit;
        RootAdvice advice;
        if (side.advisor != nullptr) {
            advice = side.advisor->advise(position);
            if (advice.root_extension) {
                options.root_extension = advice.root_extension;
            }
        }
        const kadoka::alpha_beta::SearchResult result = search.search(position, options);
        if (!result.best_move) {
            record.winner = other_color(position.side_to_move());
            record.reason = "no_move";
            return record;
        }

        PlayedMove played;
        played.before = position;
        played.move = *result.best_move;
        played.mover = position.side_to_move();
        played.used_memory = advice.used_memory;
        played.nodes = result.nodes;
        played.accepted = advice.accepted;
        played.hits = advice.hits;
        played.accepted_entries = advice.accepted_entries;
        record.plies.push_back(played);

        position = position.after_move(*result.best_move);
        history.push_back(position);
    }
    record.reason = "max_plies";
    return record;
}

// {
//   責務: [write_memory: 対局の各局面を、重要度の基準で選んで記憶へ書く（Memory Writer）],
//   処理: [
//     1: 閾値を検証する,
//     2: 各手の経験の下書きを作り、既存の記憶での最も近い経験との類似度を求める,
//     3: 新奇性・被覆・冗長・重大さから重要度を求める（重大さは負けた側の手を重くする）,
//     4: 保存の基準以上の経験だけを追加する
//   ],
//   引数: [store: 書き込み先] [game: 対局記録] [parent_game_id: 親棋譜] [model_version: 作った版] [keep_threshold: 保存の下限],
//   戻り値: [保存（追加または重複として受理）した件数],
//   副作用: [store を変更する],
//   エラー: [閾値が [0, 1] の外なら std::invalid_argument]
// }
std::size_t write_memory(EpisodicMemoryStore& store, const GameRecord& game, std::uint64_t parent_game_id,
                         std::uint32_t model_version, double keep_threshold) {
    require(keep_threshold >= 0.0 && keep_threshold <= 1.0, "保存の下限は [0, 1]");
    std::size_t saved = 0;
    for (const PlayedMove& played : game.plies) {
        double result = 0.0;
        if (game.winner) {
            result = *game.winner == played.mover ? 1.0 : -1.0;
        }
        MemoryEntry entry = make_memory_entry(played.before, played.move, result, parent_game_id, model_version);

        const auto nearest = store.semantic_search(entry.embedding, 1, RetrievalFilter{});
        double top = 0.0;
        bool same_action = false;
        if (!nearest.empty()) {
            top = std::clamp(nearest[0].similarity, 0.0, 1.0);
            same_action = store.find(nearest[0].id)->played_action == entry.played_action;
        }

        ImportanceInputs inputs;
        inputs.novelty = 1.0 - top;
        inputs.coverage = top;
        inputs.redundancy = same_action ? top : 0.0;
        // 重大さは負けた側の手を重くし、引き分けを中間、勝った側を軽くする（初期値は提案、#498）。
        inputs.severity = result < 0.0 ? 1.0 : (result == 0.0 ? 0.5 : 0.25);
        // 探索の不確実性は v1 では使わない（0 として扱う）。
        inputs.uncertainty = 0.0;
        const double importance = compute_importance(inputs);
        if (importance < keep_threshold) {
            continue;
        }
        entry.importance = importance;
        store.add(std::move(entry));
        ++saved;
    }
    return saved;
}

// {
//   責務: [make_shogi_preset_manifest: 本AIの Episodic Memory を Preset manifest（#302 の契約）として表す],
//   処理: [1: 識別子・版・対応ゲーム・必要機能・学習の扱い・既定値を設定する],
//   引数: [],
//   戻り値: [Preset manifest],
//   副作用: [なし]
// }
kadoka::shogi::ai_package::PresetManifest make_shogi_preset_manifest() {
    kadoka::shogi::ai_package::PresetManifest manifest;
    manifest.id = "episodic-memory-v1";
    manifest.version = "1";
    manifest.kind = kadoka::shogi::ai_package::PresetKind::technique;
    manifest.compatible_games = {"shogi"};
    manifest.required_capabilities = {"legal_moves", "position_encoding"};
    manifest.learning = kadoka::shogi::ai_package::LearningMode::none;
    manifest.config = R"({"top_k":8,"nprobe":4,"max_weight":0.5})";
    return manifest;
}

} // namespace kadoka::episodic::shogi
