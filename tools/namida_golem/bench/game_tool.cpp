// 涙のハートゴーレム（#309）: game tree を JSON に書き出し、外部の戦略の搾取可能性を C++ の最良応答で測る道具。
// 使い方:
//   namida_golem_game_tool tree <game>                 ... game tree を標準出力へ JSON で書く
//   namida_golem_game_tool eval <game> <profile_file>  ... 戦略ファイル（行ごとに「情報集合キー<TAB>確率 確率 ...」）の搾取可能性を書く
//   namida_golem_game_tool select <game> [budget]      ... そのゲーム自身で割引指数を自動選択し、discount_selection_json を書く（既定の budget は 20000 ノード訪問、#309）
// 用途: Python の Deep CFR が使う game tree の供給と、Python 側の搾取可能性の独立な照合。

#include "kadoka/namida_golem/extensive_game.hpp"
#include "kadoka/namida_golem/extra_games.hpp"
#include "kadoka/namida_golem/generic_cfr.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using namespace kadoka::namida_golem;

namespace {

// {
//   責務: [make_named: 名前からゲームの規則を作る],
//   引数: [name: ゲーム名]
//   戻り値: [規則。知らない名前は nullptr]
// }
std::unique_ptr<GameRules> make_named(const std::string& name) {
    if (name == "kuhn") {
        return make_kuhn_rules();
    }
    if (name == "leduc") {
        return make_leduc_rules();
    }
    if (name == "kuhn4") {
        return make_kuhn_n_rules(4);
    }
    if (name == "kuhn5") {
        return make_kuhn_n_rules(5);
    }
    if (name == "goofspiel4") {
        return make_goofspiel_rules(4);
    }
    if (name == "liars_dice3") {
        return make_liars_dice_rules(3);
    }
    if (name == "liars_dice4") {
        return make_liars_dice_rules(4);
    }
    return nullptr;
}

// {
//   責務: [json_string: 文字列を JSON の文字列リテラルにする（キーと行動ラベルは ASCII の印字文字だけ）],
//   引数: [text: 元の文字列]
//   戻り値: [引用符付きの文字列]
// }
std::string json_string(const std::string& text) {
    std::string out = "\"";
    for (char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
        }
        out += c;
    }
    return out + "\"";
}

// {
//   責務: [write_tree: game tree を JSON で標準出力へ書く],
//   引数: [game: 対象の game tree]
//   副作用: [標準出力へ書く]
// }
void write_tree(const ExplicitGame& game) {
    std::printf("{\"name\":%s,\"adapter_version\":%s,\"fingerprint\":%s,\n", json_string(game.name).c_str(),
                json_string(game.adapter_version).c_str(), json_string(game_fingerprint(game)).c_str());
    std::printf("\"infosets\":[\n");
    for (std::size_t i = 0; i < game.infosets.size(); ++i) {
        const InfosetInfo& info = game.infosets[i];
        std::printf("{\"key\":%s,\"player\":%d,\"actions\":[", json_string(info.key).c_str(), info.player);
        for (std::size_t a = 0; a < info.actions.size(); ++a) {
            std::printf("%s%s", a == 0 ? "" : ",", json_string(info.actions[a]).c_str());
        }
        std::printf("]}%s\n", i + 1 == game.infosets.size() ? "" : ",");
    }
    std::printf("],\n\"nodes\":[\n");
    for (std::size_t i = 0; i < game.nodes.size(); ++i) {
        const GameNode& n = game.nodes[i];
        const char* kind = n.kind == GameNode::Kind::terminal ? "T" : (n.kind == GameNode::Kind::chance ? "C" : "D");
        std::printf("{\"k\":\"%s\",\"p\":%d,\"i\":%d,\"c\":[", kind, n.player, n.infoset);
        for (std::size_t c = 0; c < n.children.size(); ++c) {
            std::printf("%s%d", c == 0 ? "" : ",", n.children[c]);
        }
        std::printf("],\"pr\":[");
        for (std::size_t c = 0; c < n.probabilities.size(); ++c) {
            std::printf("%s%.17g", c == 0 ? "" : ",", n.probabilities[c]);
        }
        std::printf("],\"u\":[%.17g,%.17g]}%s\n", n.utility[0], n.utility[1], i + 1 == game.nodes.size() ? "" : ",");
    }
    std::printf("]}\n");
}

// {
//   責務: [read_profile: 戦略ファイルを読み、game の情報集合の順に並べた戦略の組を作る],
//   引数: [game: 対象の game tree] [path: 戦略ファイル] [error: 失敗理由の出力先]
//   戻り値: [戦略の組。キーの欠落・行動数の不一致・確率の和が1でないものがあれば空]
// }
std::vector<std::vector<double>> read_profile(const ExplicitGame& game, const std::string& path, std::string* error) {
    std::ifstream in(path);
    std::map<std::string, std::vector<double>> table;
    std::string line;
    while (std::getline(in, line)) {
        const std::size_t tab = line.find('\t');
        if (tab == std::string::npos) {
            continue;
        }
        std::istringstream values(line.substr(tab + 1));
        std::vector<double> sigma;
        double v = 0.0;
        while (values >> v) {
            sigma.push_back(v);
        }
        table[line.substr(0, tab)] = sigma;
    }
    std::vector<std::vector<double>> profile;
    for (const InfosetInfo& info : game.infosets) {
        const auto it = table.find(info.key);
        if (it == table.end() || it->second.size() != info.actions.size()) {
            *error = "戦略が無い、または行動数が違う情報集合: " + info.key;
            return {};
        }
        double sum = 0.0;
        for (double v : it->second) {
            sum += v;
        }
        if (sum < 0.999999 || sum > 1.000001) {
            *error = "確率の和が1でない情報集合: " + info.key;
            return {};
        }
        profile.push_back(it->second);
    }
    return profile;
}

} // namespace

// {
//   責務: [main: tree または eval を実行する],
//   戻り値: [0 は成功、1 は引数・読込・照合の失敗]
// }
int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s tree <game> | eval <game> <profile_file> | select <game> [budget]\n", argv[0]);
        return 1;
    }
    const std::string command = argv[1];
    auto rules = make_named(argv[2]);
    if (!rules) {
        std::fprintf(stderr, "unknown game: %s\n", argv[2]);
        return 1;
    }
    std::string error;
    auto built = build_explicit_game(*rules, &error);
    if (!built) {
        std::fprintf(stderr, "build failed: %s\n", error.c_str());
        return 1;
    }
    if (command == "tree") {
        write_tree(*built);
        return 0;
    }
    if (command == "select") {
        const std::uint64_t budget = argc >= 4 ? std::strtoull(argv[3], nullptr, 10) : 20000;
        if (budget == 0) {
            std::fprintf(stderr, "budget は1以上です\n");
            return 1;
        }
        const auto game = std::make_shared<const ExplicitGame>(std::move(*built));
        const auto selection = select_discount_params(game, {}, budget);
        std::printf("%s\n", discount_selection_json(selection, game->name).c_str());
        return 0;
    }
    if (command == "eval" && argc >= 4) {
        const auto profile = read_profile(*built, argv[3], &error);
        if (profile.empty()) {
            std::fprintf(stderr, "profile failed: %s\n", error.c_str());
            return 1;
        }
        const auto values = evaluate_profile(*built, profile);
        const double br0 = best_response_value(*built, profile, 0);
        const double br1 = best_response_value(*built, profile, 1);
        std::printf("{\"game\":\"%s\",\"exploitability\":%.12e,\"value_p0\":%.12e,\"br0\":%.12e,\"br1\":%.12e}\n",
                    built->name.c_str(), ((br0 - values[0]) + (br1 - values[1])) / 2.0, values[0], br0, br1);
        return 0;
    }
    std::fprintf(stderr, "bad command\n");
    return 1;
}
