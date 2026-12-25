#include "kadoka/human_policy/human_game.hpp"

#include <stdexcept>
#include <unordered_set>

namespace kadoka::human_policy {

/* {
  "責務": { "is_human_vs_human": "1局の棋譜が人間同士の対局として Human Policy の教師に使えるかを判定する" },
  "処理": [
    "由来が human_vs_human であることを確かめる",
    "取得元で人間同士と確認できている（human_verified）ことを確かめる",
    "指し手が1手以上あることを確かめる"
  ],
  "引数": { "game": "判定する棋譜" },
  "戻り値": { "usable": "教師に使えるならtrue" },
  "副作用": [ "なし" ],
  "エラー": { "なし": "不完全な棋譜は例外にせず false とする" }
} */
bool is_human_vs_human(const HumanGame& game) {
    return game.origin == GameOrigin::human_vs_human && game.human_verified && !game.moves.empty();
}

/* {
  "責務": { "classify_training_use": "1局の棋譜の学習上の用途を決め、教師と自己評価の境界を保つ" },
  "処理": [
    "is_human_vs_human が真なら policy_teacher を返す",
    "由来が self_play で指し手が1手以上あるなら self_evaluation_only を返す",
    "それ以外は excluded を返す"
  ],
  "引数": { "game": "分類する棋譜" },
  "戻り値": { "use": "TrainingUse の値" },
  "副作用": [ "なし" ],
  "エラー": { "なし": "不完全な棋譜は例外にせず excluded とする" }
} */
TrainingUse classify_training_use(const HumanGame& game) {
    if (is_human_vs_human(game))
        return TrainingUse::policy_teacher;
    if (game.origin == GameOrigin::self_play && !game.moves.empty())
        return TrainingUse::self_evaluation_only;
    return TrainingUse::excluded;
}

/* {
  "責務": { "find_human_move_index": "人間が指した手の文字列が合法手の列の何番目かを返す。合法手の列挙自体は Core 側の責務" },
  "処理": [
    "合法手の列に重複が無いことを確かめる",
    "人間の手と一致する合法手の添字を探す",
    "一致が無い、または人間の手が空なら nullopt を返す"
  ],
  "引数": {
    "legal_moves": "Core が列挙した合法手の文字列の列",
    "human_move": "人間が実際に指した手の文字列"
  },
  "戻り値": { "index": "一致した合法手の添字。見つからない場合は nullopt" },
  "副作用": [ "なし" ],
  "エラー": { "invalid_argument": "legal_moves に重複がある場合" }
} */
std::optional<std::size_t> find_human_move_index(const std::vector<std::string>& legal_moves,
                                                 const std::string& human_move) {
    std::unordered_set<std::string> seen;
    seen.reserve(legal_moves.size());
    for (const auto& move : legal_moves) {
        if (!seen.insert(move).second)
            throw std::invalid_argument("legal move list contains a duplicate entry");
    }
    if (human_move.empty())
        return std::nullopt;
    for (std::size_t index = 0; index < legal_moves.size(); ++index) {
        if (legal_moves[index] == human_move)
            return index;
    }
    return std::nullopt;
}

} // namespace kadoka::human_policy
