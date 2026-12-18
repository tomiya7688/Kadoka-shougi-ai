#include "kadoka/namida_golem/extra_games.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::namida_golem {
namespace {

// {
//   責務: [KuhnNRules: 階級を n 枚に増やした Kuhn poker を GameRules として実装する],
//   フィールド: [ranks_: 札の階級数],
//   補足: [状態は「札2文字|履歴」。札は階級の数字。履歴は p=check、b=bet、c=call、f=fold。規則は Kuhn poker と同じ]
// }
class KuhnNRules final : public GameRules {
  public:
    // {
    //   責務: [コンストラクタ: 階級数を保持する],
    //   引数: [ranks: 札の階級数]
    // }
    explicit KuhnNRules(int ranks) : ranks_(ranks) {}

    std::string name() const override {
        return "kuhn_poker_" + std::to_string(ranks_);
    }

    std::string adapter_version() const override {
        return "kuhn-n-1";
    }

    std::string initial_state() const override {
        return "";
    }

    bool is_chance(const std::string& state) const override {
        return state.empty();
    }

    std::vector<std::pair<std::string, double>> chance_outcomes(const std::string& /*state*/) const override {
        std::vector<std::pair<std::string, double>> outcomes;
        const double p = 1.0 / static_cast<double>(ranks_ * (ranks_ - 1));
        for (int a = 0; a < ranks_; ++a) {
            for (int b = 0; b < ranks_; ++b) {
                if (a != b) {
                    outcomes.push_back({std::string{static_cast<char>('0' + a), static_cast<char>('0' + b), '|'}, p});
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
        std::array<double, 2> chips{1.0, 1.0};
        const std::string h = history(state);
        int folder = -1;
        for (std::size_t i = 0; i < h.size() && folder < 0; ++i) {
            const int p = static_cast<int>(i % 2);
            if (h[i] == 'b') {
                chips[static_cast<std::size_t>(p)] = std::max(chips[0], chips[1]) + 1.0;
            } else if (h[i] == 'c') {
                chips[static_cast<std::size_t>(p)] = std::max(chips[0], chips[1]);
            } else if (h[i] == 'f') {
                folder = p;
            }
        }
        const int winner = folder >= 0 ? 1 - folder : (state[0] > state[1] ? 0 : 1);
        const int loser = 1 - winner;
        std::array<double, 2> u{0.0, 0.0};
        u[static_cast<std::size_t>(winner)] = chips[static_cast<std::size_t>(loser)];
        u[static_cast<std::size_t>(loser)] = -chips[static_cast<std::size_t>(loser)];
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
        return std::to_string(p) + ":" + std::string(1, state[static_cast<std::size_t>(p)]) + ":" + history(state);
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

    int ranks_;
};

// {
//   責務: [GoofspielRules: Goofspiel を GameRules として実装する],
//   フィールド: [cards_: 札の枚数],
//   補足: [状態は「完了したラウンドの入札2文字の列＋未公開の P0 の入札0〜1文字」。札は 0 から cards-1 の数字で大きいほど強い。ラウンド r の賞札は cards - r]
// }
class GoofspielRules final : public GameRules {
  public:
    // {
    //   責務: [コンストラクタ: 札の枚数を保持する],
    //   引数: [cards: 札の枚数]
    // }
    explicit GoofspielRules(int cards) : cards_(cards) {}

    std::string name() const override {
        return "goofspiel_" + std::to_string(cards_);
    }

    std::string adapter_version() const override {
        return "goofspiel-1";
    }

    std::string initial_state() const override {
        return "";
    }

    bool is_chance(const std::string& /*state*/) const override {
        return false;
    }

    std::vector<std::pair<std::string, double>> chance_outcomes(const std::string& /*state*/) const override {
        return {};
    }

    bool is_terminal(const std::string& state) const override {
        return static_cast<int>(state.size()) == 2 * cards_;
    }

    std::array<double, 2> utility(const std::string& state) const override {
        double diff = 0.0;
        double total = 0.0;
        for (int r = 0; r < cards_; ++r) {
            const double prize = static_cast<double>(cards_ - r);
            total += prize;
            const char a = state[static_cast<std::size_t>(2 * r)];
            const char b = state[static_cast<std::size_t>(2 * r + 1)];
            if (a > b) {
                diff += prize;
            } else if (b > a) {
                diff -= prize;
            }
        }
        return {diff / total, -diff / total};
    }

    int acting_player(const std::string& state) const override {
        return static_cast<int>(state.size() % 2);
    }

    std::vector<std::string> actions(const std::string& state) const override {
        const int p = acting_player(state);
        std::vector<std::string> out;
        for (int c = 0; c < cards_; ++c) {
            const char ch = static_cast<char>('0' + c);
            bool used = false;
            for (std::size_t i = static_cast<std::size_t>(p); i < state.size(); i += 2) {
                if (state[i] == ch) {
                    used = true;
                }
            }
            if (!used) {
                out.push_back(std::string(1, ch));
            }
        }
        return out;
    }

    std::string next_state(const std::string& state, const std::string& action) const override {
        return state + action;
    }

    std::string info_key(const std::string& state) const override {
        const int p = acting_player(state);
        // P1 には P0 の未公開の入札を見せない。完了したラウンドだけを使う。
        const std::string completed = state.substr(0, state.size() - state.size() % 2);
        return std::to_string(p) + ":" + completed;
    }

  private:
    int cards_;
};

// {
//   責務: [LiarsDiceRules: 各1個のサイコロの Liar's dice を GameRules として実装する],
//   フィールド: [faces_: 目の数],
//   補足: [状態は「サイコロ2文字|入札列」。入札は個数 1〜2 と目の組を昇順に並べた番号を文字 'a' からで表し、c は challenge。P0 が先に入札する]
// }
class LiarsDiceRules final : public GameRules {
  public:
    // {
    //   責務: [コンストラクタ: 目の数を保持する],
    //   引数: [faces: 目の数]
    // }
    explicit LiarsDiceRules(int faces) : faces_(faces) {}

    std::string name() const override {
        return "liars_dice_" + std::to_string(faces_);
    }

    std::string adapter_version() const override {
        return "liars-dice-1";
    }

    std::string initial_state() const override {
        return "";
    }

    bool is_chance(const std::string& state) const override {
        return state.empty();
    }

    std::vector<std::pair<std::string, double>> chance_outcomes(const std::string& /*state*/) const override {
        std::vector<std::pair<std::string, double>> outcomes;
        const double p = 1.0 / static_cast<double>(faces_ * faces_);
        for (int a = 0; a < faces_; ++a) {
            for (int b = 0; b < faces_; ++b) {
                outcomes.push_back({std::string{static_cast<char>('0' + a), static_cast<char>('0' + b), '|'}, p});
            }
        }
        return outcomes;
    }

    bool is_terminal(const std::string& state) const override {
        return !state.empty() && state.back() == 'c';
    }

    std::array<double, 2> utility(const std::string& state) const override {
        const std::string bids = history(state);
        const int last = bids[bids.size() - 2] - 'a';
        const int bidder = static_cast<int>((bids.size() - 2) % 2);
        const int quantity = last / faces_ + 1;
        const char face = static_cast<char>('0' + last % faces_);
        const int count = (state[0] == face ? 1 : 0) + (state[1] == face ? 1 : 0);
        const int winner = count >= quantity ? bidder : 1 - bidder;
        std::array<double, 2> u{-1.0, -1.0};
        u[static_cast<std::size_t>(winner)] = 1.0;
        return u;
    }

    int acting_player(const std::string& state) const override {
        return static_cast<int>(history(state).size() % 2);
    }

    std::vector<std::string> actions(const std::string& state) const override {
        const std::string bids = history(state);
        std::vector<std::string> out;
        const int first = bids.empty() ? 0 : bids.back() - 'a' + 1;
        for (int b = first; b < 2 * faces_; ++b) {
            out.push_back(std::string(1, static_cast<char>('a' + b)));
        }
        if (!bids.empty()) {
            out.push_back("c");
        }
        return out;
    }

    std::string next_state(const std::string& state, const std::string& action) const override {
        return state + action;
    }

    std::string info_key(const std::string& state) const override {
        const int p = acting_player(state);
        return std::to_string(p) + ":" + std::string(1, state[static_cast<std::size_t>(p)]) + ":" + history(state);
    }

  private:
    // {
    //   責務: [history: 状態の入札列を返す],
    //   引数: [state: 状態文字列]
    //   戻り値: [入札列（サイコロがまだ無い状態は空）]
    // }
    static std::string history(const std::string& state) {
        return state.size() > 3 ? state.substr(3) : std::string();
    }

    int faces_;
};

} // namespace

// {
//   責務: [make_kuhn_n_rules: 階級数 n の Kuhn poker の規則を作る],
//   引数: [ranks: 札の階級数]
//   戻り値: [規則。範囲外は nullptr]
// }
std::unique_ptr<GameRules> make_kuhn_n_rules(int ranks) {
    if (ranks < 3 || ranks > 9) {
        return nullptr;
    }
    return std::make_unique<KuhnNRules>(ranks);
}

// {
//   責務: [make_goofspiel_rules: Goofspiel の規則を作る],
//   引数: [cards: 札の枚数]
//   戻り値: [規則。範囲外は nullptr]
// }
std::unique_ptr<GameRules> make_goofspiel_rules(int cards) {
    if (cards < 2 || cards > 6) {
        return nullptr;
    }
    return std::make_unique<GoofspielRules>(cards);
}

// {
//   責務: [make_liars_dice_rules: Liar's dice の規則を作る],
//   引数: [faces: サイコロの目の数]
//   戻り値: [規則。範囲外は nullptr]
// }
std::unique_ptr<GameRules> make_liars_dice_rules(int faces) {
    if (faces < 2 || faces > 6) {
        return nullptr;
    }
    return std::make_unique<LiarsDiceRules>(faces);
}

} // namespace kadoka::namida_golem
