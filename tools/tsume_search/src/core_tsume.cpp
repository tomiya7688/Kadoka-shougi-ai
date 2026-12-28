#include "kadoka/tsume/core_tsume.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::tsume {
namespace {

using kadoka::shogi::Move;
using kadoka::shogi::Position;

/*
{
  "責務": { "position_key": "反復判定用の識別文字列（盤・手番・持駒。手数を除く SFEN）を作る" },
  "引数": { "position": "局面" },
  "戻り値": { "key": "識別文字列" }
}
*/
std::string position_key(const Position& position) {
    std::string sfen = position.to_sfen();
    sfen.erase(sfen.rfind(' '));
    return sfen;
}

/*
{
  "責務": { "gives_check": "指した後の局面で相手の玉が王手されているかを調べる" },
  "引数": { "next": "指した後の局面" },
  "戻り値": { "check": "王手なら true" }
}
*/
bool gives_check(const Position& next) {
    return kadoka::shogi::is_in_check(next, next.side_to_move());
}

/*
{
  "責務": { "earlier_history_keys": "対局履歴のうち根より前の局面の識別文字列を作る" },
  "引数": { "history": "末尾が根の対局履歴" },
  "戻り値": { "keys": "識別文字列の列" },
  "エラー": { "std::invalid_argument": "履歴が空" }
}
*/
std::vector<std::string> earlier_history_keys(const std::vector<Position>& history) {
    if (history.empty()) {
        throw std::invalid_argument("対局履歴が空です");
    }
    std::vector<std::string> keys;
    keys.reserve(history.size() - 1);
    for (std::size_t i = 0; i + 1 < history.size(); ++i) {
        keys.push_back(position_key(history[i]));
    }
    return keys;
}

/*
{
  "責務": { "verify_line": "指し手の証明木の1節点を Core の規則だけで再帰的に検証する" },
  "処理": [
    "探索の経路へ戻る局面と、対局履歴を含めて4回目となる局面を拒否する",
    "攻め側は子が1つの合法な王手であることを確かめる",
    "受け側は子が全合法応手と1対1で対応し、応手がなければ王手されていることを確かめる"
  ],
  "引数": {
    "position": "この節点の局面",
    "proof": "この節点の証明",
    "attacker_turn": "攻め側の手番なら true",
    "earlier": "根より前の対局局面の識別文字列",
    "line": "根から親までの局面の識別文字列（検証中に更新する）",
    "error_text": "不正の理由を書く先（nullptr 可）"
  },
  "戻り値": { "plies": "この節点以下の最長の手数。不正なら nullopt" }
}
*/
std::optional<std::size_t> verify_line(const Position& position, const CoreProof& proof, bool attacker_turn,
                                       const std::vector<std::string>& earlier, std::vector<std::string>& line,
                                       std::string* error_text) {
    auto fail = [error_text](const char* reason) -> std::optional<std::size_t> {
        if (error_text != nullptr) {
            *error_text = reason;
        }
        return std::nullopt;
    };
    const std::string key = position_key(position);
    if (std::find(line.begin(), line.end(), key) != line.end()) {
        return fail("証明の線が同じ局面へ戻っています");
    }
    if (std::count(earlier.begin(), earlier.end(), key) >= 3) {
        return fail("千日手の局面は証明に使えません");
    }

    std::set<std::string> legal;
    for (const Move& move : kadoka::shogi::generate_legal_moves(position)) {
        legal.insert(kadoka::shogi::move_to_usi(move));
    }
    if (attacker_turn) {
        if (proof.children.size() != 1) {
            return fail("攻め側の節点は採用した手を1つだけ持つ必要があります");
        }
    } else {
        if (legal.empty() && !gives_check(position)) {
            return fail("応手がないのに王手されていません");
        }
        if (proof.children.size() != legal.size()) {
            return fail("受け側の全合法応手が証明木に揃っていません");
        }
    }

    line.push_back(key);
    std::set<std::string> seen;
    std::size_t plies = 0;
    for (const CoreProof& child : proof.children) {
        const std::string usi = kadoka::shogi::move_to_usi(child.move);
        if (legal.count(usi) == 0 || !seen.insert(usi).second) {
            return fail("証明の手が合法でないか、重複しています");
        }
        const Position next = position.after_move(child.move);
        if (attacker_turn && !gives_check(next)) {
            return fail("攻め側の手が王手ではありません");
        }
        const auto sub = verify_line(next, child, !attacker_turn, earlier, line, error_text);
        if (!sub) {
            return std::nullopt;
        }
        plies = std::max(plies, *sub + 1);
    }
    line.pop_back();
    return plies;
}

} // namespace

CoreGraphSource::CoreGraphSource(std::vector<Position> history) : earlier_keys_(earlier_history_keys(history)) {
    const Position& root = history.back();
    if (kadoka::shogi::is_in_check(root, kadoka::shogi::opposite(root.side_to_move()))) {
        throw std::invalid_argument("受け側の玉が王手されたまま攻め側の手番になっています");
    }
    Record record;
    record.node.side = Side::kAttacker;
    record.position = std::make_unique<Position>(root);
    record.key = position_key(root);
    records_.push_back(std::move(record));
}

const Node& CoreGraphSource::node(std::size_t index) {
    Record& record = records_.at(index);
    /* 根は作成時に局面を持つが辺は未作成なので、key と辺の有無ではなく作成済みの印を見る。 */
    if (!record.materialized) {
        materialize(index);
    }
    return record.node;
}

void CoreGraphSource::materialize(std::size_t index) {
    /* deque の末尾追加は要素への参照を無効にしない。 */
    Record& record = records_[index];
    if (index != 0) {
        record.position = std::make_unique<Position>(records_[record.parent].position->after_move(record.move));
        record.key = position_key(*record.position);
    }
    record.materialized = true;
    record.node.cut = find_cut(index);
    if (record.node.cut != Cut::kNone) {
        return;
    }

    const bool attacker = record.node.side == Side::kAttacker;
    for (const Move& move : kadoka::shogi::generate_legal_moves(*record.position)) {
        const bool check = gives_check(record.position->after_move(move));
        if (attacker && !check) {
            continue;
        }
        Record child;
        child.node.side = attacker ? Side::kDefender : Side::kAttacker;
        child.parent = index;
        child.move = move;
        record.node.edges.push_back(Edge{records_.size(), true, check});
        records_.push_back(std::move(child));
    }
}

Cut CoreGraphSource::find_cut(std::size_t index) const {
    const std::string& key = records_[index].key;
    std::size_t on_path = 0;
    for (std::size_t i = index; i != 0;) {
        i = records_[i].parent;
        if (records_[i].key == key) {
            ++on_path;
        }
    }
    const auto earlier = static_cast<std::size_t>(std::count(earlier_keys_.begin(), earlier_keys_.end(), key));
    if (on_path + earlier >= 3) {
        return Cut::kRuleEnd;
    }
    return on_path > 0 ? Cut::kRepetition : Cut::kNone;
}

CoreProof CoreGraphSource::core_proof(const ProofNode& proof) const {
    CoreProof result;
    result.move = records_.at(proof.node).move;
    result.children.reserve(proof.children.size());
    for (const ProofNode& child : proof.children) {
        result.children.push_back(core_proof(child));
    }
    return result;
}

std::optional<std::size_t> verify_core_proof(const std::vector<Position>& history, const CoreProof& proof,
                                             std::string* error_text) {
    const std::vector<std::string> earlier = earlier_history_keys(history);
    std::vector<std::string> line;
    return verify_line(history.back(), proof, true, earlier, line, error_text);
}

} // namespace kadoka::tsume
