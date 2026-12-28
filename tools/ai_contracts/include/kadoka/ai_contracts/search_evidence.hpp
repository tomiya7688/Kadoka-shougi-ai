#pragma once

// {
//   "責務": "探索結果の根拠を、探索方式に依らない共通の型にする",
//   "補足": ["依存: kadoka_shogi_core、kadoka_shogi_alpha_beta", "Issue #382"]
// }

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/engine.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace kadoka::ai_contracts {

// {
//   "責務": "SearchEvidence: 1回の探索の根拠を持つ",
//   "フィールド": {"score": "手番側の視点の評価値", "depth": "完了した深さ", "nodes": "ノード数", "pv": "読み筋（得られた範囲。先頭が選んだ手）", "complete": "要求した深さを完了したか", "uncertainty": "不確かさ（推定できない探索は空にする）"}
// }
struct SearchEvidence {
    int score{0};
    unsigned depth{0};
    std::uint64_t nodes{0};
    std::vector<shogi::Move> pv{};
    bool complete{false};
    std::optional<double> uncertainty{};
};

// {
//   "責務": "evidence_from: αβ の結果を共通型へ写す",
//   "引数": {"result": "αβ の結果", "requested_depth": "要求した深さ"},
//   "戻り値": "根拠（pv は最善手だけ。αβ は読み筋を返さないため）"
// }
[[nodiscard]] SearchEvidence evidence_from(const alpha_beta::SearchResult& result, unsigned requested_depth);

// {
//   "責務": "evidence_from: Engine の結果を共通型へ写す",
//   "引数": {"result": "Engine の結果", "requested_depth": "要求した深さ（空なら complete は false）"},
//   "戻り値": "根拠（着手以外の行動では pv は空）"
// }
[[nodiscard]] SearchEvidence evidence_from(const shogi::SearchResult& result, std::optional<unsigned> requested_depth);

} // namespace kadoka::ai_contracts
