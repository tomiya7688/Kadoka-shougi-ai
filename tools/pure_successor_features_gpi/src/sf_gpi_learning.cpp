#include "kadoka/successor/sf_gpi_learning.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/terminal.hpp"

#include <cmath>
#include <cstddef>
#include <optional>
#include <random>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace kadoka::shogi::successor {

namespace {

/*
{
  "責務": { "transform": "行列と特徴量の積 M φ を返す" },
  "引数": { "matrix": "M", "phi": "φ" },
  "戻り値": { "psi": "M φ" }
}
*/
FeatureVector transform(const PolicyMatrix& matrix, const FeatureVector& phi) {
    FeatureVector psi{};
    for (std::size_t row = 0; row < kFeatureDim; ++row) {
        for (std::size_t col = 0; col < kFeatureDim; ++col) {
            psi[row] += matrix[row][col] * phi[col];
        }
    }
    return psi;
}

/*
{
  "責務": { "normalized_step": "学習率を 1 + |φ|^2 で割り、大きな駒得でも発散しないようにする" },
  "引数": { "rate": "学習率", "phi": "入力の特徴量" },
  "戻り値": { "step": "正規化した更新幅" }
}
*/
double normalized_step(double rate, const FeatureVector& phi) {
    double norm = 1.0;
    for (const double value : phi) {
        norm += value * value;
    }
    return rate / norm;
}

/*
{
  "責務": { "Trajectory": "自己対局 1 局の、手番の色ごとの φ の列と勝者を保持する" },
  "フィールド": { "phi": "添字 0 は先手、1 は後手の φ の列", "winner": "勝敗が無ければ空" }
}
*/
struct Trajectory {
    std::vector<FeatureVector> phi[2];
    std::optional<Color> winner;
};

/*
{
  "責務": { "play_game": "1 つの policy の貪欲方策（探索率つき）で自己対局する" },
  "引数": { "behaviour": "policy を 1 つだけ持つ設定", "recipe": "学習条件", "rng": "乱数" },
  "戻り値": { "trajectory": "φ の列と勝者" }
}
*/
Trajectory play_game(const SuccessorFeatureGpiConfig& behaviour, const LearningRecipe& recipe, std::mt19937_64& rng) {
    SuccessorFeatureGpiEngine engine(behaviour);
    Position position = Position::startpos();
    Trajectory trajectory;
    for (std::uint32_t ply = 0; ply < recipe.max_plies; ++ply) {
        const TerminalPositionResult terminal = adjudicate_terminal_position(position);
        if (terminal.status != TerminalPositionStatus::Ongoing) {
            trajectory.winner = terminal.winner;
            break;
        }
        const Color side = position.side_to_move();
        // 標準ライブラリ間で同じ列になるよう、分布クラスを使わず剰余で選ぶ
        Move move;
        if (rng() % 1000 < recipe.epsilon_per_mille) {
            const std::vector<Move> moves = generate_legal_moves(position);
            move = moves[static_cast<std::size_t>(rng() % moves.size())];
        } else {
            move = engine.search(position, SearchLimits{}).best_move;
        }
        position = position.after_move(move);
        trajectory.phi[side == Color::Black ? 0 : 1].push_back(feature_vector(position, side));
    }
    // 最後の手で詰んだ場合も勝者を記録する
    if (!trajectory.winner) {
        const TerminalPositionResult terminal = adjudicate_terminal_position(position);
        if (terminal.status != TerminalPositionStatus::Ongoing) {
            trajectory.winner = terminal.winner;
        }
    }
    return trajectory;
}

} // namespace

/*
{
  "責務": { "train_successor_features": "自己対局から M_i を TD 学習し、w を勝敗で学習する" },
  "引数": { "initial": "学習前の設定", "recipe": "学習条件" },
  "戻り値": { "result": "学習後の設定とデータ量" }
}
*/
LearningResult train_successor_features(const SuccessorFeatureGpiConfig& initial, const LearningRecipe& recipe) {
    if (initial.policies.empty() || recipe.epsilon_per_mille > 1000 || !(recipe.gamma >= 0.0 && recipe.gamma < 1.0) ||
        !(recipe.matrix_rate >= 0.0) || !(recipe.weight_rate >= 0.0)) {
        throw std::invalid_argument("invalid successor feature learning recipe");
    }
    LearningResult result{initial, 0, 0};
    std::mt19937_64 rng(recipe.seed);
    for (std::uint32_t game = 0; game < recipe.games; ++game) {
        const std::size_t index = game % result.config.policies.size();
        const SuccessorFeatureGpiConfig behaviour{{result.config.policies[index]}, result.config.reward_weights};
        const Trajectory trajectory = play_game(behaviour, recipe, rng);

        PolicyMatrix& matrix = result.config.policies[index];
        for (const std::vector<FeatureVector>& sequence : trajectory.phi) {
            for (std::size_t t = 0; t < sequence.size(); ++t) {
                const FeatureVector& phi = sequence[t];
                const FeatureVector current = transform(matrix, phi);
                const FeatureVector next =
                    t + 1 < sequence.size() ? transform(matrix, sequence[t + 1]) : FeatureVector{};
                const double step = normalized_step(recipe.matrix_rate, phi);
                for (std::size_t row = 0; row < kFeatureDim; ++row) {
                    const double error = phi[row] + recipe.gamma * next[row] - current[row];
                    for (std::size_t col = 0; col < kFeatureDim; ++col) {
                        matrix[row][col] += step * error * phi[col];
                    }
                }
                ++result.transitions;
            }
        }

        if (!trajectory.winner) {
            continue;
        }
        ++result.decided_games;
        for (std::size_t color = 0; color < 2; ++color) {
            const Color side = color == 0 ? Color::Black : Color::White;
            const double outcome = *trajectory.winner == side ? 1.0 : -1.0;
            for (const FeatureVector& phi : trajectory.phi[color]) {
                double score = 0.0;
                for (std::size_t i = 0; i < kFeatureDim; ++i) {
                    score += result.config.reward_weights[i] * phi[i];
                }
                const double step = normalized_step(recipe.weight_rate, phi) * (outcome - std::tanh(score));
                for (std::size_t i = 0; i < kFeatureDim; ++i) {
                    result.config.reward_weights[i] += step * phi[i];
                }
            }
        }
    }
    return result;
}

/*
{
  "責務": { "serialize_config": "設定を版つきのテキストにする" },
  "引数": { "config": "保存する設定" },
  "戻り値": { "text": "版、重み、policy の行の順のテキスト" }
}
*/
std::string serialize_config(const SuccessorFeatureGpiConfig& config) {
    std::ostringstream out;
    out.precision(17);
    out << "sf_gpi_config_v1\nweights";
    for (const double value : config.reward_weights) {
        out << ' ' << value;
    }
    out << '\n';
    for (const PolicyMatrix& matrix : config.policies) {
        out << "policy";
        for (const auto& row : matrix) {
            for (const double value : row) {
                out << ' ' << value;
            }
        }
        out << '\n';
    }
    return out.str();
}

/*
{
  "責務": { "parse_config": "serialize_config の形式を読む" },
  "引数": { "text": "保存テキスト" },
  "戻り値": { "config": "読み込んだ設定" },
  "エラー": { "std::invalid_argument": "版の不一致・値の欠落や余り・非有限値・policy なし" }
}
*/
SuccessorFeatureGpiConfig parse_config(std::string_view text) {
    std::istringstream lines{std::string(text)};
    SuccessorFeatureGpiConfig config;
    config.policies.clear();
    bool has_version = false;
    bool has_weights = false;
    std::string line;
    while (std::getline(lines, line)) {
        if (line.empty() || line.front() == '#') {
            continue;
        }
        std::istringstream fields(line);
        std::string tag;
        fields >> tag;
        /*
        {
          "責務": "有限な値を 1 件読む。読めなければ例外にする"
        }
        */
        const auto read = [&fields]() {
            double value = 0.0;
            if (!(fields >> value) || !std::isfinite(value)) {
                throw std::invalid_argument("invalid successor feature config value");
            }
            return value;
        };
        if (!has_version) {
            if (tag != "sf_gpi_config_v1") {
                throw std::invalid_argument("unsupported successor feature config version");
            }
            has_version = true;
        } else if (tag == "weights" && !has_weights) {
            for (double& value : config.reward_weights) {
                value = read();
            }
            has_weights = true;
        } else if (tag == "policy") {
            PolicyMatrix matrix{};
            for (auto& row : matrix) {
                for (double& value : row) {
                    value = read();
                }
            }
            config.policies.push_back(matrix);
        } else {
            throw std::invalid_argument("unknown successor feature config line");
        }
        std::string extra;
        if (fields >> extra) {
            throw std::invalid_argument("extra successor feature config value");
        }
    }
    if (!has_weights || config.policies.empty()) {
        throw std::invalid_argument("incomplete successor feature config");
    }
    return config;
}

/*
{
  "責務": { "serialize_provenance": "学習条件・初期設定・データ量を注記行にする" },
  "引数": { "initial": "学習前の設定", "recipe": "学習条件", "result": "学習結果" },
  "戻り値": { "text": "# で始まる行だけのテキスト" }
}
*/
std::string serialize_provenance(const SuccessorFeatureGpiConfig& initial, const LearningRecipe& recipe,
                                 const LearningResult& result) {
    std::ostringstream out;
    out.precision(17);
    out << "# source=self_play_core_rules external_records=none\n"
        << "# seed=" << recipe.seed << " games=" << recipe.games << " max_plies=" << recipe.max_plies
        << " epsilon_per_mille=" << recipe.epsilon_per_mille << " gamma=" << recipe.gamma
        << " matrix_rate=" << recipe.matrix_rate << " weight_rate=" << recipe.weight_rate << '\n'
        << "# transitions=" << result.transitions << " decided_games=" << result.decided_games << '\n';
    std::istringstream lines(serialize_config(initial));
    std::string line;
    while (std::getline(lines, line)) {
        out << "# initial " << line << '\n';
    }
    return out.str();
}

} // namespace kadoka::shogi::successor
