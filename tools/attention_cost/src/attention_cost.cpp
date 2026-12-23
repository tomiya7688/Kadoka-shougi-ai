#include "kadoka/attention/attention_cost.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace kadoka::attention {

namespace {

/* {
  "責務": { "checked_mul": "uint64_tの乗算を、溢れを検出しながら行う" },
  "処理": ["右辺が上限を超えるかを割り算で先に判定する", "溢れなければ積を返す"],
  "引数": { "lhs": "左辺", "rhs": "右辺" },
  "戻り値": { "product": "積" },
  "エラー": { "std::overflow_error": "積がuint64_tを超える" }
}
*/
std::uint64_t checked_mul(const std::uint64_t lhs, const std::uint64_t rhs) {
    // 0を含む積は溢れない
    if (lhs == 0 || rhs == 0)
        return 0;
    if (rhs > std::numeric_limits<std::uint64_t>::max() / lhs)
        throw std::overflow_error("attention cost exceeds uint64_t");
    return lhs * rhs;
}

/* {
  "責務": { "checked_add": "uint64_tの加算を、溢れを検出しながら行う" },
  "処理": ["左辺が残りの上限を超えるかを判定する", "溢れなければ和を返す"],
  "引数": { "lhs": "左辺", "rhs": "右辺" },
  "戻り値": { "sum": "和" },
  "エラー": { "std::overflow_error": "和がuint64_tを超える" }
}
*/
std::uint64_t checked_add(const std::uint64_t lhs, const std::uint64_t rhs) {
    if (lhs > std::numeric_limits<std::uint64_t>::max() - rhs)
        throw std::overflow_error("attention cost exceeds uint64_t");
    return lhs + rhs;
}

/* {
  "責務": { "require_positive": "設定値が1以上であることを確かめる" },
  "処理": ["0なら名前付きの例外を送出する"],
  "引数": { "value": "確かめる値", "name": "設定値の名前" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "valueが0" }
}
*/
void require_positive(const std::uint64_t value, const std::string& name) {
    if (value == 0)
        throw std::invalid_argument(name + " must be at least 1");
}

/* {
  "責務": { "validate_config": "見積もりに使う設定値が全て1以上であることを確かめる" },
  "処理": ["隠れ次元と各候補の設定値を順に確かめる"],
  "引数": { "config": "確かめる設定値" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "いずれかの設定値が0" },
  "補足": ["history_length は 0 を許すため、ここでは確かめない"]
}
*/
void validate_config(const AttentionConfig& config) {
    require_positive(config.model_dim, "model_dim");
    require_positive(config.feature_dim, "feature_dim");
    require_positive(config.chunk_size, "chunk_size");
    require_positive(config.compression_ratio, "compression_ratio");
    require_positive(config.state_dim, "state_dim");
}

} // namespace

/* {
  "責務": { "attention_cost": "注意機構の種類と設定から、積和演算の回数の見積もりを計算する" },
  "処理": [
    "設定値を確かめる",
    "種類ごとに式を選ぶ",
    "各乗算と加算を溢れ検出付きで行う"
  ],
  "引数": {
    "kind": "注意機構の種類",
    "config": "履歴長と設定値"
  },
  "戻り値": { "cost": "積和演算の回数の見積もり" },
  "エラー": {
    "std::invalid_argument": "設定値が0",
    "std::overflow_error": "見積もりがuint64_tを超える"
  },
  "補足": ["定数倍は含めない"]
}
*/
std::uint64_t attention_cost(const AttentionKind kind, const AttentionConfig& config) {
    validate_config(config);
    const std::uint64_t n = config.history_length;
    const std::uint64_t d = config.model_dim;
    switch (kind) {
    case AttentionKind::full:
        // QK^T と softmax後のAVで、それぞれ n・n・d
        return checked_mul(checked_mul(checked_mul(2, n), n), d);
    case AttentionKind::linear:
        // 特徴写像後の K^T V と Q の積で、それぞれ n・m・d
        return checked_mul(checked_mul(checked_mul(2, n), config.feature_dim), d);
    case AttentionKind::chunked: {
        // 各トークンは最大 c 個の区間内の履歴だけを見る
        const std::uint64_t span = std::min(config.chunk_size, n);
        return checked_mul(checked_mul(checked_mul(2, n), span), d);
    }
    case AttentionKind::memory_compression: {
        // 記憶長は ceil(n / r)。割り算の切り上げを溢れなしで求める
        const std::uint64_t r = config.compression_ratio;
        const std::uint64_t slots = n / r + (n % r != 0 ? 1 : 0);
        const std::uint64_t compress = checked_mul(n, d);
        const std::uint64_t attend = checked_mul(checked_mul(checked_mul(2, n), slots), d);
        return checked_add(compress, attend);
    }
    case AttentionKind::state_space:
        // 1手ごとに状態 s と隠れ次元 d の更新を行う
        return checked_mul(checked_mul(checked_mul(2, n), config.state_dim), d);
    }
    throw std::invalid_argument("unknown attention kind");
}

/* {
  "責務": { "kind_name": "注意機構の種類を比較表で使う英語の識別子にする" },
  "処理": ["種類ごとに固定の名前を返す"],
  "引数": { "kind": "注意機構の種類" },
  "戻り値": { "name": "full・linear・chunked・memory_compression・state_space のいずれか" },
  "エラー": { "std::invalid_argument": "定義されていない種類" }
}
*/
std::string kind_name(const AttentionKind kind) {
    switch (kind) {
    case AttentionKind::full:
        return "full";
    case AttentionKind::linear:
        return "linear";
    case AttentionKind::chunked:
        return "chunked";
    case AttentionKind::memory_compression:
        return "memory_compression";
    case AttentionKind::state_space:
        return "state_space";
    }
    throw std::invalid_argument("unknown attention kind");
}

/* {
  "責務": { "build_comparison_table": "全注意機構の見積もりを1つの比較表にまとめる" },
  "処理": [
    "履歴長が1以上であることを確かめる",
    "標準注意の見積もりを求める",
    "定義順に各候補の見積もりと比を求める"
  ],
  "引数": { "config": "履歴長と設定値" },
  "戻り値": { "rows": "定義順に並んだ比較表の行" },
  "エラー": {
    "std::invalid_argument": "履歴長が0、または設定値が0",
    "std::overflow_error": "見積もりがuint64_tを超える"
  }
}
*/
std::vector<AttentionCostRow> build_comparison_table(const AttentionConfig& config) {
    require_positive(config.history_length, "history_length");
    const std::uint64_t full_cost = attention_cost(AttentionKind::full, config);
    const std::vector<AttentionKind> kinds = {AttentionKind::full, AttentionKind::linear, AttentionKind::chunked,
                                              AttentionKind::memory_compression, AttentionKind::state_space};
    std::vector<AttentionCostRow> rows;
    rows.reserve(kinds.size());
    for (const AttentionKind kind : kinds) {
        AttentionCostRow row;
        row.kind = kind;
        row.cost = attention_cost(kind, config);
        // 履歴長と設定値が正なので見積もりは1以上になる
        row.ratio_to_full = static_cast<double>(full_cost) / static_cast<double>(row.cost);
        rows.push_back(row);
    }
    return rows;
}

/* {
  "責務": { "format_comparison_markdown": "比較表をMarkdownの表として文字列にする" },
  "処理": ["見出し行と区切り行を書く", "各行を候補名・見積もり・比の順に書く", "比は小数点以下2桁で出す"],
  "引数": { "rows": "build_comparison_table の戻り値" },
  "戻り値": { "markdown": "Markdownの表の文字列" }
}
*/
std::string format_comparison_markdown(const std::vector<AttentionCostRow>& rows) {
    std::ostringstream out;
    out << "| 注意機構 | 見積もり（積和回数） | 標準注意に対する比 |\n";
    out << "| --- | ---: | ---: |\n";
    for (const AttentionCostRow& row : rows) {
        out << "| " << kind_name(row.kind) << " | " << row.cost << " | " << std::fixed << std::setprecision(2)
            << row.ratio_to_full << " |\n";
    }
    return out.str();
}

/* {
  "責務": { "growth_exponent": "履歴長を変えたときの計算量の増え方の指数を求める" },
  "処理": [
    "履歴長の範囲と設定値を確かめる",
    "低い履歴長と高い履歴長の見積もりを求める",
    "対数の比から指数を求める"
  ],
  "引数": {
    "kind": "注意機構の種類",
    "config": "設定値（history_length は使わない）",
    "low_length": "低い履歴長",
    "high_length": "高い履歴長"
  },
  "戻り値": { "exponent": "増え方の指数" },
  "エラー": {
    "std::invalid_argument": "low_length が0、high_length が low_length 以下、または設定値が0",
    "std::overflow_error": "見積もりがuint64_tを超える"
  }
}
*/
double growth_exponent(const AttentionKind kind, const AttentionConfig& config, const std::uint64_t low_length,
                       const std::uint64_t high_length) {
    require_positive(low_length, "low_length");
    if (high_length <= low_length)
        throw std::invalid_argument("high_length must be greater than low_length");
    AttentionConfig low = config;
    low.history_length = low_length;
    AttentionConfig high = config;
    high.history_length = high_length;
    const double low_cost = static_cast<double>(attention_cost(kind, low));
    const double high_cost = static_cast<double>(attention_cost(kind, high));
    return std::log2(high_cost / low_cost) /
           std::log2(static_cast<double>(high_length) / static_cast<double>(low_length));
}

} // namespace kadoka::attention
