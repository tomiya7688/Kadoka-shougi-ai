// {
//   責務: [kadoka_banken_nunu_bridge_test: 番犬ヌーヌーの接続（定跡候補の問い合わせ・Dataset 登録・Model 登録）が仕様どおり動くことを確かめる],
//   処理: [1: 行の分解と検査を確かめる] [2: OpeningProvider への登録と候補の返却を確かめる] [3: Registry への登録と重複・矛盾の拒否を確かめる],
//   補足: [期待値は手計算で書く（開始局面から 7g7f は合法、7g7e は不正）]
// }

#include "kadoka/banken_nunu/bridge.hpp"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

// 平手の開始局面（手番は先手）。
const char* const kStartSfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
const char* const kHash = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

// {
//   責務: [check: 期待に反した場合テストを失敗させる],
//   引数: [condition: 検証条件] [message: 失敗理由],
//   戻り値: []
// }
void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [rejects: 期待する入力拒否を確認する],
//   引数: [action: 拒否される操作],
//   戻り値: [rejected: std::invalid_argument か std::runtime_error を投げた場合 true]
// }
template <typename Action> bool rejects(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

// {
//   責務: [make_temp_dir: テスト専用の空ディレクトリを作る],
//   処理: [1: 一時領域に時刻付きの名前を作る] [2: ディレクトリを作る],
//   引数: [name: 名前の一部],
//   戻り値: [path: 作ったディレクトリ],
//   副作用: [ディレクトリを作る]
// }
std::filesystem::path make_temp_dir(const std::string& name) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    auto path = std::filesystem::temp_directory_path() / ("kadoka_bridge_" + name + "_" + std::to_string(stamp));
    std::filesystem::create_directories(path);
    return path;
}

// {
//   責務: [test_split_and_book_row: タブ分解と定跡行の検査を確かめる],
//   処理: [1: 空の項目が残ることを確かめる] [2: 項目数の不足と範囲外を拒否する] [3: 正しい行を読む],
//   引数: [],
//   戻り値: []
// }
void test_split_and_book_row() {
    check(kadoka::banken_nunu::split_tabs("a\t\tc").size() == 3, "空の項目は残すこと");
    check(rejects([] { static_cast<void>(kadoka::banken_nunu::parse_book_row("k\tsfen\t7g7f\t0.5")); }),
          "項目が 4 つは拒否すること");
    check(rejects([] { static_cast<void>(kadoka::banken_nunu::parse_book_row("k\tsfen\t7g7f\t1.5\t1")); }),
          "信頼度 1 超は拒否すること");
    check(rejects([] { static_cast<void>(kadoka::banken_nunu::parse_book_row("k\tsfen\t7g7f\t0.5\t-1")); }),
          "負の重みは拒否すること");
    check(rejects([] { static_cast<void>(kadoka::banken_nunu::parse_book_row("k\tsfen\t7g7f\tnan\t1")); }),
          "nan は拒否すること");
    const auto row = kadoka::banken_nunu::parse_book_row("start\t" + std::string(kStartSfen) + "\t7g7f\t0.75\t2");
    check(row.position_key == "start" && row.usi == "7g7f", "局面と指し手を読むこと");
    check(row.confidence == 0.75 && row.weight == 2.0, "信頼度と重みを読むこと");
}

// {
//   責務: [test_opening_provider_bridge: OpeningProvider への登録と問い合わせの行形式を確かめる],
//   処理: [1: 合法手 7g7f の候補を登録する] [2: 候補の行と END を確かめる] [3: 未登録の局面は END だけ返すことを確かめる] [4: 不正な USI は拒否する],
//   補足: [7g7f は平手の合法手。7g7e は合法手ではない]
// }
void test_opening_provider_bridge() {
    std::vector<kadoka::banken_nunu::BookRow> rows{
        kadoka::banken_nunu::parse_book_row("start\t" + std::string(kStartSfen) + "\t7g7f\t0.5\t1"),
    };
    const auto provider = kadoka::banken_nunu::build_opening_provider(rows);
    std::istringstream in("start\nunknown\n");
    std::ostringstream out;
    const auto count = kadoka::banken_nunu::answer_opening_queries(provider, in, out);
    check(count == 2, "問い合わせは 2 件のはず");
    check(out.str() == "7g7f\t0.5\t1\nEND\nEND\n", "候補の行と END の形式が違う");

    std::vector<kadoka::banken_nunu::BookRow> illegal{
        kadoka::banken_nunu::parse_book_row("start\t" + std::string(kStartSfen) + "\t7g7e\t0.5\t1"),
    };
    check(rejects([&] { static_cast<void>(kadoka::banken_nunu::build_opening_provider(illegal)); }),
          "合法手でない USI は拒否すること");
}

// {
//   責務: [test_dataset_registry_bridge: Dataset Registry への登録と重複の扱いを確かめる],
//   処理: [1: 正しい行を登録する] [2: 同じ ID は登録せず exists を返す] [3: 項目数が違う行は拒否する],
//   引数: [],
//   戻り値: []
// }
void test_dataset_registry_bridge() {
    const auto dir = make_temp_dir("dataset");
    const std::string line = "banken-nunu-test-1\tself_play\t\t\t\t\t\t0\t" + std::string(kHash) + "\t" +
                             std::string(kHash) + "\t2026-12-18T00:00:00Z\tApache-2.0\ttraining";
    std::ostringstream out;
    check(kadoka::banken_nunu::add_dataset(dir, line, out), "初回の登録は added のはず");
    check(out.str() == "added\n", "added を書くこと");
    std::ostringstream again;
    check(!kadoka::banken_nunu::add_dataset(dir, line, again), "同じ ID の再登録は行わないこと");
    check(again.str() == "exists\n", "exists を書くこと");
    check(rejects([&] {
              std::ostringstream sink;
              kadoka::banken_nunu::add_dataset(dir, "a\tb", sink);
          }),
          "項目数が違う行は拒否すること");
    std::filesystem::remove_all(dir);
}

// {
//   責務: [test_model_registry_bridge: Model Registry への登録・同内容の再登録・内容の矛盾を確かめる],
//   処理: [1: 正しい行を登録する] [2: 同内容は登録せず exists を返す] [3: 同じ版で内容が違えば拒否する],
//   引数: [],
//   戻り値: []
// }
void test_model_registry_bridge() {
    const auto dir = make_temp_dir("model");
    const std::string line = "kadoka.shogi.banken_nunu\t1\tbanken_nunu_package\tjson_package\t1\t1\t" +
                             std::string(kHash) + "\tuser_trained\tbanken-nunu-test\tApache-2.0\tcpu\t256\t1";
    std::ostringstream out;
    check(kadoka::banken_nunu::add_model(dir, line, out), "初回の登録は added のはず");
    std::ostringstream again;
    check(!kadoka::banken_nunu::add_model(dir, line, again), "同内容の再登録は行わないこと");
    check(again.str() == "exists\n", "exists を書くこと");
    const std::string changed = "kadoka.shogi.banken_nunu\t1\tbanken_nunu_package\tjson_package\t1\t1\t" +
                                std::string(kHash) + "\tuser_trained\tbanken-nunu-test\tApache-2.0\tcpu\t512\t1";
    std::ostringstream sink;
    check(rejects([&] { kadoka::banken_nunu::add_model(dir, changed, sink); }), "同じ版で内容が違えば拒否すること");
    std::filesystem::remove_all(dir);
}

} // namespace

// {
//   責務: [main: 接続の検査を順に実行し、失敗を終了コードにする],
//   処理: [1: 各検査を実行する] [2: 例外を失敗として標準エラーに書く],
//   引数: [],
//   戻り値: [0: 全て成功] [1: 失敗]
// }
int main() {
    try {
        test_split_and_book_row();
        test_opening_provider_bridge();
        test_dataset_registry_bridge();
        test_model_registry_bridge();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_banken_nunu_bridge_test: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
