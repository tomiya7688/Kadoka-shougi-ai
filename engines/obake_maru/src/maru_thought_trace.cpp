#include "kadoka/obake_maru/maru_thought_trace.hpp"

#include <cstdio>

namespace kadoka::shogi::obake_maru {
namespace {

/*
{
  "責務": { "format_double": "実数を固定小数点の文字列にする（再現可能な出力のため）" },
  "処理": ["小数点以下 6 桁の printf 形式で整形する"],
  "引数": { "value": "整形する実数" },
  "戻り値": { "text": "整形後の文字列" }
}
*/
std::string format_double(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.6f", value);
    return buffer;
}

} // namespace

/*
{
  "責務": { "json_escape": "文字列を JSON の文字列リテラルの中身として安全な形にする" },
  "処理": ["引用符・バックスラッシュ・制御文字を escape する"],
  "引数": { "text": "変換する文字列" },
  "戻り値": { "escaped": "escape 後の文字列（前後の引用符は含まない）" }
}
*/
std::string json_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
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
            // 制御文字は \u00XX の形にする
            if (static_cast<unsigned char>(c) < 0x20) {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(c));
                out += buffer;
            } else {
                out += c;
            }
            break;
        }
    }
    return out;
}

/*
{
  "責務": { "MaruThoughtTrace::mark_core_status": "指定の USI の候補へ Core の提出結果を書き込む" },
  "処理": ["USI が一致する候補を探す", "一致した候補の core_status を書き換える"],
  "引数": {
    "move_usi": "提出した指し手の USI",
    "status": "accepted または illegal"
  },
  "副作用": { "candidates": "一致する候補の core_status が変わる" }
}
*/
void MaruThoughtTrace::mark_core_status(std::string_view move_usi, std::string_view status) {
    for (MaruCandidateTrace& candidate : candidates) {
        if (candidate.move_usi == move_usi) {
            candidate.core_status = std::string(status);
        }
    }
}

/*
{
  "責務": { "MaruThoughtTrace::to_json": "思考の記録を 1 行の JSON 文字列にする" },
  "処理": [
    "版・seed・予算・決定状態を書く",
    "候補ごとの寄与を書く",
    "Fruit Thought を thought 名と理由コードで書く"
  ],
  "戻り値": { "json": "1 行の JSON 文字列" }
}
*/
std::string MaruThoughtTrace::to_json() const {
    std::string out;
    out += "{\"algorithm_version\":\"" + json_escape(algorithm_version) + "\"";
    out += ",\"config_version\":\"" + json_escape(config_version) + "\"";
    out += ",\"seed\":" + std::to_string(seed);
    out += ",\"retry_index\":" + std::to_string(retry_index);
    out += ",\"generated_count\":" + std::to_string(generated_count);
    out += ",\"scored_count\":" + std::to_string(scored_count);
    out += ",\"budget_total\":" + std::to_string(budget_total);
    out += ",\"budget_remaining\":" + std::to_string(budget_remaining);
    out += ",\"decision_status\":\"" + json_escape(decision_status) + "\"";
    out += ",\"selected_move\":\"" + json_escape(selected_move_usi) + "\"";

    // 果物の思考（予算を消費した記録）
    out += ",\"fruit_thoughts\":[";
    for (std::size_t i = 0; i < fruit_thoughts.size(); ++i) {
        const MaruFruitEvent& event = fruit_thoughts[i];
        if (i > 0) {
            out += ",";
        }
        out += "{\"thought\":\"" + fruit_thought_name(event.kind) + "\"";
        out += ",\"cost\":" + std::to_string(event.cost);
        out += ",\"paid\":" + std::to_string(event.paid);
        out += ",\"text_reason\":\"" + fruit_reason_name(event.kind) + "\"}";
    }
    out += "]";

    // 候補ごとの記録（寄与・理由・提出結果）
    out += ",\"candidates\":[";
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const MaruCandidateTrace& candidate = candidates[i];
        if (i > 0) {
            out += ",";
        }
        out += "{\"move\":\"" + json_escape(candidate.move_usi) + "\"";
        out += ",\"rejected_by_maru\":" + std::string(candidate.rejected_by_maru ? "true" : "false");
        out += ",\"scored\":" + std::string(candidate.scored ? "true" : "false");
        out += ",\"selected\":" + std::string(candidate.selected ? "true" : "false");
        out += ",\"total\":" + format_double(candidate.total);
        out += ",\"noise\":" + format_double(candidate.noise);
        out += ",\"reason\":\"" + json_escape(candidate.reason) + "\"";
        out += ",\"core_status\":\"" + json_escape(candidate.core_status) + "\"";
        out += ",\"contributions\":{";
        for (std::size_t j = 0; j < candidate.contributions.size(); ++j) {
            const MaruFeatureContribution& contribution = candidate.contributions[j];
            if (j > 0) {
                out += ",";
            }
            out += "\"" + feature_name(contribution.feature) + "\":" + format_double(contribution.value);
        }
        out += "}}";
    }
    out += "]}";
    return out;
}

} // namespace kadoka::shogi::obake_maru
