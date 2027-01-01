#include "kadoka/tuned_tree/teacher_export.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <ostream>
#include <queue>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unordered_map>
#include <vector>

namespace kadoka::tuned_tree {
namespace {

using kadoka::shogi::tree::PureTree;
using kadoka::shogi::tree::PureTreeEdge;
using kadoka::shogi::tree::PureTreeNode;
using kadoka::shogi::tree::SourceStats;
using kadoka::shogi::tree::TreeSource;

/*
{
  "責務": {
    "valid_utf8": "文字列が妥当なUTF-8かを確かめる"
  },
  "処理": [
    "先頭バイトから系列長を決める",
    "継続バイトの範囲を確かめる",
    "過長・サロゲート・範囲外の符号化を拒否する"
  ],
  "引数": {
    "value": "確かめる文字列"
  },
  "戻り値": {
    "valid": "妥当なUTF-8なら真"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
bool valid_utf8(std::string_view value) {
    std::size_t index = 0;
    while (index < value.size()) {
        const auto lead = static_cast<unsigned char>(value[index]);
        std::size_t length = 0;
        std::uint32_t code = 0;
        std::uint32_t minimum = 0;
        if (lead < 0x80) {
            ++index;
            continue;
        }
        if (lead >= 0xC2 && lead <= 0xDF) {
            length = 2;
            code = lead & 0x1Fu;
            minimum = 0x80;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            length = 3;
            code = lead & 0x0Fu;
            minimum = 0x800;
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            length = 4;
            code = lead & 0x07u;
            minimum = 0x10000;
        } else {
            return false;
        }
        if (index + length > value.size()) {
            return false;
        }
        for (std::size_t offset = 1; offset < length; ++offset) {
            const auto next = static_cast<unsigned char>(value[index + offset]);
            if ((next & 0xC0u) != 0x80u) {
                return false;
            }
            code = (code << 6) | (next & 0x3Fu);
        }
        // 過長の符号化、サロゲート、U+10FFFF を超える値は不正とする
        if (code < minimum || (code >= 0xD800 && code <= 0xDFFF) || code > 0x10FFFF) {
            return false;
        }
        index += length;
    }
    return true;
}

/*
{
  "責務": {
    "escape_json_string": "文字列をJSONの文字列リテラルへ変換する"
  },
  "処理": [
    "UTF-8を検査する",
    "引用符・反斜線・制御文字をescapeする",
    "それ以外の文字はUTF-8のまま出力する"
  ],
  "引数": {
    "value": "変換する文字列"
  },
  "戻り値": {
    "literal": "引用符で囲んだJSON文字列"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  },
  "エラー": {
    "invalid_argument": "文字列が不正なUTF-8"
  }
}
*/
std::string escape_json_string(std::string_view value) {
    if (!valid_utf8(value)) {
        throw std::invalid_argument("teacher export string must be valid UTF-8");
    }
    static constexpr std::array<char, 16> kHex = {'0', '1', '2', '3', '4', '5', '6', '7',
                                                  '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};
    std::string out;
    out.reserve(value.size() + 2);
    out.push_back('"');
    for (const char raw : value) {
        const auto c = static_cast<unsigned char>(raw);
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            // 制御文字（U+0000〜U+001F）は \u00xx で表す
            if (c < 0x20) {
                out += "\\u00";
                out.push_back(kHex[c >> 4]);
                out.push_back(kHex[c & 0x0F]);
            } else {
                out.push_back(raw);
            }
            break;
        }
    }
    out.push_back('"');
    return out;
}

/*
{
  "責務": {
    "format_number": "有限の浮動小数を、往復して元の値に戻せる JSON 数値へ変換する"
  },
  "処理": [
    "有限かを確かめる",
    "最短で往復できる桁数（max_digits10）で書式化する"
  ],
  "引数": {
    "value": "変換する値（有限であること）"
  },
  "戻り値": {
    "text": "JSON の数値表記"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  },
  "エラー": {
    "invalid_argument": "値が NaN または無限大"
  }
}
*/
std::string format_number(double value) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument("teacher export number must be finite");
    }
    std::array<char, 64> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value,
                                            std::chars_format::general, std::numeric_limits<double>::max_digits10);
    if (error != std::errc{}) {
        throw std::invalid_argument("teacher export number could not be formatted");
    }
    return std::string(buffer.data(), end);
}

/*
{
  "責務": {
    "check_options": "出力オプションの来歴と事前確率の組み合わせを検査する"
  },
  "処理": [
    "アルゴリズム名と版が空でないことを確かめる",
    "事前確率関数が空なら供給元が none であることを確かめる",
    "事前確率関数があるなら供給元が none や空でないことを確かめる"
  ],
  "引数": {
    "options": "検査するオプション"
  },
  "戻り値": {},
  "副作用": {
    "なし": "外部状態を使わない"
  },
  "エラー": {
    "invalid_argument": "来歴が空、または事前確率の供給元と関数が不整合"
  }
}
*/
void check_options(const TeacherExportOptions& options) {
    if (options.algorithm.empty()) {
        throw std::invalid_argument("teacher export algorithm must not be empty");
    }
    if (options.version.empty()) {
        throw std::invalid_argument("teacher export version must not be empty");
    }
    if (!valid_utf8(options.algorithm) || !valid_utf8(options.version) || !valid_utf8(options.prior_source)) {
        throw std::invalid_argument("teacher export provenance must be valid UTF-8");
    }
    if (!options.prior_of) {
        // 事前確率関数が無いなら、供給元は none でなければ矛盾する
        if (options.prior_source != "none") {
            throw std::invalid_argument("prior_source must be none when prior_of is empty");
        }
        return;
    }
    if (options.prior_source.empty() || options.prior_source == "none") {
        throw std::invalid_argument("prior_source must name the provider when prior_of is set");
    }
}

/*
{
  "責務": {
    "depth_from_root": "ルートから各ノードまでの辺の数（深さ）を幅優先で求める"
  },
  "処理": [
    "ルートを深さ0として、親から子へ辺をたどる",
    "各ノードの深さを表へ記録する"
  ],
  "引数": {
    "tree": "検証済みの探索木（ルートを持つこと）"
  },
  "戻り値": {
    "depths": "ノード識別子から深さへの表（到達しないノードは含まない）"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  }
}
*/
std::unordered_map<std::string, std::size_t> depth_from_root(const PureTree& tree) {
    std::unordered_map<std::string, std::vector<const PureTreeEdge*>> children;
    for (const auto& edge : tree.edges()) {
        children[edge.parent_node_id].push_back(&edge);
    }
    std::unordered_map<std::string, std::size_t> depths;
    const auto& root = tree.root_node_id();
    if (!root.has_value()) {
        return depths;
    }
    depths[*root] = 0;
    std::queue<std::string> pending;
    pending.push(*root);
    while (!pending.empty()) {
        const std::string current = pending.front();
        pending.pop();
        const auto found = children.find(current);
        if (found == children.end()) {
            continue;
        }
        for (const PureTreeEdge* edge : found->second) {
            // 木は検証済みなので、子は未訪問で深さが1増える
            if (depths.count(edge->child_node_id) == 0) {
                depths[edge->child_node_id] = depths[current] + 1;
                pending.push(edge->child_node_id);
            }
        }
    }
    return depths;
}

/*
{
  "責務": {
    "append_source_stats": "出所別の統計を、出所の名前をキーにした JSON オブジェクトとして追記する"
  },
  "処理": [
    "出所の順に、訪問・勝敗・評価値の合計を書く",
    "評価値の合計が有限であることを確かめる"
  ],
  "引数": {
    "out": "追記先の文字列",
    "table": "出所別の統計の表"
  },
  "戻り値": {},
  "副作用": {
    "out": "JSON の断片を末尾へ追記する"
  },
  "エラー": {
    "invalid_argument": "評価値の合計が NaN または無限大"
  }
}
*/
void append_source_stats(std::string& out, const kadoka::shogi::tree::SourceStatsTable& table) {
    out += "{";
    for (std::size_t index = 0; index < kadoka::shogi::tree::kTreeSourceCount; ++index) {
        const auto source = static_cast<TreeSource>(index);
        const SourceStats& stats = table[index];
        if (index != 0) {
            out += ",";
        }
        out += escape_json_string(kadoka::shogi::tree::tree_source_name(source));
        out += ":{\"visits\":" + std::to_string(stats.visits) + ",\"wins\":" + std::to_string(stats.wins) +
               ",\"losses\":" + std::to_string(stats.losses) + ",\"value_sum\":" + format_number(stats.value_sum) + "}";
    }
    out += "}";
}

/*
{
  "責務": {
    "render_candidate": "辺1本を教師候補の JSON オブジェクトへ変換する"
  },
  "処理": [
    "辺の識別子・着手・統計を書く",
    "事前確率関数があれば事前確率を求めて検査し、無ければ null にする",
    "出所別の統計を書く"
  ],
  "引数": {
    "edge": "候補の辺",
    "options": "事前確率の供給元を含む出力オプション"
  },
  "戻り値": {
    "json": "候補の JSON オブジェクト"
  },
  "副作用": {
    "なし": "外部状態を使わない（事前確率関数は呼び出し側の関数に従う）"
  },
  "エラー": {
    "invalid_argument": "事前確率が負または非有限、文字列が不正なUTF-8、数値が非有限"
  }
}
*/
std::string render_candidate(const PureTreeEdge& edge, const TeacherExportOptions& options) {
    std::string out = "{";
    out += "\"edge_id\":" + escape_json_string(edge.id);
    out += ",\"move_usi\":" + escape_json_string(edge.move_usi);
    out += ",\"visits\":" + std::to_string(edge.visits);
    out += ",\"wins\":" + std::to_string(edge.wins);
    out += ",\"losses\":" + std::to_string(edge.losses);
    out += ",\"draws\":" + std::to_string(edge.draws);
    out += ",\"mean_value\":" + format_number(edge.mean_value);
    out += ",\"prior\":";
    if (options.prior_of) {
        const std::optional<double> prior = options.prior_of(edge);
        if (prior.has_value()) {
            // 事前確率は 0 以上の有限値だけを受け付ける。不正な値は黙って直さない
            if (!std::isfinite(*prior) || *prior < 0.0) {
                throw std::invalid_argument("teacher export prior must be finite and non-negative");
            }
            out += format_number(*prior);
        } else {
            // 事前確率が不明な辺は、既定値 0 と区別するために null とする
            out += "null";
        }
    } else {
        out += "null";
    }
    out += ",\"source_stats\":";
    append_source_stats(out, edge.source_stats);
    out += "}";
    return out;
}

/*
{
  "責務": {
    "render_record": "局面ノード1つと候補の辺から、教師候補の1行（JSON）を作る"
  },
  "処理": [
    "局面・ノード・深さ・結果の統計を書く",
    "候補の辺を木の並び順で候補の配列にする",
    "来歴（アルゴリズム名・版・事前確率の供給元・木の規模）を書く"
  ],
  "引数": {
    "tree": "検証済みの探索木",
    "node": "局面ノード",
    "candidates": "このノードから出る辺（木の並び順）",
    "depth": "ルートからの深さ",
    "options": "出力オプション"
  },
  "戻り値": {
    "line": "1行分の JSON 文字列（改行を含まない）"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  },
  "エラー": {
    "invalid_argument": "候補の変換でのエラーと同じ"
  }
}
*/
std::string render_record(const PureTree& tree, const PureTreeNode& node,
                          const std::vector<const PureTreeEdge*>& candidates, std::size_t depth,
                          const TeacherExportOptions& options) {
    std::string out = "{";
    out += "\"format\":" + escape_json_string(kTeacherFormatName);
    out += ",\"position\":" + escape_json_string(node.position_identity);
    out += ",\"node_id\":" + escape_json_string(node.id);
    out += ",\"depth\":" + std::to_string(depth);
    out += ",\"result\":{\"visits\":" + std::to_string(node.visits) + ",\"wins\":" + std::to_string(node.wins) +
           ",\"losses\":" + std::to_string(node.losses) + ",\"draws\":" + std::to_string(node.draws) + "}";
    // 探索後の値は、局面ノードの平均評価値（手番視点）を使う
    out += ",\"post_search_value\":" + format_number(node.mean_value);
    out += ",\"candidates\":[";
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        if (index != 0) {
            out += ",";
        }
        out += render_candidate(*candidates[index], options);
    }
    out += "]";
    out += ",\"provenance\":{";
    out += "\"algorithm\":" + escape_json_string(options.algorithm);
    out += ",\"version\":" + escape_json_string(options.version);
    out += ",\"prior_source\":" + escape_json_string(options.prior_source);
    out += ",\"tree_schema_version\":" + std::to_string(kadoka::shogi::tree::kPureTreeSchemaVersion);
    out += ",\"tree_root_node_id\":" + escape_json_string(*tree.root_node_id());
    out += ",\"tree_node_count\":" + std::to_string(tree.nodes().size());
    out += ",\"tree_edge_count\":" + std::to_string(tree.edges().size());
    out += "}}";
    return out;
}

} // namespace

/*
{
  "責務": {
    "export_teacher_jsonl": "探索木を、局面ごとに1行の教師候補（JSON Lines）へ変換する"
  },
  "処理": [
    "オプションの来歴と事前確率の組み合わせを検査する",
    "木を検証し、ルートからの深さを求める",
    "辺を持つ局面ノードだけを、木の並び順で1レコードにする",
    "各行を改行で終える"
  ],
  "引数": {
    "tree": "出力する探索木（空木なら空文字列を返す）",
    "options": "来歴と事前確率の供給元"
  },
  "戻り値": {
    "jsonl": "UTF-8の JSON Lines。1行が1局面の教師候補"
  },
  "副作用": {
    "なし": "木とオプションを変更しない"
  },
  "エラー": {
    "invalid_argument": "来歴の空・不整合、事前確率の不正、不正なUTF-8、木の不整合"
  },
  "補足": [
    "候補の無い葉は教師にならないため出力しない",
    "レコードの形式は doc/training/TUNED_TREE_TEACHER_EXPORT_V1.md の規則に従う"
  ]
}
*/
std::string export_teacher_jsonl(const PureTree& tree, const TeacherExportOptions& options) {
    check_options(options);
    kadoka::shogi::tree::validate_pure_tree(tree);
    if (!tree.root_node_id().has_value()) {
        return std::string{};
    }

    const auto depths = depth_from_root(tree);
    // 親ノードごとに出る辺を、木の並び順で集める
    std::unordered_map<std::string, std::vector<const PureTreeEdge*>> candidates_by_parent;
    for (const auto& edge : tree.edges()) {
        candidates_by_parent[edge.parent_node_id].push_back(&edge);
    }

    std::string out;
    for (const auto& node : tree.nodes()) {
        const auto found = candidates_by_parent.find(node.id);
        // 候補の無い葉は教師にならないため飛ばす
        if (found == candidates_by_parent.end() || found->second.empty()) {
            continue;
        }
        const auto depth = depths.find(node.id);
        if (depth == depths.end()) {
            // 検証済みの木ではルートから到達するため、ここには来ない
            throw std::invalid_argument("teacher export node is not reachable from root");
        }
        out += render_record(tree, node, found->second, depth->second, options);
        out += "\n";
    }
    return out;
}

/*
{
  "責務": {
    "write_teacher_jsonl": "教師候補のJSON Linesを出力ストリームへ書き込み、書き込みの成否を確かめる"
  },
  "処理": [
    "export_teacher_jsonl で文字列を作る",
    "文字列を出力ストリームへ書き込む",
    "ストリームの状態を確認し、失敗なら例外を送出する"
  ],
  "引数": {
    "out": "書き込み先の出力ストリーム",
    "tree": "出力する探索木",
    "options": "来歴と事前確率の供給元"
  },
  "戻り値": {},
  "副作用": {
    "out": "教師候補の行を末尾へ書き込む"
  },
  "エラー": {
    "invalid_argument": "export_teacher_jsonl と同じ条件",
    "std::runtime_error": "書き込みに失敗した（ストリームの状態が不正）"
  }
}
*/
void write_teacher_jsonl(std::ostream& out, const PureTree& tree, const TeacherExportOptions& options) {
    const std::string text = export_teacher_jsonl(tree, options);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.flush();
    if (!out) {
        throw std::runtime_error("failed to write teacher JSONL");
    }
}

} // namespace kadoka::tuned_tree
