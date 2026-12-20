#include "kadoka/naive_bayes/pure_naive_bayes_engine.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::shogi::pure_naive_bayes {

namespace {

// 盤上の駒種ごとのカテゴリ数（空 + 自分の駒 14 種 + 相手の駒 14 種）
constexpr std::size_t kBoardCategories = 29;
// 持ち駒の数のカテゴリ数（0・1・2 以上）
constexpr std::size_t kHandCategories = 3;
// 持ち駒の種類数（歩・香・桂・銀・金・角・飛）
constexpr std::size_t kHandTypes = 7;
// 駒種の数（歩から竜王まで）。PieceType の 1..14 に対応する
constexpr std::size_t kPieceTypes = 14;

/*
{
  "責務": { "SelfPlaySample": "自己生成対局の1局面（特徴と、直前に指した側）を保持する" },
  "フィールド": {
    "values": "特徴ごとのカテゴリ番号",
    "mover": "直前に指した側（この側から見た勝敗がラベルになる）"
  }
}
*/
struct SelfPlaySample {
    std::vector<std::size_t> values{};
    Color mover = Color::Black;
};

/*
{
  "責務": { "opposite": "先後の反対側を返す" },
  "引数": { "color": "先後" },
  "戻り値": { "opposite": "反対の先後" },
  "副作用": { "状態": "なし" },
  "エラー": { "なし": "" }
}
*/
Color opposite(Color color) {
    return color == Color::Black ? Color::White : Color::Black;
}

/*
{
  "責務": { "board_value": "盤上の1マスの駒を、mover から見たカテゴリ番号にする" },
  "処理": [
    "空なら 0",
    "mover の駒なら 1 + 駒種 - 1、相手の駒なら 1 + 14 + 駒種 - 1"
  ],
  "引数": {
    "piece": "マスの駒",
    "mover": "特徴の視点となる側"
  },
  "戻り値": { "value": "0 以上 28 以下のカテゴリ番号" },
  "副作用": { "状態": "なし" },
  "エラー": { "なし": "" }
}
*/
std::size_t board_value(const Piece& piece, Color mover) {
    if (piece.empty()) {
        return 0;
    }
    const std::size_t type_index = static_cast<std::size_t>(piece.type) - 1;
    const std::size_t owner_offset = piece.color == mover ? 0 : kPieceTypes;
    return 1 + owner_offset + type_index;
}

/*
{
  "責務": { "hand_value": "持ち駒の数を 0・1・2 以上の3カテゴリにまとめる" },
  "引数": { "count": "持ち駒の数" },
  "戻り値": { "value": "0 から 2 のカテゴリ番号" },
  "副作用": { "状態": "なし" },
  "エラー": { "なし": "" }
}
*/
std::size_t hand_value(std::uint8_t count) {
    return std::min<std::size_t>(count, kHandCategories - 1);
}

} // namespace

/*
{
  "責務": { "extract_features": "局面を、指定した側から見た離散化特徴の列にする" },
  "処理": [
    "9x9 の各マスについて、空・自分の駒・相手の駒の種類をカテゴリにする",
    "自分の持ち駒の7種と相手の持ち駒の7種を、0・1・2以上にまとめる"
  ],
  "引数": {
    "position": "特徴を作る局面",
    "mover": "特徴の視点となる側"
  },
  "戻り値": { "values": "盤面81特徴と持ち駒14特徴のカテゴリ番号の列" },
  "副作用": { "状態": "なし" },
  "エラー": { "なし": "" }
}
*/
std::vector<std::size_t> extract_features(const Position& position, Color mover) {
    std::vector<std::size_t> values;
    values.reserve(81 + 2 * kHandTypes);
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            values.push_back(board_value(position.at(Square{file, rank}), mover));
        }
    }
    const Hands& hands = position.hands();
    const auto& mine = mover == Color::Black ? hands.black : hands.white;
    const auto& theirs = mover == Color::Black ? hands.white : hands.black;
    for (std::size_t type = 0; type < kHandTypes; ++type) {
        values.push_back(hand_value(mine[type]));
    }
    for (std::size_t type = 0; type < kHandTypes; ++type) {
        values.push_back(hand_value(theirs[type]));
    }
    return values;
}

/*
{
  "責務": { "feature_category_counts": "extract_features の各特徴のカテゴリ数の列を返す" },
  "処理": [
    "盤面の81特徴は各 29 カテゴリ",
    "持ち駒の14特徴は各 3 カテゴリ"
  ],
  "引数": { "なし": "" },
  "戻り値": { "counts": "特徴ごとのカテゴリ数の列" },
  "副作用": { "状態": "なし" },
  "エラー": { "なし": "" }
}
*/
std::vector<std::size_t> feature_category_counts() {
    std::vector<std::size_t> counts;
    counts.reserve(81 + 2 * kHandTypes);
    counts.insert(counts.end(), 81, kBoardCategories);
    counts.insert(counts.end(), 2 * kHandTypes, kHandCategories);
    return counts;
}

/*
{
  "責務": { "train_checkpoint": "自己生成のランダム対局から学習データを作り、train で学習して heldout で評価する" },
  "処理": [
    "heldout_modulus が0なら不正として止める",
    "seed の乱数で各対局の合法手を一様に選び、max_playout_plies まで進める",
    "勝敗が付いた対局だけ、各局面の直前に指した側の勝ちをラベルにする（引分・未決着は捨てる）",
    "対局番号で train と heldout に分け、train で fit し heldout の符号一致率を記録する"
  ],
  "引数": { "options": "学習データ生成と平滑化の設定" },
  "戻り値": { "checkpoint": "学習済みモデルと記録" },
  "副作用": { "状態": "なし" },
  "エラー": { "std::invalid_argument": "heldout_modulus が0、または smoothing_alpha が0以下" }
}
*/
NaiveBayesCheckpoint train_checkpoint(const PureNaiveBayesOptions& options) {
    if (options.heldout_modulus == 0) {
        throw std::invalid_argument("heldout_modulus must be at least 1");
    }
    std::mt19937_64 rng(options.seed);
    std::vector<naive_bayes::LabeledExample> train;
    std::vector<naive_bayes::LabeledExample> heldout;
    TrainingReport report;

    for (std::size_t game = 0; game < options.training_games; ++game) {
        std::vector<SelfPlaySample> samples;
        Position position = Position::startpos();
        for (std::uint32_t ply = 0; ply < options.max_playout_plies; ++ply) {
            if (adjudicate_terminal_position(position).status != TerminalPositionStatus::Ongoing) {
                break;
            }
            const std::vector<Move> moves = generate_legal_moves(position);
            if (moves.empty()) {
                break;
            }
            const Color mover = position.side_to_move();
            std::uniform_int_distribution<std::size_t> pick(0, moves.size() - 1);
            const Position child = position.after_move(moves[pick(rng)]);
            samples.push_back(SelfPlaySample{extract_features(child, mover), mover});
            position = child;
        }

        // 勝者を決める。投了・詰みで勝者が出ない対局は学習に使わない
        const TerminalPositionResult end = adjudicate_terminal_position(position);
        std::optional<Color> winner = end.winner;
        if (!winner && end.loser) {
            winner = opposite(*end.loser);
        }
        if (!winner) {
            continue;
        }
        ++report.decisive_games;

        // 対局単位で train と heldout に分け、同じ対局の局面が両方に入らないようにする
        const bool is_heldout = game % options.heldout_modulus == options.heldout_modulus - 1;
        for (const SelfPlaySample& sample : samples) {
            naive_bayes::LabeledExample example{sample.values, sample.mover == *winner};
            if (is_heldout) {
                heldout.push_back(std::move(example));
            } else {
                train.push_back(std::move(example));
            }
        }
    }

    NaiveBayesCheckpoint checkpoint;
    checkpoint.model =
        naive_bayes::NaiveBayesModel::fit(feature_category_counts(), train, options.smoothing_alpha);
    report.train_positions = train.size();
    report.heldout_positions = heldout.size();

    // heldout の局面で、対数オッズの符号が勝敗と一致した割合を記録する
    std::size_t correct = 0;
    for (const naive_bayes::LabeledExample& example : heldout) {
        const bool predicted = checkpoint.model.log_odds(example.values) > 0.0;
        if (predicted == example.positive) {
            ++correct;
        }
    }
    if (!heldout.empty()) {
        report.heldout_accuracy = static_cast<double>(correct) / static_cast<double>(heldout.size());
    }
    checkpoint.report = report;
    return checkpoint;
}

namespace {

/*
{
  "責務": { "score_child": "合法後継を、根の手番側から見た評価値（cp）にする" },
  "処理": [
    "後継が終局なら、勝ちは +終局値、負けは -終局値、引分は 0 にする",
    "そうでなければ、根の手番側から見た Naive Bayes の対数オッズを倍率で cp にし、終局値の範囲内に収める"
  ],
  "引数": {
    "child": "根手を指した後の局面",
    "root": "根の手番側",
    "model": "学習済みモデル（変えない）",
    "scale": "対数オッズから cp への倍率"
  },
  "戻り値": { "score": "根の手番側の視点の評価値（cp）" },
  "副作用": { "状態": "なし" },
  "エラー": { "なし": "" }
}
*/
std::int32_t score_child(const Position& child, Color root, const naive_bayes::NaiveBayesModel& model,
                         std::int32_t scale) {
    const TerminalPositionResult terminal = adjudicate_terminal_position(child);
    if (terminal.winner) {
        return *terminal.winner == root ? kTerminalScoreCp : -kTerminalScoreCp;
    }
    if (terminal.loser) {
        return *terminal.loser == root ? -kTerminalScoreCp : kTerminalScoreCp;
    }
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        return 0;
    }
    const double scaled = model.log_odds(extract_features(child, root)) * static_cast<double>(scale);
    const double limit = static_cast<double>(kTerminalScoreCp - 1);
    return static_cast<std::int32_t>(std::lround(std::clamp(scaled, -limit, limit)));
}

} // namespace

/*
{
  "責務": { "PureNaiveBayesEngine": "設定から checkpoint を学習して Engine を作る" },
  "処理": [
    "探索と学習の設定を保持する",
    "train_checkpoint で学習し、checkpoint_ に保存する"
  ],
  "引数": { "options": "学習と探索の設定" },
  "戻り値": { "engine": "作った Engine" },
  "副作用": { "状態": "checkpoint_ に学習済みモデルを保存する" },
  "エラー": { "std::invalid_argument": "train_checkpoint と同じ" }
}
*/
PureNaiveBayesEngine::PureNaiveBayesEngine(PureNaiveBayesOptions options)
    : options_(options), checkpoint_(train_checkpoint(options)) {}

/*
{
  "責務": { "name": "Engine の表示名（Registry ID）を返す" },
  "戻り値": { "name": "pure_naive_bayes" },
  "副作用": { "状態": "なし" },
  "エラー": { "なし": "" }
}
*/
std::string PureNaiveBayesEngine::name() const {
    return std::string(kPureNaiveBayesRegistryId);
}

/*
{
  "責務": { "training_report": "構築時の学習記録を返す" },
  "戻り値": { "report": "学習データと heldout 評価の記録" },
  "副作用": { "状態": "なし" },
  "エラー": { "なし": "" }
}
*/
const TrainingReport& PureNaiveBayesEngine::training_report() const noexcept {
    return checkpoint_.report;
}

/*
{
  "責務": { "search": "局面の根手を Naive Bayes の評価で選ぶ" },
  "処理": [
    "合法手を Core で列挙し、無ければ指さずに終える",
    "根手ごとに後継を score_child で評価し、node_limit と time_limit を確かめながら続ける",
    "評価値が最大の根手を返す。1つも評価できなければ合法手の先頭を返す（合法fallback）"
  ],
  "引数": {
    "position": "探索する局面（変更しない）",
    "limits": "node_limit は評価する根手の数の上限、time_limit は時間上限"
  },
  "戻り値": { "result": "合法手・評価値・評価した根手の数・停止理由" },
  "副作用": { "状態": "なし" },
  "エラー": { "なし": "" }
}
*/
SearchResult PureNaiveBayesEngine::search(const Position& position, const SearchLimits& limits) {
    SearchResult out;
    const std::vector<Move> root_moves = generate_legal_moves(position);
    if (root_moves.empty()) {
        out.score_cp = -kTerminalScoreCp;
        out.info = "pure_naive_bayes no_legal_moves";
        return out;
    }

    const auto started = std::chrono::steady_clock::now();
    const std::uint64_t node_budget = limits.node_limit.value_or(options_.default_node_limit);
    const Color root = position.side_to_move();
    std::optional<std::size_t> best_index;
    std::int32_t best_score = 0;
    std::uint64_t evaluated = 0;
    std::string stop = "all_evaluated";
    for (std::size_t index = 0; index < root_moves.size(); ++index) {
        if (evaluated >= node_budget) {
            stop = "node_limit";
            break;
        }
        if (limits.time_limit && std::chrono::steady_clock::now() - started >= *limits.time_limit) {
            stop = "time_limit";
            break;
        }
        const Position child = position.after_move(root_moves[index]);
        const std::int32_t score = score_child(child, root, checkpoint_.model, options_.score_scale_cp);
        ++evaluated;
        if (!best_index || score > best_score) {
            best_index = index;
            best_score = score;
        }
    }

    out.nodes = evaluated;
    out.depth = 1;
    const bool fallback = !best_index.has_value();
    if (best_index) {
        out.best_move = root_moves[*best_index];
        out.score_cp = best_score;
    } else {
        // 1つも評価できなかった時は、合法手の先頭を返す（合法fallback）
        out.best_move = root_moves.front();
        out.score_cp = 0;
    }
    out.info = "pure_naive_bayes stop=" + stop + " evaluated=" + std::to_string(evaluated) +
               " fallback=" + (fallback ? "yes" : "no") +
               " train_positions=" + std::to_string(checkpoint_.report.train_positions) +
               " heldout_accuracy=" + std::to_string(checkpoint_.report.heldout_accuracy);
    return out;
}

/*
{
  "責務": { "make_pure_naive_bayes_participant": "設定から Registry に登録する pure_naive_bayes の競技個体を作る" },
  "処理": [
    "family と model_id を Registry ID にし、種別 classical・層 raw にする",
    "学習データの設定と探索の上限を search_config_hash に入れる",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": { "options": "個体の学習と探索の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "副作用": { "状態": "なし" },
  "エラー": { "なし": "" }
}
*/
best::Participant make_pure_naive_bayes_participant(const PureNaiveBayesOptions& options) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = std::string(kPureNaiveBayesRegistryId);
    participant.layer = best::LayerType::raw;
    participant.model_id = std::string(kPureNaiveBayesRegistryId);
    participant.model_version = "v1";
    participant.search_config_hash = best::compute_config_hash({
        {"seed", std::to_string(options.seed)},
        {"training_games", std::to_string(options.training_games)},
        {"max_playout_plies", std::to_string(options.max_playout_plies)},
        {"heldout_modulus", std::to_string(options.heldout_modulus)},
        {"smoothing_alpha", std::to_string(options.smoothing_alpha)},
        {"default_node_limit", std::to_string(options.default_node_limit)},
        {"score_scale_cp", std::to_string(options.score_scale_cp)},
        {"features", "board81_hand14_categorical"},
    });
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "node_or_time_limit"}});
    participant.id = best::participant_id(participant);
    return participant;
}

} // namespace kadoka::shogi::pure_naive_bayes
