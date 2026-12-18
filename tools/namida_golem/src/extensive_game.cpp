#include "kadoka/namida_golem/extensive_game.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <stdexcept>

namespace kadoka::namida_golem {
namespace {

// 札の文字。Kuhn poker と Leduc poker で共通に使う（J < Q < K）。
constexpr char kCardChars[3] = {'J', 'Q', 'K'};

// {
//   責務: [card_rank: 札の文字を階級の番号（J=0, Q=1, K=2）へ変える],
//   引数: [card: 札の文字]
//   戻り値: [階級の番号。知らない文字は -1]
// }
int card_rank(char card) {
    for (int r = 0; r < 3; ++r) {
        if (kCardChars[r] == card) {
            return r;
        }
    }
    return -1;
}

// {
//   責務: [max_contribution: 2人の拠出額の大きい方を返す],
//   引数: [chips: 各プレイヤーの拠出額]
//   戻り値: [大きい方の拠出額]
// }
double max_contribution(const std::array<double, 2>& chips) {
    return std::max(chips[0], chips[1]);
}

// {
//   責務: [KuhnRules: Kuhn poker の規則を GameRules として実装する],
//   補足: [状態は「札2文字|履歴」。履歴は p=check、b=bet、c=call、f=fold。初期状態は空文字（配札の chance）]
// }
class KuhnRules final : public GameRules {
  public:
    std::string name() const override {
        return "kuhn_poker";
    }

    std::string adapter_version() const override {
        return "kuhn-generic-1";
    }

    std::string initial_state() const override {
        return "";
    }

    bool is_chance(const std::string& state) const override {
        return state.empty();
    }

    std::vector<std::pair<std::string, double>> chance_outcomes(const std::string& /*state*/) const override {
        std::vector<std::pair<std::string, double>> outcomes;
        for (int a = 0; a < 3; ++a) {
            for (int b = 0; b < 3; ++b) {
                if (a != b) {
                    outcomes.push_back({std::string{kCardChars[a], kCardChars[b], '|'}, 1.0 / 6.0});
                }
            }
        }
        return outcomes;
    }

    bool is_terminal(const std::string& state) const override {
        if (is_chance(state)) {
            return false;
        }
        const std::string h = history(state);
        return h == "pp" || h == "bc" || h == "bf" || h == "pbc" || h == "pbf";
    }

    std::array<double, 2> utility(const std::string& state) const override {
        // 拠出額。ante は1、ベットは1上乗せ。
        std::array<double, 2> chips{1.0, 1.0};
        const std::string h = history(state);
        int folder = -1;
        for (std::size_t i = 0; i < h.size() && folder < 0; ++i) {
            const int p = static_cast<int>(i % 2);
            if (h[i] == 'b') {
                chips[p] = max_contribution(chips) + 1.0;
            } else if (h[i] == 'c') {
                chips[p] = max_contribution(chips);
            } else if (h[i] == 'f') {
                folder = p;
            }
        }
        int winner = 0;
        if (folder >= 0) {
            winner = 1 - folder;
        } else {
            winner = card_rank(state[0]) > card_rank(state[1]) ? 0 : 1;
        }
        const int loser = 1 - winner;
        std::array<double, 2> u{0.0, 0.0};
        u[winner] = chips[loser];
        u[loser] = -chips[loser];
        return u;
    }

    int acting_player(const std::string& state) const override {
        return static_cast<int>(history(state).size() % 2);
    }

    std::vector<std::string> actions(const std::string& state) const override {
        const std::string h = history(state);
        if (!h.empty() && h.back() == 'b') {
            return {"c", "f"};
        }
        return {"p", "b"};
    }

    std::string next_state(const std::string& state, const std::string& action) const override {
        return state + action;
    }

    std::string info_key(const std::string& state) const override {
        const int p = acting_player(state);
        const int card = card_rank(state[static_cast<std::size_t>(p)]);
        return std::to_string(p) + ":" + std::to_string(card) + ":" + history(state);
    }

  private:
    // {
    //   責務: [history: 状態の履歴部分を返す],
    //   引数: [state: 状態文字列]
    //   戻り値: [履歴（札がまだ無い状態は空）]
    // }
    static std::string history(const std::string& state) {
        return state.size() > 3 ? state.substr(3) : std::string();
    }
};

// {
//   責務: [LeducRules: Leduc poker の規則を GameRules として実装する],
//   補足: [状態は「札A札B|公開札|履歴」。履歴の '/' は第1ラウンドの終了を表す。公開札は未配布なら '-']
// }
class LeducRules final : public GameRules {
  public:
    std::string name() const override {
        return "leduc_poker";
    }

    std::string adapter_version() const override {
        return "leduc-generic-1";
    }

    std::string initial_state() const override {
        return "";
    }

    bool is_chance(const std::string& state) const override {
        if (state.empty()) {
            return true;
        }
        const std::string h = history(state);
        return community(state) == '-' && !h.empty() && h.back() == '/';
    }

    std::vector<std::pair<std::string, double>> chance_outcomes(const std::string& state) const override {
        std::vector<std::pair<std::string, double>> outcomes;
        if (state.empty()) {
            // 札は各階級2枚（計6枚）。Player 0 の札 A（確率 2/6）、続いて Player 1 の札 B（残りから 2/5 または 1/5）。
            for (int a = 0; a < 3; ++a) {
                for (int b = 0; b < 3; ++b) {
                    const double p = (2.0 / 6.0) * ((a == b ? 1.0 : 2.0) / 5.0);
                    outcomes.push_back({std::string{kCardChars[a], kCardChars[b], '|', '-', '|'}, p});
                }
            }
            return outcomes;
        }
        // 公開札は残りの札から一様に引く（残り4枚）。
        for (int x = 0; x < 3; ++x) {
            int count = 2;
            count -= state[0] == kCardChars[x] ? 1 : 0;
            count -= state[1] == kCardChars[x] ? 1 : 0;
            if (count > 0) {
                std::string next = state;
                next[3] = kCardChars[x];
                outcomes.push_back({next, static_cast<double>(count) / 4.0});
            }
        }
        return outcomes;
    }

    bool is_terminal(const std::string& state) const override {
        if (state.empty() || is_chance(state)) {
            return false;
        }
        const std::string h = history(state);
        if (h.find('f') != std::string::npos) {
            return true;
        }
        const std::size_t slash = h.find('/');
        if (slash == std::string::npos || community(state) == '-') {
            return false;
        }
        return closed(h.substr(slash + 1));
    }

    std::array<double, 2> utility(const std::string& state) const override {
        const std::string h = history(state);
        std::array<double, 2> chips{1.0, 1.0};
        int round = 0;
        int index = 0;
        int folder = -1;
        for (char ch : h) {
            if (ch == '/') {
                round = 1;
                index = 0;
                continue;
            }
            const int actor = ((round == 0 ? 0 : 1) + index) % 2;
            const double size = round == 0 ? 2.0 : 4.0;
            if (ch == 'b') {
                chips[actor] = max_contribution(chips) + size;
            } else if (ch == 'c') {
                chips[actor] = max_contribution(chips);
            } else if (ch == 'f') {
                folder = actor;
                break;
            }
            ++index;
        }
        std::array<double, 2> u{0.0, 0.0};
        if (folder >= 0) {
            const int winner = 1 - folder;
            u[winner] = chips[folder];
            u[folder] = -chips[folder];
            return u;
        }
        // 公開札と同じ階級の札を持つ方が勝つ。そうでなければ高い札が勝つ。同点は折半。
        const int x = card_rank(community(state));
        const int ra = card_rank(state[0]);
        const int rb = card_rank(state[1]);
        const bool pair_a = ra == x;
        const bool pair_b = rb == x;
        int winner = -1;
        if (pair_a != pair_b) {
            winner = pair_a ? 0 : 1;
        } else if (ra != rb) {
            winner = ra > rb ? 0 : 1;
        }
        if (winner < 0) {
            u[0] = (chips[1] - chips[0]) / 2.0;
            u[1] = (chips[0] - chips[1]) / 2.0;
            return u;
        }
        const int loser = 1 - winner;
        u[winner] = chips[loser];
        u[loser] = -chips[loser];
        return u;
    }

    int acting_player(const std::string& state) const override {
        const std::string h = history(state);
        const std::size_t slash = h.find('/');
        const int first = slash == std::string::npos ? 0 : 1;
        const std::string seg = segment(h);
        return (first + static_cast<int>(seg.size())) % 2;
    }

    std::vector<std::string> actions(const std::string& state) const override {
        const std::string seg = segment(history(state));
        const bool facing = !seg.empty() && seg.back() == 'b';
        const auto bets = std::count(seg.begin(), seg.end(), 'b');
        if (facing) {
            if (bets < 2) {
                return {"f", "c", "b"};
            }
            return {"f", "c"};
        }
        return {"k", "b"};
    }

    std::string next_state(const std::string& state, const std::string& action) const override {
        std::string h = history(state) + action;
        const bool first_round = h.find('/') == std::string::npos;
        if (first_round && closed(h)) {
            h += '/';
        }
        return state.substr(0, 5) + h;
    }

    std::string info_key(const std::string& state) const override {
        const int p = acting_player(state);
        return std::to_string(p) + ":" + state[static_cast<std::size_t>(p)] + ":" + community(state) + ":" +
               history(state);
    }

  private:
    // {
    //   責務: [history: 状態の履歴部分を返す],
    //   引数: [state: 状態文字列]
    //   戻り値: [履歴。配札前は空]
    // }
    static std::string history(const std::string& state) {
        return state.size() > 5 ? state.substr(5) : std::string();
    }

    // {
    //   責務: [community: 状態の公開札を返す],
    //   引数: [state: 状態文字列]
    //   戻り値: [公開札の文字。未配布なら '-'。配札前は '-']
    // }
    static char community(const std::string& state) {
        return state.size() > 3 ? state[3] : '-';
    }

    // {
    //   責務: [segment: 履歴のうち現在のラウンドの行動列を返す],
    //   引数: [h: 履歴]
    //   戻り値: ['/' より後ろ。'/' が無ければ全体]
    // }
    static std::string segment(const std::string& h) {
        const std::size_t slash = h.find('/');
        return slash == std::string::npos ? h : h.substr(slash + 1);
    }

    // {
    //   責務: [closed: 1ラウンドの行動列が終わったかを判定する],
    //   引数: [seg: そのラウンドの行動列]
    //   戻り値: [call で終わる、または両者が check した（kk）なら true]
    // }
    static bool closed(const std::string& seg) {
        return !seg.empty() && (seg.back() == 'c' || seg == "kk");
    }
};

// {
//   責務: [TreeBuilder: GameRules を根から再帰的に展開し、ExplicitGame を組み立てる],
//   フィールド: [
//     rules: 規則,
//     game: 組み立て中の game tree,
//     infoset_ids: 情報集合キーから番号への対応,
//     error: 失敗理由
//   ]
// }
class TreeBuilder {
  public:
    explicit TreeBuilder(const GameRules& rules) : rules_(rules) {}

    // {
    //   責務: [build: 状態から始まる部分木を作り、ノード番号を返す。親のノードより子の番号は大きい],
    //   引数: [state: 状態文字列]
    //   戻り値: [作ったノードの番号。失敗時は -1]
    // }
    int build(const std::string& state) {
        const int id = static_cast<int>(game_.nodes.size());
        game_.nodes.emplace_back();
        if (rules_.is_terminal(state)) {
            game_.nodes[static_cast<std::size_t>(id)].kind = GameNode::Kind::terminal;
            game_.nodes[static_cast<std::size_t>(id)].utility = rules_.utility(state);
            return id;
        }
        if (rules_.is_chance(state)) {
            game_.nodes[static_cast<std::size_t>(id)].kind = GameNode::Kind::chance;
            for (const auto& [next, p] : rules_.chance_outcomes(state)) {
                const int child = build(next);
                if (child < 0) {
                    return -1;
                }
                auto& node = game_.nodes[static_cast<std::size_t>(id)];
                node.children.push_back(child);
                node.probabilities.push_back(p);
            }
            return id;
        }
        return build_decision(state, id);
    }

    // {
    //   責務: [take: 組み立てた game tree を取り出す],
    //   戻り値: [ExplicitGame]
    //   副作用: [内部の game tree を空にする]
    // }
    ExplicitGame take() {
        game_.name = rules_.name();
        game_.adapter_version = rules_.adapter_version();
        return std::move(game_);
    }

    std::string error;

  private:
    // {
    //   責務: [build_decision: 決定状態のノードを作り、行動ごとの子を再帰的に展開する],
    //   引数: [state: 決定状態] [id: 作成済みのノード番号]
    //   戻り値: [id。失敗時は -1]
    //   副作用: [情報集合の登録とノードの子を更新する]
    // }
    int build_decision(const std::string& state, int id) {
        const std::vector<std::string> actions = rules_.actions(state);
        if (actions.empty()) {
            error = "合法手が空の決定状態があります";
            return -1;
        }
        const std::string key = rules_.info_key(state);
        const int player = rules_.acting_player(state);
        int infoset = -1;
        const auto found = infoset_ids_.find(key);
        if (found == infoset_ids_.end()) {
            infoset = static_cast<int>(game_.infosets.size());
            infoset_ids_[key] = infoset;
            game_.infosets.push_back(InfosetInfo{key, player, actions, {}});
        } else {
            infoset = found->second;
            const InfosetInfo& info = game_.infosets[static_cast<std::size_t>(infoset)];
            if (info.actions != actions || info.player != player) {
                error = "同じ情報集合キーで行動ラベルまたは手番が食い違います: " + key;
                return -1;
            }
        }
        game_.infosets[static_cast<std::size_t>(infoset)].nodes.push_back(id);
        {
            auto& node = game_.nodes[static_cast<std::size_t>(id)];
            node.kind = GameNode::Kind::decision;
            node.player = player;
            node.infoset = infoset;
        }
        for (const std::string& action : actions) {
            const int child = build(rules_.next_state(state, action));
            if (child < 0) {
                return -1;
            }
            game_.nodes[static_cast<std::size_t>(id)].children.push_back(child);
        }
        return id;
    }

    const GameRules& rules_;
    ExplicitGame game_;
    std::map<std::string, int> infoset_ids_;
};

// {
//   責務: [FNV-1a 64bit で文字列のハッシュを求める],
//   引数: [text: 対象の文字列]
//   戻り値: [ハッシュ値]
// }
std::uint64_t fnv1a(const std::string& text) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (unsigned char c : text) {
        hash ^= c;
        hash *= 1099511628211ULL;
    }
    return hash;
}

// {
//   責務: [evaluate_node: 戦略の組で部分木の期待利得を再帰的に求める],
//   引数: [game: 対象の game tree] [profile: 情報集合の行動確率] [node: 評価するノード]
//   戻り値: [Player 0 と Player 1 の期待利得（そのノードに到達した条件付き）]
// }
std::array<double, 2> evaluate_node(const ExplicitGame& game, const std::vector<std::vector<double>>& profile,
                                    int node) {
    const GameNode& n = game.nodes[static_cast<std::size_t>(node)];
    if (n.kind == GameNode::Kind::terminal) {
        return n.utility;
    }
    std::array<double, 2> value{0.0, 0.0};
    for (std::size_t a = 0; a < n.children.size(); ++a) {
        const double w =
            n.kind == GameNode::Kind::chance ? n.probabilities[a] : profile[static_cast<std::size_t>(n.infoset)][a];
        const auto child = evaluate_node(game, profile, n.children[a]);
        value[0] += w * child[0];
        value[1] += w * child[1];
    }
    return value;
}

} // namespace

// {
//   責務: [build_explicit_game: GameRules を根から展開して ExplicitGame を作る],
//   引数: [rules: 展開する規則] [error: 失敗理由の出力先。省略可]
//   戻り値: [展開できた game tree。失敗なら空]
// }
std::optional<ExplicitGame> build_explicit_game(const GameRules& rules, std::string* error) {
    TreeBuilder builder(rules);
    const int root = builder.build(rules.initial_state());
    if (root < 0) {
        if (error != nullptr) {
            *error = builder.error;
        }
        return std::nullopt;
    }
    return builder.take();
}

// {
//   責務: [game_fingerprint: game tree の構造を要約した文字列を返す],
//   引数: [game: 対象の game tree]
//   戻り値: [名前・版・ノード数・情報集合数・キーのハッシュを連結した文字列]
// }
std::string game_fingerprint(const ExplicitGame& game) {
    std::string keys;
    for (const InfosetInfo& info : game.infosets) {
        keys += info.key;
        keys += '\n';
        for (const std::string& a : info.actions) {
            keys += a;
            keys += ',';
        }
        keys += '\n';
    }
    char hash[32];
    std::snprintf(hash, sizeof(hash), "%016llx", static_cast<unsigned long long>(fnv1a(keys)));
    return game.name + "|" + game.adapter_version + "|nodes=" + std::to_string(game.nodes.size()) +
           "|infosets=" + std::to_string(game.infosets.size()) + "|hash=" + hash;
}

// {
//   責務: [make_kuhn_rules: Kuhn poker の規則を作る],
//   戻り値: [KuhnRules の所有ポインタ]
// }
std::unique_ptr<GameRules> make_kuhn_rules() {
    return std::make_unique<KuhnRules>();
}

// {
//   責務: [make_leduc_rules: Leduc poker の規則を作る],
//   戻り値: [LeducRules の所有ポインタ]
// }
std::unique_ptr<GameRules> make_leduc_rules() {
    return std::make_unique<LeducRules>();
}

// {
//   責務: [fixed_policy_profile: 固定方策の戦略組を作る],
//   引数: [game: 対象の game tree] [kind: uniform / first / last]
//   戻り値: [情報集合ごとの行動確率。未知の kind は空]
// }
std::vector<std::vector<double>> fixed_policy_profile(const ExplicitGame& game, const std::string& kind) {
    std::vector<std::vector<double>> profile;
    if (kind != "uniform" && kind != "first" && kind != "last") {
        return profile;
    }
    for (const InfosetInfo& info : game.infosets) {
        const std::size_t n = info.actions.size();
        std::vector<double> sigma(n, 0.0);
        if (kind == "uniform") {
            std::fill(sigma.begin(), sigma.end(), 1.0 / static_cast<double>(n));
        } else if (kind == "first") {
            sigma[0] = 1.0;
        } else {
            sigma[n - 1] = 1.0;
        }
        profile.push_back(sigma);
    }
    return profile;
}

// {
//   責務: [evaluate_profile: 戦略の組で game tree を評価し、期待利得を返す],
//   引数: [game: 対象の game tree] [profile: 情報集合ごとの行動確率]
//   戻り値: [Player 0 と Player 1 の期待利得]
// }
std::array<double, 2> evaluate_profile(const ExplicitGame& game, const std::vector<std::vector<double>>& profile) {
    return evaluate_node(game, profile, 0);
}

// {
//   責務: [best_response_value: 相手の戦略に対する最良応答の期待利得を求める。情報集合ごとに、同じ情報集合の全ノードの重み付き和が最大の行動を選ぶ],
//   引数: [game: 対象の game tree] [profile: 相手の戦略] [player: 最良応答を求めるプレイヤー]
//   戻り値: [最良応答の期待利得]
//   補足: [完全記憶（perfect recall）の木で正しい。決定はメモ化した再帰で、子の情報集合を先に決める]
// }
double best_response_value(const ExplicitGame& game, const std::vector<std::vector<double>>& profile, int player) {
    const auto& nodes = game.nodes;
    const int opponent = 1 - player;
    // 相手と偶然の到達確率。親の番号は子より小さいので前から順に求められる。
    std::vector<double> prefix(nodes.size(), 0.0);
    prefix[0] = 1.0;
    for (std::size_t n = 0; n < nodes.size(); ++n) {
        const GameNode& node = nodes[n];
        for (std::size_t a = 0; a < node.children.size(); ++a) {
            double w = 1.0;
            if (node.kind == GameNode::Kind::chance) {
                w = node.probabilities[a];
            } else if (node.kind == GameNode::Kind::decision && node.player == opponent) {
                w = profile[static_cast<std::size_t>(node.infoset)][a];
            }
            prefix[static_cast<std::size_t>(node.children[a])] = prefix[n] * w;
        }
    }

    std::vector<double> value(nodes.size(), 0.0);
    std::vector<char> done(nodes.size(), 0);
    std::vector<int> chosen(game.infosets.size(), -1);
    std::function<double(int)> best;
    // {
    //   責務: [decide: 最良応答プレイヤーの情報集合で行動を1つ決める],
    //   引数: [infoset: 情報集合番号]
    //   副作用: [chosen に行動を書く]
    // }
    std::function<void(int)> decide = [&](int infoset) {
        const InfosetInfo& info = game.infosets[static_cast<std::size_t>(infoset)];
        std::vector<double> score(info.actions.size(), 0.0);
        for (int h : info.nodes) {
            const auto& children = nodes[static_cast<std::size_t>(h)].children;
            for (std::size_t a = 0; a < children.size(); ++a) {
                score[a] += prefix[static_cast<std::size_t>(h)] * best(children[a]);
            }
        }
        chosen[static_cast<std::size_t>(infoset)] =
            static_cast<int>(std::max_element(score.begin(), score.end()) - score.begin());
    };
    // {
    //   責務: [best: ノードから先の、最良応答の下での自分の利得（到達確率は付けない）を返す],
    //   引数: [n: ノード番号]
    //   戻り値: [条件付きの期待利得]
    // }
    best = [&](int n) -> double {
        const std::size_t idx = static_cast<std::size_t>(n);
        if (done[idx] != 0) {
            return value[idx];
        }
        const GameNode& node = nodes[idx];
        double v = 0.0;
        if (node.kind == GameNode::Kind::terminal) {
            v = node.utility[static_cast<std::size_t>(player)];
        } else if (node.kind == GameNode::Kind::chance) {
            for (std::size_t a = 0; a < node.children.size(); ++a) {
                v += node.probabilities[a] * best(node.children[a]);
            }
        } else if (node.player == opponent) {
            const auto& sigma = profile[static_cast<std::size_t>(node.infoset)];
            for (std::size_t a = 0; a < node.children.size(); ++a) {
                v += sigma[a] * best(node.children[a]);
            }
        } else {
            if (chosen[static_cast<std::size_t>(node.infoset)] < 0) {
                decide(node.infoset);
            }
            v = best(node.children[static_cast<std::size_t>(chosen[static_cast<std::size_t>(node.infoset)])]);
        }
        done[idx] = 1;
        value[idx] = v;
        return v;
    };
    return best(0);
}

} // namespace kadoka::namida_golem
