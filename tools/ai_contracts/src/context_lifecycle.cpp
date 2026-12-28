#include "kadoka/ai_contracts/context_lifecycle.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <stdexcept>
#include <utility>

namespace kadoka::ai_contracts {

// {"責務": "load: 値を読む", "引数": {"key": "キー"}, "戻り値": "値（無ければ空）"}
std::optional<std::string> InMemoryPersistentStore::load(std::string_view key) const {
    const auto found = values_.find(key);
    if (found == values_.end())
        return std::nullopt;
    return found->second;
}

// {"責務": "save: 値を上書きする", "引数": {"key": "キー", "value": "値"}}
void InMemoryPersistentStore::save(std::string_view key, std::string value) {
    values_.insert_or_assign(std::string{key}, std::move(value));
}

// {"責務": "ContextLifecycle: 組の整合を検査して保持する", "引数": {"episode": "一局の状態", "profile": "複数局の状態", "store": "保存先"}}
ContextLifecycle::ContextLifecycle(specialty::EpisodeState& episode, PersistentProfile* profile, PersistentStore* store)
    : episode_(episode), profile_(profile), store_(store) {
    if ((profile_ == nullptr) != (store_ == nullptr))
        throw std::invalid_argument("profile and store must be given together");
}

// {"責務": "begin_game: Profile を読み Episode を初期化する", "引数": {"start": "開始局面"}}
void ContextLifecycle::begin_game(const shogi::Position& start) {
    if (current_)
        throw std::logic_error("game already in progress");
    if (profile_ != nullptr)
        profile_->load(*store_);
    episode_.on_game_start(start);
    current_ = start;
}

// {"責務": "begin_turn: 現在局面と合法手を返す", "戻り値": "TurnContext"}
TurnContext ContextLifecycle::begin_turn() const {
    if (!current_)
        throw std::logic_error("no game in progress");
    return TurnContext{*current_, shogi::generate_legal_moves(*current_)};
}

// {"責務": "commit: 合法手を検査して Episode へ反映し局面を進める", "引数": {"move": "採用手"}}
void ContextLifecycle::commit(const shogi::Move& move) {
    if (!current_)
        throw std::logic_error("no game in progress");
    if (!shogi::move_from_usi(*current_, shogi::move_to_usi(move)))
        throw std::invalid_argument("move is not legal");
    const shogi::Position after = current_->after_move(move);
    episode_.on_transition(*current_, move, after);
    current_ = after;
}

// {"責務": "end_game: Profile を更新・保存して対局を閉じる", "引数": {"outcome": "結果"}}
void ContextLifecycle::end_game(GameOutcome outcome) {
    if (!current_)
        throw std::logic_error("no game in progress");
    if (profile_ != nullptr) {
        profile_->on_game_end(outcome);
        profile_->save(*store_);
    }
    current_.reset();
}

} // namespace kadoka::ai_contracts
