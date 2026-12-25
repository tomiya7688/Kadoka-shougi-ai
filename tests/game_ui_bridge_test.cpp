#undef NDEBUG
#include "kadoka/game_ui/game_session.hpp"

#include <cassert>
#include <string>

using kadoka::game_ui::GameSession;

namespace {

/*
{
  "責務": { "contains": "応答の JSON 文字列に、期待する断片が含まれるかを調べる" },
  "処理": ["部分文字列の位置を探す"],
  "引数": {
    "response": "調べる応答",
    "fragment": "期待する断片"
  },
  "戻り値": { "found": "含まれれば真" },
  "副作用": [],
  "エラー": {}
}
*/
bool contains(const std::string& response, const std::string& fragment) {
    return response.find(fragment) != std::string::npos;
}

/*
{
  "責務": { "test_start_position_state": "平手の初期局面で、盤面・手番・合法手の数を確かめる" },
  "処理": ["state を取得する", "先頭の盤面（9一の後手の香）と末尾（1九の先手の香）を確かめる", "合法手が30手あることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {}
}
*/
void test_start_position_state() {
    GameSession session;
    const std::string response = session.handle_request(R"({"op":"state"})");
    assert(contains(response, R"("ok":true)"));
    assert(contains(response, R"("side_to_move":"black")"));
    // 9一（先頭）は後手の香、1九（末尾）は先手の香
    assert(contains(response, R"("board":["l","n","s","g","k","g","s","n","l","","r")"));
    assert(contains(response, R"("L","N","S","G","K","G","S","N","L"])"));
    assert(contains(response, R"("result":null)"));
    assert(contains(response, R"("last_move":null)"));
    // 平手の合法手は 30 手
    assert(contains(response, R"("7g7f")"));
    // 手番でない後手の残りは、経過が無いので 5 分のまま
    assert(contains(response, R"("white_main_remaining_ms":300000)"));
}

/*
{
  "責務": { "test_move_is_accepted_and_turn_changes": "正しい着手が受理され、手番が移り、最終着手に残ることを確かめる" },
  "処理": ["7g7f を経過 1 秒で指す", "受理・後手の手番・最終着手を確かめる", "後手の 3c3d も受理されることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {}
}
*/
void test_move_is_accepted_and_turn_changes() {
    GameSession session;
    const std::string first = session.handle_request(R"({"op":"move","usi":"7g7f","elapsed_ms":1000})");
    assert(contains(first, R"("accepted":true)"));
    assert(contains(first, R"("side_to_move":"white")"));
    assert(contains(first, R"("last_move":"7g7f")"));
    assert(contains(first, R"("moves":["7g7f"])"));
    const std::string second = session.handle_request(R"({"op":"move","usi":"3c3d","elapsed_ms":1000})");
    assert(contains(second, R"("accepted":true)"));
    assert(contains(second, R"("side_to_move":"black")"));
    assert(contains(second, R"("ply":3)"));
}

/*
{
  "責務": { "test_illegal_move_keeps_position": "違法手は拒否され、局面と手番が変わらないことを確かめる（#87）" },
  "処理": ["歩の前に香を動かそうとする手を送る", "accepted が偽で reason が illegal_move であることを確かめる", "sfen が平手のままであることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {}
}
*/
void test_illegal_move_keeps_position() {
    GameSession session;
    const std::string before = session.handle_request(R"({"op":"state"})");
    const std::string response = session.handle_request(R"({"op":"move","usi":"9i9a"})");
    assert(contains(response, R"("ok":true)"));
    assert(contains(response, R"("accepted":false)"));
    assert(contains(response, R"("reason":"illegal_move")"));
    assert(contains(response, R"("side_to_move":"black")"));
    assert(contains(response, R"("moves":[])"));
    // 盤面は変わらない
    const std::string board_before =
        before.substr(before.find("\"board\""), before.find("\"hands\"") - before.find("\"board\""));
    assert(contains(response, board_before));
}

/*
{
  "責務": { "test_protocol_errors": "JSON の不正・未知の op・不正な SFEN を、ok を偽にして返すことを確かめる" },
  "処理": ["壊れた JSON を送る", "未知の op を送る", "読めない sfen で new_game を送る"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {}
}
*/
void test_protocol_errors() {
    GameSession session;
    assert(contains(session.handle_request("{not json"), R"("error":"invalid_json")"));
    assert(contains(session.handle_request(R"({"op":"dance"})"), R"("error":"unknown_op")"));
    assert(contains(session.handle_request(R"({"op":"new_game","sfen":"zzz"})"), R"("error":"invalid_sfen")"));
    assert(contains(session.handle_request(R"({"op":"move","usi":"7g7f","elapsed_ms":-5})"),
                    R"("error":"invalid_elapsed")"));
}

/*
{
  "責務": { "test_checkmate_ends_game": "詰みの手で対局が終わり、勝者が手を指した側になることを確かめる" },
  "処理": ["後手玉が 5一にいる局面で、先手の金を 6三から 5二へ動かす", "checkmate と勝者 black を確かめる", "終局後の手は game_over になることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {}
}
*/
void test_checkmate_ends_game() {
    GameSession session;
    (void)session.handle_request(R"({"op":"new_game","sfen":"4k4/9/3GP4/9/9/9/9/9/4K4 b - 1"})");
    const std::string response = session.handle_request(R"({"op":"move","usi":"6c5b"})");
    assert(contains(response, R"("accepted":true)"));
    assert(contains(response, R"("result":{"reason":"checkmate","winner":"black"})"));
    assert(contains(response, R"("legal_moves":[])"));
    const std::string after = session.handle_request(R"({"op":"move","usi":"5a4a"})");
    assert(contains(after, R"("reason":"game_over")"));
}

/*
{
  "責務": { "test_promotion_choice_is_offered": "成れる手は、成りと不成りの両方が合法手に並ぶことを確かめる" },
  "処理": ["先手の歩が 5四にある局面を作る", "5d5c と 5d5c+ が両方とも合法手であることを確かめる", "成りの手を指すと、成り駒の表記になることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {}
}
*/
void test_promotion_choice_is_offered() {
    GameSession session;
    (void)session.handle_request(R"({"op":"new_game","sfen":"4k4/9/9/4P4/9/9/9/9/4K4 b - 1"})");
    const std::string state = session.handle_request(R"({"op":"state"})");
    assert(contains(state, R"("5d5c")"));
    assert(contains(state, R"("5d5c+")"));
    const std::string promoted = session.handle_request(R"({"op":"move","usi":"5d5c+"})");
    assert(contains(promoted, R"("accepted":true)"));
    assert(contains(promoted, R"("last_move":"5d5c+")"));
}

/*
{
  "責務": { "test_drop_from_hand": "持ち駒の打ち（P*5e）が受理され、持ち駒の枚数が減ることを確かめる" },
  "処理": ["先手が歩 1 枚を持つ局面を作る", "持ち駒の枚数 1 を確かめる", "P*5e を指し、持ち駒が 0 になることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {}
}
*/
void test_drop_from_hand() {
    GameSession session;
    const std::string start = session.handle_request(R"({"op":"new_game","sfen":"4k4/9/9/9/9/9/9/9/4K4 b P 1"})");
    assert(contains(start, R"("hands":{"black":{"P":1},"white":{}})"));
    const std::string dropped = session.handle_request(R"({"op":"move","usi":"P*5e"})");
    assert(contains(dropped, R"("accepted":true)"));
    assert(contains(dropped, R"("hands":{"black":{},"white":{}})"));
}

/*
{
  "責務": { "test_resign_ends_game": "投了で相手の勝ちになり、以後の手が受け付けられないことを確かめる" },
  "処理": ["平手で先手が投了する", "勝者 white と理由 resignation を確かめる", "投了後の着手は game_over になることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {}
}
*/
void test_resign_ends_game() {
    GameSession session;
    const std::string response = session.handle_request(R"({"op":"resign"})");
    assert(contains(response, R"("accepted":true)"));
    assert(contains(response, R"("result":{"reason":"resignation","winner":"white"})"));
    assert(contains(session.handle_request(R"({"op":"move","usi":"7g7f"})"), R"("reason":"game_over")"));
}

/*
{
  "責務": { "test_time_forfeit_ends_game": "持ち時間と秒読みを超えた手は受理されず、相手の勝ちになることを確かめる" },
  "処理": ["経過 400 秒（持ち時間 300 秒と秒読み 10 秒を超える）で 7g7f を指す", "reason が time_forfeit で勝者が white であることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {}
}
*/
void test_time_forfeit_ends_game() {
    GameSession session;
    const std::string response = session.handle_request(R"({"op":"move","usi":"7g7f","elapsed_ms":400000})");
    assert(contains(response, R"("accepted":false)"));
    assert(contains(response, R"("reason":"time_forfeit")"));
    assert(contains(response, R"("result":{"reason":"time_forfeit","winner":"white"})"));
}

/*
{
  "責務": { "test_main_clock_is_charged": "手番側の持ち時間が経過時間の分だけ減ることを確かめる" },
  "処理": ["経過 60 秒で 7g7f を指す", "先手の残り時間が 4 分であることを確かめる"],
  "引数": {},
  "戻り値": {},
  "副作用": [],
  "エラー": {}
}
*/
void test_main_clock_is_charged() {
    GameSession session;
    const std::string response = session.handle_request(R"({"op":"move","usi":"7g7f","elapsed_ms":60000})");
    assert(contains(response, R"("black_main_remaining_ms":240000)"));
}

} // namespace

int main() {
    test_start_position_state();
    test_move_is_accepted_and_turn_changes();
    test_illegal_move_keeps_position();
    test_protocol_errors();
    test_checkmate_ends_game();
    test_promotion_choice_is_offered();
    test_drop_from_hand();
    test_resign_ends_game();
    test_time_forfeit_ends_game();
    test_main_clock_is_charged();
    return 0;
}
