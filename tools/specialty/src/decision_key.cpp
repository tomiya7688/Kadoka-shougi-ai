#include "kadoka/specialty/decision_key.hpp"

#include <array>
#include <cstdio>

namespace kadoka::specialty {

namespace {

// 区切り記号（SFEN には現れない文字）
constexpr char kKeySeparator = '|';

/* {
  "責務": "format_hex64: 64bitの値を16桁の小文字16進数の文字列にする",
  "処理": ["値を16桁の16進表記へ整形する"],
  "引数": { "value": "整形する値" },
  "戻り値": "16桁の小文字16進数",
  "副作用": "なし",
  "エラー": "なし"
} */
std::string format_hex64(std::uint64_t value) {
    // 16桁 + 終端の NUL を収める領域
    std::array<char, 17> buffer{};
    std::snprintf(buffer.data(), buffer.size(), "%016llx", static_cast<unsigned long long>(value));
    return std::string(buffer.data());
}

} // namespace

/* {
  "責務": "make_decision_key: 局面・対局状態の digest・設定から DecisionKey を作る",
  "処理": ["局面を to_sfen で文字列にする", "設定を specialty_config_hash で hash にする", "digest と合わせて DecisionKey にする"],
  "引数": { "position": "評価する局面", "episode_digest": "対局状態の digest", "config": "Objective設定" },
  "戻り値": "局面・対局状態・設定の組を表す DecisionKey",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "設定が違えば hash が変わるため、同じ局面でも別の鍵になる"
} */
DecisionKey make_decision_key(const shogi::Position& position, std::uint64_t episode_digest,
                              const SpecialtyConfig& config) {
    DecisionKey key;
    key.position_sfen = position.to_sfen();
    key.episode_digest = episode_digest;
    key.objective_config_hash = specialty_config_hash(config);
    return key;
}

/* {
  "責務": "canonical_decision_key: DecisionKey を一意な文字列にする（キャッシュの map のキーやログに使う）",
  "処理": ["SFEN を先頭に置く", "digest と hash を16桁の小文字16進数にする", "区切り記号 | で連結する"],
  "引数": { "key": "文字列にする DecisionKey" },
  "戻り値": "同じ鍵には必ず同じ文字列。例: sfen|0123456789abcdef|0123456789abcdef",
  "副作用": "なし",
  "エラー": "なし",
  "補足": "SFEN には | が現れないため、区切りは一意に読み戻せる"
} */
std::string canonical_decision_key(const DecisionKey& key) {
    std::string text = key.position_sfen;
    text.push_back(kKeySeparator);
    text += format_hex64(key.episode_digest);
    text.push_back(kKeySeparator);
    text += format_hex64(key.objective_config_hash);
    return text;
}

} // namespace kadoka::specialty
