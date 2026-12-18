#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::namida_golem {

// {
//   責務: [GameRules: ゲームの規則をGame Adapterとして与える。状態は文字列で表す],
//   処理: [初期状態、chance の遷移、終局判定、利得、手番、合法手、情報集合キー、次状態を返す],
//   補足: [情報集合キーは同じ手番から見て区別できない状態に同じ値を返す。完全情報では自分の札などを含めない]
// }
class GameRules {
  public:
    virtual ~GameRules() = default;

    // {
    //   責務: [name: ゲーム名を返す],
    //   戻り値: [ゲーム名（artifact と checkpoint の照合に使う）]
    // }
    virtual std::string name() const = 0;

    // {
    //   責務: [adapter_version: Adapter の版を返す],
    //   戻り値: [版の文字列。規則を変えたら変える]
    // }
    virtual std::string adapter_version() const = 0;

    // {
    //   責務: [initial_state: 初期状態（chance 状態）を返す],
    //   戻り値: [状態文字列]
    // }
    virtual std::string initial_state() const = 0;

    // {
    //   責務: [is_chance: 状態が chance（配札・公開札）かを判定する],
    //   引数: [state: 状態文字列]
    //   戻り値: [chance なら true]
    // }
    virtual bool is_chance(const std::string& state) const = 0;

    // {
    //   責務: [chance_outcomes: chance 状態の結果と確率を列挙する],
    //   引数: [state: chance 状態]
    //   戻り値: [(次の状態, 確率) の一覧。確率の和は1]
    // }
    virtual std::vector<std::pair<std::string, double>> chance_outcomes(const std::string& state) const = 0;

    // {
    //   責務: [is_terminal: 状態が終局かを判定する],
    //   引数: [state: 状態文字列]
    //   戻り値: [終局なら true]
    // }
    virtual bool is_terminal(const std::string& state) const = 0;

    // {
    //   責務: [utility: 終局の各プレイヤーの利得を返す],
    //   引数: [state: 終局状態]
    //   戻り値: [Player 0 と Player 1 の利得]
    // }
    virtual std::array<double, 2> utility(const std::string& state) const = 0;

    // {
    //   責務: [acting_player: 決定状態の手番を返す],
    //   引数: [state: 決定状態]
    //   戻り値: [0 または 1]
    // }
    virtual int acting_player(const std::string& state) const = 0;

    // {
    //   責務: [actions: 決定状態の合法手の行動ラベルを、戦略ベクトルの並び順に返す],
    //   引数: [state: 決定状態]
    //   戻り値: [行動ラベルの一覧（1件以上）]
    // }
    virtual std::vector<std::string> actions(const std::string& state) const = 0;

    // {
    //   責務: [next_state: 決定状態で行動ラベルを選んだ後の状態を返す],
    //   引数: [state: 決定状態] [action: 行動ラベル]
    //   戻り値: [次の状態文字列]
    // }
    virtual std::string next_state(const std::string& state, const std::string& action) const = 0;

    // {
    //   責務: [info_key: 決定状態の情報集合キーを返す],
    //   引数: [state: 決定状態]
    //   戻り値: [情報集合キー。同じ情報集合の状態は同じキーになる]
    // }
    virtual std::string info_key(const std::string& state) const = 0;
};

// {
//   責務: [GameNode: 展開済みの game tree の1ノードを表す],
//   フィールド: [
//     kind: 終局・chance・決定のいずれか,
//     player: 決定ノードの手番（それ以外は -1）,
//     infoset: 決定ノードの情報集合番号（それ以外は -1）,
//     children: 行動または chance 結果の子ノード番号（行動は情報集合の actions と同じ並び）,
//     probabilities: chance ノードの結果の確率（それ以外は空）,
//     utility: 終局ノードの Player 0 と Player 1 の利得（それ以外は 0）
//   ]
// }
struct GameNode {
    enum class Kind : std::uint8_t { terminal, chance, decision };
    Kind kind = Kind::terminal;
    int player = -1;
    int infoset = -1;
    std::vector<int> children;
    std::vector<double> probabilities;
    std::array<double, 2> utility{0.0, 0.0};
};

// {
//   責務: [InfosetInfo: 同じ情報集合に属する決定ノードの一覧を表す],
//   フィールド: [
//     key: 情報集合キー,
//     player: 手番,
//     actions: 行動ラベル（戦略ベクトルの並び順）,
//     nodes: この情報集合に属するノード番号の一覧
//   ]
// }
struct InfosetInfo {
    std::string key;
    int player = -1;
    std::vector<std::string> actions;
    std::vector<int> nodes;
};

// {
//   責務: [ExplicitGame: GameRules を展開した game tree を保持し、CFR と最良応答の計算に使う],
//   フィールド: [
//     name: ゲーム名,
//     adapter_version: Adapter の版,
//     nodes: ノード一覧（根は 0 番）,
//     infosets: 情報集合一覧
//   ],
//   補足: [完全に展開するため、大きなゲームには向かない。Leduc poker の規模までを想定する]
// }
struct ExplicitGame {
    std::string name;
    std::string adapter_version;
    std::vector<GameNode> nodes;
    std::vector<InfosetInfo> infosets;
};

// {
//   責務: [build_explicit_game: GameRules を根から展開して ExplicitGame を作る],
//   引数: [rules: 展開する規則] [error: 失敗理由の出力先。省略可]
//   戻り値: [展開できた game tree。同じ情報集合キーで行動ラベルが食い違う、または合法手が空なら空]
//   副作用: [error が与えられ失敗した時は理由を書く]
// }
std::optional<ExplicitGame> build_explicit_game(const GameRules& rules, std::string* error);

// {
//   責務: [game_fingerprint: game tree の構造を要約した文字列を返す。checkpoint の照合に使う],
//   引数: [game: 対象の game tree]
//   戻り値: [ゲーム名・版・ノード数・情報集合数・情報集合キーの FNV-1a ハッシュを含む文字列]
// }
std::string game_fingerprint(const ExplicitGame& game);

// {
//   責務: [make_kuhn_rules: Kuhn poker の規則（3枚・2人・1ベット）を作る],
//   戻り値: [Kuhn poker の GameRules。状態は「札2文字|履歴」。札は J=0・Q=1・K=2 の数字で情報集合キーに出す]
// }
std::unique_ptr<GameRules> make_kuhn_rules();

// {
//   責務: [make_leduc_rules: Leduc poker の規則（6枚・2人・2ラウンド・ラウンドごと最大2回のベット）を作る],
//   戻り値: [Leduc poker の GameRules。状態は「札2文字|公開札|履歴」。札は J・Q・K の2枚ずつ]
//   補足: [ベット額は第1ラウンド2、第2ラウンド4。第1ラウンドは Player 0、第2ラウンドは Player 1 から行動する。ante は1。配札は札の階級の組で扱う（スートは利得に影響しない）]
// }
std::unique_ptr<GameRules> make_leduc_rules();

// {
//   責務: [fixed_policy_profile: 固定の方策（一様・常に先頭・常に末尾）を、全情報集合の戦略として返す。held-out 相手に使う],
//   引数: [game: 対象の game tree] [kind: 方策の種類（uniform / first / last）]
//   戻り値: [情報集合番号ごとの行動確率。使わない手番の要素も含む]
// }
std::vector<std::vector<double>> fixed_policy_profile(const ExplicitGame& game, const std::string& kind);

// {
//   責務: [evaluate_profile: 全情報集合の戦略で game tree を評価し、各プレイヤーの期待利得を返す],
//   引数: [game: 対象の game tree] [profile: 情報集合番号ごとの行動確率]
//   戻り値: [Player 0 と Player 1 の期待利得]
// }
std::array<double, 2> evaluate_profile(const ExplicitGame& game, const std::vector<std::vector<double>>& profile);

// {
//   責務: [best_response_value: 相手の戦略に対する指定プレイヤーの最良応答の期待利得を、情報集合ごとの貪欲法（完全記憶の木で正しい）で求める],
//   引数: [game: 対象の game tree] [profile: 相手の戦略（自分の情報集合の要素は無視する）] [player: 最良応答を求めるプレイヤー]
//   戻り値: [最良応答の期待利得]
// }
double best_response_value(const ExplicitGame& game, const std::vector<std::vector<double>>& profile, int player);

} // namespace kadoka::namida_golem
