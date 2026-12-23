#include "kadoka/attention/attention_cost.hpp"

#include <cmath>
#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::attention::attention_cost;
using kadoka::attention::AttentionConfig;
using kadoka::attention::AttentionKind;
using kadoka::attention::build_comparison_table;
using kadoka::attention::format_comparison_markdown;
using kadoka::attention::growth_exponent;

/* {
  "責務": { "require": "Releaseでも回帰条件を評価し、失敗理由を報告する" },
  "処理": ["条件が偽なら例外を送出する"],
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "戻り値": {},
  "エラー": { "std::runtime_error": "条件が偽" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": { "expect_throw": "関数が指定した例外を送出することを確かめる" },
  "処理": ["関数を実行し、例外型Eが送出されれば成功とする", "送出されない、または別型なら失敗とする"],
  "引数": { "action": "実行する関数", "message": "失敗理由" },
  "戻り値": {},
  "エラー": { "std::runtime_error": "期待した例外が送出されない" }
}
*/
template <typename E> void expect_throw(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const E&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": { "default_config": "既定値を使い、履歴長だけを指定した設定を作る" },
  "処理": ["既定値のAttentionConfigへ履歴長を入れる"],
  "引数": { "history_length": "履歴長" },
  "戻り値": { "config": "既定値を持つ設定" }
}
*/
AttentionConfig default_config(const std::uint64_t history_length) {
    AttentionConfig config;
    config.history_length = history_length;
    return config;
}

/* {
  "責務": { "test_formulas": "各注意機構の見積もりが式どおりの値になることを確かめる" },
  "処理": [
    "n=1024、d=m=64 の標準注意と線形注意の値と比を確かめる",
    "chunked・memory_compression・state_space の値を確かめる",
    "n が chunk_size より小さい場合は n で頭打ちになることを確かめる"
  ],
  "引数": {},
  "戻り値": {}
}
*/
void test_formulas() {
    const AttentionConfig config = default_config(1024);
    // 2 * 1024 * 1024 * 64
    require(attention_cost(AttentionKind::full, config) == 134217728, "full cost formula changed");
    // 2 * 1024 * 64 * 64
    require(attention_cost(AttentionKind::linear, config) == 8388608, "linear cost formula changed");
    // 2 * 1024 * 64 * 64
    require(attention_cost(AttentionKind::chunked, config) == 8388608, "chunked cost formula changed");
    // 1024 * 64 + 2 * 1024 * 256 * 64（記憶長は 1024 / 4 = 256）
    require(attention_cost(AttentionKind::memory_compression, config) == 33619968,
            "memory_compression cost formula changed");
    // 2 * 1024 * 16 * 64
    require(attention_cost(AttentionKind::state_space, config) == 2097152, "state_space cost formula changed");
    // 記憶長は ceil(10 / 4) = 3 で、10 * 64 + 2 * 10 * 3 * 64
    require(attention_cost(AttentionKind::memory_compression, default_config(10)) == 640 + 3840,
            "memory_compression must round the slot count up");
    // n=32 < chunk_size=64 では span が 32 に頭打ちされる
    require(attention_cost(AttentionKind::chunked, default_config(32)) == 2 * 32 * 32 * 64,
            "chunked span must be capped at history_length");
}

/* {
  "責務": { "test_ratios": "比較表の標準注意に対する比が見積もりの比と一致することを確かめる" },
  "処理": ["n=1024 の比較表を作る", "線形注意と chunked は 16 倍、state_space は 64 倍になることを確かめる", "標準注意は 1 倍になることを確かめる"],
  "引数": {},
  "戻り値": {}
}
*/
void test_ratios() {
    const auto rows = build_comparison_table(default_config(1024));
    require(rows.size() == 5, "comparison table must have one row per kind");
    require(rows[0].kind == AttentionKind::full && rows[0].ratio_to_full == 1.0, "full ratio must be 1");
    require(rows[1].kind == AttentionKind::linear && std::abs(rows[1].ratio_to_full - 16.0) < 1e-12,
            "linear ratio must be 16 at n=1024");
    require(rows[2].kind == AttentionKind::chunked && std::abs(rows[2].ratio_to_full - 16.0) < 1e-12,
            "chunked ratio must be 16 at n=1024");
    require(rows[4].kind == AttentionKind::state_space && std::abs(rows[4].ratio_to_full - 64.0) < 1e-12,
            "state_space ratio must be 64 at n=1024");
    require(std::abs(rows[3].ratio_to_full - 134217728.0 / 33619968.0) < 1e-12, "memory_compression ratio changed");
}

/* {
  "責務": { "test_growth": "履歴長を増やしたときの増え方の指数が理論どおりになることを確かめる" },
  "処理": [
    "標準注意と記憶圧縮の指数が2に近いことを確かめる",
    "線形注意・chunked・state_space の指数が1になることを確かめる",
    "記憶圧縮は ceil の影響で 2 から少しずれるため、許容差 0.05 で確かめる"
  ],
  "引数": {},
  "戻り値": {}
}
*/
void test_growth() {
    const AttentionConfig config = default_config(0);
    require(std::abs(growth_exponent(AttentionKind::full, config, 256, 4096) - 2.0) < 1e-9,
            "full attention must grow quadratically");
    require(std::abs(growth_exponent(AttentionKind::linear, config, 256, 4096) - 1.0) < 1e-9,
            "linear attention must grow linearly");
    require(std::abs(growth_exponent(AttentionKind::chunked, config, 256, 4096) - 1.0) < 1e-9,
            "chunked attention must grow linearly when history is at least chunk_size");
    require(std::abs(growth_exponent(AttentionKind::state_space, config, 256, 4096) - 1.0) < 1e-9,
            "state space must grow linearly");
    require(std::abs(growth_exponent(AttentionKind::memory_compression, config, 256, 4096) - 2.0) < 0.05,
            "memory compression must stay close to quadratic");
}

/* {
  "責務": { "test_monotone": "履歴長が増えても全候補の見積もりが減らないことを確かめる" },
  "処理": ["n=0から300まで、各候補の見積もりを1つずつ比べる"],
  "引数": {},
  "戻り値": {}
}
*/
void test_monotone() {
    for (int kind_index = 0; kind_index < 5; ++kind_index) {
        const auto kind = static_cast<AttentionKind>(kind_index);
        std::uint64_t previous = 0;
        for (std::uint64_t n = 0; n <= 300; ++n) {
            const std::uint64_t current = attention_cost(kind, default_config(n));
            require(current >= previous, "cost must not decrease when history grows");
            previous = current;
        }
    }
}

/* {
  "責務": { "test_invalid_inputs": "不正な入力を名前付きの例外で拒否することを確かめる" },
  "処理": [
    "履歴長0の比較表を拒否する",
    "設定値0を拒否する",
    "増え方の範囲が不正（low=0、high<=low）なら拒否する"
  ],
  "引数": {},
  "戻り値": {}
}
*/
void test_invalid_inputs() {
    expect_throw<std::invalid_argument>([] { build_comparison_table(default_config(0)); },
                                        "history_length 0 must be rejected");
    AttentionConfig zero_dim = default_config(16);
    zero_dim.model_dim = 0;
    expect_throw<std::invalid_argument>([&] { attention_cost(AttentionKind::full, zero_dim); },
                                        "model_dim 0 must be rejected");
    AttentionConfig zero_ratio = default_config(16);
    zero_ratio.compression_ratio = 0;
    expect_throw<std::invalid_argument>([&] { attention_cost(AttentionKind::memory_compression, zero_ratio); },
                                        "compression_ratio 0 must be rejected");
    expect_throw<std::invalid_argument>([] { growth_exponent(AttentionKind::full, default_config(0), 0, 10); },
                                        "low_length 0 must be rejected");
    expect_throw<std::invalid_argument>([] { growth_exponent(AttentionKind::full, default_config(0), 10, 10); },
                                        "high_length equal to low_length must be rejected");
}

/* {
  "責務": { "test_overflow": "見積もりがuint64_tを超える場合に溢れとして拒否することを確かめる" },
  "処理": ["n=2^32、d=2^32 の標準注意は溢れとして拒否する"],
  "引数": {},
  "戻り値": {}
}
*/
void test_overflow() {
    AttentionConfig huge = default_config(std::uint64_t{1} << 32);
    huge.model_dim = std::uint64_t{1} << 32;
    expect_throw<std::overflow_error>([&] { attention_cost(AttentionKind::full, huge); },
                                      "full attention overflow must be reported");
}

/* {
  "責務": { "test_markdown": "比較表のMarkdownに候補名・見積もり・比が出ることを確かめる" },
  "処理": ["n=1024 の比較表を整形し、線形注意と標準注意の行を探す"],
  "引数": {},
  "戻り値": {}
}
*/
void test_markdown() {
    const std::string markdown = format_comparison_markdown(build_comparison_table(default_config(1024)));
    require(markdown.find("| full | 134217728 | 1.00 |") != std::string::npos, "full row changed");
    require(markdown.find("| linear | 8388608 | 16.00 |") != std::string::npos, "linear row changed");
}

} // namespace

/* {
  "責務": { "main": "注意機構の計算量の見積もりと比較表の回帰テストを実行する" },
  "処理": ["各検査を順に実行し、失敗があれば終了コードを1にする"],
  "引数": {},
  "戻り値": { "exit_code": "全検査が成功なら0、失敗なら1" }
}
*/
int main() {
    try {
        test_formulas();
        test_ratios();
        test_growth();
        test_monotone();
        test_invalid_inputs();
        test_overflow();
        test_markdown();
    } catch (const std::exception& error) {
        // 失敗理由を標準エラーへ出し、終了コードで失敗を伝える
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
