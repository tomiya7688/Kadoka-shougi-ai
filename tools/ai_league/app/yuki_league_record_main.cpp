// {
//   責務: [kadoka_yuki_league_record: USI 対局の games.jsonl を、ユキムラの登録記録の個体として League の rating に記録する（#517）],
//   補足: [状態フォルダの participants.txt・rating.txt・imports.txt を更新する。同時実行には対応しない]
// }

#include "kadoka/best/yuki_participant.hpp"
#include "kadoka/league/usi_import.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

namespace best = kadoka::best;
namespace league = kadoka::league;

// {
//   責務: [read_file: ファイル全体を文字列として読む],
//   引数: [path: 読むファイル],
//   戻り値: [内容],
//   処理: [1: 2進で開いて全体を読む],
//   エラー: [開けない場合は std::runtime_error]
// }
std::string read_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("cannot read " + path.string());
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

// {
//   責務: [write_file: 一時ファイルへ書いてから置き換える],
//   引数: [path: 書き込み先] [content: 内容],
//   戻り値: [なし],
//   処理: [1: path.tmp へ書く 2: rename で置き換える],
//   エラー: [書けない場合は例外]
// }
void write_file(const std::filesystem::path& path, const std::string& content) {
    auto temporary = path;
    temporary += ".tmp";
    {
        std::ofstream output(temporary, std::ios::binary);
        output << content;
        output.flush();
        if (!output)
            throw std::runtime_error("cannot write " + temporary.string());
    }
    std::filesystem::rename(temporary, path);
}

// {
//   責務: [resolve: 指定が登録簿の model_version なら個体を登録し、登録済みの個体 ID ならそのまま返す],
//   引数: [name: model_version または sha256: で始まる個体 ID] [pool: 登録記録の一覧] [registry: League の参加者],
//   戻り値: [個体 ID],
//   処理: [1: 登録済み ID を探す 2: 無ければ pool の model_version と照合して個体を作り、未登録なら登録する],
//   エラー: [どちらにも無ければ std::invalid_argument]
// }
best::ParticipantId resolve(const std::string& name, const std::vector<best::YukiPoolEntry>& pool,
                            best::ParticipantRegistry& registry) {
    if (registry.find({name}) != nullptr)
        return {name};
    for (const auto& entry : pool) {
        if (best::yuki_model_version(entry.weight_sha256) != name)
            continue;
        const auto participant = best::make_yuki_participant(entry);
        if (registry.find(participant.id) == nullptr)
            registry.register_participant(participant);
        return participant.id;
    }
    throw std::invalid_argument("unknown participant: " + name);
}

// {
//   責務: [run: 引数の対局記録を League の状態へ反映する],
//   引数: [options: --pool・--candidate・--opponent・--games・--state の値],
//   戻り値: [なし],
//   処理: [1: 参加者と rating を読む 2: 同じ games.jsonl の二重反映を拒否する 3: 結果を反映する 4: participants・imports・rating の順に保存する]
// }
void run(const std::map<std::string, std::string>& options) {
    const std::filesystem::path state = options.at("--state");
    const auto pool = best::parse_yuki_pool_registry(read_file(options.at("--pool")));
    const auto participants_path = state / "participants.txt";
    const auto rating_path = state / "rating.txt";
    const auto imports_path = state / "imports.txt";

    best::ParticipantRegistry registry;
    if (std::filesystem::exists(participants_path))
        registry = best::deserialize_registry(read_file(participants_path));
    const auto candidate = resolve(options.at("--candidate"), pool, registry);
    const auto opponent = resolve(options.at("--opponent"), pool, registry);

    std::optional<league::RatingStore> previous;
    if (std::filesystem::exists(rating_path))
        previous = league::deserialize_rating_store(read_file(rating_path));
    const std::size_t recorded = previous ? previous->history().size() : 0;

    const auto document = read_file(options.at("--games"));
    const auto games = league::parse_usi_games(document);
    const auto digest = best::compute_config_hash({{"games", document}});
    // imports.txt の行は「対局記録の hash」と「反映後の総局数」。rating の保存前に中断した行は総局数で見分ける。
    std::string imports = std::filesystem::exists(imports_path) ? read_file(imports_path) : std::string();
    std::istringstream lines(imports);
    std::string seen;
    std::size_t total = 0;
    while (lines >> seen >> total) {
        if (seen == digest && total <= recorded)
            throw std::invalid_argument("this games.jsonl is already recorded");
    }

    const auto store = league::apply_usi_games(previous ? &*previous : nullptr, registry, candidate, opponent, games);
    std::filesystem::create_directories(state);
    write_file(participants_path, best::serialize_registry(registry));
    write_file(imports_path, imports + digest + " " + std::to_string(store.history().size()) + "\n");
    write_file(rating_path, league::serialize_rating_store(store));

    for (const auto& id : {candidate, opponent}) {
        const auto* snapshot = store.find(id);
        std::cout << id.value << " rating=" << snapshot->rating << " rd=" << snapshot->uncertainty
                  << " games=" << snapshot->games << '\n';
    }
}

} // namespace

// {
//   責務: [main: 引数を読んで run を呼び、成否を終了コードにする],
//   引数: [argc・argv: コマンドライン],
//   戻り値: [成功 0、入力や保存の失敗 1、引数の形式の誤り 2],
//   処理: [1: 名前と値の組を読む 2: 必須の5引数を確かめる 3: run を呼ぶ]
// }
int main(int argc, char** argv) {
    const char* const required[] = {"--pool", "--candidate", "--opponent", "--games", "--state"};
    std::map<std::string, std::string> options;
    for (int index = 1; index + 1 < argc; index += 2)
        options[argv[index]] = argv[index + 1];
    const bool complete = argc == 11 && std::all_of(std::begin(required), std::end(required),
                                                    [&options](const char* name) { return options.contains(name); });
    if (!complete) {
        std::cerr << "usage: kadoka_yuki_league_record --pool FILE --candidate VERSION --opponent VERSION_OR_ID"
                     " --games FILE --state DIR\n";
        return 2;
    }
    try {
        run(options);
    } catch (const std::exception& error) {
        std::cerr << "kadoka_yuki_league_record: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
