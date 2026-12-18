#include "kadoka/expert_iteration/merry_bridge.hpp"

#include <cstring>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace kadoka::expert_iteration {

namespace {

// {
//   "責務": "タブと改行を含まないよう escape する",
//   "引数": {"text": "元の文字列"},
//   "戻り値": "escape 済みの文字列"
// }
std::string escape_field(const std::string& text) {
    std::string out;
    for (char c : text) {
        if (c == '\\')
            out += "\\\\";
        else if (c == '\t')
            out += "\\t";
        else if (c == '\n')
            out += "\\n";
        else
            out += c;
    }
    return out;
}

// {
//   "責務": "escape_field の逆変換を行う",
//   "引数": {"text": "escape 済みの文字列"},
//   "戻り値": "元の文字列"
// }
std::string unescape_field(const std::string& text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            const char next = text[++i];
            out += (next == 't') ? '\t' : (next == 'n') ? '\n' : next;
        } else {
            out += text[i];
        }
    }
    return out;
}

// {
//   "責務": "1行をタブで区切った列にする",
//   "引数": {"line": "1行"},
//   "戻り値": "列（escape 済みのまま）"
// }
std::vector<std::string> columns(const std::string& line) {
    std::vector<std::string> cols;
    std::string cur;
    for (char c : line) {
        if (c == '\t') {
            cols.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    cols.push_back(cur);
    return cols;
}

// {
//   "責務": "倍精度の値を、往復できる桁数の文字列にする",
//   "引数": {"value": "値"},
//   "戻り値": "文字列"
// }
std::string num(double value) {
    std::ostringstream out;
    out << std::setprecision(17) << value;
    return out.str();
}

// {
//   "責務": "float のビット列を16進8桁で表す",
//   "引数": {"value": "値"},
//   "戻り値": "16進8桁"
// }
std::string float_hex(float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    std::ostringstream out;
    out << std::hex << std::setw(8) << std::setfill('0') << bits;
    return out.str();
}

// {
//   "責務": "16進8桁のビット列を float に戻す",
//   "引数": {"hex": "16進文字列"},
//   "戻り値": "float"
// }
float hex_float(const std::string& hex) {
    const std::uint32_t bits = static_cast<std::uint32_t>(std::stoul(hex, nullptr, 16));
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

} // namespace

/*
{
  "責務": "依頼を、タブ区切りの行の形式へ符号化する",
  "処理": ["1: 見出し行を書く", "2: 局面・ノード・世代を1行ずつ書く"],
  "引数": {"request": "依頼"},
  "戻り値": "符号化した文字列"
}
*/
std::string encode_teacher_request(const TeacherRequest& request) {
    std::ostringstream out;
    out << "KADOKA_EXIT_REQUEST_V1\n";
    out << "position\t" << escape_field(request.position_key) << '\n';
    out << "nodes\t" << request.nodes << '\n';
    out << "generation\t" << request.generation_id << '\n';
    return out.str();
}

/*
{
  "責務": "サンプルを、メリースライムの応答の行形式へ符号化する",
  "処理": ["1: 見出しと識別子を書く", "2: 特徴量をビット列で書く", "3: 教師情報と候補を書く"],
  "引数": {"sample": "符号化するサンプル"},
  "戻り値": "符号化した文字列"
}
*/
std::string encode_teacher_response(const ExItSample& sample) {
    std::ostringstream out;
    out << "KADOKA_EXIT_RESPONSE_V1\n";
    out << "position\t" << escape_field(sample.position_key) << '\n';
    out << "league\t" << escape_field(sample.league_id) << '\n';
    out << "participant\t" << escape_field(sample.participant_id) << '\n';
    out << "features";
    for (float f : sample.features)
        out << '\t' << float_hex(f);
    out << '\n';
    out << "value\t" << num(sample.value_target) << '\n';
    out << "result\t" << (sample.game_result ? num(*sample.game_result) : std::string("-")) << '\n';
    const TeacherProvenance& p = sample.provenance;
    out << "teacher\t" << escape_field(p.teacher_id) << '\t' << escape_field(p.teacher_version) << '\t'
        << escape_field(p.config_hash) << '\t' << p.depth << '\t' << p.nodes << '\t' << p.time_ms << '\t'
        << num(p.confidence) << '\t' << num(p.disagreement) << '\t' << (p.forced ? 1 : 0) << '\n';
    for (const CandidateTarget& c : sample.candidates) {
        out << "cand\t" << c.action_index << '\t' << escape_field(c.action) << '\t' << num(c.visits) << '\t' << num(c.q)
            << '\n';
    }
    return out.str();
}

/*
{
  "責務": "メリースライムの応答を復号し、Expert Iteration の検証（形式・範囲・方策空間）を通す",
  "処理": ["1: 見出しを確かめる", "2: 行を読み、未知の行を失敗にする", "3: 必須の行の有無を確かめる", "4: validate_sample で検証する"],
  "引数": {"text": "応答の文字列", "policy_size": "方策空間の大きさ", "feature_dim": "特徴量の次元"},
  "戻り値": "復号結果"
}
*/
DecodeResult decode_teacher_response(const std::string& text, std::size_t policy_size, std::size_t feature_dim) {
    DecodeResult result;
    auto fail = [&result](const std::string& reason) {
        result.ok = false;
        result.error = reason;
        return result;
    };

    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line != "KADOKA_EXIT_RESPONSE_V1")
        return fail("bad_header");

    ExItSample sample;
    bool has_position = false, has_league = false, has_participant = false, has_features = false;
    bool has_value = false, has_teacher = false;
    try {
        while (std::getline(in, line)) {
            const std::vector<std::string> cols = columns(line);
            const std::string& key = cols[0];
            if (key.empty())
                continue;
            if (key == "position" && cols.size() == 2) {
                sample.position_key = unescape_field(cols[1]);
                has_position = true;
            } else if (key == "league" && cols.size() == 2) {
                sample.league_id = unescape_field(cols[1]);
                has_league = true;
            } else if (key == "participant" && cols.size() == 2) {
                sample.participant_id = unescape_field(cols[1]);
                has_participant = true;
            } else if (key == "features") {
                for (std::size_t i = 1; i < cols.size(); ++i)
                    sample.features.push_back(hex_float(cols[i]));
                has_features = true;
            } else if (key == "value" && cols.size() == 2) {
                sample.value_target = std::stod(cols[1]);
                has_value = true;
            } else if (key == "result" && cols.size() == 2) {
                if (cols[1] != "-")
                    sample.game_result = std::stod(cols[1]);
            } else if (key == "teacher" && cols.size() == 10) {
                sample.provenance.teacher_id = unescape_field(cols[1]);
                sample.provenance.teacher_version = unescape_field(cols[2]);
                sample.provenance.config_hash = unescape_field(cols[3]);
                sample.provenance.depth = static_cast<std::uint32_t>(std::stoul(cols[4]));
                sample.provenance.nodes = std::stoull(cols[5]);
                sample.provenance.time_ms = std::stoull(cols[6]);
                sample.provenance.confidence = std::stod(cols[7]);
                sample.provenance.disagreement = std::stod(cols[8]);
                sample.provenance.forced = cols[9] == "1";
                has_teacher = true;
            } else if (key == "cand" && cols.size() == 5) {
                CandidateTarget c;
                c.action_index = static_cast<std::uint32_t>(std::stoul(cols[1]));
                c.action = unescape_field(cols[2]);
                c.visits = std::stod(cols[3]);
                c.q = std::stod(cols[4]);
                sample.candidates.push_back(c);
            } else {
                return fail("bad_line:" + key);
            }
        }
    } catch (const std::exception&) {
        return fail("bad_number");
    }
    if (!has_position)
        return fail("missing_position");
    if (!has_league)
        return fail("missing_league");
    if (!has_participant)
        return fail("missing_participant");
    if (!has_features)
        return fail("missing_features");
    if (!has_value)
        return fail("missing_value");
    if (!has_teacher)
        return fail("missing_teacher");

    const ValidationResult valid = validate_sample(sample, policy_size, feature_dim);
    if (!valid.ok)
        return fail(valid.reason);
    result.ok = true;
    result.sample = sample;
    return result;
}

/*
{
  "責務": "Student の記述を、教師ルーターが選べる教師の候補へ変換する",
  "処理": ["1: expert_id を teacher_id にする", "2: 費用と精度を写す"],
  "引数": {"expert": "Student の記述"},
  "戻り値": "教師の候補"
}
*/
TeacherOption to_teacher_option(const CheapExpertDescriptor& expert) {
    TeacherOption option;
    option.teacher_id = expert.expert_id;
    option.accuracy = expert.accuracy;
    option.cost_ms = expert.cost_ms;
    return option;
}

} // namespace kadoka::expert_iteration
