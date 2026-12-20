#include "kadoka/naive_bayes/naive_bayes.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::naive_bayes {

namespace {

// 千日手の判定に必要な最小の履歴長。同一局面 4 回には少なくとも 13 局面が要る
constexpr std::size_t kMinRepetitionHistory = 13;

// 持ち駒の順（歩・香・桂・銀・金・角・飛）の価値
constexpr std::array<int, 7> kHandValues = {1, 3, 3, 5, 6, 8, 10};

/*
{
  "責務": { "piece_value": "盤上の駒の価値を返す。玉は 0 とする" },
  "引数": { "type": "駒の種類" },
  "戻り値": { "value": "駒の価値（素材差の計算に使う）" }
}
*/
int piece_value(PieceType type) {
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
  "責務": { "bin_material": "素材差を 5 段階の bin へ写す" },
  "引数": { "diff": "手番側から見た素材差" },
  "戻り値": { "bin": "0 から 4 の bin 番号" }
}
*/
std::uint8_t bin_material(int diff) {
    if (diff < -5) {
        return 0;
    }
    if (diff < -1) {
        return 1;
    }
    if (diff <= 1) {
        return 2;
    }
    if (diff <= 5) {
        return 3;
    }
    return 4;
}

/*
{
  "責務": { "clamp_count": "件数を 0 から 3 の範囲に丸める" },
  "引数": { "count": "丸める前の件数" },
  "戻り値": { "bin": "0 から 3 の bin 番号" }
}
*/
std::uint8_t clamp_count(int count) {
    return static_cast<std::uint8_t>(std::min(count, 3));
}

/*
{
  "責務": { "bin_hand": "持ち駒数を 4 段階の bin へ写す" },
  "引数": { "count": "手番側の持ち駒の総数" },
  "戻り値": { "bin": "0 から 3 の bin 番号" }
}
*/
std::uint8_t bin_hand(int count) {
    if (count == 0) {
        return 0;
    }
    if (count <= 2) {
        return 1;
    }
    if (count <= 5) {
        return 2;
    }
    return 3;
}

/*
{
  "責務": { "find_king": "指定の色の玉の位置を探す" },
  "処理": ["盤の 81 マスを走査し、最初に見つかった玉の位置を返す"],
  "引数": {
    "position": "探す局面",
    "color": "玉の色"
  },
  "戻り値": { "square": "玉の位置。盤上に無ければ空" }
}
*/
std::optional<Square> find_king(const Position& position, Color color) {
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Piece& piece = position.at(Square{file, rank});
            if (piece.type == PieceType::King && piece.color == color) {
                return Square{file, rank};
            }
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "count_neighbors": "指定のマスの周囲 8 マスにある、指定の色の非玉駒数を数える" },
  "引数": {
    "position": "数える局面",
    "center": "中心のマス",
    "color": "数える駒の色"
  },
  "戻り値": { "count": "周囲の非玉駒数" }
}
*/
int count_neighbors(const Position& position, Square center, Color color) {
    int count = 0;
    for (int df = -1; df <= 1; ++df) {
        for (int dr = -1; dr <= 1; ++dr) {
            if (df == 0 && dr == 0) {
                continue;
            }
            const int file = static_cast<int>(center.file) + df;
            const int rank = static_cast<int>(center.rank) + dr;
            if (file < 1 || file > 9 || rank < 1 || rank > 9) {
                continue;
            }
            const Piece& piece = position.at(Square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)});
            if (!piece.empty() && piece.color == color && piece.type != PieceType::King) {
                ++count;
            }
        }
    }
    return count;
}

/*
{
  "責務": { "count_front_pieces": "手番側の非玉駒のうち、相手陣に近い 3 段にある駒数を数える" },
  "処理": [
    "先手の敵陣は 1 から 3 段、後手の敵陣は 7 から 9 段とする",
    "盤の 81 マスを走査して数える"
  ],
  "引数": {
    "position": "数える局面",
    "color": "手番側の色"
  },
  "戻り値": { "count": "前線の非玉駒数" }
}
*/
int count_front_pieces(const Position& position, Color color) {
    int count = 0;
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Piece& piece = position.at(Square{file, rank});
            if (piece.empty() || piece.color != color || piece.type == PieceType::King) {
                continue;
            }
            const bool front = color == Color::Black ? rank <= 3 : rank >= 7;
            if (front) {
                ++count;
            }
        }
    }
    return count;
}

/*
{
  "責務": { "game_seed": "局番号から、その局の乱数の種を作る" },
  "処理": ["seed と局番号を混ぜ、splitmix64 の 1 段で散らす"],
  "引数": {
    "seed": "学習設定の seed",
    "game": "局番号"
  },
  "戻り値": { "value": "その局の乱数の種" }
}
*/
std::uint64_t game_seed(std::uint64_t seed, std::uint64_t game) {
    std::uint64_t z = seed + 0x9E3779B97F4A7C15ULL * (game + 1);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": { "SplitMix": "自己対局の着手選択に使う決定的な乱数列を保持する" },
  "フィールド": { "state_": "乱数列の内部状態" },
  "補足": ["同じ種なら同じ列になる。外部の乱数源は使わない"]
}
*/
class SplitMix {
  public:
    /*
    {
      "責務": { "SplitMix": "種を受けて乱数列を作る" },
      "引数": { "seed": "乱数の種" }
    }
    */
    explicit SplitMix(std::uint64_t seed) : state_(seed) {}

    /*
    {
      "責務": { "next_index": "0 から n-1 の一様に近い整数を返す" },
      "引数": { "n": "要素数。1 以上" },
      "戻り値": { "index": "0 以上 n 未満の整数" }
    }
    */
    std::size_t next_index(std::size_t n) {
        state_ += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        z ^= z >> 31;
        return static_cast<std::size_t>(z % n);
    }

  private:
    std::uint64_t state_;
};

/*
{
  "責務": { "terminal_or_repetition_outcome": "自己対局の現在局面で、終局か千日手で決まった勝敗を求める。決まらなければ空" },
  "処理": [
    "終局は Core の終端判定の勝者を使う",
    "連続王手の千日手は反則側の負けとして、相手を勝者にする",
    "通常の千日手と打ち切りは勝者なし"
  ],
  "引数": {
    "position": "判定する現在の局面",
    "history": "局面履歴。末尾は position"
  },
  "戻り値": { "winner": "勝った側。勝敗が付かなければ空" },
  "補足": ["勝敗が付かない局の教師は作らない"]
}
*/
std::optional<std::optional<Color>> terminal_or_repetition_outcome(const Position& position,
                                                                   std::span<const Position> history) {
    const TerminalPositionResult terminal = adjudicate_terminal_position(position);
    if (terminal.status != TerminalPositionStatus::Ongoing) {
        return terminal.winner;
    }
    if (history.size() >= kMinRepetitionHistory) {
        switch (adjudicate_repetition(history).status) {
        case RepetitionStatus::None:
            break;
        case RepetitionStatus::Draw:
            return std::optional<Color>{};
        case RepetitionStatus::BlackLosesPerpetualCheck:
            return std::optional<Color>{Color::White};
        case RepetitionStatus::WhiteLosesPerpetualCheck:
            return std::optional<Color>{Color::Black};
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "play_selfplay_game": "1 局を一様ランダムの合法手で指し、各局面の特徴と勝敗の教師を作る" },
  "処理": [
    "各手番で終局・千日手を Core で判定し、決まれば打ち切る",
    "未終局の局面は特徴を取り、合法手から乱数で 1 手を選んで進める",
    "上限手数に達したら勝敗なしとする"
  ],
  "引数": {
    "game": "局番号（乱数の種の決定に使う）",
    "config": "学習の設定"
  },
  "戻り値": { "examples": "勝敗が付いた局の教師。勝敗が無ければ空" }
}
*/
std::vector<TrainingExample> play_selfplay_game(std::uint64_t game, const NaiveBayesConfig& config) {
    SplitMix rng(game_seed(config.seed, game));
    Position current = Position::startpos();
    std::vector<Position> history{current};
    std::vector<std::pair<FeatureVector, Color>> visited;
    std::optional<Color> winner;
    bool decided = false;

    for (std::uint32_t ply = 0; ply < config.max_selfplay_plies; ++ply) {
        const std::optional<std::optional<Color>> outcome = terminal_or_repetition_outcome(current, history);
        if (outcome) {
            winner = *outcome;
            decided = true;
            break;
        }
        const std::vector<Move> moves = generate_legal_moves(current);
        if (moves.empty()) {
            // 合法手が無い局面は終端判定で既に処理されるため、ここへは来ない想定。安全側で打ち切る
            break;
        }
        visited.emplace_back(extract_features(current), current.side_to_move());
        current = current.after_move(moves[rng.next_index(moves.size())]);
        history.push_back(current);
    }

    std::vector<TrainingExample> examples;
    if (!decided || !winner) {
        return examples;
    }
    examples.reserve(visited.size());
    for (const auto& [features, side] : visited) {
        examples.push_back(TrainingExample{features, side == *winner});
    }
    return examples;
}

} // namespace

/*
{
  "責務": { "extract_features": "局面から、手番側の視点の離散特徴を作る" },
  "処理": [
    "素材差を手番側の盤上と持ち駒の価値から求め、5 段階に分ける",
    "手番側の前線の非玉駒数と、玉周囲の手番側駒数、相手玉周囲の手番側駒数を 0 から 3 で丸める",
    "手番側の持ち駒数を 4 段階に分ける"
  ],
  "引数": { "position": "特徴を作る局面（変更しない）" },
  "戻り値": { "features": "手番側の視点の離散特徴" }
}
*/
FeatureVector extract_features(const Position& position) {
    const Color own = position.side_to_move();
    const Color enemy = opposite(own);

    int material = 0;
    for (std::uint8_t file = 1; file <= 9; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const Piece& piece = position.at(Square{file, rank});
            if (piece.empty()) {
                continue;
            }
            material += piece.color == own ? piece_value(piece.type) : -piece_value(piece.type);
        }
    }
    const Hands& hands = position.hands();
    const auto& own_hand = own == Color::Black ? hands.black : hands.white;
    const auto& enemy_hand = own == Color::Black ? hands.white : hands.black;
    int own_hand_total = 0;
    for (std::size_t index = 0; index < kHandValues.size(); ++index) {
        material += kHandValues[index] * static_cast<int>(own_hand[index]);
        material -= kHandValues[index] * static_cast<int>(enemy_hand[index]);
        own_hand_total += own_hand[index];
    }

    FeatureVector features;
    features.bins[0] = bin_material(material);
    features.bins[1] = clamp_count(count_front_pieces(position, own));

    const std::optional<Square> own_king = find_king(position, own);
    const std::optional<Square> enemy_king = find_king(position, enemy);
    features.bins[2] = own_king ? clamp_count(count_neighbors(position, *own_king, own)) : 0;
    features.bins[3] = enemy_king ? clamp_count(count_neighbors(position, *enemy_king, own)) : 0;
    features.bins[4] = bin_hand(own_hand_total);
    return features;
}

/*
{
  "責務": { "generate_selfplay_dataset": "固定 seed の一様ランダム自己対局から、局単位で学習用と held-out 用の教師を作る" },
  "処理": [
    "局番号ごとに自己対局を行い、勝敗が付いた局の教師を作る",
    "局番号を heldout_every で割った余りが heldout_every - 1 の局を held-out に入れる",
    "それ以外の局は学習用に入れる"
  ],
  "引数": { "config": "学習の設定。heldout_every は 2 以上" },
  "戻り値": { "dataset": "学習用と held-out 用の教師" },
  "エラー": { "std::invalid_argument": "heldout_every が 2 未満" }
}
*/
Dataset generate_selfplay_dataset(const NaiveBayesConfig& config) {
    if (config.heldout_every < 2) {
        throw std::invalid_argument("naive bayes heldout_every must be at least 2");
    }
    Dataset dataset;
    for (std::size_t game = 0; game < config.train_games; ++game) {
        std::vector<TrainingExample> examples = play_selfplay_game(game, config);
        const bool held_out = game % config.heldout_every == config.heldout_every - 1;
        std::vector<TrainingExample>& target = held_out ? dataset.heldout : dataset.train;
        target.insert(target.end(), examples.begin(), examples.end());
    }
    return dataset;
}

/*
{
  "責務": { "NaiveBayesModel": "件数を 0 にした空のモデルを作る（平滑化の加算値は 1）" }
}
*/
NaiveBayesModel::NaiveBayesModel() = default;

/*
{
  "責務": { "train": "教師から件数を数え、平滑化の加算値を設定したモデルを作る" },
  "処理": ["教師を 1 件ずつ見て、特徴の bin と勝敗の件数を増やす"],
  "引数": {
    "examples": "学習用の教師",
    "alpha": "Laplace 平滑化の加算値。0 より大きいこと"
  },
  "戻り値": { "model": "学習済みモデル" },
  "エラー": { "std::invalid_argument": "alpha が 0 以下、または NaN" }
}
*/
NaiveBayesModel NaiveBayesModel::train(std::span<const TrainingExample> examples, double alpha) {
    if (!(alpha > 0.0)) {
        throw std::invalid_argument("naive bayes laplace alpha must be positive");
    }
    NaiveBayesModel model;
    model.alpha_ = alpha;
    for (const TrainingExample& example : examples) {
        const std::size_t label = example.side_to_move_won ? 1 : 0;
        model.totals_[label] += 1;
        for (std::size_t feature = 0; feature < kFeatureCount; ++feature) {
            const std::size_t bin = example.features.bins[feature];
            model.counts_[feature][bin][label] += 1;
        }
    }
    return model;
}

/*
{
  "責務": { "win_probability": "局面の手番側が勝つ事後確率を返す" },
  "処理": [
    "勝敗ごとに、事前確率と各特徴の平滑化した条件付き確率の対数を足す",
    "logsumexp で正規化し、手番側が勝つ確率を返す"
  ],
  "引数": { "features": "局面の離散特徴" },
  "戻り値": { "probability": "手番側が勝つ確率。0 から 1" }
}
*/
double NaiveBayesModel::win_probability(const FeatureVector& features) const {
    const double total = static_cast<double>(totals_[0] + totals_[1]);
    std::array<double, 2> log_score{};
    for (std::size_t label = 0; label < 2; ++label) {
        // 事前確率の対数
        log_score[label] = std::log((static_cast<double>(totals_[label]) + alpha_) / (total + 2.0 * alpha_));
        for (std::size_t feature = 0; feature < kFeatureCount; ++feature) {
            const std::size_t bin = features.bins[feature];
            const double numerator = static_cast<double>(counts_[feature][bin][label]) + alpha_;
            const double denominator =
                static_cast<double>(totals_[label]) + alpha_ * static_cast<double>(kFeatureBinCounts[feature]);
            log_score[label] += std::log(numerator / denominator);
        }
    }
    // logsumexp で正規化する。最大値を引いて桁落ちを防ぐ
    const double maximum = std::max(log_score[0], log_score[1]);
    const double lose = std::exp(log_score[0] - maximum);
    const double win = std::exp(log_score[1] - maximum);
    return win / (win + lose);
}

/*
{
  "責務": { "log_loss": "教師の集合に対する平均の対数損失を返す（予測誤差の指標）" },
  "処理": ["各教師の勝ち確率を求め、正解の確率の対数を平均して符号を反転する"],
  "引数": { "examples": "評価する教師の集合" },
  "戻り値": { "loss": "平均の対数損失。空なら 0" }
}
*/
double NaiveBayesModel::log_loss(std::span<const TrainingExample> examples) const {
    if (examples.empty()) {
        return 0.0;
    }
    // 確率が 0 や 1 になっても対数が発散しないように小さい下限で挟む
    constexpr double kEpsilon = 1e-12;
    double sum = 0.0;
    for (const TrainingExample& example : examples) {
        const double p = std::clamp(win_probability(example.features), kEpsilon, 1.0 - kEpsilon);
        sum += example.side_to_move_won ? std::log(p) : std::log(1.0 - p);
    }
    return -sum / static_cast<double>(examples.size());
}

/*
{
  "責務": { "accuracy": "勝ち確率が 0.5 以上なら勝ちと予測し、その正答率を返す" },
  "引数": { "examples": "評価する教師の集合" },
  "戻り値": { "rate": "正答率。空なら 0" }
}
*/
double NaiveBayesModel::accuracy(std::span<const TrainingExample> examples) const {
    if (examples.empty()) {
        return 0.0;
    }
    std::size_t correct = 0;
    for (const TrainingExample& example : examples) {
        const bool predicted_win = win_probability(example.features) >= 0.5;
        if (predicted_win == example.side_to_move_won) {
            ++correct;
        }
    }
    return static_cast<double>(correct) / static_cast<double>(examples.size());
}

/*
{
  "責務": { "serialize": "件数と平滑化の加算値を、再現の比較に使う文字列へ書き出す" },
  "戻り値": { "text": "1 行 1 項目の文字列。同じ学習結果なら同じ文字列になる" }
}
*/
std::string NaiveBayesModel::serialize() const {
    std::string text = "alpha " + std::to_string(alpha_) + "\n";
    text += "totals " + std::to_string(totals_[0]) + " " + std::to_string(totals_[1]) + "\n";
    for (std::size_t feature = 0; feature < kFeatureCount; ++feature) {
        for (std::size_t bin = 0; bin < kFeatureBinCounts[feature]; ++bin) {
            text += "count " + std::to_string(feature) + " " + std::to_string(bin) + " " +
                    std::to_string(counts_[feature][bin][0]) + " " + std::to_string(counts_[feature][bin][1]) + "\n";
        }
    }
    return text;
}

/*
{
  "責務": { "parameter_bytes": "件数の表が使うメモリの概算を返す（測定用）" },
  "戻り値": { "bytes": "件数の配列の大きさ（バイト）" }
}
*/
std::size_t NaiveBayesModel::parameter_bytes() const {
    return sizeof(counts_) + sizeof(totals_) + sizeof(alpha_);
}

/*
{
  "責務": { "total_examples": "学習に使った教師の件数を返す" },
  "戻り値": { "count": "勝敗の件数の合計" }
}
*/
std::uint64_t NaiveBayesModel::total_examples() const {
    return totals_[0] + totals_[1];
}

/*
{
  "責務": { "train_naive_bayes": "設定から自己生成局の学習用教師だけを使って、学習済みモデルを作る" },
  "処理": ["generate_selfplay_dataset で教師を作り、学習用の局だけで NaiveBayesModel::train を行う"],
  "引数": { "config": "学習の設定" },
  "戻り値": { "model": "学習済みモデル。held-out の局は含まない" }
}
*/
NaiveBayesModel train_naive_bayes(const NaiveBayesConfig& config) {
    const Dataset dataset = generate_selfplay_dataset(config);
    return NaiveBayesModel::train(dataset.train, config.laplace_alpha);
}

} // namespace kadoka::shogi::naive_bayes
