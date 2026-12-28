#pragma once

/*
{
  "責務": "必至と詰めろの有限深さ全幅探索を、Core に依存しない純粋な型と関数として提供する",
  "依存": ["標準ライブラリのみ。合法手・局面遷移・想定手番は呼び出し側が TacticalPort の関数として渡す（Core への接続は core_adapter.hpp）"],
  "補足": ["証明の結果（proven / not_proven / unknown）だけを返す。手順序などのヒューリスティックは含めない（証明と分離する）"]
}
*/

#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <vector>

namespace kadoka::tsumero {

/*
{
  "責務": "必至・詰めろの判定結果を表す",
  "値": {
    "kProven": "攻方が深さ内で詰ませる（必至または詰めろが証明された）",
    "kNotProven": "深さ内では証明できない（全幅で確認済み。反例の受けがある）",
    "kUnknown": "ノード上限に達したため判定できない（証明にも反証にもならない）",
    "kNotApplicable": "想定手番を使えない局面（王手中など）のため判定の対象外"
  }
}
*/
enum class ProofVerdict {
    kProven,       /* 攻方が深さ内で詰ませる */
    kNotProven,    /* 深さ内では証明できない（全幅で確認済み） */
    kUnknown,      /* ノード上限に達した */
    kNotApplicable /* 想定手番を使えない局面 */
};

/*
{
  "責務": "判定結果の識別名を返す",
  "引数": { "verdict": "判定結果" },
  "戻り値": "proven / not_proven / unknown / not_applicable のいずれか"
}
*/
const char* to_string(ProofVerdict verdict);

/* 既定のノード上限（仮の値 #192。実測後に決める） */
inline constexpr std::int64_t kDefaultNodeLimit = 200000; /* 仮の値 #192 */

/*
{
  "責務": "探索が使う局面の操作を、呼び出し側（Core 等）から受け取る口",
  "フィールド": {
    "legal_moves": "局面の手番側の合法手の一覧。空なら手番側は負け（詰み）とみなす",
    "apply": "局面に合法手を指した後の局面",
    "can_pass": "手番を想定的に渡せるか（王手中は false）",
    "pass_turn": "手番を想定的に渡した局面（想定手番。合法遷移ではない）",
    "can_declare_win": "手番側が着手せず勝ちを宣言できるか（入玉宣言など）。任意で、未設定なら宣言は無いとみなす"
  },
  "補足": ["王手の判定・合法手の生成は Core 側の責務。この口は Core 非依存のまま保つ"]
}
*/
template <typename State, typename Move> struct TacticalPort {
    std::function<std::vector<Move>(const State&)> legal_moves;
    std::function<State(const State&, const Move&)> apply;
    std::function<bool(const State&)> can_pass;
    std::function<State(const State&)> pass_turn;
    std::function<bool(const State&)> can_declare_win;
};

/*
{
  "責務": "必至・詰めろ判定の結果を保持する",
  "フィールド": {
    "verdict": "判定結果",
    "key_move": "詰めろ判定で攻方が最初に指す証明手（証明されなかった時は空）",
    "defense": "必至判定で反例となった防御側の受け（受かる時に記録。証明時は空）",
    "uses_virtual_turn": "想定手番を使った判定か（詰めろは true、必至は false）",
    "refuted_by_declaration": "必至判定で、防御側が勝ちを宣言できるため反証されたか（この時 defense は空）",
    "nodes": "探索したノード数"
  }
}
*/
template <typename Move> struct TacticalResult {
    ProofVerdict verdict = ProofVerdict::kUnknown;
    std::optional<Move> key_move;
    std::optional<Move> defense;
    bool uses_virtual_turn = false;
    bool refuted_by_declaration = false;
    std::int64_t nodes = 0;
};

namespace detail {

/*
{
  "責務": "port の関数が全て設定され、深さとノード上限が有効かを確かめる",
  "引数": { "port": "局面の口", "depth": "攻方の手数の上限", "node_limit": "ノード上限" },
  "戻り値": "なし（不正な時は std::invalid_argument を投げる）"
}
*/
template <typename State, typename Move>
void validate_arguments(const TacticalPort<State, Move>& port, int depth, std::int64_t node_limit) {
    if (!port.legal_moves || !port.apply || !port.can_pass || !port.pass_turn) {
        throw std::invalid_argument("TacticalPort に未設定の関数があります");
    }
    if (depth < 0) {
        throw std::invalid_argument("depth は 0 以上で指定してください");
    }
    if (node_limit <= 0) {
        throw std::invalid_argument("node_limit は 1 以上で指定してください");
    }
}

/*
{
  "責務": "有限深さの全幅探索で、攻方の詰み（攻方手番）と防御側の全応手の敗北（防御側手番）を判定する",
  "処理": [
    "攻方手番では全合法手を試し、どれか1手で防御側の全応手が敗北すれば証明する",
    "防御側手番では全合法手を試し、1つでも攻方が深さ内で詰まさない応手があれば反証する",
    "防御側に合法手が無い局面は詰みとして証明する",
    "防御側が勝ちを宣言できる局面は反証する",
    "ノード上限に達した枝は kUnknown として扱い、確定した反証を優先する"
  ],
  "フィールド": {
    "port_": "局面の口",
    "node_limit_": "ノード上限",
    "nodes_": "探索したノード数"
  },
  "補足": ["深さは攻方が指せる手数。kNotProven は上限内の全幅探索で確定した結果"]
}
*/
template <typename State, typename Move> class Searcher {
  public:
    /*
    {
      "責務": "探索の口とノード上限を保持する",
      "引数": { "port": "局面の口", "node_limit": "ノード上限（1以上）" }
    }
    */
    Searcher(const TacticalPort<State, Move>& port, std::int64_t node_limit) : port_(port), node_limit_(node_limit) {}

    /*
    {
      "責務": "攻方手番の局面で、depth 手以内に詰ませられるかを判定する",
      "引数": {
        "s": "攻方が手番の局面",
        "depth": "攻方が指せる手数の残り",
        "key": "根の呼び出しでのみ非空。証明できた最初の攻方手を記録する"
      },
      "戻り値": "判定結果（proven / not_proven / unknown）"
    }
    */
    ProofVerdict attacker_mates(const State& s, int depth, std::optional<Move>* key) {
        if (nodes_ >= node_limit_) {
            return ProofVerdict::kUnknown;
        }
        ++nodes_;
        if (depth <= 0) {
            return ProofVerdict::kNotProven;
        }
        ProofVerdict result = ProofVerdict::kNotProven;
        for (const Move& m : port_.legal_moves(s)) {
            const State after = port_.apply(s, m);
            const ProofVerdict v = defender_all_lose(after, depth - 1, nullptr);
            if (v == ProofVerdict::kProven) {
                if (key != nullptr) {
                    *key = m;
                }
                return ProofVerdict::kProven;
            }
            if (v == ProofVerdict::kUnknown) {
                result = ProofVerdict::kUnknown;
            }
        }
        return result;
    }

    /*
    {
      "責務": "防御側手番の局面で、全ての合法応手に対して攻方が depth 手以内に詰ませられるかを判定する",
      "引数": {
        "s": "防御側が手番の局面",
        "depth": "各応手の後に攻方が指せる手数",
        "refutation": "非空なら、反証となった最初の防御側の応手を記録する",
        "declared": "非空なら、防御側の勝ちの宣言で反証したかを記録する"
      },
      "戻り値": "判定結果（proven / not_proven / unknown）"
    }
    */
    ProofVerdict defender_all_lose(const State& s, int depth, std::optional<Move>* refutation,
                                   bool* declared = nullptr) {
        if (port_.can_declare_win && port_.can_declare_win(s)) {
            if (declared != nullptr) {
                *declared = true;
            }
            return ProofVerdict::kNotProven;
        }
        const std::vector<Move> replies = port_.legal_moves(s);
        if (replies.empty()) {
            return ProofVerdict::kProven;
        }
        ProofVerdict result = ProofVerdict::kProven;
        for (const Move& r : replies) {
            const ProofVerdict v = attacker_mates(port_.apply(s, r), depth, nullptr);
            if (v == ProofVerdict::kNotProven) {
                if (refutation != nullptr) {
                    *refutation = r;
                }
                return ProofVerdict::kNotProven;
            }
            if (v == ProofVerdict::kUnknown) {
                result = ProofVerdict::kUnknown;
            }
        }
        return result;
    }

    /*
    {
      "責務": "これまでに探索したノード数を返す",
      "戻り値": "ノード数"
    }
    */
    std::int64_t nodes() const {
        return nodes_;
    }

  private:
    const TacticalPort<State, Move>& port_;
    std::int64_t node_limit_;
    std::int64_t nodes_ = 0;
};

} /* namespace detail */

/*
{
  "責務": "防御側手番の局面が必至か（全ての合法応手に対して攻方が depth 手以内に詰ませるか）を判定する",
  "処理": [
    "防御側の全合法手（逆王手・自玉の詰み・脅威駒の捕獲・逃走を含む）を検査する",
    "反例となった受けがあれば defense に記録する",
    "防御側に合法手が無い局面は証明済みとする",
    "防御側が勝ちを宣言できる局面は、着手を調べず反証とする"
  ],
  "引数": {
    "port": "局面の口",
    "defender_to_move": "防御側が手番の局面",
    "depth": "各応手の後に攻方が指せる手数の上限（0以上）",
    "node_limit": "ノード上限（1以上）"
  },
  "戻り値": "必至の判定結果（想定手番は使わない）",
  "補足": ["非王手の脅威も対象。ヒューリスティックによる打ち切りは行わない（証明のみ）"]
}
*/
template <typename State, typename Move>
TacticalResult<Move> prove_inevitable_mate(const TacticalPort<State, Move>& port, const State& defender_to_move,
                                           int depth, std::int64_t node_limit = kDefaultNodeLimit) {
    detail::validate_arguments(port, depth, node_limit);
    detail::Searcher<State, Move> searcher(port, node_limit);
    std::optional<Move> refutation;
    TacticalResult<Move> result;
    result.verdict = searcher.defender_all_lose(defender_to_move, depth, &refutation, &result.refuted_by_declaration);
    result.defense = refutation;
    result.uses_virtual_turn = false;
    result.nodes = searcher.nodes();
    return result;
}

/*
{
  "責務": "手番を想定的に渡した時に攻方が depth 手以内に詰ませるか（詰めろ）を判定する",
  "処理": [
    "王手中など想定手番を使えない局面は kNotApplicable を返す",
    "想定手番の局面で攻方の詰みを探索し、証明手を key_move に記録する",
    "想定手番は合法遷移ではないため、実際の防御側の応手は検査しない（必至とは別の判定）"
  ],
  "引数": {
    "port": "局面の口",
    "defender_to_move": "防御側が手番の局面",
    "depth": "攻方が指せる手数の上限（0以上）",
    "node_limit": "ノード上限（1以上）"
  },
  "戻り値": "詰めろの判定結果（uses_virtual_turn は true）"
}
*/
template <typename State, typename Move>
TacticalResult<Move> prove_mate_threat(const TacticalPort<State, Move>& port, const State& defender_to_move, int depth,
                                       std::int64_t node_limit = kDefaultNodeLimit) {
    detail::validate_arguments(port, depth, node_limit);
    TacticalResult<Move> result;
    if (!port.can_pass(defender_to_move)) {
        result.verdict = ProofVerdict::kNotApplicable;
        return result;
    }
    detail::Searcher<State, Move> searcher(port, node_limit);
    std::optional<Move> key;
    result.verdict = searcher.attacker_mates(port.pass_turn(defender_to_move), depth, &key);
    result.key_move = key;
    result.uses_virtual_turn = true;
    result.nodes = searcher.nodes();
    return result;
}

} /* namespace kadoka::tsumero */
