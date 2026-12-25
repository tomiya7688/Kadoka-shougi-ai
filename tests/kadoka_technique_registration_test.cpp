#include "kadoka/best/technique_registration.hpp"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {

// {
//   責務: [expect: 条件が偽なら失敗を表示して失敗数を増やす]
//   引数: [condition: 検査する条件 / message: 失敗時の表示 / failures: 失敗数]
//   戻り値: [なし]
//   副作用: [failures を増やし、標準エラーへ表示する]
//   処理: [1: 条件が偽なら表示して failures を1増やす]
// }
void expect(bool condition, const std::string& message, int& failures) {
    if (!condition) {
        ++failures;
        std::cerr << "FAILED: " << message << '\n';
    }
}

// {
//   責務: [valid_hash: テスト用の正しい形式の設定 hash を作る]
//   引数: [fill: 64桁の hex を作る文字]
//   戻り値: [sha256: 接頭辞付きの設定 hash]
//   処理: [1: 指定文字を64桁並べ、接頭辞を付ける]
// }
std::string valid_hash(char fill) {
    return "sha256:" + std::string(64, fill);
}

// {
//   責務: [pure_registration: Pure 手法の登録情報を作る]
//   引数: なし
//   戻り値: [pure.uniform_random@1 の登録情報]
//   処理: [1: 分類・層・設定 hash を埋める]
// }
kadoka::best::TechniqueRegistration pure_registration() {
    kadoka::best::TechniqueRegistration registration;
    registration.technique_id = "pure.uniform_random@1";
    registration.technique_class = kadoka::best::TechniqueClass::pure;
    registration.layer = kadoka::best::LayerType::raw;
    registration.search_config_hash = valid_hash('a');
    registration.orchestrator_config_hash = valid_hash('b');
    registration.time_control_config_hash = valid_hash('c');
    return registration;
}

// {
//   責務: [learning_registration: Learning 手法の登録情報を作る]
//   引数: なし
//   戻り値: [learning.td_lambda@1 の登録情報（checkpoint 付き）]
//   処理: [1: 分類・checkpoint・設定 hash を埋める]
// }
kadoka::best::TechniqueRegistration learning_registration() {
    kadoka::best::TechniqueRegistration registration = pure_registration();
    registration.technique_id = "learning.td_lambda@1";
    registration.technique_class = kadoka::best::TechniqueClass::learning;
    registration.checkpoint_id = "td-ckpt";
    registration.checkpoint_version = "3";
    return registration;
}

// {
//   責務: [throws_invalid: 関数が std::invalid_argument を送出するかを判定する]
//   引数: [action: 実行する処理]
//   戻り値: [invalid_argument が送出されれば true]
//   処理: [1: action を実行し、invalid_argument を捕まえたら true を返す]
// }
template <class Action> bool throws_invalid(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

} // namespace

// {
//   責務: [main: 手法の共通Pool登録 I/F を検証する]
//   引数: なし
//   戻り値: [全件合格なら0、失敗があれば1]
//   処理: [1: Pure・Learning の変換を確かめる / 2: 不正な組み合わせの拒否を確かめる / 3: Registry への登録を確かめる / 4: 制限の設定 hash が Python の変換と同じ値になることを確かめる]
// }
int main() {
    int failures = 0;

    const auto pure = kadoka::best::to_participant(pure_registration());
    expect(pure.kind == kadoka::best::ParticipantKind::classical, "pure は classical になる", failures);
    expect(pure.family == "pure", "family は technique_id の family 部分になる", failures);
    expect(pure.model_id == "pure.uniform_random", "pure の model_id は手法の識別子になる", failures);
    expect(pure.model_version == "1", "pure の model_version は版になる", failures);
    expect(!pure.id.value.empty() && pure.id.value.rfind("sha256:", 0) == 0, "ID は sha256 接頭辞付きになる", failures);

    const auto learning = kadoka::best::to_participant(learning_registration());
    expect(learning.kind == kadoka::best::ParticipantKind::experimental, "learning は experimental になる", failures);
    expect(learning.model_id == "td-ckpt" && learning.model_version == "3",
           "learning は checkpoint を model 参照にする", failures);
    expect(learning.id != pure.id, "異なる手法は異なる ID になる", failures);

    auto no_checkpoint = learning_registration();
    no_checkpoint.checkpoint_id.clear();
    expect(throws_invalid([&] { kadoka::best::to_participant(no_checkpoint); }),
           "learning で checkpoint が無い場合は拒否する", failures);

    auto pure_with_checkpoint = pure_registration();
    pure_with_checkpoint.checkpoint_id = "unexpected";
    pure_with_checkpoint.checkpoint_version = "1";
    expect(throws_invalid([&] { kadoka::best::to_participant(pure_with_checkpoint); }),
           "pure に checkpoint がある場合は拒否する", failures);

    auto bad_id = pure_registration();
    bad_id.technique_id = "pure_uniform_random@1";
    expect(throws_invalid([&] { kadoka::best::to_participant(bad_id); }), "形式の違う technique_id は拒否する",
           failures);

    auto bad_hash = pure_registration();
    bad_hash.search_config_hash = "sha256:XYZ";
    expect(throws_invalid([&] { kadoka::best::to_participant(bad_hash); }), "形式の違う設定 hash は拒否する", failures);

    kadoka::best::ParticipantRegistry registry;
    kadoka::best::register_technique(registry, pure_registration());
    kadoka::best::register_technique(registry, learning_registration());
    expect(registry.participants().size() == 2, "Registry に2件登録される", failures);
    expect(registry.find(pure.id) != nullptr, "登録した Pure を ID で探せる", failures);
    expect(registry.find(learning.id) != nullptr, "登録した Learning を ID で探せる", failures);

    // #208 の決定の例。Python の manifest_registration の試験と同じ値を使う。
    expect(kadoka::best::compute_config_hash({{"limits.node_limit", "10000"}, {"limits.time_limit_ms", "1000"}}) ==
               "sha256:7957925584117861ed81213dfb5f37a2ec58d704be1fd1facfdfc9df3240ecf9",
           "制限の設定 hash は決定の例と一致する", failures);
    expect(kadoka::best::compute_config_hash({}) ==
               "sha256:44136fa355b3678a1146ad16f7e8649e94fb4fc21fe77e8310c060f61caaff8a",
           "orchestrator がない時の設定 hash は空 map の値になる", failures);

    if (failures != 0) {
        std::cerr << failures << " 件の検査が失敗しました\n";
        return 1;
    }
    std::cout << "kadoka_technique_registration_test: OK\n";
    return 0;
}
