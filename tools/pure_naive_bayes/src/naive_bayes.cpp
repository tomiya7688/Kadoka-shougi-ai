#include "kadoka/naive_bayes/naive_bayes.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::naive_bayes {

namespace {

// 同一局面が 4 回出現するには少なくとも 13 局面の履歴が要る（Core の千日手判定の前提）
constexpr std::size_t kRepetitionMinHistory = 13;

// 持ち駒の駒種（Hands の添字順: 歩・香・桂・銀・金・角・飛）の駒価値（暫定の固定値、#481）
constexpr std::array<std::int32_t, 7> kHandValues{1, 3, 3, 5, 6, 8, 10};

// 盤上の持ち駒数を数える上限。これを超える差は同じ bin に入れる（#481）
constexpr std::uint8_t kHandCountCap = 4;

// 自己生成の対局で heldout に回す剰余（添字 % 4 == 3 の局を検証に使う。#481）
constexpr std::size_t kHeldoutModulo = 4;
constexpr std::size_t kHeldoutRemainder = 3;

/*
{
  "責務": { "piece_value": "駒種の駒価値を返す（物質差の特徴に使う、暫定の固定値、#481）" },
  "引数": { "type": "駒種" },
  "戻り値": { "value": "駒価値。玉と空は 0" }
}
*/
std::int32_t piece_value(PieceType type) {
    switch (type) {
    case PieceType::None:
    case PieceType::King:
        return 0;
    case PieceType::Pawn:
        return 1;
    case PieceType::Lance:
    case PieceType::Knight:
        return 3;
    case PieceType::Silver:
        return 5;
    case PieceType::Gold:
    case PieceType::ProPawn:
    case PieceType::ProLance:
    case PieceType::ProKnight:
    case PieceType::ProSilver:
        return 6;
    case PieceType::Bishop:
        return 8;
    case PieceType::Rook:
        return 10;
    case PieceType::Horse:
        return 10;
    case PieceType::Dragon:
        return 12;
    }
    return 0;
}

/*
{
  "責務": { "RandomIndex": "seed から決まる乱数列で、一様な添字を返す（自己生成の着手選択に使う）" },
  "処理": [
    "std::mt19937_64 の生成値を使う",
    "剰余の偏りを避けるため、割り切れない端の値は棄却して引き直す"
  ],
  "フィールド": { "engine_": "std::mt19937_64 の状態。同じ seed なら同じ列を返す" },
  "補足": ["std::uniform_int_distribution は処理系依存のため使わず、決定性を保つ（#481）"]
}
*/
class RandomIndex {
  public:
    /*
    {
      "責務": { "RandomIndex": "seed を受けて乱数列を初期化する" },
      "引数": { "seed": "乱数の種" },
      "副作用": { "engine_": "seed で初期化される" }
    }
    */
    explicit RandomIndex(std::uint64_t seed) : engine_(seed) {}

    /*
    {
      "責務": { "next_index": "[0, count) の一様な添字を返す" },
      "処理": ["2^64 を count で割った余りを棄却しきい値にし、それ未満の値は引き直す"],
      "引数": { "count": "添字の個数。1 以上であること" },
      "戻り値": { "index": "0 以上 count 未満の添字" },
      "副作用": { "engine_": "乱数列を進める" }
    }
    */
    [[nodiscard]] std::size_t next_index(std::size_t count) {
        const std::uint64_t range = static_cast<std::uint64_t>(count);
        const std::uint64_t threshold = (0ULL - range) % range;
        while (true) {
            const std::uint64_t value = engine_();
            if (value >= threshold) {
                return static_cast<std::size_t>(value % range);
            }
        }
    }

  private:
    std::mt19937_64 engine_;
};

/*
{
  "責務": { "CorpusGame": "自己生成した 1 局の局面列と、勝者（引分なら空）を保持する" },
  "フィールド": {
    "positions": "開始局面から終局（または打ち切り）までの局面列",
    "winner": "勝者。引分・打ち切りは空"
  }
}
*/
struct CorpusGame {
    std::vector<Position> positions;
    std::optional<Color> winner;
};

/*
{
  "責務": { "play_corpus_game": "乱数で合法手を選んで 1 局を指し、Core の判定で勝者を決める" },
  "処理": [
    "各局面で Core の終局判定を先に使い、勝者（無ければ敗者の相手）を取る",
    "千日手は Core の判定を使い、連続王手の反則なら相手を勝者にする",
    "合法手が無い、または max_plies に達したら引分として終える"
  ],
  "引数": {
    "rng": "着手選択の乱数列",
    "max_plies": "打ち切りの手数"
  },
  "戻り値": { "game": "局面列と勝者" },
  "副作用": { "rng": "乱数列を進める" }
}
*/
CorpusGame play_corpus_game(RandomIndex& rng, std::uint32_t max_plies) {
    CorpusGame game;
    game.positions.push_back(Position::startpos());
    for (std::uint32_t ply = 0; ply < max_plies; ++ply) {
        const Position current = game.positions.back();
        const TerminalPositionResult terminal = adjudicate_terminal_position(current);
        if (terminal.status != TerminalPositionStatus::Ongoing) {
            if (terminal.winner) {
                game.winner = terminal.winner;
            } else if (terminal.loser) {
                game.winner = opposite(*terminal.loser);
            }
            return game;
        }
        if (game.positions.size() >= kRepetitionMinHistory) {
            const RepetitionResult repetition = adjudicate_repetition(game.positions);
            if (repetition.status == RepetitionStatus::BlackLosesPerpetualCheck) {
                game.winner = Color::White;
                return game;
            }
            if (repetition.status == RepetitionStatus::WhiteLosesPerpetualCheck) {
                game.winner = Color::Black;
                return game;
            }
            if (repetition.status == RepetitionStatus::Draw) {
                return game;
            }
        }
        const std::vector<Move> moves = generate_legal_moves(current);
        if (moves.empty()) {
            return game;
        }
        Position next = current.after_move(moves[rng.next_index(moves.size())]);
        game.positions.push_back(std::move(next));
    }
    return game;
}

/*
{
  "責務": { "outcome_class": "勝者から、局面の手番側視点のクラス番号を作る" },
  "処理": [
    "勝者が手番側なら 0（勝ち）、相手なら 2（負け）",
    "勝者が無い（引分・打ち切り）なら 1（引分）"
  ],
  "引数": {
    "winner": "勝者。空なら引分",
    "side": "局面の手番"
  },
  "戻り値": { "label": "クラス番号（0 勝ち・1 引分・2 負け）" }
}
*/
std::size_t outcome_class(const std::optional<Color>& winner, Color side) {
    if (!winner) {
        return 1;
    }
    return *winner == side ? 0 : 2;
}

/*
{
  "責務": { "terminal_root_reward": "Core の終局判定を、根の手番から見た報酬 [-1,1] に変換する" },
  "処理": [
    "勝者が根の手番なら +1、勝者が相手なら -1",
    "敗者が根の手番なら -1、敗者が相手なら +1",
    "勝敗が無い場合は 0"
  ],
  "引数": {
    "terminal": "Core の終局判定結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬。[-1,1]" }
}
*/
double terminal_root_reward(const TerminalPositionResult& terminal, Color root) {
    if (terminal.winner) {
        return *terminal.winner == root ? 1.0 : -1.0;
    }
    if (terminal.loser) {
        return *terminal.loser == root ? -1.0 : 1.0;
    }
    return 0.0;
}

/*
{
  "責務": { "repetition_root_reward": "Core の千日手判定を、根の手番から見た報酬 [-1,1] に変換する" },
  "処理": [
    "通常の千日手（Draw）は 0",
    "先手の連続王手の反則なら、先手が根ならば -1、後手が根ならば +1",
    "後手の連続王手の反則なら、後手が根ならば -1、先手が根ならば +1",
    "None は 0 を返す"
  ],
  "引数": {
    "status": "Core の千日手判定の結果",
    "root": "根局面の手番"
  },
  "戻り値": { "reward": "根の手番から見た報酬。None の場合は 0" }
}
*/
double repetition_root_reward(RepetitionStatus status, Color root) {
    switch (status) {
    case RepetitionStatus::None:
    case RepetitionStatus::Draw:
        return 0.0;
    case RepetitionStatus::BlackLosesPerpetualCheck:
        return root == Color::Black ? -1.0 : 1.0;
    case RepetitionStatus::WhiteLosesPerpetualCheck:
        return root == Color::White ? -1.0 : 1.0;
    }
    return 0.0;
}

/*
{
  "責務": { "elapsed_over": "開始から時間上限を超えたかを判定する" },
  "引数": {
    "start": "探索を始めた時刻",
    "limit": "時間上限。空なら上限なし"
  },
  "戻り値": { "over": "上限があり、経過が上限以上なら true" }
}
*/
bool elapsed_over(std::chrono::steady_clock::time_point start, const std::optional<std::chrono::milliseconds>& limit) {
    if (!limit) {
        return false;
    }
    return std::chrono::steady_clock::now() - start >= *limit;
}

/*
{
  "責務": { "child_root_value": "根の合法手の後継局面を、Core の判定と Naive Bayes で根視点の値にする" },
  "処理": [
    "後継が終局なら Core の終局判定から報酬を作る",
    "履歴が 13 局面以上なら Core の千日手判定を使い、千日手なら報酬を作る",
    "それ以外は後継の手番側視点の事後 P(勝ち) - P(負け) を根視点へ符号を合わせる"
  ],
  "引数": {
    "child": "根の手を指した後の局面",
    "work": "履歴の作業用の列。呼び出し前後で内容は変わらない",
    "root": "根局面の手番",
    "checkpoint": "固定の学習済みモデル"
  },
  "戻り値": { "value": "根の手番から見た値。[-1,1]" },
  "副作用": { "work": "一時的に後継局面を末尾へ足し、呼び出し前に取り除く" }
}
*/
double child_root_value(const Position& child, std::vector<Position>& work, Color root,
                        const NaiveBayesCheckpoint& checkpoint) {
    const TerminalPositionResult terminal = adjudicate_terminal_position(child);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        return terminal_root_reward(terminal, root);
    }
    work.push_back(child);
    double value = 0.0;
    if (work.size() >= kRepetitionMinHistory) {
        const RepetitionResult repetition = adjudicate_repetition(work);
        if (repetition.status != RepetitionStatus::None) {
            value = repetition_root_reward(repetition.status, root);
            work.pop_back();
            return value;
        }
    }
    work.pop_back();
    const double mover_view = checkpoint.model.value(extract_features(child));
    value = child.side_to_move() == root ? mover_view : -mover_view;
    return std::clamp(value, -1.0, 1.0);
}

} // namespace

/*
{
  "責務": { "train": "1 件の標本の特徴とクラスを頻度に加える" },
  "引数": {
    "features": "標本の離散特徴",
    "label": "クラス番号（0 勝ち・1 引分・2 負け）"
  },
  "副作用": { "class_count": "クラスの標本数が 1 増える", "counts": "各特徴の該当 bin が 1 増える" },
  "エラー": { "std::invalid_argument": "label が範囲外、または特徴が bin の範囲外" }
}
*/
void NaiveBayesModel::train(const FeatureVector& features, std::size_t label) {
    if (label >= kClassCount) {
        throw std::invalid_argument("naive bayes label is out of range");
    }
    for (std::size_t feature = 0; feature < kFeatureCount; ++feature) {
        if (features[feature] > kFeatureBins[feature]) {
            throw std::invalid_argument("naive bayes feature bin is out of range");
        }
    }
    class_count[label] += 1;
    for (std::size_t feature = 0; feature < kFeatureCount; ++feature) {
        counts[feature][label][features[feature]] += 1;
    }
}

/*
{
  "責務": { "posterior": "特徴から手番側視点のクラス事後確率を計算する" },
  "処理": [
    "各クラスの log 事前確率（(標本数 + 1) / (全体 + 3)）と log 尤度の和を作る",
    "尤度は (頻度 + 1) / (クラス標本数 + bin 数 + 1) で平滑化し、ゼロ頻度を残さない",
    "logsumexp で正規化し、確率に戻す"
  ],
  "引数": { "features": "局面の離散特徴" },
  "戻り値": { "probabilities": "勝ち・引分・負けの確率。合計は 1" },
  "副作用": { "なし": "モデルは変更しない" },
  "エラー": { "std::invalid_argument": "特徴が bin の範囲外" }
}
*/
std::array<double, kClassCount> NaiveBayesModel::posterior(const FeatureVector& features) const {
    for (std::size_t feature = 0; feature < kFeatureCount; ++feature) {
        if (features[feature] > kFeatureBins[feature]) {
            throw std::invalid_argument("naive bayes feature bin is out of range");
        }
    }
    std::uint64_t total = 0;
    for (const std::uint64_t count : class_count) {
        total += count;
    }
    std::array<double, kClassCount> log_score{};
    for (std::size_t label = 0; label < kClassCount; ++label) {
        const double prior = static_cast<double>(class_count[label] + 1) / static_cast<double>(total + kClassCount);
        log_score[label] = std::log(prior);
        for (std::size_t feature = 0; feature < kFeatureCount; ++feature) {
            const double numerator = static_cast<double>(counts[feature][label][features[feature]] + 1);
            const double denominator = static_cast<double>(class_count[label] + kFeatureBins[feature] + 1);
            log_score[label] += std::log(numerator / denominator);
        }
    }
    const double peak = *std::max_element(log_score.begin(), log_score.end());
    double sum = 0.0;
    std::array<double, kClassCount> probabilities{};
    for (std::size_t label = 0; label < kClassCount; ++label) {
        probabilities[label] = std::exp(log_score[label] - peak);
        sum += probabilities[label];
    }
    for (double& probability : probabilities) {
        probability /= sum;
    }
    return probabilities;
}

/*
{
  "責務": { "value": "手番側視点の評価値 P(勝ち) - P(負け) を返す" },
  "引数": { "features": "局面の離散特徴" },
  "戻り値": { "value": "[-1,1] の評価値" }
}
*/
double NaiveBayesModel::value(const FeatureVector& features) const {
    const std::array<double, kClassCount> probabilities = posterior(features);
    return probabilities[0] - probabilities[2];
}

/*
{
  "責務": { "extract_features": "局面から手番側視点の離散特徴を取り出す" },
  "処理": [
    "物質差（盤上と持ち駒の駒価値の差）を [-10,10] に丸めて 2 点刻みの bin にする",
    "手番側の王手の有無、双方の持ち駒数（4 以上は 4）、玉の進み（自陣・中盤・敵陣寄り）を取る",
    "玉が見つからない場合は玉の進みを未知 bin にする"
  ],
  "引数": { "position": "特徴を取る局面" },
  "戻り値": { "features": "離散特徴" },
  "副作用": { "なし": "局面は変更しない" }
}
*/
FeatureVector extract_features(const Position& position) {
    const Color stm = position.side_to_move();
    const Color opp = opposite(stm);
    std::int32_t material = 0;
    std::uint8_t king_advance_bin = static_cast<std::uint8_t>(kFeatureBins[4]);
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Piece& piece = position.at(Square{file, rank});
            if (piece.empty()) {
                continue;
            }
            const std::int32_t value = piece_value(piece.type);
            material += piece.color == stm ? value : -value;
            if (piece.type == PieceType::King && piece.color == stm) {
                // 先手の自陣は 9 段目、後手の自陣は 1 段目とみなして進みを数える
                const int advance = stm == Color::Black ? 9 - static_cast<int>(rank) : static_cast<int>(rank) - 1;
                king_advance_bin = advance <= 2 ? 0 : (advance <= 5 ? 1 : 2);
            }
        }
    }
    const Hands& hands = position.hands();
    const auto& stm_hand = stm == Color::Black ? hands.black : hands.white;
    const auto& opp_hand = opp == Color::Black ? hands.black : hands.white;
    std::uint32_t stm_hand_total = 0;
    std::uint32_t opp_hand_total = 0;
    for (std::size_t index = 0; index < kHandValues.size(); ++index) {
        material += kHandValues[index] * static_cast<std::int32_t>(stm_hand[index]);
        material -= kHandValues[index] * static_cast<std::int32_t>(opp_hand[index]);
        stm_hand_total += stm_hand[index];
        opp_hand_total += opp_hand[index];
    }
    const std::int32_t clamped = std::clamp(material, -10, 10);
    FeatureVector features{};
    features[0] = static_cast<std::uint8_t>((clamped + 10) / 2);
    features[1] = is_in_check(position, stm) ? 1 : 0;
    features[2] = static_cast<std::uint8_t>(std::min<std::uint32_t>(stm_hand_total, kHandCountCap));
    features[3] = static_cast<std::uint8_t>(std::min<std::uint32_t>(opp_hand_total, kHandCountCap));
    features[4] = king_advance_bin;
    return features;
}

/*
{
  "責務": { "train_checkpoint": "固定 seed の自己生成対局から学習し、heldout で検証した checkpoint を作る" },
  "処理": [
    "設定を検査する。corpus_games は heldout 用に 4 以上が必要",
    "乱数の一様選択で合法手を指す対局を corpus_games 局生成する（外部棋譜は使わない）",
    "添字 % 4 == 3 の局を heldout に回し、対局単位で train と分離する",
    "各局面の特徴と、その局の結果を手番側視点にしたクラスを作り、train 局だけで学習する",
    "heldout 局の平均負の対数尤度と正解率を記録する"
  ],
  "引数": { "config": "学習データの設定" },
  "戻り値": { "checkpoint": "学習済みモデルと検証結果" },
  "副作用": { "なし": "局面や外部状態は変更しない。同じ設定なら同じ結果になる" },
  "エラー": { "std::invalid_argument": "corpus_games が 4 未満、corpus_max_plies が 1 未満、または score_scale_cp が 1 未満" }
}
*/
NaiveBayesCheckpoint train_checkpoint(const NaiveBayesConfig& config) {
    if (config.corpus_games < kHeldoutModulo) {
        throw std::invalid_argument("naive bayes corpus_games must be at least 4");
    }
    if (config.corpus_max_plies < 1) {
        throw std::invalid_argument("naive bayes corpus_max_plies must be at least 1");
    }
    if (config.score_scale_cp < 1) {
        throw std::invalid_argument("naive bayes score_scale_cp must be at least 1");
    }
    NaiveBayesCheckpoint checkpoint;
    RandomIndex rng(config.corpus_seed);
    std::vector<std::pair<FeatureVector, std::size_t>> heldout;
    for (std::uint32_t game_index = 0; game_index < config.corpus_games; ++game_index) {
        const CorpusGame game = play_corpus_game(rng, config.corpus_max_plies);
        const bool is_heldout = game_index % kHeldoutModulo == kHeldoutRemainder;
        if (is_heldout) {
            checkpoint.heldout_games += 1;
        } else {
            checkpoint.train_games += 1;
        }
        for (const Position& position : game.positions) {
            const FeatureVector features = extract_features(position);
            const std::size_t label = outcome_class(game.winner, position.side_to_move());
            if (is_heldout) {
                heldout.emplace_back(features, label);
            } else {
                checkpoint.model.train(features, label);
                checkpoint.train_samples += 1;
            }
        }
    }
    // 検証は学習後のモデルで行う。heldout の標本は学習に一度も使っていない
    double log_loss_sum = 0.0;
    std::uint64_t correct = 0;
    for (const auto& [features, label] : heldout) {
        const std::array<double, kClassCount> probabilities = checkpoint.model.posterior(features);
        log_loss_sum += -std::log(probabilities[label]);
        const auto best = std::max_element(probabilities.begin(), probabilities.end());
        if (static_cast<std::size_t>(best - probabilities.begin()) == label) {
            correct += 1;
        }
    }
    checkpoint.heldout_samples = heldout.size();
    if (!heldout.empty()) {
        checkpoint.heldout_log_loss = log_loss_sum / static_cast<double>(heldout.size());
        checkpoint.heldout_accuracy = static_cast<double>(correct) / static_cast<double>(heldout.size());
    }
    return checkpoint;
}

/*
{
  "責務": { "run_naive_bayes": "根の合法手を 1 手ずつ後継局面で評価し、完了した評価のうち最大の手を選ぶ探索本体" },
  "処理": [
    "履歴が空、末尾が局面と違えば例外。scale_cp が 1 未満なら例外",
    "根が終端、または合法手が無ければ指さずに理由を返す",
    "開始時に先頭の合法手を fallback として確保する",
    "各手の前に中断旗と時間上限を確かめ、後継の値を child_root_value で求める",
    "node_limit に達するか全手を評価したら止める。完了した評価のうち最大の値の手を返す。同点は先頭の手"
  ],
  "引数": {
    "position": "探索対象の局面",
    "history": "実対局の局面履歴。末尾は position と一致すること",
    "limits": "time_limit は時間上限、node_limit は評価した手の数の上限（無ければ全手）。depth_limit は使わない",
    "checkpoint": "固定の学習済みモデル",
    "scale_cp": "評価値を cp へ写す倍率。config.score_scale_cp と同じ値",
    "cancel": "中断旗"
  },
  "戻り値": { "outcome": "探索結果、根手ごとの内訳、停止理由" },
  "副作用": { "なし": "局面・履歴・モデルは変更しない" },
  "エラー": { "std::invalid_argument": "履歴が空、末尾が局面と不一致、または scale_cp が 1 未満" },
  "補足": ["停止理由は node_limit・time_limit・cancel・terminal・no_legal_moves・complete のいずれか", "中断や時間切れの時は、完了した評価の中で最大の手を返す（#481 の解釈。報告で確認する）"]
}
*/
NaiveBayesOutcome run_naive_bayes(const Position& position, std::span<const Position> history,
                                  const SearchLimits& limits, const NaiveBayesCheckpoint& checkpoint,
                                  std::int32_t scale_cp, const std::atomic<bool>& cancel) {
    if (history.empty() || !detail::same_position(history.back(), position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    if (scale_cp < 1) {
        throw std::invalid_argument("naive bayes score_scale_cp must be at least 1");
    }
    NaiveBayesOutcome outcome;
    const auto started = std::chrono::steady_clock::now();

    // 根が終端なら指す手が無いため、理由だけ返す
    const TerminalPositionResult root_terminal = adjudicate_terminal_position(position);
    if (root_terminal.status != TerminalPositionStatus::Ongoing) {
        outcome.stop = "terminal";
        outcome.result.info = "pure_naive_bayes stop=terminal";
        return outcome;
    }
    const std::vector<Move> moves = generate_legal_moves(position);
    if (moves.empty()) {
        outcome.stop = "no_legal_moves";
        outcome.result.info = "pure_naive_bayes stop=no_legal_moves";
        return outcome;
    }

    const Color root = position.side_to_move();
    outcome.arms.reserve(moves.size());
    for (const Move& move : moves) {
        NaiveBayesArmStats arm;
        arm.move = move;
        outcome.arms.push_back(arm);
    }
    // 開始時点で合法な fallback を確保する。評価が 1 手も完了しなくても、この手を返す
    outcome.result.best_move = moves.front();

    // node_limit が無ければ全手を評価して探索を必ず終わらせる
    const std::uint64_t budget = limits.node_limit.value_or(static_cast<std::uint64_t>(moves.size()));
    std::vector<Position> work(history.begin(), history.end());
    work.reserve(history.size() + 1);
    std::uint64_t nodes = 0;
    std::optional<std::size_t> best;
    double best_value = 0.0;
    std::string stop = "complete";
    for (std::size_t index = 0; index < moves.size(); ++index) {
        // 各手の評価の前に中断旗と時間上限を確かめる
        if (nodes >= budget) {
            stop = "node_limit";
            break;
        }
        if (cancel.load(std::memory_order_relaxed)) {
            stop = "cancel";
            break;
        }
        if (elapsed_over(started, limits.time_limit)) {
            stop = "time_limit";
            break;
        }
        const Position child = position.after_move(moves[index]);
        const double value = child_root_value(child, work, root, checkpoint);
        outcome.arms[index].evaluated = true;
        outcome.arms[index].value = value;
        nodes += 1;
        if (!best || value > best_value) {
            best = index;
            best_value = value;
        }
    }

    std::int32_t score_cp = 0;
    if (best) {
        outcome.result.best_move = moves[*best];
        score_cp = static_cast<std::int32_t>(std::lround(best_value * static_cast<double>(scale_cp)));
    }
    outcome.result.score_cp = score_cp;
    outcome.result.nodes = nodes;
    outcome.result.depth = 1;
    outcome.result.info = "pure_naive_bayes stop=" + stop + " evaluated=" + std::to_string(nodes) +
                          " arms=" + std::to_string(moves.size()) +
                          " train_games=" + std::to_string(checkpoint.train_games);
    outcome.stop = stop;
    return outcome;
}

/*
{
  "責務": { "NaiveBayesEngine": "設定を受けて checkpoint を学習し、Engine を作る" },
  "引数": { "config": "学習データと換算の設定" },
  "エラー": { "std::invalid_argument": "設定が不正（train_checkpoint と同じ）" }
}
*/
NaiveBayesEngine::NaiveBayesEngine(NaiveBayesConfig config)
    : config_(config), checkpoint_(std::make_shared<const NaiveBayesCheckpoint>(train_checkpoint(config_))) {}

/*
{
  "責務": { "name": "Registry ID と同じ個体名を返す" },
  "戻り値": { "name": "pure_naive_bayes" }
}
*/
std::string NaiveBayesEngine::name() const {
    return "pure_naive_bayes";
}

/*
{
  "責務": { "search": "履歴なしの探索。局面だけを履歴とみなして探索本体へ渡す" },
  "引数": {
    "position": "探索対象の局面",
    "limits": "探索の上限"
  },
  "戻り値": { "result": "探索結果。info に停止理由を書く" }
}
*/
SearchResult NaiveBayesEngine::search(const Position& position, const SearchLimits& limits) {
    const Position single[1] = {position};
    const SearchRequest request{position, limits, SearchHistoryView{std::span<const Position>(single, 1)}};
    return search(request);
}

/*
{
  "責務": { "history_aware": "履歴つき探索を実装しているため true を返す" },
  "戻り値": { "aware": "true" }
}
*/
bool NaiveBayesEngine::history_aware() const {
    return true;
}

/*
{
  "責務": { "search": "履歴つきの探索要求を処理し、千日手判定へ実対局の履歴を渡す" },
  "処理": [
    "探索本体（run_naive_bayes）へ局面・上限・履歴・固定の checkpoint・中断旗を渡す",
    "内訳は捨て、Engine の結果だけを返す"
  ],
  "引数": { "request": "局面・上限・履歴をまとめた要求" },
  "戻り値": { "result": "探索結果" },
  "エラー": { "std::invalid_argument": "履歴が空、または末尾が探索対象と一致しない" }
}
*/
SearchResult NaiveBayesEngine::search(const SearchRequest& request) {
    return run_naive_bayes(request.position, request.history.positions, request.limits, *checkpoint_,
                           config_.score_scale_cp, cancel_)
        .result;
}

/*
{
  "責務": { "request_cancel": "実行中または次の探索へ中断を要求する" },
  "副作用": { "cancel_": "true になる。clear_cancel を呼ぶまで探索は打ち切られる" }
}
*/
void NaiveBayesEngine::request_cancel() noexcept {
    cancel_.store(true, std::memory_order_relaxed);
}

/*
{
  "責務": { "clear_cancel": "中断要求を取り消す" },
  "副作用": { "cancel_": "false になる" }
}
*/
void NaiveBayesEngine::clear_cancel() noexcept {
    cancel_.store(false, std::memory_order_relaxed);
}

/*
{
  "責務": { "cancel_requested": "中断要求が立っているかを返す" },
  "戻り値": { "requested": "旗が立っていれば true" }
}
*/
bool NaiveBayesEngine::cancel_requested() const noexcept {
    return cancel_.load(std::memory_order_relaxed);
}

/*
{
  "責務": { "checkpoint": "生成時に学習した checkpoint を返す（検証結果の記録に使う）" },
  "戻り値": { "checkpoint": "固定の学習済みモデルと検証結果" }
}
*/
const NaiveBayesCheckpoint& NaiveBayesEngine::checkpoint() const noexcept {
    return *checkpoint_;
}

} // namespace kadoka::shogi::naive_bayes
