#include "kadoka/expert_iteration/gate.hpp"
#include "kadoka/expert_iteration/merry_bridge.hpp"
#include "kadoka/expert_iteration/sample.hpp"

#include <cstdint>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

const char* const kHeader = "KADOKA_EXIT_RESPONSE_V1";

/*
{
  "責務": "カンマ区切りの文字列を列に分ける",
  "引数": {"text": "区切る文字列", "sep": "区切り文字"},
  "戻り値": "空でない要素の列"
}
*/
std::vector<std::string> split(const std::string& text, char sep) {
    std::vector<std::string> out;
    std::string cur;
    std::istringstream in(text);
    while (std::getline(in, cur, sep)) {
        if (!cur.empty())
            out.push_back(cur);
    }
    return out;
}

/*
{
  "責務": "標準入力の応答ブロックを、ヘッダ行ごとに分ける",
  "処理": ["1: 行を読む", "2: ヘッダ行で新しいブロックを始める", "3: 各ブロックを改行付きの文字列にする"],
  "引数": {"in": "入力"},
  "戻り値": "ブロックの列（元の文字列のまま）"
}
*/
std::vector<std::string> read_blocks(std::istream& in) {
    std::vector<std::string> blocks;
    std::string line;
    while (std::getline(in, line)) {
        if (line == kHeader)
            blocks.emplace_back();
        if (blocks.empty())
            continue;
        blocks.back() += line + "\n";
    }
    return blocks;
}

} // namespace

/*
{
  "責務": "応答ブロックを、自己リーグ・教師精度・品質ゲートで選別し、通ったブロックだけを標準出力へ書く（学習器への入力）",
  "処理": [
    "1: 引数（リーグID、名簿、教師精度、特徴量次元、方策次元）を読む",
    "2: 各ブロックを復号・検証し、名簿、教師精度、品質ゲートの順に拒否する",
    "3: 通ったブロックを出力し、拒否理由の件数を標準エラーへ書く"
  ],
  "引数": {
    "argv[1]": "自己リーグID",
    "argv[2]": "名簿（個体IDをカンマ区切り）",
    "argv[3]": "教師精度（教師ID=精度 を ; 区切り）",
    "argv[4]": "特徴量の次元",
    "argv[5]": "方策空間の大きさ"
  },
  "戻り値": "終了コード（0 は成功、2 は引数エラー）"
}
*/
int main(int argc, char** argv) {
    using namespace kadoka::expert_iteration;
    if (argc != 6) {
        std::cerr
            << "usage: kadoka_exit_gate <league_id> <participants,csv> <teacher=acc;...> <feature_dim> <policy_size>\n";
        return 2;
    }
    LeagueRoster roster;
    roster.league_id = argv[1];
    for (const std::string& p : split(argv[2], ','))
        roster.participants.insert(p);

    std::map<std::string, double> accuracy_of;
    for (const std::string& pair : split(argv[3], ';')) {
        const std::size_t eq = pair.find('=');
        if (eq == std::string::npos) {
            std::cerr << "bad teacher accuracy: " << pair << '\n';
            return 2;
        }
        accuracy_of[pair.substr(0, eq)] = std::stod(pair.substr(eq + 1));
    }
    const std::size_t feature_dim = std::stoul(argv[4]);
    const std::size_t policy_size = std::stoul(argv[5]);

    const std::vector<std::string> blocks = read_blocks(std::cin);
    std::map<std::string, std::size_t> rejected;
    std::size_t accepted = 0;
    const GateConfig config;
    for (const std::string& block : blocks) {
        const DecodeResult decoded = decode_teacher_response(block, policy_size, feature_dim);
        if (!decoded.ok) {
            ++rejected[decoded.error];
            continue;
        }
        const ValidationResult own = accept_for_own_league(decoded.sample, roster);
        if (!own.ok) {
            ++rejected[own.reason];
            continue;
        }
        const auto it = accuracy_of.find(decoded.sample.provenance.teacher_id);
        if (it == accuracy_of.end()) {
            ++rejected["uncalibrated_teacher"];
            continue;
        }
        const GateDecision decision =
            evaluate_teacher_sample(decoded.sample, config, it->second, policy_size, feature_dim);
        if (!decision.accepted) {
            ++rejected[decision.reject_reason];
            continue;
        }
        std::cout << block;
        ++accepted;
    }
    std::cerr << "accepted=" << accepted << " rejected=" << (blocks.size() - accepted) << '\n';
    for (const auto& r : rejected)
        std::cerr << "reject " << r.first << "=" << r.second << '\n';
    return 0;
}
