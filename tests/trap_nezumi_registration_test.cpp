#include "kadoka/best/participant_registry.hpp"
#include "kadoka/trap_nezumi/league_registration.hpp"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {

namespace best = kadoka::best;

// {
//   責務: [require: 条件が偽なら例外を投げる],
//   引数: [condition: 検証する条件], [message: 失敗時の説明],
//   副作用: [なし],
//   エラー: [condition が偽なら std::runtime_error]
// }
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [test_official_participant_registers: 公式個体が検証を通り、Registry へ登録でき、ID が安定することを確かめる],
//   処理: [1: 検証エラーが無いか確かめる] [2: Registry へ登録して検索できるか確かめる] [3: 2回作って ID が一致するか確かめる]
// }
void test_official_participant_registers() {
    const best::Participant first = kadoka::trap::official_trap_nezumi_participant();
    require(best::validate_participant(first).empty(), "公式個体の検証に通ること");
    require(first.id.value.rfind("sha256:", 0) == 0, "ID は sha256 接頭辞つき");

    best::ParticipantRegistry registry;
    registry.register_participant(first);
    require(registry.find(first.id) != nullptr, "登録後に ID で検索できること");
    require(registry.participants().size() == 1, "登録数は1");

    const best::Participant second = kadoka::trap::official_trap_nezumi_participant();
    require(second.id == first.id, "同じ設定から作った ID は一致すること");
    require(best::serialize_registry(registry).find("trap_nezumi") != std::string::npos,
            "保存形式に family が含まれること");
}

} // namespace

int main() {
    try {
        test_official_participant_registers();
    } catch (const std::exception& error) {
        std::cerr << "trap_nezumi_registration_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "trap_nezumi_registration_test passed\n";
    return 0;
}
