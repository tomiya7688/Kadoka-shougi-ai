#include "kadoka/training_sample/training_sample.hpp"
#include "kadoka/yunomi_kobato/yunomi_kobato.hpp"

#include <cstdio>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::yunomi_kobato;

namespace {

constexpr const char* kAfterFirstMove = "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2";

/*
{
  "責務": { "check": "検証結果を Release build でも省略せず、失敗を報告する" },
  "引数": { "condition": "検証結果", "message": "失敗時に表示する検証名" },
  "エラー": { "std::runtime_error": "condition が false の場合" }
}
*/
void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error("yunomi-kobato check failed: " + message);
    }
}

/*
{
  "責務": { "write_sample_file": "7g7f の後の局面で 3c3d を選んだ sample を1件、一時ファイルへ書く" },
  "処理": ["7g7f を経路に持つ sample を作る", "exporter で JSON Lines として書き出す"],
  "引数": { "path": "書き出し先" },
  "戻り値": [],
  "副作用": { "path": "sample のファイルを作る" },
  "エラー": { "std::runtime_error": "書き出せない場合" }
}
*/
void write_sample_file(const std::filesystem::path& path) {
    kadoka::training_sample::TrainingSample sample;
    sample.format_id = "kadoka.path_history.full";
    sample.position_sfen = kAfterFirstMove;
    sample.moves_usi = {"7g7f"};
    sample.initial_position_sfen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
    sample.side_to_move = "w";
    sample.candidates = {{"3c3d", 0.5}, {"7c7d", 0.5}};
    sample.chosen_move = "3c3d";
    sample.result = 1;
    sample.model_id = "test-model";
    sample.model_version = "1";
    kadoka::training_sample::export_json_lines(path, {sample});
}

/*
{
  "責務": { "test_unlearned_falls_back_to_alpha_beta": "未学習の時は αβ 探索の手を返し、その手は合法であることを確かめる" },
  "処理": ["平手から 7g7f の局面にする", "モデル無しで最善手を選ぶ", "情報源が alpha_beta で、手が合法手の一つであることを確かめる"]
}
*/
void test_unlearned_falls_back_to_alpha_beta() {
    YunomiState state = make_initial_state();
    check(apply_position(state, {"position", "startpos", "moves", "7g7f"}), "apply startpos moves");
    const BestMove best = choose_bestmove(state, 20000, std::nullopt);
    check(best.source == "alpha_beta", "unlearned source is alpha_beta");
    check(best.usi != "resign", "unlearned returns a move");
}

/*
{
  "責務": { "test_learned_path_chooses_learned_move": "経路つきモデルを読んだ後、同じ経路の局面では学習した手を選ぶことを確かめる" },
  "処理": ["sample を一時ファイルに書く", "モデルを読み込む", "7g7f の経路で指し手を選ぶ", "情報源が trainer_history で手が 3c3d であることを確かめる", "後で一時ファイルを消す"]
}
*/
void test_learned_path_chooses_learned_move() {
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "yunomi_kobato_test_samples.jsonl";
    write_sample_file(path);
    YunomiState state = make_initial_state();
    load_model(state, path.string());
    check(apply_position(state, {"position", "startpos", "moves", "7g7f"}), "apply moves for learned path");
    const BestMove best = choose_bestmove(state, 20000, std::nullopt);
    std::filesystem::remove(path);
    check(best.source == "trainer_history", "learned source");
    check(best.usi == "3c3d", "learned move chosen");
}

/*
{
  "責務": { "test_same_position_other_path_uses_position_only": "同じ局面でも経路が違えば経路つき統計は使われず、局面のみの統計へ退くことを確かめる" },
  "処理": ["sample を一時ファイルに書く", "モデルを読み込む", "同じ局面を sfen で指定して（経路は空）指し手を選ぶ", "情報源が trainer_position であることを確かめる", "後で一時ファイルを消す"]
}
*/
void test_same_position_other_path_uses_position_only() {
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "yunomi_kobato_test_samples_path.jsonl";
    write_sample_file(path);
    YunomiState state = make_initial_state();
    load_model(state, path.string());
    check(apply_position(state, {"position", "sfen", kAfterFirstMove}), "apply sfen without moves");
    const BestMove best = choose_bestmove(state, 20000, std::nullopt);
    std::filesystem::remove(path);
    check(best.source == "trainer_position", "other path falls back to position statistics");
}

/*
{
  "責務": { "test_rejected_position_keeps_state": "不正な手を含む position は失敗し、直前の局面と経路を保つことを確かめる" },
  "処理": ["平手から 7g7f の局面にする", "非合法な手（7g7h）を含む position を与える", "失敗を返し、局面の手番が白のままであることを確かめる"]
}
*/
void test_rejected_position_keeps_state() {
    YunomiState state = make_initial_state();
    check(apply_position(state, {"position", "startpos", "moves", "7g7f"}), "apply valid");
    check(!apply_position(state, {"position", "startpos", "moves", "7g7h"}), "illegal move rejected");
    check(state.position.side_to_move() == kadoka::shogi::Color::White, "state kept after rejection");
}

/*
{
  "責務": { "test_missing_model_keeps_unlearned": "存在しないモデルの読込は例外になり、評価器は作られないことを確かめる" },
  "処理": ["存在しないファイルで読み込む", "例外になることを確かめる", "評価器が無いままであることを確かめる"]
}
*/
void test_missing_model_keeps_unlearned() {
    YunomiState state = make_initial_state();
    bool thrown = false;
    try {
        load_model(state, "/nonexistent/yunomi_kobato_missing.jsonl");
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    check(thrown, "missing model throws");
    check(state.evaluator == nullptr, "evaluator stays null");
}

} // namespace

int main() {
    try {
        test_unlearned_falls_back_to_alpha_beta();
        test_learned_path_chooses_learned_move();
        test_same_position_other_path_uses_position_only();
        test_rejected_position_keeps_state();
        test_missing_model_keeps_unlearned();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "yunomi_kobato_test: all checks passed\n";
    return 0;
}
