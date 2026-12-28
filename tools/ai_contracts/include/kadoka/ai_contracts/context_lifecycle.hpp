#pragma once

// {
//   "責務": "1手（TurnContext）・1局（EpisodeState）・複数局（PersistentProfile）の3寿命を分けて管理する",
//   "補足": ["依存: kadoka_shogi_core、kadoka_shogi_specialty（EpisodeState）", "Issue #382"]
// }

#include "kadoka/position.hpp"
#include "kadoka/specialty/episode_state.hpp"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::ai_contracts {

// {
//   "責務": "TurnContext: 1手の間だけ有効な情報を持つ",
//   "フィールド": {"position": "手番の局面", "legal_moves": "合法手"}
// }
struct TurnContext {
    shogi::Position position{};
    std::vector<shogi::Move> legal_moves{};
};

// {"責務": "GameOutcome: 1局の結果を対象AIの視点で表す"}
enum class GameOutcome { Win, Draw, Loss, Unknown };

// {
//   "責務": "PersistentStore: 複数局にまたがる値の保存先の境界",
//   "補足": ["ファイルなどの永続化先は各 AI の Issue（#307 の OpponentModelStore など）が実装して接続する"]
// }
class PersistentStore {
  public:
    // {"責務": "~PersistentStore: 基底ポインタ経由で安全に破棄する"}
    virtual ~PersistentStore() = default;

    // {"責務": "load: 値を読む", "引数": {"key": "キー"}, "戻り値": "値（無ければ空）"}
    [[nodiscard]] virtual std::optional<std::string> load(std::string_view key) const = 0;

    // {"責務": "save: 値を書く", "引数": {"key": "キー", "value": "値"}}
    virtual void save(std::string_view key, std::string value) = 0;
};

// {"責務": "InMemoryPersistentStore: プロセス内だけで値を保持する保存先", "フィールド": {"values_": "キーと値"}}
class InMemoryPersistentStore final : public PersistentStore {
  public:
    // {"責務": "load: 値を読む", "引数": {"key": "キー"}, "戻り値": "値（無ければ空）"}
    [[nodiscard]] std::optional<std::string> load(std::string_view key) const override;

    // {"責務": "save: 値を上書きする", "引数": {"key": "キー", "value": "値"}}
    void save(std::string_view key, std::string value) override;

  private:
    std::map<std::string, std::string, std::less<>> values_;
};

// {
//   "責務": "PersistentProfile: 複数局にまたがる状態の境界",
//   "補足": ["一局内の状態は EpisodeState に置き、ここへ混ぜない"]
// }
class PersistentProfile {
  public:
    // {"責務": "~PersistentProfile: 基底ポインタ経由で安全に破棄する"}
    virtual ~PersistentProfile() = default;

    // {"責務": "load: 保存先から状態を読む", "引数": {"store": "保存先"}}
    virtual void load(const PersistentStore& store) = 0;

    // {"責務": "on_game_end: 1局の結果を反映する", "引数": {"outcome": "結果"}}
    virtual void on_game_end(GameOutcome outcome) = 0;

    // {"責務": "save: 状態を保存先へ書く", "引数": {"store": "保存先"}}
    virtual void save(PersistentStore& store) const = 0;
};

// {
//   "責務": "ContextLifecycle: 3寿命の呼び出し順を守らせる",
//   "処理": ["begin_game で Episode を初期化し Profile を読む", "begin_turn で TurnContext を作る", "commit で採用手だけを Episode へ反映する", "end_game で Profile を更新して保存する"],
//   "フィールド": {"episode_": "一局の状態（借用）", "profile_": "複数局の状態（借用、無ければ null）", "store_": "保存先（借用、profile_ がある時は必須）", "current_": "現在の局面（対局外は空）"}
// }
class ContextLifecycle {
  public:
    // {
    //   "責務": "ContextLifecycle: 状態を借用して作る",
    //   "引数": {"episode": "一局の状態", "profile": "複数局の状態（任意）", "store": "保存先（任意）"},
    //   "エラー": {"std::invalid_argument": "profile と store の片方だけが null"}
    // }
    explicit ContextLifecycle(specialty::EpisodeState& episode, PersistentProfile* profile = nullptr,
                              PersistentStore* store = nullptr);

    // {"責務": "begin_game: 対局を開始する", "引数": {"start": "開始局面"}, "エラー": {"std::logic_error": "対局中"}}
    void begin_game(const shogi::Position& start);

    // {"責務": "begin_turn: 現在局面の TurnContext を作る（状態は変えない）", "戻り値": "TurnContext", "エラー": {"std::logic_error": "対局外"}}
    [[nodiscard]] TurnContext begin_turn() const;

    // {
    //   "責務": "commit: 採用された手（自分と相手の両方）を反映する",
    //   "引数": {"move": "現在局面の合法手"},
    //   "エラー": {"std::logic_error": "対局外", "std::invalid_argument": "合法手でない"}
    // }
    void commit(const shogi::Move& move);

    // {"責務": "end_game: 対局を終えて Profile を更新・保存する", "引数": {"outcome": "結果"}, "エラー": {"std::logic_error": "対局外"}}
    void end_game(GameOutcome outcome);

  private:
    specialty::EpisodeState& episode_;
    PersistentProfile* profile_;
    PersistentStore* store_;
    std::optional<shogi::Position> current_{};
};

} // namespace kadoka::ai_contracts
