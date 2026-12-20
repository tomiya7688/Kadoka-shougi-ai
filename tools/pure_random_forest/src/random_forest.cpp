#include "kadoka/random_forest/random_forest.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <numeric>
#include <optional>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::shogi::random_forest {

namespace {

// 分散の比較に使う許容誤差。これより小さい改善は分割として採らない
constexpr double kCostEpsilon = 1e-12;

// splitmix64 の定数（木ごとの乱数の種を seed から分けるために使う）
constexpr std::uint64_t kGoldenGamma = 0x9E3779B97F4A7C15ULL;

// 決着しなかった自己対局の教師値に使う換算の除数（cp を [-1,1] へ写す）。暫定値 #477
constexpr double kProxyScaleCp = 1000.0;

/*
{
  "責務": { "splitmix64": "種の値から、木ごとに独立した乱数の種を作る" },
  "処理": ["splitmix64 の混合関数で 64 bit を攪拌する"],
  "引数": { "x": "元の種" },
  "戻り値": { "seed": "攪拌後の種" },
  "副作用": { "なし": "状態を持たない" },
  "エラー": { "なし": "例外を投げない" }
}
*/
std::uint64_t splitmix64(std::uint64_t x) {
    x += kGoldenGamma;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

/*
{
  "責務": { "Rng": "seed から決まる乱数列で、一様な添字を返す（bootstrap・特徴抽出・自己対局に使う）" },
  "処理": [
    "std::mt19937_64 の生成値を使う",
    "剰余の偏りを避けるため、割り切れない端の値は棄却して引き直す"
  ],
  "フィールド": { "engine_": "std::mt19937_64 の状態。同じ seed なら同じ列を返す" },
  "補足": ["std::uniform_int_distribution は処理系依存のため使わず、決定性を保つ"]
}
*/
class Rng {
  public:
    /*
    {
      "責務": { "Rng": "seed を受けて乱数列を初期化する" },
      "引数": { "seed": "乱数の種" },
      "副作用": { "engine_": "seed で初期化される" }
    }
    */
    explicit Rng(std::uint64_t seed) : engine_(seed) {}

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
  "責務": { "reward_for_side": "決着した対局の勝敗から、指定の手番側視点の教師値 [-1,1] を作る" },
  "処理": [
    "勝者があれば、勝者が手番側なら +1、そうでなければ -1",
    "勝者が無く敗者があれば、敗者が手番側なら -1、そうでなければ +1",
    "どちらも無ければ 0"
  ],
  "引数": {
    "side": "教師値を付ける局面の手番",
    "winner": "Core の判定による勝者（無ければ空）",
    "loser": "Core の判定による敗者（無ければ空）"
  },
  "戻り値": { "target": "手番側から見た教師値" },
  "副作用": { "なし": "状態を持たない" },
  "エラー": { "なし": "例外を投げない" }
}
*/
double reward_for_side(Color side, const std::optional<Color>& winner, const std::optional<Color>& loser) {
    if (winner) {
        return *winner == side ? 1.0 : -1.0;
    }
    if (loser) {
        return *loser == side ? -1.0 : 1.0;
    }
    return 0.0;
}

/*
{
  "責務": { "TreeBuilder": "1 本の回帰木を、共有の連結配列へ分割しながら作る" },
  "処理": [
    "節点ごとに教師値の平均を葉の値として置く",
    "深さ上限・葉の最小件数・教師値の一様性で分割を止める",
    "各分岐で √d 個の特徴を選び、両側の平方和の合計が最小になる分割を採る"
  ],
  "フィールド": {
    "samples_": "学習データ（借用）",
    "options_": "学習設定",
    "rng_": "特徴の部分抽出に使う乱数（木ごとに作り直す）",
    "nodes_": "全木の節点を連結した配列（借用。子の添字は全体の添字）"
  },
  "補足": ["節点は添字で参照する。配列が伸びても添字は変わらない"]
}
*/
class TreeBuilder {
  public:
    /*
    {
      "責務": { "TreeBuilder": "学習データ・設定・乱数・出力配列を受けて木の作成器を作る" },
      "引数": {
        "samples": "学習データ",
        "options": "学習設定",
        "rng": "乱数列",
        "nodes": "出力する連結配列"
      },
      "副作用": { "なし": "参照を保持するだけ" }
    }
    */
    TreeBuilder(const std::vector<TrainingSample>& samples, const ForestTrainOptions& options, Rng& rng,
                std::vector<ForestNode>& nodes)
        : samples_(samples), options_(options), rng_(rng), nodes_(nodes) {}

    /*
    {
      "責務": { "build": "指定の行を使って節点を作り、その添字を返す（再帰）" },
      "処理": [
        "節点を追加し、教師値の平均を葉の値にする",
        "止める条件に当たれば葉のまま返す",
        "特徴を √d 個選び、最良の分割で左右の子を再帰的に作る"
      ],
      "引数": {
        "rows": "この節点に属する学習データの添字（bootstrap で重複しうる）",
        "depth": "根からの深さ"
      },
      "戻り値": { "index": "作った節点の添字（連結配列内）" },
      "副作用": { "nodes_": "節点が追加される" },
      "エラー": { "なし": "例外を投げない" }
    }
    */
    std::int32_t build(const std::vector<std::size_t>& rows, std::size_t depth) {
        const std::int32_t index = static_cast<std::int32_t>(nodes_.size());
        nodes_.push_back(ForestNode{});

        double total = 0.0;
        double total_sq = 0.0;
        for (const std::size_t row : rows) {
            const double target = samples_[row].target;
            total += target;
            total_sq += target * target;
        }
        const double count = static_cast<double>(rows.size());
        nodes_[static_cast<std::size_t>(index)].value = total / count;
        const double total_cost = total_sq - total * total / count;

        const std::size_t min_leaf = options_.min_leaf;
        if (depth >= options_.max_depth || rows.size() < 2 * min_leaf || total_cost <= kCostEpsilon) {
            return index;
        }

        // 特徴を √d 個だけ無作為に選ぶ（部分 Fisher-Yates）
        std::array<std::size_t, kFeatureCount> order{};
        std::iota(order.begin(), order.end(), std::size_t{0});
        const std::size_t tried = static_cast<std::size_t>(std::sqrt(static_cast<double>(kFeatureCount)));
        for (std::size_t i = 0; i < tried; ++i) {
            const std::size_t j = i + rng_.next_index(kFeatureCount - i);
            std::swap(order[i], order[j]);
        }

        bool found = false;
        double best_cost = total_cost;
        std::size_t best_feature = 0;
        double best_threshold = 0.0;
        for (std::size_t i = 0; i < tried; ++i) {
            const std::size_t feature = order[i];
            std::vector<std::size_t> sorted = rows;
            std::stable_sort(sorted.begin(), sorted.end(), [&](std::size_t lhs, std::size_t rhs) {
                return samples_[lhs].features[feature] < samples_[rhs].features[feature];
            });
            double left_sum = 0.0;
            double left_sq = 0.0;
            for (std::size_t k = 0; k + 1 < sorted.size(); ++k) {
                const double target = samples_[sorted[k]].target;
                left_sum += target;
                left_sq += target * target;
                const std::size_t left_count = k + 1;
                const std::size_t right_count = sorted.size() - left_count;
                if (left_count < min_leaf) {
                    continue;
                }
                if (right_count < min_leaf) {
                    break;
                }
                const double value = samples_[sorted[k]].features[feature];
                const double next_value = samples_[sorted[k + 1]].features[feature];
                if (value == next_value) {
                    continue;
                }
                const double right_sum = total - left_sum;
                const double right_sq = total_sq - left_sq;
                const double cost = (left_sq - left_sum * left_sum / static_cast<double>(left_count)) +
                                    (right_sq - right_sum * right_sum / static_cast<double>(right_count));
                if (cost < best_cost - kCostEpsilon) {
                    best_cost = cost;
                    best_feature = feature;
                    best_threshold = (value + next_value) / 2.0;
                    found = true;
                }
            }
        }
        if (!found) {
            return index;
        }

        std::vector<std::size_t> left_rows;
        std::vector<std::size_t> right_rows;
        for (const std::size_t row : rows) {
            if (samples_[row].features[best_feature] <= best_threshold) {
                left_rows.push_back(row);
            } else {
                right_rows.push_back(row);
            }
        }
        if (left_rows.empty() || right_rows.empty()) {
            return index;
        }

        nodes_[static_cast<std::size_t>(index)].feature = static_cast<std::int32_t>(best_feature);
        nodes_[static_cast<std::size_t>(index)].threshold = best_threshold;
        const std::int32_t left = build(left_rows, depth + 1);
        const std::int32_t right = build(right_rows, depth + 1);
        nodes_[static_cast<std::size_t>(index)].left = left;
        nodes_[static_cast<std::size_t>(index)].right = right;
        return index;
    }

  private:
    const std::vector<TrainingSample>& samples_;
    const ForestTrainOptions& options_;
    Rng& rng_;
    std::vector<ForestNode>& nodes_;
};

/*
{
  "責務": { "fnv_mix": "64 bit の値を FNV-1a の状態へ1バイトずつ混ぜる" },
  "引数": { "hash": "現在の状態", "value": "混ぜる値" },
  "戻り値": { "hash": "混ぜた後の状態" },
  "副作用": { "なし": "状態を持たない" },
  "エラー": { "なし": "例外を投げない" }
}
*/
std::uint64_t fnv_mix(std::uint64_t hash, std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8) {
        hash ^= (value >> shift) & 0xFFULL;
        hash *= 0x100000001B3ULL;
    }
    return hash;
}

/*
{
  "責務": { "bits_of": "double をビット列として 64 bit の整数にする（指紋に使う）" },
  "引数": { "value": "変換する値" },
  "戻り値": { "bits": "値のビット列" },
  "副作用": { "なし": "状態を持たない" },
  "エラー": { "なし": "例外を投げない" }
}
*/
std::uint64_t bits_of(double value) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

} // namespace

/*
{
  "責務": { "RandomForest": "連結配列と根の添字から森を作る" },
  "引数": { "nodes": "全木の節点を連結した配列", "roots": "各木の根の添字" },
  "エラー": { "std::invalid_argument": "根が無い、または添字・子の関係が配列と合わない" }
}
*/
RandomForest::RandomForest(std::vector<ForestNode> nodes, std::vector<std::size_t> roots)
    : nodes_(std::move(nodes)), roots_(std::move(roots)) {
    if (roots_.empty()) {
        throw std::invalid_argument("random forest needs at least one tree");
    }
    for (const std::size_t root : roots_) {
        if (root >= nodes_.size()) {
            throw std::invalid_argument("random forest root index is out of range");
        }
    }
    for (const ForestNode& node : nodes_) {
        if (node.feature < 0) {
            if (node.left != -1 || node.right != -1) {
                throw std::invalid_argument("random forest leaf must not have children");
            }
            continue;
        }
        if (static_cast<std::size_t>(node.feature) >= kFeatureCount) {
            throw std::invalid_argument("random forest feature index is out of range");
        }
        const auto size = static_cast<std::int64_t>(nodes_.size());
        if (node.left < 0 || node.left >= size || node.right < 0 || node.right >= size) {
            throw std::invalid_argument("random forest child index is out of range");
        }
    }
}

/*
{
  "責務": { "predict": "特徴ベクトルに対する全木の平均と分散を返す" },
  "処理": [
    "各木の根から、特徴値がしきい値以下なら左、より大きければ右へ辿る",
    "葉の値を木ごとに集め、平均と（母）分散を求める"
  ],
  "引数": { "features": "特徴ベクトル" },
  "戻り値": { "prediction": "全木の平均と分散" },
  "副作用": { "なし": "森は変更しない" },
  "エラー": { "なし": "例外を投げない" }
}
*/
ForestPrediction RandomForest::predict(const FeatureVector& features) const {
    double sum = 0.0;
    double sum_sq = 0.0;
    for (const std::size_t root : roots_) {
        std::size_t index = root;
        while (nodes_[index].feature >= 0) {
            const ForestNode& node = nodes_[index];
            const auto feature = static_cast<std::size_t>(node.feature);
            index = static_cast<std::size_t>(features[feature] <= node.threshold ? node.left : node.right);
        }
        const double value = nodes_[index].value;
        sum += value;
        sum_sq += value * value;
    }
    const double count = static_cast<double>(roots_.size());
    ForestPrediction prediction;
    prediction.mean = sum / count;
    prediction.variance = std::max(0.0, sum_sq / count - prediction.mean * prediction.mean);
    return prediction;
}

/*
{
  "責務": { "tree_count": "木の本数を返す" },
  "戻り値": { "count": "根の数" }
}
*/
std::size_t RandomForest::tree_count() const noexcept {
    return roots_.size();
}

/*
{
  "責務": { "node_count": "連結配列の節点数を返す" },
  "戻り値": { "count": "全木の節点数" }
}
*/
std::size_t RandomForest::node_count() const noexcept {
    return nodes_.size();
}

/*
{
  "責務": { "fingerprint": "森の構造と値から FNV-1a の指紋を作る" },
  "処理": ["根・節点の順に、分岐・しきい値・子・葉の値を混ぜる"],
  "戻り値": { "hash": "64 bit の指紋" },
  "副作用": { "なし": "森は変更しない" },
  "エラー": { "なし": "例外を投げない" }
}
*/
std::uint64_t RandomForest::fingerprint() const noexcept {
    std::uint64_t hash = 0xCBF29CE484222325ULL;
    for (const std::size_t root : roots_) {
        hash = fnv_mix(hash, root);
    }
    for (const ForestNode& node : nodes_) {
        hash = fnv_mix(hash, static_cast<std::uint64_t>(static_cast<std::int64_t>(node.feature)));
        hash = fnv_mix(hash, bits_of(node.threshold));
        hash = fnv_mix(hash, static_cast<std::uint64_t>(static_cast<std::int64_t>(node.left)));
        hash = fnv_mix(hash, static_cast<std::uint64_t>(static_cast<std::int64_t>(node.right)));
        hash = fnv_mix(hash, bits_of(node.value));
    }
    return hash;
}

/*
{
  "責務": { "extract_features": "局面を手番側視点の固定長の特徴ベクトルにする" },
  "処理": [
    "盤上の駒を種類と色で数え、手番側は添字 0..13、相手側は 14..27 へ入れる（種類は 1..14 を 0..13 へ写す）",
    "持ち駒を数え、手番側は 28..34、相手側は 35..41 へ入れる（種類は 1..7）"
  ],
  "引数": { "position": "特徴を作る局面（変更しない）" },
  "戻り値": { "features": "特徴ベクトル" },
  "副作用": { "なし": "局面は変更しない" },
  "エラー": { "なし": "例外を投げない" },
  "補足": ["添字の対応は kFeatureCount の説明と同じ（CART 共通特徴 v1）"]
}
*/
FeatureVector extract_features(const Position& position) {
    FeatureVector features{};
    const Color mover = position.side_to_move();
    for (const Piece& piece : position.board()) {
        if (piece.empty()) {
            continue;
        }
        const auto type = static_cast<std::size_t>(piece.type);
        const std::size_t offset = piece.color == mover ? 0 : 14;
        features[offset + type - 1] += 1.0;
    }
    for (std::size_t type = 1; type <= 7; ++type) {
        const auto piece_type = static_cast<PieceType>(type);
        const double own = static_cast<double>(position.hand_count(mover, piece_type));
        const double opponent = static_cast<double>(position.hand_count(opposite(mover), piece_type));
        features[28 + type - 1] = own;
        features[35 + type - 1] = opponent;
    }
    return features;
}

/*
{
  "責務": { "train_random_forest": "対局単位の bootstrap と特徴の部分抽出で回帰木を作り、連結配列の森にする" },
  "処理": [
    "学習設定と学習データを検証する",
    "対局の識別子ごとに学習データの添字を集める",
    "木ごとに seed から乱数を作り、対局を重複を許して抽出し、その対局の全件で木を作る",
    "全木の節点を連結配列にして森を作る"
  ],
  "引数": {
    "samples": "学習データ",
    "options": "学習設定"
  },
  "戻り値": { "forest": "学習した森" },
  "副作用": { "なし": "引数は変更しない" },
  "エラー": { "std::invalid_argument": "samples が空、trees が 0、min_leaf が 0" }
}
*/
RandomForest train_random_forest(const std::vector<TrainingSample>& samples, const ForestTrainOptions& options) {
    if (samples.empty()) {
        throw std::invalid_argument("random forest needs at least one training sample");
    }
    if (options.trees == 0) {
        throw std::invalid_argument("random forest needs at least one tree");
    }
    if (options.min_leaf == 0) {
        throw std::invalid_argument("random forest min_leaf must be at least 1");
    }

    // 対局の識別子ごとに学習データの添字を集める（順序は識別子の昇順で決定的）
    std::map<std::uint64_t, std::vector<std::size_t>> by_game;
    for (std::size_t row = 0; row < samples.size(); ++row) {
        by_game[samples[row].game_id].push_back(row);
    }
    std::vector<const std::vector<std::size_t>*> games;
    games.reserve(by_game.size());
    for (const auto& entry : by_game) {
        games.push_back(&entry.second);
    }

    std::vector<ForestNode> nodes;
    std::vector<std::size_t> roots;
    roots.reserve(options.trees);
    for (std::size_t tree = 0; tree < options.trees; ++tree) {
        Rng rng(splitmix64(options.seed + static_cast<std::uint64_t>(tree) + 1));
        // 対局単位の bootstrap。同じ対局が重複して選ばれうる
        std::vector<std::size_t> rows;
        for (std::size_t draw = 0; draw < games.size(); ++draw) {
            const std::vector<std::size_t>& game_rows = *games[rng.next_index(games.size())];
            rows.insert(rows.end(), game_rows.begin(), game_rows.end());
        }
        TreeBuilder builder(samples, options, rng, nodes);
        roots.push_back(static_cast<std::size_t>(builder.build(rows, 0)));
    }
    return RandomForest(std::move(nodes), std::move(roots));
}

/*
{
  "責務": { "generate_self_play_samples": "一様ランダム着手の自己対局から、勝敗で付けた教師値つきの学習データを作る" },
  "処理": [
    "対局ごとに開始局面から、Core の終端判定と合法手の列挙で局面を進める",
    "終端では勝者・敗者を取り、上限手数に達したら引き分けとして扱う",
    "各局面の教師値を、その局面の手番側視点で付ける"
  ],
  "引数": { "options": "自己対局の条件" },
  "戻り値": { "samples": "学習データ。game_id は対局の順番" },
  "副作用": { "なし": "乱数は options.seed から作り直す" },
  "エラー": { "なし": "例外を投げない" },
  "補足": [
    "一様ランダムの対局は決着しにくいため、決着しなければ最終局面の駒得（MaterialEvaluator、暫定 #477）を kProxyScaleCp で割って勝敗期待値の代用にする",
    "外部棋譜は使わない。千日手は上限手数で打ち切るため、学習は Core の履歴判定を使わない"
  ]
}
*/
std::vector<TrainingSample> generate_self_play_samples(const SelfPlayOptions& options) {
    std::vector<TrainingSample> samples;
    Rng rng(options.seed);
    for (std::size_t game = 0; game < options.games; ++game) {
        struct Pending {
            FeatureVector features;
            Color side;
        };
        std::vector<Pending> pending;
        Position position = Position::startpos();
        std::optional<Color> winner;
        std::optional<Color> loser;
        for (std::uint32_t ply = 0;; ++ply) {
            const TerminalPositionResult terminal = adjudicate_terminal_position(position);
            if (terminal.status != TerminalPositionStatus::Ongoing) {
                winner = terminal.winner;
                loser = terminal.loser;
                break;
            }
            if (ply >= options.max_plies) {
                break;
            }
            const std::vector<Move> moves = generate_legal_moves(position);
            if (moves.empty()) {
                break;
            }
            pending.push_back(Pending{extract_features(position), position.side_to_move()});
            position = position.after_move(moves[rng.next_index(moves.size())]);
        }
        // 決着しなかった対局は、最終局面の駒得（手番側視点）を勝敗期待値の代用にする
        const kadoka::alpha_beta::MaterialEvaluator evaluator;
        const double final_view = static_cast<double>(evaluator.evaluate(position));
        for (const Pending& entry : pending) {
            TrainingSample sample;
            sample.game_id = static_cast<std::uint64_t>(game);
            sample.features = entry.features;
            if (winner || loser) {
                sample.target = reward_for_side(entry.side, winner, loser);
            } else {
                const double view = entry.side == position.side_to_move() ? final_view : -final_view;
                sample.target = std::clamp(view / kProxyScaleCp, -1.0, 1.0);
            }
            samples.push_back(sample);
        }
    }
    return samples;
}

} // namespace kadoka::shogi::random_forest
