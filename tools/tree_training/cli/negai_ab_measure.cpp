// {
//   責務: [negai_ab_measure: 学習前の木と学習後の木を、同じ固定相手・同じ探索予算・同じ開始局面・同じ先後入れ替えで対局させ、各側の勝敗を games.jsonl と summary.json に書く。adoption_gate の入力を作る実測用の実行ファイル（Issue #197, #428）],
//   依存: [kadoka_shogi_tree_training の自己対局・取り込み・同条件比較、kadoka_shogi_tree_strategy の UCT・PUCT]
// }

#include "kadoka/tree_strategy/tree_search_strategy.hpp"
#include "kadoka/tree_training/learning_cycle.hpp"
#include "kadoka/tree_training/tree_search_compare.hpp"
#include "kadoka/tree_training/tree_training_base.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using kadoka::tree_strategy::PuctStrategy;
using kadoka::tree_strategy::UctStrategy;
using kadoka::tree_training::ComparePlan;
using kadoka::tree_training::CompareSide;
using kadoka::tree_training::ComparisonResult;
using kadoka::tree_training::TreeTrainingBaseModel;

// {
//   責務: [CliOptions: 実測の条件（学習局数・組数・探索予算・手数上限・開始局面・seed・出力先）を保持する],
//   フィールド: [train_games: 学習後の木へ取り込む自己対局の局数] [pairs: 1側あたりの組数（1組で2局。1側の局数は2倍）] [simulations: 1手あたりの再探索回数（両側で同じ）] [max_plies: 手数上限] [opening_plies: 開始局面の無作為手数] [repetition: 1 なら千日手を Core の規則で裁定、0 なら裁定しない] [train_max_plies: 学習用の自己対局の手数上限（0なら max_plies と同じ）] [seed: 基準の乱数の種] [out_dir: games.jsonl と summary.json の出力先（必須）]
// }
struct CliOptions {
    std::uint32_t train_games{200};
    std::uint32_t pairs{100};
    std::uint32_t simulations{16};
    std::uint32_t max_plies{256};
    std::uint32_t opening_plies{4};
    std::uint32_t train_max_plies{0};
    std::uint32_t repetition{1};
    std::uint64_t seed{1};
    std::string out_dir{};
};

// {
//   責務: [parse_options: コマンドライン引数を CliOptions にする],
//   処理: [1: 引数を2つずつ読む] [2: 値の無いものと未知の引数を拒否する] [3: 数値を変換する] [4: 出力先が無ければ拒否する],
//   引数: [argc: 引数の数] [argv: 引数の列],
//   戻り値: [options: 解析結果],
//   副作用: [なし],
//   エラー: [不正な引数は std::invalid_argument]
// }
CliOptions parse_options(int argc, char** argv) {
    CliOptions options{};
    for (int index = 1; index < argc; index += 2) {
        const std::string_view key = argv[index];
        if (index + 1 >= argc)
            throw std::invalid_argument("missing value for " + std::string(key));
        const std::string value = argv[index + 1];
        if (key == "--train-games")
            options.train_games = static_cast<std::uint32_t>(std::stoul(value));
        else if (key == "--pairs")
            options.pairs = static_cast<std::uint32_t>(std::stoul(value));
        else if (key == "--simulations")
            options.simulations = static_cast<std::uint32_t>(std::stoul(value));
        else if (key == "--max-plies")
            options.max_plies = static_cast<std::uint32_t>(std::stoul(value));
        else if (key == "--opening-plies")
            options.opening_plies = static_cast<std::uint32_t>(std::stoul(value));
        else if (key == "--repetition")
            options.repetition = static_cast<std::uint32_t>(std::stoul(value));
        else if (key == "--train-max-plies")
            options.train_max_plies = static_cast<std::uint32_t>(std::stoul(value));
        else if (key == "--seed")
            options.seed = std::stoull(value);
        else if (key == "--out-dir")
            options.out_dir = value;
        else
            throw std::invalid_argument("unknown option: " + std::string(key));
    }
    if (options.out_dir.empty())
        throw std::invalid_argument("--out-dir is required");
    if (options.pairs == 0 || options.train_games == 0)
        throw std::invalid_argument("--pairs and --train-games must be positive");
    return options;
}

// {
//   責務: [ArmResult: 片側（学習前または学習後）の対局結果を、組ごとの比較結果の合計として保持する],
//   フィールド: [games: 局数] [a_win: 当該側の勝ち] [b_win: 当該側の負け] [draw: 引き分け] [games_jsonl: 1局ずつの結果行（JSON Lines。終局理由・手数・当該側の先後つき）] [distinct_starts: 異なる開始局面の数] [games_with_repeat: 同一局面が2回以上出た局数] [games_with_fourfold: 同一局面が4回以上出た局数] [reason_counts: 「終局理由/結果/当該側の先後」ごとの局数]
// }
struct ArmResult {
    std::uint64_t games{0};
    std::uint64_t a_win{0};
    std::uint64_t b_win{0};
    std::uint64_t draw{0};
    std::string games_jsonl{};
    std::map<std::string, std::uint64_t> reason_counts{};
    std::uint64_t distinct_starts{0};
    std::uint64_t games_with_repeat{0};
    std::uint64_t games_with_fourfold{0};
};

// {
//   責務: [run_arm: 片側の木を、固定相手と同じ条件で組ごとに対局させ、勝敗を集める],
//   処理: [1: 組ごとに seed を変えて compare_tree_models を1組で呼ぶ（側ごとに同じ seed を使うので対になる）] [2: 組の勝敗を1局ずつの行にする] [3: 合計を数える],
//   引数: [model: 対象の木] [side: 対象の探索方式と重み] [opponent: 固定相手の木] [opponent_side: 固定相手の探索方式と重み] [options: 実測の条件],
//   戻り値: [arm: 対局結果],
//   副作用: [なし（木は変えない）],
//   エラー: [compare_tree_models の例外をそのまま送出する]
// }
ArmResult run_arm(const TreeTrainingBaseModel& model, const CompareSide& side, const TreeTrainingBaseModel& opponent,
                  const CompareSide& opponent_side, const CliOptions& options) {
    ArmResult arm{};
    std::ostringstream lines;
    std::uint64_t record_index = 0;
    std::set<std::string> starts;
    for (std::uint32_t pair = 0; pair < options.pairs; ++pair) {
        ComparePlan plan{};
        plan.seed = options.seed + 1000 + pair;
        plan.pairs = 1;
        plan.max_plies = options.max_plies;
        plan.opening_plies = options.opening_plies;
        plan.simulations = options.simulations;
        plan.adjudicate_repetition = options.repetition != 0;
        const ComparisonResult result =
            kadoka::tree_training::compare_tree_models(model, side, opponent, opponent_side, plan);
        arm.games += result.games;
        arm.a_win += result.first_wins;
        arm.b_win += result.second_wins;
        arm.draw += result.draws;
        // 1局ずつの行にする。終局理由・手数・当該側の先後は比較の記録から書く。
        for (const auto& record : result.records) {
            const char* result_name = record.outcome == 0 ? "a_win" : (record.outcome == 1 ? "b_win" : "draw");
            const char* reason_name = kadoka::tree_training::game_end_reason_name(record.reason);
            const char* color = record.first_is_black ? "black" : "white";
            lines << "{\"game\":" << record_index++ << ",\"result\":\"" << result_name << "\",\"reason\":\""
                  << reason_name << "\",\"plies\":" << record.plies << ",\"subject_color\":\"" << color
                  << "\",\"max_position_count\":" << record.max_position_count
                  << ",\"distinct_positions\":" << record.distinct_positions << ",\"start_sfen\":\""
                  << record.start_sfen << "\"}\n";
            starts.insert(record.start_sfen);
            if (record.max_position_count >= 2)
                ++arm.games_with_repeat;
            if (record.max_position_count >= 4)
                ++arm.games_with_fourfold;
            ++arm.reason_counts[std::string(reason_name) + "/" + result_name + "/" + color];
        }
    }
    arm.games_jsonl = lines.str();
    arm.distinct_starts = starts.size();
    return arm;
}

// {
//   責務: [write_arm: 片側の結果を games.jsonl と summary.json として書き出す。adoption_gate が読む形式],
//   処理: [1: 出力先を作る] [2: games.jsonl に1局1行を書く] [3: summary.json に局数・勝ち数・内訳・終局理由の集計・識別条件を書く],
//   引数: [dir: 出力先のフォルダ] [arm: 対局結果] [name: 側の名前] [model_identity: 木の識別子] [config: 比較条件の要約（JSON 断片）],
//   戻り値: [なし],
//   副作用: [dir に games.jsonl と summary.json を作る（既存は上書き）],
//   エラー: [書き出しに失敗したら std::runtime_error]
// }
void write_arm(const std::filesystem::path& dir, const ArmResult& arm, const std::string& name,
               const std::string& model_identity, const std::string& config) {
    std::filesystem::create_directories(dir);
    {
        std::ofstream games(dir / "games.jsonl", std::ios::trunc);
        if (!games)
            throw std::runtime_error("cannot write games.jsonl: " + (dir / "games.jsonl").string());
        games << arm.games_jsonl;
    }
    {
        std::ofstream summary(dir / "summary.json", std::ios::trunc);
        if (!summary)
            throw std::runtime_error("cannot write summary.json: " + (dir / "summary.json").string());
        summary << "{\"name\":\"" << name << "\",\"model_identity\":\"" << model_identity << "\","
                << "\"games\":" << arm.games << ",\"a_win\":" << arm.a_win << ",\"b_win\":" << arm.b_win
                << ",\"draw\":" << arm.draw << ",\"distinct_starts\":" << arm.distinct_starts
                << ",\"games_with_repeat\":" << arm.games_with_repeat
                << ",\"games_with_fourfold\":" << arm.games_with_fourfold << ",\"end_reasons\":{";
        bool first_entry = true;
        for (const auto& [key, count] : arm.reason_counts) {
            summary << (first_entry ? "" : ",") << "\"" << key << "\":" << count;
            first_entry = false;
        }
        summary << "},\"condition\":" << config << "}\n";
    }
}

} // namespace

// {
//   責務: [main: 学習前（空の木）と学習後（学習局を取り込んだ木）を、同じ固定相手（空の木・UCT）と同じ条件で対局させ、2つのフォルダに結果を書く],
//   処理: [1: 引数を読む] [2: 自己対局を生成して学習後の木へ取り込む] [3: 学習前・学習後それぞれを固定相手と同条件で対局させる] [4: 各側を before・after のフォルダに書く],
//   引数: [argc: 引数の数] [argv: 引数の列]（--train-games --pairs --simulations --max-plies --opening-plies --train-max-plies --repetition --seed --out-dir）,
//   戻り値: [終了コード: 0 は成功、2 は失敗],
//   副作用: [out_dir/before と out_dir/after に games.jsonl と summary.json を書く],
//   エラー: [不正な引数・書き出しの失敗は標準エラーに出して 2 を返す]
// }
int main(int argc, char** argv) {
    try {
        const CliOptions options = parse_options(argc, argv);
        const std::string config_json =
            "{\"train_games\":" + std::to_string(options.train_games) + ",\"pairs\":" + std::to_string(options.pairs) +
            ",\"simulations\":" + std::to_string(options.simulations) +
            ",\"max_plies\":" + std::to_string(options.max_plies) +
            ",\"opening_plies\":" + std::to_string(options.opening_plies) +
            ",\"repetition\":" + std::to_string(options.repetition) + ",\"train_max_plies\":" +
            std::to_string(options.train_max_plies != 0 ? options.train_max_plies : options.max_plies) +
            ",\"seed\":" + std::to_string(options.seed) +
            ",\"opponent\":\"empty_tree_uct_1.0\",\"subject\":\"puct_1.0_before_empty_after_learned\"}";

        // 学習後の木: 自己対局を取り込んだ木（採用判定は行わず、学習の効果だけを測る）。
        kadoka::tree_training::SelfPlayConfig self_play{};
        self_play.seed = options.seed;
        self_play.games = options.train_games;
        self_play.max_plies = options.train_max_plies != 0 ? options.train_max_plies : options.max_plies;
        self_play.dataset_id = "negai_ab_train";
        self_play.game_id_prefix = "ab";
        const auto games = kadoka::tree_training::generate_self_play_games(self_play);
        TreeTrainingBaseModel learned;
        const std::size_t applied = learned.learn_games(games);
        if (applied != games.size())
            throw std::runtime_error("some training games were not applied");

        // 学習前の木: 空の木（学習前の状態）。固定相手: 空の木を UCT で指す側（学習しない）。
        const TreeTrainingBaseModel before;
        const TreeTrainingBaseModel opponent;
        const PuctStrategy puct(1.0);
        const UctStrategy uct(1.0);
        const CompareSide subject_side{"tuned", &puct, kadoka::tree_training::all_sources_weight()};
        const CompareSide opponent_side{"reference", &uct, kadoka::tree_training::all_sources_weight()};

        const ArmResult before_arm = run_arm(before, subject_side, opponent, opponent_side, options);
        const ArmResult after_arm = run_arm(learned, subject_side, opponent, opponent_side, options);

        const std::filesystem::path out(options.out_dir);
        write_arm(out / "before", before_arm, "before_learning", kadoka::tree_training::model_identity(before),
                  config_json);
        write_arm(out / "after", after_arm, "after_learning", kadoka::tree_training::model_identity(learned),
                  config_json);

        std::cout << "{\"before_games\":" << before_arm.games << ",\"before_a_win\":" << before_arm.a_win
                  << ",\"after_games\":" << after_arm.games << ",\"after_a_win\":" << after_arm.a_win
                  << ",\"learned_games_applied\":" << applied << "}\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "negai_ab_measure: " << error.what() << "\n";
        return 2;
    }
}
