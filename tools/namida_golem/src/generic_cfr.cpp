#include "kadoka/namida_golem/generic_cfr.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::namida_golem {
namespace {

// checkpoint の版の文字列。形式を変えたら上げる。
constexpr const char* kCheckpointMagic = "namida_golem_checkpoint";
constexpr const char* kCheckpointFormat = "v1";

// {
//   責務: [variant_name: 更新規則の名前を返す],
//   引数: [variant: 更新規則]
//   戻り値: [vanilla / plus / discounted]
// }
std::string variant_name(CfrVariant variant) {
    switch (variant) {
    case CfrVariant::vanilla:
        return "vanilla";
    case CfrVariant::plus:
        return "plus";
    case CfrVariant::discounted:
        return "discounted";
    }
    return "vanilla";
}

// {
//   責務: [parse_variant: 名前から更新規則を読む],
//   引数: [name: 更新規則の名前]
//   戻り値: [更新規則。知らない名前は空]
// }
std::optional<CfrVariant> parse_variant(const std::string& name) {
    if (name == "vanilla") {
        return CfrVariant::vanilla;
    }
    if (name == "plus") {
        return CfrVariant::plus;
    }
    if (name == "discounted") {
        return CfrVariant::discounted;
    }
    return std::nullopt;
}

// {
//   責務: [regret_matching: 後悔和から行動確率を作る（正の部分の比。正が無ければ一様）],
//   引数: [regret: 行動ごとの後悔和]
//   戻り値: [行動確率]
// }
std::vector<double> regret_matching(const std::vector<double>& regret) {
    std::vector<double> sigma(regret.size(), 0.0);
    double positive_sum = 0.0;
    for (double r : regret) {
        positive_sum += std::max(r, 0.0);
    }
    for (std::size_t a = 0; a < regret.size(); ++a) {
        sigma[a] =
            positive_sum > 0.0 ? std::max(regret[a], 0.0) / positive_sum : 1.0 / static_cast<double>(regret.size());
    }
    return sigma;
}

// {
//   責務: [format_hex: 浮動小数点を16進表記で書く。往復で完全に一致する],
//   引数: [value: 対象の値]
//   戻り値: [16進表記の文字列]
// }
std::string format_hex(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%a", value);
    return buffer;
}

// {
//   責務: [parse_finite: 文字列を有限の浮動小数点として読む],
//   引数: [text: 対象の文字列] [value: 結果の出力先]
//   戻り値: [読めて有限なら true]
// }
bool parse_finite(const std::string& text, double& value) {
    if (text.empty()) {
        return false;
    }
    char* end = nullptr;
    value = std::strtod(text.c_str(), &end);
    return end != nullptr && *end == '\0' && std::isfinite(value);
}

// {
//   責務: [split: 区切り文字で文字列を分ける],
//   引数: [text: 対象] [sep: 区切り文字]
//   戻り値: [分けた部分の一覧。末尾の区切りの後ろの空の部分は含めない]
// }
std::vector<std::string> split(const std::string& text, char sep) {
    std::vector<std::string> parts;
    std::string current;
    std::istringstream in(text);
    while (std::getline(in, current, sep)) {
        parts.push_back(current);
    }
    return parts;
}

// {
//   責務: [set_error: 失敗理由を出力先へ書く（出力先が無ければ何もしない）],
//   引数: [error: 出力先] [message: 理由]
// }
void set_error(std::string* error, const std::string& message) {
    if (error != nullptr) {
        *error = message;
    }
}

} // namespace

// {
//   責務: [GenericCfrSolver::GenericCfrSolver: game tree と更新規則を設定し、後悔和と戦略和を0で初期化する],
//   引数: [game: 対象の game tree] [variant: 更新規則] [params: DCFR の割引指数]
// }
GenericCfrSolver::GenericCfrSolver(std::shared_ptr<const ExplicitGame> game, CfrVariant variant, DiscountParams params)
    : game_(std::move(game)), variant_(variant), params_(params) {
    for (const InfosetInfo& info : game_->infosets) {
        regret_.emplace_back(info.actions.size(), 0.0);
        strategy_sum_.emplace_back(info.actions.size(), 0.0);
    }
}

// {
//   責務: [GenericCfrSolver::run: 同時更新の反復を指定回数行う],
//   引数: [iterations: 追加の反復数]
//   副作用: [後悔和・戦略和・反復数・ノード訪問数を更新する]
//   補足: [各反復は、反復の開始時点の戦略で全ノードを1回訪れ、差分を集めて最後にまとめて反映する]
// }
void GenericCfrSolver::run(std::size_t iterations) {
    const auto& nodes = game_->nodes;
    for (std::size_t k = 0; k < iterations; ++k) {
        const double td = static_cast<double>(iterations_ + 1);
        if (variant_ == CfrVariant::discounted) {
            // DCFR: 後悔は正負で別々に割り引き、戦略和は (t/(t+1))^gamma で割り引く。
            const double positive = std::pow(td, params_.alpha) / (std::pow(td, params_.alpha) + 1.0);
            const double negative = std::pow(td, params_.beta) / (std::pow(td, params_.beta) + 1.0);
            const double strategy = std::pow(td / (td + 1.0), params_.gamma);
            for (auto& regret_row : regret_) {
                for (double& r : regret_row) {
                    r = r > 0.0 ? r * positive : r * negative;
                }
            }
            for (auto& sum_row : strategy_sum_) {
                for (double& s : sum_row) {
                    s *= strategy;
                }
            }
        }
        const double weight = variant_ == CfrVariant::plus ? td : 1.0;

        // 差分の集計先。反復中は後悔和・戦略和を変えないので、戦略は反復の開始時点のものになる。
        std::vector<std::vector<double>> delta_regret;
        std::vector<std::vector<double>> delta_strategy;
        for (const auto& row : regret_) {
            delta_regret.emplace_back(row.size(), 0.0);
            delta_strategy.emplace_back(row.size(), 0.0);
        }

        // {
        //   責務: [walk: ノードから先を再帰的に訪れ、両プレイヤーの差分を集める],
        //   引数: [n: ノード番号] [pi0: Player 0 側の到達確率（chance を含む）] [pi1: Player 1 側の到達確率（chance を含む）]
        //   戻り値: [各プレイヤーの条件付き期待利得]
        //   副作用: [delta_regret と delta_strategy を増やし、ノード訪問数を増やす]
        // }
        std::function<std::array<double, 2>(int, double, double)> walk = [&](int n, double pi0,
                                                                             double pi1) -> std::array<double, 2> {
            ++node_visits_;
            const GameNode& node = nodes[static_cast<std::size_t>(n)];
            if (node.kind == GameNode::Kind::terminal) {
                return node.utility;
            }
            if (node.kind == GameNode::Kind::chance) {
                std::array<double, 2> value{0.0, 0.0};
                for (std::size_t a = 0; a < node.children.size(); ++a) {
                    const double p = node.probabilities[a];
                    const auto child = walk(node.children[a], pi0 * p, pi1 * p);
                    value[0] += p * child[0];
                    value[1] += p * child[1];
                }
                return value;
            }
            const auto info = static_cast<std::size_t>(node.infoset);
            const int p = node.player;
            const std::vector<double> sigma = regret_matching(regret_[info]);
            std::vector<std::array<double, 2>> values(node.children.size());
            std::array<double, 2> value{0.0, 0.0};
            for (std::size_t a = 0; a < node.children.size(); ++a) {
                const double next0 = p == 0 ? pi0 * sigma[a] : pi0;
                const double next1 = p == 1 ? pi1 * sigma[a] : pi1;
                values[a] = walk(node.children[a], next0, next1);
                value[0] += sigma[a] * values[a][0];
                value[1] += sigma[a] * values[a][1];
            }
            const double opponent_reach = p == 0 ? pi1 : pi0;
            const double own_reach = p == 0 ? pi0 : pi1;
            for (std::size_t a = 0; a < node.children.size(); ++a) {
                delta_regret[info][a] +=
                    opponent_reach * (values[a][static_cast<std::size_t>(p)] - value[static_cast<std::size_t>(p)]);
                delta_strategy[info][a] += weight * own_reach * sigma[a];
            }
            return value;
        };
        walk(0, 1.0, 1.0);

        for (std::size_t i = 0; i < regret_.size(); ++i) {
            for (std::size_t a = 0; a < regret_[i].size(); ++a) {
                regret_[i][a] += delta_regret[i][a];
                if (variant_ == CfrVariant::plus) {
                    regret_[i][a] = std::max(regret_[i][a], 0.0);
                }
                strategy_sum_[i][a] += delta_strategy[i][a];
            }
        }
        iterations_ += 1;
    }
}

// {
//   責務: [GenericCfrSolver::run_node_budget: ノード訪問数が目標に達するまで反復する],
//   引数: [budget: 目標のノード訪問数]
//   副作用: [run を反復単位で呼ぶ]
// }
void GenericCfrSolver::run_node_budget(std::uint64_t budget) {
    while (node_visits_ < budget) {
        run(1);
    }
}

// {
//   責務: [GenericCfrSolver::iterations: 実行済みの反復数を返す],
//   戻り値: [反復数]
// }
std::size_t GenericCfrSolver::iterations() const {
    return iterations_;
}

// {
//   責務: [GenericCfrSolver::node_visits: 実行済みのノード訪問数を返す],
//   戻り値: [ノード訪問数]
// }
std::uint64_t GenericCfrSolver::node_visits() const {
    return node_visits_;
}

// {
//   責務: [GenericCfrSolver::variant: 更新規則を返す],
//   戻り値: [CfrVariant]
// }
CfrVariant GenericCfrSolver::variant() const {
    return variant_;
}

// {
//   責務: [GenericCfrSolver::params: 割引指数を返す],
//   戻り値: [DiscountParams]
// }
DiscountParams GenericCfrSolver::params() const {
    return params_;
}

// {
//   責務: [default_discount_candidates: 自動選択の既定の候補一覧を返す],
//   戻り値: [(3,-0.5,2) を先頭にした6件]
// }
std::vector<DiscountParams> default_discount_candidates() {
    return {{3.0, -0.5, 2.0}, {1.5, 0.0, 2.0}, {3.0, -0.5, 3.0}, {3.0, -0.5, 4.0}, {5.0, -0.5, 2.0}, {2.0, -0.5, 3.0}};
}

// {
//   責務: [select_discount_params: 各候補を同じノード訪問数だけ実行し、搾取可能性が最小の候補を選ぶ],
//   引数: [game: 学習するゲーム] [candidates: 候補（空なら既定）] [budget: 候補ごとのノード訪問数]
//   戻り値: [選んだ値と全試行],
//   エラー: [budget が0なら std::invalid_argument]
// }
DiscountSelection select_discount_params(std::shared_ptr<const ExplicitGame> game,
                                         std::vector<DiscountParams> candidates, std::uint64_t budget) {
    if (budget == 0) {
        throw std::invalid_argument("budget は1以上です");
    }
    if (candidates.empty()) {
        candidates = default_discount_candidates();
    }
    DiscountSelection result;
    result.budget = budget;
    std::size_t best = 0;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        GenericCfrSolver solver(game, CfrVariant::discounted, candidates[i]);
        solver.run_node_budget(budget);
        result.trials.push_back({candidates[i], solver.exploitability(), solver.node_visits()});
        // 厳密に小さい時だけ入れ替えるので、同値なら先の候補が残る。
        if (result.trials[i].exploitability < result.trials[best].exploitability) {
            best = i;
        }
    }
    result.chosen = candidates[best];
    return result;
}

// {
//   責務: [discount_selection_json: 自動選択の記録を JSON にする],
//   引数: [selection: 結果] [game: ゲーム名]
//   戻り値: [1行の JSON]
// }
std::string discount_selection_json(const DiscountSelection& selection, const std::string& game) {
    auto num = [](double v) {
        char buffer[40];
        std::snprintf(buffer, sizeof(buffer), "%.17g", v);
        return std::string(buffer);
    };
    auto params = [&](const DiscountParams& p) {
        return "{\"alpha\":" + num(p.alpha) + ",\"beta\":" + num(p.beta) + ",\"gamma\":" + num(p.gamma) + "}";
    };
    std::string out = "{\"game\":\"" + game + "\",\"budget\":" + std::to_string(selection.budget) +
                      ",\"chosen\":" + params(selection.chosen) + ",\"trials\":[";
    for (std::size_t i = 0; i < selection.trials.size(); ++i) {
        const DiscountTrial& t = selection.trials[i];
        out += (i ? "," : "") + std::string("{\"params\":") + params(t.params) +
               ",\"exploitability\":" + num(t.exploitability) + ",\"node_visits\":" + std::to_string(t.node_visits) +
               "}";
    }
    return out + "]}";
}

// {
//   責務: [GenericCfrSolver::set_discount_selection: 割引指数の自動選択の記録を保持する],
//   引数: [json: discount_selection_json の文字列]
//   副作用: [discount_selection_ を更新する]
// }
void GenericCfrSolver::set_discount_selection(std::string json) {
    discount_selection_ = std::move(json);
}

// {
//   責務: [GenericCfrSolver::discount_selection: 割引指数の自動選択の記録を返す],
//   戻り値: [記録の文字列。自動選択を通していなければ空文字列]
// }
const std::string& GenericCfrSolver::discount_selection() const {
    return discount_selection_;
}

// {
//   責務: [GenericCfrSolver::game: 対象の game tree を返す],
//   戻り値: [game tree への参照]
// }
const ExplicitGame& GenericCfrSolver::game() const {
    return *game_;
}

// {
//   責務: [GenericCfrSolver::average_profile: 戦略和を正規化した平均戦略の組を返す],
//   戻り値: [平均戦略の組。和が0の情報集合は一様分布]
// }
Profile GenericCfrSolver::average_profile() const {
    Profile profile;
    for (const auto& sums : strategy_sum_) {
        const double total = std::accumulate(sums.begin(), sums.end(), 0.0);
        std::vector<double> sigma(sums.size(), 1.0 / static_cast<double>(sums.size()));
        if (total > 0.0) {
            for (std::size_t a = 0; a < sums.size(); ++a) {
                sigma[a] = sums[a] / total;
            }
        }
        profile.push_back(sigma);
    }
    return profile;
}

// {
//   責務: [GenericCfrSolver::regret_sums: 後悔和を返す],
//   戻り値: [情報集合ごとの後悔和]
// }
const std::vector<std::vector<double>>& GenericCfrSolver::regret_sums() const {
    return regret_;
}

// {
//   責務: [GenericCfrSolver::strategy_sums: 戦略和を返す],
//   戻り値: [情報集合ごとの戦略和]
// }
const std::vector<std::vector<double>>& GenericCfrSolver::strategy_sums() const {
    return strategy_sum_;
}

// {
//   責務: [GenericCfrSolver::exploitability: 平均戦略の搾取可能性を、両プレイヤーの最良応答との差の平均で返す],
//   戻り値: [0以上の搾取可能性]
// }
double GenericCfrSolver::exploitability() const {
    const Profile avg = average_profile();
    const auto v = evaluate_profile(*game_, avg);
    const double br0 = best_response_value(*game_, avg, 0);
    const double br1 = best_response_value(*game_, avg, 1);
    return ((br0 - v[0]) + (br1 - v[1])) / 2.0;
}

// {
//   責務: [GenericCfrSolver::values: 平均戦略の組での各プレイヤーの期待利得を返す],
//   戻り値: [Player 0 と Player 1 の期待利得]
// }
std::array<double, 2> GenericCfrSolver::values() const {
    return evaluate_profile(*game_, average_profile());
}

// {
//   責務: [serialize_checkpoint: ソルバーの全状態を版付きテキストへ直列化する],
//   引数: [solver: 保存するソルバー]
//   戻り値: [ヘッダー（版と指紋）、割引と反復数の行、情報集合ごとの後悔和と戦略和の行]
// }
std::string serialize_checkpoint(const GenericCfrSolver& solver) {
    std::ostringstream out;
    out << kCheckpointMagic << '\t' << kCheckpointFormat << '\t' << game_fingerprint(solver.game()) << '\n';
    const DiscountParams p = solver.params();
    out << "variant\t" << variant_name(solver.variant()) << "\talpha\t" << format_hex(p.alpha) << "\tbeta\t"
        << format_hex(p.beta) << "\tgamma\t" << format_hex(p.gamma) << "\titerations\t" << solver.iterations()
        << "\tnode_visits\t" << solver.node_visits() << '\n';
    const auto& regret = solver.regret_sums();
    const auto& strategy = solver.strategy_sums();
    for (std::size_t i = 0; i < regret.size(); ++i) {
        out << "infoset\t" << i << '\t';
        for (std::size_t a = 0; a < regret[i].size(); ++a) {
            out << (a == 0 ? "" : ",") << format_hex(regret[i][a]);
        }
        out << '\t';
        for (std::size_t a = 0; a < strategy[i].size(); ++a) {
            out << (a == 0 ? "" : ",") << format_hex(strategy[i][a]);
        }
        out << '\n';
    }
    return out.str();
}

// {
//   責務: [load_checkpoint: checkpoint テキストからソルバーを復元し、版・指紋・件数・有限値を検査する],
//   引数: [game: 対象の game tree] [text: checkpoint のテキスト] [error: 失敗理由の出力先。省略可]
//   戻り値: [復元したソルバー。失敗なら空]
// }
std::optional<GenericCfrSolver> load_checkpoint(std::shared_ptr<const ExplicitGame> game, const std::string& text,
                                                std::string* error) {
    const std::vector<std::string> lines = split(text, '\n');
    if (game == nullptr || lines.size() < 2) {
        set_error(error, "checkpoint の行数が足りません");
        return std::nullopt;
    }
    const std::vector<std::string> head = split(lines[0], '\t');
    if (head.size() != 3 || head[0] != kCheckpointMagic || head[1] != kCheckpointFormat) {
        set_error(error, "checkpoint の版が一致しません");
        return std::nullopt;
    }
    if (head[2] != game_fingerprint(*game)) {
        set_error(error, "checkpoint の game 指紋が一致しません");
        return std::nullopt;
    }
    const std::vector<std::string> meta = split(lines[1], '\t');
    if (meta.size() != 12 || meta[0] != "variant" || meta[2] != "alpha" || meta[4] != "beta" || meta[6] != "gamma" ||
        meta[8] != "iterations" || meta[10] != "node_visits") {
        set_error(error, "checkpoint の設定行の形式が不正です");
        return std::nullopt;
    }
    const auto variant = parse_variant(meta[1]);
    DiscountParams params;
    if (!variant || !parse_finite(meta[3], params.alpha) || !parse_finite(meta[5], params.beta) ||
        !parse_finite(meta[7], params.gamma)) {
        set_error(error, "checkpoint の更新規則または割引指数が不正です");
        return std::nullopt;
    }
    if (lines.size() != game->infosets.size() + 2) {
        set_error(error, "checkpoint の情報集合の行数が一致しません");
        return std::nullopt;
    }
    GenericCfrSolver solver(game, *variant, params);
    char* end = nullptr;
    const auto iterations = std::strtoull(meta[9].c_str(), &end, 10);
    if (end == nullptr || *end != '\0') {
        set_error(error, "checkpoint の反復数が不正です");
        return std::nullopt;
    }
    const auto visits = std::strtoull(meta[11].c_str(), &end, 10);
    if (end == nullptr || *end != '\0') {
        set_error(error, "checkpoint のノード訪問数が不正です");
        return std::nullopt;
    }
    for (std::size_t i = 0; i < game->infosets.size(); ++i) {
        const std::vector<std::string> row = split(lines[i + 2], '\t');
        if (row.size() != 4 || row[0] != "infoset" || row[1] != std::to_string(i)) {
            set_error(error, "checkpoint の情報集合の行が不正です");
            return std::nullopt;
        }
        const std::size_t n = game->infosets[i].actions.size();
        const auto regret = split(row[2], ',');
        const auto strategy = split(row[3], ',');
        if (regret.size() != n || strategy.size() != n) {
            set_error(error, "checkpoint の行動数が情報集合と一致しません");
            return std::nullopt;
        }
        for (std::size_t a = 0; a < n; ++a) {
            if (!parse_finite(regret[a], solver.regret_[i][a]) ||
                !parse_finite(strategy[a], solver.strategy_sum_[i][a])) {
                set_error(error, "checkpoint の値が有限でないか不正です");
                return std::nullopt;
            }
        }
    }
    solver.iterations_ = static_cast<std::size_t>(iterations);
    solver.node_visits_ = visits;
    return solver;
}

// {
//   責務: [evaluate_held_out: 学習した平均戦略を、固定方策の相手と両座席で対戦させ、期待利得を求める],
//   引数: [game: 対象の game tree] [learned: 学習した平均戦略] [opponents: 相手の方策の種類]
//   戻り値: [相手ごとの成績]
// }
std::vector<HeldOutResult> evaluate_held_out(const ExplicitGame& game, const Profile& learned,
                                             const std::vector<std::string>& opponents) {
    std::vector<HeldOutResult> results;
    for (const std::string& kind : opponents) {
        const Profile fixed = fixed_policy_profile(game, kind);
        HeldOutResult result;
        result.opponent = kind;
        // 座席0: Player 0 の情報集合は学習結果、Player 1 は固定方策。座席1 は逆。
        Profile seat0 = fixed;
        Profile seat1 = fixed;
        for (std::size_t i = 0; i < game.infosets.size(); ++i) {
            if (game.infosets[i].player == 0) {
                seat0[i] = learned[i];
            } else {
                seat1[i] = learned[i];
            }
        }
        result.value_as_p0 = evaluate_profile(game, seat0)[0];
        result.value_as_p1 = evaluate_profile(game, seat1)[1];
        result.mean = (result.value_as_p0 + result.value_as_p1) / 2.0;
        results.push_back(result);
    }
    return results;
}

// {
//   責務: [alternative_regret_target: 代替手の値から後悔の目標値を作る],
//   引数: [q_alternative: 代替手の値] [q_chosen: 実際に選んだ手の値]
//   戻り値: [max(0, Q_alt - Q_chosen)]
// }
double alternative_regret_target(double q_alternative, double q_chosen) {
    return std::max(0.0, q_alternative - q_chosen);
}

} // namespace kadoka::namida_golem
