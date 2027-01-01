#pragma once

/*
{
  "責務": "どこか物憂げな少女（#418）の仮説ジャーナルを提供する。反証された仮説と改訂された仮説を、系譜つきで削除せず残す",
  "依存": "仮説集合（#418）に依存する。盤面・探索・Engine には依存しない"
}
*/

#include "kadoka/melancholy/hypothesis.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::melancholy {

/*
{
  "責務": { "JournalEntry": "終了した仮説（#418）1件の記録を保持する。棄却の理由と改訂の系譜を残す" },
  "フィールド": {
    "id": "仮説（#418）の識別子",
    "parent": "改訂元の識別子。改訂でなければ空",
    "revision_generation": "改訂の世代",
    "status": "終了時の状態（Falsified または Revised）",
    "claim": "主張の文",
    "scope": "適用範囲。別局面へ転用する時の条件として使う",
    "falsified_predictions": "反例になった予測の識別子の列",
    "falsifiers": "反証条件の列"
  },
  "補足": ["別局面への転用判定は局面情報を要するため未実装（仕様不足。Issue #418 の未実装部分）"]
}
*/
struct JournalEntry {
    std::uint32_t id = 0;
    std::optional<std::uint32_t> parent;
    std::uint32_t revision_generation = 0;
    HypothesisStatus status = HypothesisStatus::Falsified;
    std::string claim;
    std::string scope;
    std::vector<std::string> falsified_predictions;
    std::vector<std::string> falsifiers;
};

/*
{
  "責務": { "build_journal": "仮説集合（#418）から終了した仮説の記録を、集合内の順序のまま作る" },
  "処理": [
    "状態が Falsified または Revised の仮説（#418）だけを対象にする",
    "反例になった予測（failed が true）の識別子を集める"
  ],
  "引数": { "set": "仮説（#418）集合" },
  "戻り値": { "entries": "終了した仮説（#418）の記録の列。集合に無ければ空" },
  "副作用": ["なし（集合は変更しない）"]
}
*/
std::vector<JournalEntry> build_journal(const HypothesisSet& set);

} /* namespace kadoka::melancholy */
