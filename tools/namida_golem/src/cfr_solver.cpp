#include "kadoka/namida_golem/cfr_solver.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <utility>

namespace kadoka::namida_golem {
namespace {

// 版と種類の文字列。artifactの互換性検査に使う。
constexpr const char* kArtifactMagic = "namida_golem_artifact";
constexpr const char* kArtifactFormat = "v1";
constexpr const char* kKuhnGame = "kuhn_poker";
constexpr const char* kAdapterVersion = "kuhn-1";
constexpr const char* kExactEngine = "exact_enumeration";

// Kuhn poker の配札は 3枚から異なる2枚を選ぶ 6通りの一様分布。
constexpr double kChance = 1.0 / 6.0;

using Deal = std::array<int, 2>;
using Table = std::map<std::string, std::pair<std::vector<double>, std::vector<double>>>;

// {
//   責務: [all_deals: 配札の6通りを返す],
//   戻り値: [各要素は {Player 0 の札, Player 1 の札}]
// }
std::vector<Deal> all_deals() {
    std::vector<Deal> deals;
    for (int a = 0; a < 3; ++a) {
        for (int b = 0; b < 3; ++b) {
            if (a != b) {
                deals.push_back({a, b});
            }
        }
    }
    return deals;
}

// {
//   責務: [is_terminal: 履歴が終局かを判定する],
//   引数: [h: 行動履歴。p=check/pass、b=bet、c=call、f=fold]
//   戻り値: [終局なら true]
// }
bool is_terminal(const std::string& h) {
    return h == "pp" || h == "bc" || h == "bf" || h == "pbc" || h == "pbf";
}

// {
//   責務: [to_act: 履歴の次に行動する手番を返す],
//   引数: [h: 行動履歴]
//   戻り値: [0 または 1]
// }
int to_act(const std::string& h) {
    return h.size() % 2 == 0 ? 0 : 1;
}

// {
//   責務: [legal_actions: 履歴の合法手を、行動番号の順に返す],
//   引数: [h: 行動履歴。直前が bet なら call/fold、それ以外は check/bet]
//   戻り値: [2つの行動文字。インデックス0と1が戦略ベクトルの並び]
// }
std::array<char, 2> legal_actions(const std::string& h) {
    if (!h.empty() && h.back() == 'b') {
        return {'c', 'f'};
    }
    return {'p', 'b'};
}

// {
//   責務: [info_key: 情報集合キーを作る],
//   引数: [player: 手番] [card: その手番の札] [h: 行動履歴]
//   戻り値: [player:card:history の文字列]
// }
std::string info_key(int player, int card, const std::string& h) {
    return std::to_string(player) + ":" + std::to_string(card) + ":" + h;
}

// {
//   責務: [enumerate_keys: Kuhn poker の全情報集合キー（12個）を返す],
//   戻り値: [キーの一覧]
// }
std::vector<std::string> enumerate_keys() {
    std::vector<std::string> keys;
    for (int card = 0; card < 3; ++card) {
        for (const char* h : {"", "p", "b", "pb"}) {
            const std::string history(h);
            keys.push_back(info_key(to_act(history), card, history));
        }
    }
    return keys;
}

// {
//   責務: [payoff_p0: 終局でのPlayer 0の効用を返す],
//   引数: [d: 配札] [h: 終局の行動履歴]
//   戻り値: [Player 0 の利得（ante 1、ベット2、フォールド時は失うか得る1）]
// }
double payoff_p0(const Deal& d, const std::string& h) {
    if (h == "pp") {
        return d[0] > d[1] ? 1.0 : -1.0;
    }
    if (h == "bc" || h == "pbc") {
        return d[0] > d[1] ? 2.0 : -2.0;
    }
    if (h == "bf") {
        return 1.0;
    }
    return -1.0; // "pbf": Player 0 がベットに降りる
}

// {
//   責務: [regret_matching: 後悔和から正規化した戦略を作る（正の部分のみ使用）],
//   引数: [regret: 行動ごとの後悔和]
//   戻り値: [行動確率。正の後悔が無い時は一様分布]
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
//   責務: [walk_value: 戦略組でPlayer 0の期待効用を再帰的に求める],
//   引数: [d: 配札] [h: 行動履歴] [s0: Player 0 の戦略] [s1: Player 1 の戦略]
//   戻り値: [この配札・この履歴からの Player 0 の期待効用]
// }
double walk_value(const Deal& d, const std::string& h, const StrategyMap& s0, const StrategyMap& s1) {
    if (is_terminal(h)) {
        return payoff_p0(d, h);
    }
    const int p = to_act(h);
    const auto& sigma = (p == 0 ? s0 : s1).at(info_key(p, d[p], h));
    const auto actions = legal_actions(h);
    double value = 0.0;
    for (std::size_t a = 0; a < actions.size(); ++a) {
        value += sigma[a] * walk_value(d, h + actions[a], s0, s1);
    }
    return value;
}

// {
//   責務: [expected_p0_value: 戦略組での Player 0 の期待効用（配札について平均）を返す],
//   引数: [s0: Player 0 の戦略] [s1: Player 1 の戦略]
//   戻り値: [期待効用]
// }
double expected_p0_value(const StrategyMap& s0, const StrategyMap& s1) {
    double total = 0.0;
    for (const Deal& d : all_deals()) {
        total += kChance * walk_value(d, "", s0, s1);
    }
    return total;
}

// {
//   責務: [prefix_probability: 配札の下で履歴に至る確率を、指定した手番の行動を除いて求める],
//   引数: [d: 配札] [h: 行動履歴] [s: 戦略組] [skip_player: 確率に含めない手番。-1 なら全員]
//   戻り値: [チャンスを含む到達確率]
// }
double prefix_probability(const Deal& d, const std::string& h, const StrategyMap& s, int skip_player) {
    double probability = kChance;
    std::string prefix;
    for (char c : h) {
        const int actor = to_act(prefix);
        if (actor != skip_player) {
            const auto actions = legal_actions(prefix);
            const std::size_t index = actions[0] == c ? 0 : 1;
            probability *= s.at(info_key(actor, d[actor], prefix))[index];
        }
        prefix.push_back(c);
    }
    return probability;
}

// {
//   責務: [pure_strategies_value: 指定手番を全純粋戦略で動かし、最良応答の値を返す],
//   引数: [player: 動かす手番] [fixed: 相手側を含む現在の戦略] [maximize: Player 0 のとき最大化するか]
//   戻り値: [Player 0 の期待効用の最大値または最小値]
//   補足: [情報集合は6個ずつなので、2^6 通りを列挙する]
// }
double pure_strategies_value(int player, const StrategyMap& fixed, bool maximize) {
    std::vector<std::string> keys;
    for (const std::string& key : enumerate_keys()) {
        if (key[0] - '0' == player) {
            keys.push_back(key);
        }
    }
    double best = maximize ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
    const std::size_t masks = std::size_t{1} << keys.size();
    for (std::size_t mask = 0; mask < masks; ++mask) {
        StrategyMap pure = fixed;
        for (std::size_t k = 0; k < keys.size(); ++k) {
            const std::size_t action = (mask >> k) & 1U;
            std::vector<double> one_hot(2, 0.0);
            one_hot[action] = 1.0;
            pure[keys[k]] = one_hot;
        }
        const double value = player == 0 ? expected_p0_value(pure, fixed) : expected_p0_value(fixed, pure);
        best = maximize ? std::max(best, value) : std::min(best, value);
    }
    return best;
}

// {
//   責務: [parse_variant: 更新規則の文字列を値へ変換する],
//   引数: [name: vanilla/plus/discounted]
//   戻り値: [変換できれば値、できなければ空]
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
//   責務: [variant_name: 更新規則を文字列へ変換する],
//   引数: [variant: 更新規則]
//   戻り値: [vanilla/plus/discounted]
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
//   責務: [cfr_walk: 1配札について更新者の後悔と戦略和の差分を集める],
//   引数: [d: 配札] [h: 行動履歴] [pi0] [pi1: 各手番の到達確率（チャンスを含む）] [updater: 更新する手番]
//         [weight: 戦略和の重み] [table: 反復開始時点の後悔和・戦略和] [delta: 差分の集計先]
//   戻り値: [更新者から見た期待効用]
//   副作用: [delta の後悔と戦略和を増やす]
// }
double cfr_walk(const Deal& d, const std::string& h, double pi0, double pi1, int updater, double weight,
                const Table& table, Table& delta) {
    if (is_terminal(h)) {
        const double u = payoff_p0(d, h);
        return updater == 0 ? u : -u;
    }
    const int p = to_act(h);
    const std::string key = info_key(p, d[p], h);
    const auto sigma = regret_matching(table.at(key).first);
    const auto actions = legal_actions(h);
    std::vector<double> values(actions.size(), 0.0);
    double value = 0.0;
    for (std::size_t a = 0; a < actions.size(); ++a) {
        const double next0 = p == 0 ? pi0 * sigma[a] : pi0;
        const double next1 = p == 1 ? pi1 * sigma[a] : pi1;
        values[a] = cfr_walk(d, h + actions[a], next0, next1, updater, weight, table, delta);
        value += sigma[a] * values[a];
    }
    if (p == updater) {
        const double opponent_reach = p == 0 ? pi1 : pi0;
        const double own_reach = p == 0 ? pi0 : pi1;
        auto& target = delta.at(key);
        for (std::size_t a = 0; a < actions.size(); ++a) {
            target.first[a] += opponent_reach * (values[a] - value);
            target.second[a] += weight * own_reach * sigma[a];
        }
    }
    return value;
}

} // namespace

// {
//   責務: [KuhnCfrSolver::KuhnCfrSolver: 更新規則を設定し、全情報集合を0で初期化する],
//   引数: [variant: 更新規則] [params: DCFRの割引指数]
// }
KuhnCfrSolver::KuhnCfrSolver(CfrVariant variant, DiscountParams params) : variant_(variant), params_(params) {
    for (const std::string& key : enumerate_keys()) {
        stats_[key] = Stats{std::vector<double>(2, 0.0), std::vector<double>(2, 0.0)};
    }
}

// {
//   責務: [KuhnCfrSolver::run: 同時更新の反復を指定回数行う],
//   引数: [iterations: 追加の反復数]
//   副作用: [後悔和・戦略和・反復数を更新する]
// }
void KuhnCfrSolver::run(std::size_t iterations) {
    for (std::size_t k = 0; k < iterations; ++k) {
        const std::size_t t = iterations_ + 1;
        const double td = static_cast<double>(t);
        if (variant_ == CfrVariant::discounted) {
            const double positive = std::pow(td, params_.alpha) / (std::pow(td, params_.alpha) + 1.0);
            const double negative = std::pow(td, params_.beta) / (std::pow(td, params_.beta) + 1.0);
            const double strategy = std::pow(td / (td + 1.0), params_.gamma);
            for (auto& [key, s] : stats_) {
                for (double& r : s.regret) {
                    r = r > 0.0 ? r * positive : r * negative;
                }
                for (double& s_sum : s.strategy_sum) {
                    s_sum *= strategy;
                }
            }
        }
        const double weight = variant_ == CfrVariant::plus ? td : 1.0;

        Table table;
        Table delta;
        for (const auto& [key, s] : stats_) {
            table[key] = {s.regret, s.strategy_sum};
            delta[key] = {std::vector<double>(2, 0.0), std::vector<double>(2, 0.0)};
        }
        for (const Deal& d : all_deals()) {
            for (int updater = 0; updater < 2; ++updater) {
                cfr_walk(d, "", kChance, kChance, updater, weight, table, delta);
            }
        }
        for (auto& [key, s] : stats_) {
            const auto& dl = delta.at(key);
            for (std::size_t a = 0; a < 2; ++a) {
                s.regret[a] += dl.first[a];
                if (variant_ == CfrVariant::plus) {
                    s.regret[a] = std::max(s.regret[a], 0.0);
                }
                s.strategy_sum[a] += dl.second[a];
            }
        }
        iterations_ = t;
    }
}

// {
//   責務: [KuhnCfrSolver::iterations: 実行済みの反復数を返す],
//   戻り値: [反復数]
// }
std::size_t KuhnCfrSolver::iterations() const {
    return iterations_;
}

// {
//   責務: [KuhnCfrSolver::variant: 更新規則を返す],
//   戻り値: [CfrVariant]
// }
CfrVariant KuhnCfrSolver::variant() const {
    return variant_;
}

// {
//   責務: [KuhnCfrSolver::average_strategy_map: 戦略和を正規化した平均戦略を返す],
//   戻り値: [情報集合キーから行動確率への対応表]
// }
StrategyMap KuhnCfrSolver::average_strategy_map() const {
    StrategyMap result;
    for (const auto& [key, s] : stats_) {
        const double sum = s.strategy_sum[0] + s.strategy_sum[1];
        if (sum > 0.0) {
            result[key] = {s.strategy_sum[0] / sum, s.strategy_sum[1] / sum};
        } else {
            result[key] = {0.5, 0.5};
        }
    }
    return result;
}

// {
//   責務: [KuhnCfrSolver::regret_rows: 後悔和の表をキー順に返す],
//   戻り値: [後悔和の行一覧]
// }
std::vector<TableRow> KuhnCfrSolver::regret_rows() const {
    std::vector<TableRow> rows;
    for (const auto& [key, s] : stats_) {
        rows.push_back({key, s.regret});
    }
    return rows;
}

// {
//   責務: [KuhnCfrSolver::regret_artifact: 後悔和を単独のartifactとして作る],
//   戻り値: [kind が regret の TableArtifact]
// }
TableArtifact KuhnCfrSolver::regret_artifact() const {
    TableArtifact artifact;
    artifact.kind = ArtifactKind::regret;
    artifact.variant = variant_;
    artifact.game_adapter_version = kAdapterVersion;
    artifact.iterations = iterations_;
    artifact.rows = regret_rows();
    return artifact;
}

// {
//   責務: [KuhnCfrSolver::average_strategy_artifact: 平均戦略を単独のartifactとして作る],
//   戻り値: [kind が average_strategy の TableArtifact]
// }
TableArtifact KuhnCfrSolver::average_strategy_artifact() const {
    TableArtifact artifact;
    artifact.kind = ArtifactKind::average_strategy;
    artifact.variant = variant_;
    artifact.game_adapter_version = kAdapterVersion;
    artifact.iterations = iterations_;
    for (const auto& [key, probabilities] : average_strategy_map()) {
        artifact.rows.push_back({key, probabilities});
    }
    return artifact;
}

// {
//   責務: [KuhnCfrSolver::game_value_p0: 平均戦略同士のPlayer 0の期待値を返す],
//   戻り値: [Player 0 の期待効用]
// }
double KuhnCfrSolver::game_value_p0() const {
    const StrategyMap average = average_strategy_map();
    return expected_p0_value(average, average);
}

// {
//   責務: [KuhnCfrSolver::exploitability: 平均戦略の搾取可能性を返す],
//   戻り値: [(最良応答0 - 最良応答1) / 2 に相当する値]
// }
double KuhnCfrSolver::exploitability() const {
    const StrategyMap average = average_strategy_map();
    const double best0 = pure_strategies_value(0, average, true);
    const double best1 = pure_strategies_value(1, average, false);
    return (best0 - best1) / 2.0;
}

// {
//   責務: [serialize_artifact: 表artifactを版付きのテキスト形式へ直列化する],
//   引数: [artifact: 保存する表]
//   戻り値: [テキスト全文]
// }
std::string serialize_artifact(const TableArtifact& artifact) {
    std::ostringstream out;
    out << std::setprecision(std::numeric_limits<double>::max_digits10);
    out << kArtifactMagic << '\t' << kArtifactFormat << '\t'
        << "kind=" << (artifact.kind == ArtifactKind::regret ? "regret" : "average_strategy") << '\t'
        << "variant=" << variant_name(artifact.variant) << '\t' << "adapter=" << artifact.game_adapter_version << '\t'
        << "iterations=" << artifact.iterations << '\n';
    for (const TableRow& row : artifact.rows) {
        out << row.key;
        for (double value : row.values) {
            out << '\t' << value;
        }
        out << '\n';
    }
    return out.str();
}

// {
//   責務: [parse_artifact: テキスト形式の表artifactを読み込み、版と形式と数値を検査する],
//   引数: [text: serialize_artifact の出力] [error: 失敗理由の出力先。省略可]
//   戻り値: [読み込めた表。失敗時は空]
// }
std::optional<TableArtifact> parse_artifact(const std::string& text, std::string* error) {
    auto fail = [error](const std::string& reason) -> std::optional<TableArtifact> {
        if (error != nullptr) {
            *error = reason;
        }
        return std::nullopt;
    };
    auto split = [](const std::string& line, char sep) {
        std::vector<std::string> parts;
        std::string current;
        std::istringstream in(line);
        while (std::getline(in, current, sep)) {
            parts.push_back(current);
        }
        return parts;
    };

    std::istringstream lines(text);
    std::string line;
    if (!std::getline(lines, line)) {
        return fail("ヘッダーがありません");
    }
    const auto header = split(line, '\t');
    if (header.size() != 6 || header[0] != kArtifactMagic) {
        return fail("artifactの形式が不正です");
    }
    if (header[1] != kArtifactFormat) {
        return fail("未対応の版です");
    }
    TableArtifact artifact;
    if (header[2] == "kind=regret") {
        artifact.kind = ArtifactKind::regret;
    } else if (header[2] == "kind=average_strategy") {
        artifact.kind = ArtifactKind::average_strategy;
    } else {
        return fail("種類が不正です");
    }
    const auto variant =
        header[3].rfind("variant=", 0) == 0 ? parse_variant(header[3].substr(8)) : std::optional<CfrVariant>{};
    if (!variant) {
        return fail("更新規則が不正です");
    }
    artifact.variant = *variant;
    if (header[4].rfind("adapter=", 0) != 0) {
        return fail("adapter版がありません");
    }
    artifact.game_adapter_version = header[4].substr(8);
    if (header[5].rfind("iterations=", 0) != 0) {
        return fail("反復数がありません");
    }
    try {
        artifact.iterations = static_cast<std::size_t>(std::stoull(header[5].substr(11)));
    } catch (const std::exception&) {
        return fail("反復数が数値ではありません");
    }

    while (std::getline(lines, line)) {
        if (line.empty()) {
            continue;
        }
        const auto cells = split(line, '\t');
        if (cells.size() < 2) {
            return fail("行の形式が不正です");
        }
        TableRow row{cells[0], {}};
        for (std::size_t i = 1; i < cells.size(); ++i) {
            try {
                const double value = std::stod(cells[i]);
                if (!std::isfinite(value)) {
                    return fail("非有限値があります");
                }
                row.values.push_back(value);
            } catch (const std::exception&) {
                return fail("数値が不正です");
            }
        }
        artifact.rows.push_back(std::move(row));
    }
    if (error != nullptr) {
        error->clear();
    }
    return artifact;
}

// {
//   責務: [validate_record: 反実仮想記録の項目を検査する],
//   引数: [record: 検査する記録]
//   戻り値: [問題がなければ空文字列]
// }
std::string validate_record(const CounterfactualRecord& record) {
    if (record.game.empty() || record.state_ref.empty() || record.source_engine.empty()) {
        return "game・state_ref・source_engine は空にできません";
    }
    if (!std::isfinite(record.source_confidence) || record.source_confidence < 0.0 || record.source_confidence > 1.0) {
        return "source_confidence は [0,1] の有限値です";
    }
    if (!std::isfinite(record.instantaneous_regret) || !std::isfinite(record.cumulative_regret)) {
        return "regret は有限値です";
    }
    if (std::find(record.legal_candidates.begin(), record.legal_candidates.end(), record.candidate_action) ==
        record.legal_candidates.end()) {
        return "candidate_action が合法候補にありません";
    }
    if (record.actual_action && std::find(record.legal_candidates.begin(), record.legal_candidates.end(),
                                          *record.actual_action) == record.legal_candidates.end()) {
        return "actual_action が合法候補にありません";
    }
    if (record.counterfactual_value && !std::isfinite(*record.counterfactual_value)) {
        return "counterfactual_value は有限値です";
    }
    if (record.reach_probability && (!std::isfinite(*record.reach_probability) || *record.reach_probability < 0.0 ||
                                     *record.reach_probability > 1.0)) {
        return "reach_probability は [0,1] の有限値です";
    }
    return "";
}

// {
//   責務: [build_counterfactual_records: 厳密な木の走査で、各情報集合の全合法候補について反実仮想記録を作る],
//   引数: [solver: 反復済みのソルバー]
//   戻り値: [候補ごとの記録]
//   補足: [反実仮想値は、相手の到達確率（チャンス込み）と平均戦略の続きで求める]
// }
std::vector<CounterfactualRecord> build_counterfactual_records(const KuhnCfrSolver& solver) {
    const StrategyMap average = solver.average_strategy_map();
    std::map<std::string, std::vector<double>> regret;
    for (const TableRow& row : solver.regret_rows()) {
        regret[row.key] = row.values;
    }
    const std::string model_version = std::string(kAdapterVersion) + ";variant=" + variant_name(solver.variant()) +
                                      ";iterations=" + std::to_string(solver.iterations());

    std::vector<CounterfactualRecord> records;
    for (const auto& [key, sigma] : average) {
        const int player = key[0] - '0';
        const int card = key[2] - '0';
        const std::string h = key.substr(4);
        const auto actions = legal_actions(h);

        std::vector<double> cfv(actions.size(), 0.0);
        double reach = 0.0;
        for (const Deal& d : all_deals()) {
            if (d[player] != card) {
                continue;
            }
            const double opponent_reach = prefix_probability(d, h, average, player);
            reach += prefix_probability(d, h, average, -1);
            const double sign = player == 0 ? 1.0 : -1.0;
            for (std::size_t a = 0; a < actions.size(); ++a) {
                cfv[a] += opponent_reach * sign * walk_value(d, h + actions[a], average, average);
            }
        }
        double cfv_sigma = 0.0;
        for (std::size_t a = 0; a < actions.size(); ++a) {
            cfv_sigma += sigma[a] * cfv[a];
        }

        std::vector<std::string> candidates;
        for (char c : actions) {
            candidates.emplace_back(1, c);
        }
        for (std::size_t a = 0; a < actions.size(); ++a) {
            CounterfactualRecord record;
            record.game = kKuhnGame;
            record.state_ref = key;
            record.legal_candidates = candidates;
            record.actual_action = std::nullopt;
            record.candidate_action = candidates[a];
            record.actual_value = cfv_sigma;
            record.counterfactual_value = cfv[a];
            record.instantaneous_regret = cfv[a] - cfv_sigma;
            record.cumulative_regret = regret.at(key)[a];
            record.reach_probability = reach;
            record.source_engine = kExactEngine;
            record.source_confidence = 1.0;
            record.relabel_provenance = "exact_tree_walk";
            record.model_version = model_version;
            records.push_back(std::move(record));
        }
    }
    return records;
}

} // namespace kadoka::namida_golem
