#include "kadoka/model_registry/model_hub_security_profile.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using kadoka::model_registry::PermissionKind;
using kadoka::model_registry::ProfileDecision;
using kadoka::model_registry::SecurityProfile;
using kadoka::model_registry::SecurityProfileError;
using kadoka::model_registry::SecurityProfileErrorCode;
using kadoka::model_registry::SecurityProfileStore;

/*
{
  "責務": {
    "g_assertions": "実行した検査の総数を数える"
  },
  "補足": [
    "テストの件数報告に使う"
  ]
}
*/
int g_assertions = 0;

/*
{
  "責務": {
    "check": "条件が偽ならテスト失敗として例外を投げ、成立したら件数を数える"
  },
  "処理": [
    "1: 検査件数を1増やす",
    "2: 偽なら理由つきで例外を投げる"
  ],
  "引数": {
    "condition": "検査結果",
    "message": "失敗時の理由"
  },
  "戻り値": {},
  "副作用": {
    "状態変更": "検査件数を増やす"
  },
  "エラー": {
    "runtime_error": "条件が偽の場合に投げる"
  }
}
*/
void check(const bool condition, const char* message) {
    ++g_assertions;
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": {
    "expect_code": "関数が指定の問題種類の SecurityProfileError を投げることを検査する"
  },
  "処理": [
    "1: 検査件数を1増やす",
    "2: 関数を実行する",
    "3: 投げられた問題種類が一致するか確認する"
  ],
  "引数": {
    "code": "期待する問題の種類",
    "action": "実行する処理",
    "message": "失敗時の理由"
  },
  "戻り値": {},
  "副作用": {
    "状態変更": "検査件数を増やす"
  },
  "エラー": {
    "runtime_error": "投げない、または別の問題種類で投げた場合に投げる"
  }
}
*/
template <typename Action> void expect_code(const SecurityProfileErrorCode code, Action&& action, const char* message) {
    ++g_assertions;
    try {
        action();
    } catch (const SecurityProfileError& error) {
        if (error.code() != code)
            throw std::runtime_error(std::string(message) + " 期待と異なる問題種類: " +
                                     std::string(kadoka::model_registry::security_profile_error_name(error.code())));
        return;
    }
    throw std::runtime_error(std::string(message) + " 例外が投げられませんでした。");
}

/*
{
  "責務": {
    "replace_once": "JSON文字列内の最初の一致を置き換え、無ければテスト失敗にする"
  },
  "処理": [
    "1: 一致位置を探す",
    "2: 無ければ例外を投げる",
    "3: 一致部分を置換する"
  ],
  "引数": {
    "json": "元のJSON文字列",
    "from": "探す文字列",
    "to": "置き換える文字列"
  },
  "戻り値": {
    "result": "置換後の文字列"
  },
  "副作用": {
    "なし": "引数を変更せず新しい文字列を返す"
  },
  "エラー": {
    "runtime_error": "一致しない場合に投げる"
  }
}
*/
std::string replace_once(const std::string& json, const std::string& from, const std::string& to) {
    const auto position = json.find(from);
    if (position == std::string::npos)
        throw std::runtime_error("フィクスチャの置換位置が見つかりません: " + from);
    std::string result = json;
    result.replace(position, from.size(), to);
    return result;
}

/*
{
  "責務": {
    "make_uniform": "6種すべてを同じ判断にしたプロファイルを作る"
  },
  "処理": [
    "1: 名前を設定する",
    "2: 6種すべてに同じ判断を入れる"
  ],
  "引数": {
    "name": "プロファイル名",
    "decision": "全権限に入れる判断"
  },
  "戻り値": {
    "profile": "作成したプロファイル"
  },
  "副作用": {
    "なし": "新しいオブジェクトを返す"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
SecurityProfile make_uniform(const std::string& name, const ProfileDecision decision) {
    SecurityProfile profile;
    profile.name = name;
    for (const auto kind : kadoka::model_registry::all_permission_kinds())
        profile.decisions[kind] = decision;
    return profile;
}

/*
{
  "責務": {
    "expect_error_from_json": "JSON読込が指定の問題種類で失敗することを検査する"
  },
  "処理": [
    "1: deserialize を実行する",
    "2: 問題種類が一致するか確認する"
  ],
  "引数": {
    "json": "読み込ませるJSON",
    "code": "期待する問題の種類",
    "message": "失敗時の理由"
  },
  "戻り値": {},
  "副作用": {
    "状態変更": "検査件数を増やす"
  },
  "エラー": {
    "runtime_error": "期待と異なる結果の場合に投げる"
  }
}
*/
void expect_error_from_json(const std::string& json, const SecurityProfileErrorCode code, const char* message) {
    expect_code(code, [&json]() { (void)SecurityProfileStore::deserialize(json); }, message);
}

/*
{
  "責務": {
    "run_file_tests": "資源上限と設定ファイルの保存・再読込を検査する"
  },
  "処理": [
    "1: 資源上限の往復と不正入力を検査する",
    "2: 一時ディレクトリで保存・再読込・初回起動・破損・保存失敗を検査する",
    "3: 件数上限まで登録した状態を保存して読み直す",
    "4: 作業用ディレクトリを消す"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": {
    "ファイル": "カレントディレクトリに作業用ディレクトリを作り、終了時に消す"
  },
  "エラー": {
    "runtime_error": "検査が失敗した場合に投げる"
  }
}
*/
void run_file_tests() {
    namespace fs = std::filesystem;
    constexpr auto kMax = std::numeric_limits<std::uint64_t>::max();

    SecurityProfileStore limited;
    SecurityProfile lab = make_uniform("lab", ProfileDecision::ask);
    lab.limits = kadoka::model_registry::ResourceLimits{4, 0, kMax};
    limited.set_profile(lab);
    limited.set_package_override("pkg.a", "lab");
    limited.set_default_profile("strict");
    const std::string json = limited.serialize();
    const auto parsed = SecurityProfileStore::deserialize(json);
    check(parsed.serialize() == json, "資源上限を含む状態はバイト単位で一致するべきです");
    check(parsed.get_profile("lab").limits == lab.limits, "資源上限が復元されるべきです");
    check(!parsed.get_profile("strict").limits.has_value(), "未設定の資源上限は nullopt のままであるべきです");
    expect_error_from_json(replace_once(json, "\"ram_mb\": 0", "\"ram_mb\": \"0\""),
                           SecurityProfileErrorCode::invalid_type, "文字列の資源上限は拒否されるべきです");
    expect_error_from_json(replace_once(json, "\"ram_mb\": 0,", ""), SecurityProfileErrorCode::missing_field,
                           "資源上限の欠落は拒否されるべきです");
    expect_error_from_json(replace_once(json, "\"ram_mb\"", "\"disk_mb\""), SecurityProfileErrorCode::unknown_field,
                           "未知の資源項目は拒否されるべきです");

    const fs::path root = "model_hub_security_profile_test_work";
    fs::remove_all(root);
    const fs::path file = root / "nested" / "settings.json";
    check(SecurityProfileStore::load(file).serialize() == SecurityProfileStore().serialize(),
          "設定ファイルが無ければ工場出荷時の状態であるべきです");
    limited.save(file);
    check(SecurityProfileStore::load(file).serialize() == json, "保存した内容を再読込できるべきです");
    limited.clear_package_override("pkg.a");
    limited.save(file);
    check(SecurityProfileStore::load(file).serialize() == limited.serialize(), "上書き保存が反映されるべきです");
    check(!fs::exists(root / "nested" / "settings.json.tmp"), "一時ファイルは残らないべきです");

    expect_code(
        SecurityProfileErrorCode::io_error, [&root]() { (void)SecurityProfileStore::load(root); },
        "ディレクトリは読み込めないべきです");
    expect_code(
        SecurityProfileErrorCode::io_error, [&limited, &root]() { limited.save(root / "nested"); },
        "ディレクトリへの保存は失敗するべきです");
    check(!fs::exists(root / "nested.tmp"), "失敗した保存の一時ファイルは残らないべきです");

    std::ofstream(file, std::ios::binary | std::ios::trunc) << "{";
    expect_code(
        SecurityProfileErrorCode::invalid_json, [&file]() { (void)SecurityProfileStore::load(file); },
        "壊れた設定は既定値に置き換えず拒否するべきです");
    std::ofstream(file, std::ios::binary | std::ios::trunc)
        << std::string(kadoka::model_registry::kMaxSecurityProfileJsonBytes + 1, ' ');
    expect_code(
        SecurityProfileErrorCode::too_large, [&file]() { (void)SecurityProfileStore::load(file); },
        "大きすぎる設定ファイルは拒否するべきです");

    SecurityProfileStore full;
    std::string name(64, 'n');
    for (std::size_t index = 0; full.list_profiles().size() < kadoka::model_registry::kMaxSecurityProfiles; ++index) {
        const std::string suffix = std::to_string(index);
        SecurityProfile profile = make_uniform(name.substr(0, 64 - suffix.size()) + suffix, ProfileDecision::allow);
        profile.limits = kadoka::model_registry::ResourceLimits{kMax, kMax, kMax};
        full.set_profile(profile);
    }
    const std::string longest = full.list_profiles().front().name;
    for (std::size_t index = 0; index < kadoka::model_registry::kMaxPackageOverrides; ++index) {
        const std::string suffix = std::to_string(index);
        full.set_package_override(name.substr(0, 64 - suffix.size()) + suffix, longest);
    }
    full.save(file);
    check(SecurityProfileStore::load(file).serialize() == full.serialize(),
          "件数上限まで登録した状態も保存・再読込できるべきです");
    fs::remove_all(root);
}

/*
{
  "責務": {
    "run_all_tests": "全検査を順に実行し、件数を返す"
  },
  "処理": [
    "1: 既定・set/get/list/reset の検査を行う",
    "2: 不正入力（権限種別・判断値・名前・JSON）の検査を行う",
    "3: JSON round-trip の検査を行う"
  ],
  "引数": {},
  "戻り値": {
    "assertions": "実行した検査の件数"
  },
  "副作用": {
    "状態変更": "検査件数を増やす"
  },
  "エラー": {
    "runtime_error": "いずれかの検査が失敗した場合に投げる"
  }
}
*/
int run_all_tests() {
    using kadoka::model_registry::decision_name;
    using kadoka::model_registry::security_profile_error_name;

    // 既定プロファイル
    SecurityProfileStore store;
    const auto builtins = store.list_profiles();
    check(builtins.size() == 3, "組み込みプロファイルは3件あるべきです");
    check(builtins[0].name == "permissive" && builtins[1].name == "standard" && builtins[2].name == "strict",
          "組み込みプロファイルは名前順に並ぶべきです");
    check(store.default_profile_name() == "standard", "既定プロファイルは standard であるべきです");
    check(store.default_profile().name == "standard", "既定プロファイルの内容が standard であるべきです");
    check(store.get_profile("strict").decisions.at(PermissionKind::network) == ProfileDecision::deny,
          "strict の network は deny であるべきです");
    check(store.get_profile("permissive").decisions.at(PermissionKind::gpu) == ProfileDecision::allow,
          "permissive の gpu は allow であるべきです");
    check(store.get_profile("standard").decisions.at(PermissionKind::child_process) == ProfileDecision::deny,
          "standard の child_process は deny であるべきです");

    // set / get / list / default
    store.set_profile(make_uniform("lab", ProfileDecision::ask));
    check(store.get_profile("lab").decisions.at(PermissionKind::gpu) == ProfileDecision::ask,
          "set した利用者プロファイルを get で取得できるべきです");
    check(store.list_profiles().size() == 4, "利用者プロファイルを加えると一覧は4件になるべきです");
    store.set_default_profile("lab");
    check(store.default_profile_name() == "lab", "既定を lab に変更できるべきです");
    expect_code(
        SecurityProfileErrorCode::unknown_profile, [&store]() { store.set_default_profile("missing"); },
        "未登録の名前を既定にすると unknown_profile であるべきです");
    expect_code(
        SecurityProfileErrorCode::unknown_profile, [&store]() { (void)store.get_profile("missing"); },
        "未登録の名前の取得は unknown_profile であるべきです");

    // reset
    store.set_profile([&store]() {
        auto profile = store.get_profile("standard");
        profile.decisions[PermissionKind::network] = ProfileDecision::allow;
        return profile;
    }());
    check(store.get_profile("standard").decisions.at(PermissionKind::network) == ProfileDecision::allow,
          "変更した組み込みプロファイルは保存されるべきです");
    store.reset_profile("standard");
    check(store.get_profile("standard").decisions.at(PermissionKind::network) == ProfileDecision::ask,
          "組み込みプロファイルの reset は工場出荷時の値に戻すべきです");
    check(store.default_profile_name() == "lab", "組み込みの reset は既定を変えないべきです");
    store.reset_profile("lab");
    check(store.list_profiles().size() == 3, "利用者プロファイルの reset は削除であるべきです");
    check(store.default_profile_name() == "standard",
          "既定の利用者プロファイルを削除すると既定は standard に戻るべきです");
    expect_code(
        SecurityProfileErrorCode::unknown_profile, [&store]() { store.reset_profile("nope"); },
        "未登録の名前の reset は unknown_profile であるべきです");
    store.set_profile(make_uniform("tmp", ProfileDecision::deny));
    store.set_default_profile("tmp");
    store.reset_all();
    check(store.list_profiles().size() == 3 && store.default_profile_name() == "standard",
          "reset_all は工場出荷時の状態に戻すべきです");

    // 不正な入力（型付きAPI）
    expect_code(
        SecurityProfileErrorCode::unknown_permission,
        [&store]() {
            auto profile = make_uniform("bad", ProfileDecision::allow);
            profile.decisions[static_cast<PermissionKind>(42)] = ProfileDecision::allow;
            store.set_profile(profile);
        },
        "未知の権限種別は unknown_permission であるべきです");
    expect_code(
        SecurityProfileErrorCode::invalid_decision,
        [&store]() {
            auto profile = make_uniform("bad", ProfileDecision::allow);
            profile.decisions[PermissionKind::network] = static_cast<ProfileDecision>(9);
            store.set_profile(profile);
        },
        "無効な判断値は invalid_decision であるべきです");
    expect_code(
        SecurityProfileErrorCode::incomplete_profile,
        [&store]() {
            SecurityProfile profile;
            profile.name = "partial";
            profile.decisions[PermissionKind::network] = ProfileDecision::allow;
            store.set_profile(profile);
        },
        "権限種別が欠けたプロファイルは incomplete_profile であるべきです");
    expect_code(
        SecurityProfileErrorCode::invalid_value,
        [&store]() { store.set_profile(make_uniform("bad name", ProfileDecision::allow)); },
        "空白を含む名前は invalid_value であるべきです");
    expect_code(
        SecurityProfileErrorCode::invalid_value,
        [&store]() { store.set_profile(make_uniform("-leading", ProfileDecision::allow)); },
        "記号で始まる名前は invalid_value であるべきです");
    expect_code(
        SecurityProfileErrorCode::invalid_value,
        [&store]() { store.set_profile(make_uniform(std::string(65, 'a'), ProfileDecision::allow)); },
        "65文字の名前は invalid_value であるべきです");
    check(store.list_profiles().size() == 3, "失敗した set は状態を変えないべきです");

    // 件数上限
    SecurityProfileStore full;
    for (std::size_t index = 0; index < 61; ++index)
        full.set_profile(make_uniform("p" + std::to_string(index), ProfileDecision::ask));
    check(full.list_profiles().size() == 64, "件数上限の直前までは登録できるべきです");
    expect_code(
        SecurityProfileErrorCode::too_many_profiles,
        [&full]() { full.set_profile(make_uniform("overflow", ProfileDecision::ask)); },
        "件数上限を超えると too_many_profiles であるべきです");

    // 直列化と復元（JSONの検査）
    const std::string json = store.serialize();
    check(json.find("\"schema\": \"kadoka.model_hub_security_profile\"") != std::string::npos,
          "schema 名は kadoka.model_hub_security_profile であるべきです");
    check(json.find("\"version\": 1") != std::string::npos, "version は 1 であるべきです");
    expect_error_from_json(replace_once(json, "\"version\": 1", "\"version\": 2"),
                           SecurityProfileErrorCode::unsupported_version, "version 2 は拒否されるべきです");
    expect_error_from_json(replace_once(json, "\"version\": 1", "\"version\": \"1\""),
                           SecurityProfileErrorCode::invalid_type, "version の文字列表記は拒否されるべきです");
    expect_error_from_json(replace_once(json, "kadoka.model_hub_security_profile", "kadoka.other"),
                           SecurityProfileErrorCode::unsupported_schema, "未知の schema は拒否されるべきです");
    expect_error_from_json(replace_once(json, "\"version\": 1", "\"version\": 1,\n  \"extra\": 1"),
                           SecurityProfileErrorCode::unknown_field, "未知の項目は拒否されるべきです");
    expect_error_from_json(replace_once(json, "\"network\": \"allow\"", "\"clipboard\": \"allow\""),
                           SecurityProfileErrorCode::unknown_permission, "未知の権限種別は拒否されるべきです");
    expect_error_from_json(replace_once(json, "\"network\": \"allow\"", "\"network\": \"maybe\""),
                           SecurityProfileErrorCode::invalid_decision, "未知の判断値は拒否されるべきです");
    expect_error_from_json(replace_once(json, "\"network\": \"allow\"", "\"network\": 1"),
                           SecurityProfileErrorCode::invalid_type, "判断の非文字列は拒否されるべきです");
    expect_error_from_json(
        replace_once(json, "\"environment\": \"allow\",\n        \"gpu\": \"allow\"\n", "\"environment\": \"allow\"\n"),
        SecurityProfileErrorCode::missing_field, "権限種別の欠落は拒否されるべきです");
    expect_error_from_json(replace_once(json, "\"name\": \"permissive\"", "\"name\": \"standard\""),
                           SecurityProfileErrorCode::duplicate_entry, "同名のプロファイルは拒否されるべきです");
    expect_error_from_json(replace_once(json, "\"gpu\": \"allow\"", "\"gpu\": \"allow\", \"network\": \"allow\""),
                           SecurityProfileErrorCode::duplicate_entry, "同じ権限種別の重複は拒否されるべきです");
    expect_error_from_json(replace_once(json, "\"default_profile\": \"standard\"", "\"default_profile\": \"ghost\""),
                           SecurityProfileErrorCode::unknown_profile, "一覧にない既定は拒否されるべきです");
    expect_error_from_json(json.substr(0, json.size() / 2), SecurityProfileErrorCode::invalid_json,
                           "途中で切れたJSONは拒否されるべきです");
    expect_error_from_json(json + " x", SecurityProfileErrorCode::invalid_json, "末尾の余分な文字は拒否されるべきです");
    expect_error_from_json(std::string(kadoka::model_registry::kMaxSecurityProfileJsonBytes + 1, ' ') + "{}",
                           SecurityProfileErrorCode::too_large, "上限を超える入力は拒否されるべきです");

    // 誤りの場所が分かること
    try {
        (void)SecurityProfileStore::deserialize(
            replace_once(json, "\"network\": \"allow\"", "\"clipboard\": \"allow\""));
        check(false, "未知の権限種別は例外になるべきです");
    } catch (const SecurityProfileError& error) {
        check(error.path().find("clipboard") != std::string::npos, "エラーの場所に問題の項目名が含まれるべきです");
    }
    check(security_profile_error_name(SecurityProfileErrorCode::unsupported_version) == "unsupported_version",
          "問題種類の固定名が一致するべきです");
    check(decision_name(ProfileDecision::ask) == "ask", "判断値の語が一致するべきです");

    // round-trip
    const std::string first = store.serialize();
    const std::string second = SecurityProfileStore::deserialize(first).serialize();
    check(first == second, "既定の状態は直列化と復元の後もバイト単位で同一であるべきです");

    SecurityProfileStore custom;
    custom.set_profile(make_uniform("lab", ProfileDecision::ask));
    custom.set_profile(make_uniform("kids", ProfileDecision::deny));
    custom.set_default_profile("kids");
    const std::string custom_json = custom.serialize();
    const auto restored = SecurityProfileStore::deserialize(custom_json);
    check(restored.serialize() == custom_json, "利用者プロファイルを含む状態はバイト単位で同一であるべきです");
    check(restored.default_profile_name() == "kids", "既定の選択が復元されるべきです");
    check(restored.get_profile("lab").decisions.at(PermissionKind::gpu) == ProfileDecision::ask,
          "利用者プロファイルの内容が復元されるべきです");

    // 空白の違う入力も受理し、保存時は固定形式になること
    const std::string compact =
        R"({"schema":"kadoka.model_hub_security_profile","version":1,"default_profile":"strict",)"
        R"("profiles":[{"name":"strict","decisions":{"network":"deny","filesystem":"deny",)"
        R"("child_process":"deny","native_library":"deny","environment":"deny","gpu":"ask"}}]})";
    const auto compact_store = SecurityProfileStore::deserialize(compact);
    check(compact_store.default_profile_name() == "strict" && compact_store.list_profiles().size() == 3,
          "空白のない入力も読めるべきです");
    check(SecurityProfileStore::deserialize(compact_store.serialize()).serialize() == compact_store.serialize(),
          "読み直した状態の直列化は安定しているべきです");

    // 組み込み名のエントリは、保存内容で組み込みを置き換える（判定に反映され、reset で戻る）
    const std::string override_json =
        R"({"schema":"kadoka.model_hub_security_profile","version":1,"default_profile":"strict","profiles":[)"
        R"({"name":"strict","decisions":{"network":"allow","filesystem":"allow","child_process":"allow",)"
        R"("native_library":"allow","environment":"allow","gpu":"allow"}}]})";
    const auto overridden = SecurityProfileStore::deserialize(override_json);
    check(overridden.get_profile("strict").decisions.at(PermissionKind::network) == ProfileDecision::allow,
          "組み込み名のエントリは保存内容で置き換えられるべきです");
    check(overridden.default_profile_name() == "strict", "上書きした組み込みを既定に選べるべきです");
    check(overridden.list_profiles().size() == 3, "組み込みの上書きで件数は増えないべきです");
    check(overridden.get_profile("standard").decisions.at(PermissionKind::network) == ProfileDecision::ask,
          "上書きしていない組み込みは工場出荷時の内容のままであるべきです");
    SecurityProfileStore reset_copy = overridden;
    reset_copy.reset_profile("strict");
    check(reset_copy.get_profile("strict").decisions.at(PermissionKind::network) == ProfileDecision::deny,
          "上書きした組み込みは reset_profile で工場出荷時の内容に戻るべきです");

    // 件数上限は組み込みを含む総数で数える（set_profile と deserialize の基準を揃える）
    const auto profiles_json = [](const std::vector<std::string>& names) {
        std::string text = R"({"schema":"kadoka.model_hub_security_profile","version":1,"default_profile":"standard",)"
                           R"("profiles":[)";
        for (std::size_t index = 0; index < names.size(); ++index) {
            if (index > 0)
                text += ",";
            text += R"({"name":")" + names[index] +
                    R"(","decisions":{"network":"ask","filesystem":"ask","child_process":"ask",)"
                    R"("native_library":"ask","environment":"ask","gpu":"ask"}})";
        }
        return text + "]}";
    };
    std::vector<std::string> names;
    for (std::size_t index = 0; index < 61; ++index)
        names.push_back("p" + std::to_string(index));
    check(SecurityProfileStore::deserialize(profiles_json(names)).list_profiles().size() == 64,
          "組み込み3種と合わせて64件なら読み込めるべきです");
    std::vector<std::string> overrides_plus_new = names;
    overrides_plus_new.insert(overrides_plus_new.begin(), {"strict", "standard", "permissive"});
    check(SecurityProfileStore::deserialize(profiles_json(overrides_plus_new)).list_profiles().size() == 64,
          "組み込みの上書きを含めて総数64件なら読み込めるべきです");
    names.push_back("p61");
    expect_error_from_json(profiles_json(names), SecurityProfileErrorCode::too_many_profiles,
                           "組み込み3種を含めて65件になると too_many_profiles であるべきです");
    std::vector<std::string> sixty_four = {};
    for (std::size_t index = 0; index < 64; ++index)
        sixty_four.push_back("q" + std::to_string(index));
    expect_error_from_json(profiles_json(sixty_four), SecurityProfileErrorCode::too_many_profiles,
                           "利用者プロファイルだけ64件でも組み込みと合わせて超えるなら拒否されるべきです");

    SecurityProfileStore overrides;
    overrides.set_profile(make_uniform("lab", ProfileDecision::ask));
    check(overrides.effective_profile_name("pkg.a") == "standard", "上書きが無ければ既定が適用されるべきです");
    overrides.set_package_override("pkg.a", "lab");
    check(overrides.effective_profile_name("pkg.a") == "lab", "上書きは既定より優先されるべきです");
    check(overrides.effective_profile("pkg.a").decisions.at(PermissionKind::gpu) == ProfileDecision::ask,
          "上書き先の内容がパッケージに適用されるべきです");
    check(overrides.effective_profile_name("pkg.b") == "standard", "他のパッケージには影響しないべきです");
    check(overrides.package_override("pkg.a").value_or("") == "lab", "割り当てを取得できるべきです");
    check(!overrides.package_override("pkg.b").has_value(), "上書きが無いパッケージは nullopt であるべきです");
    overrides.set_default_profile("strict");
    check(overrides.effective_profile_name("pkg.a") == "lab" && overrides.effective_profile_name("pkg.b") == "strict",
          "既定を変えても上書きは残り、上書きの無いパッケージは新しい既定に従うべきです");
    overrides.set_package_override("pkg.a", "permissive");
    check(overrides.list_package_overrides().size() == 1 &&
              overrides.package_override("pkg.a").value_or("") == "permissive",
          "同じパッケージへの再設定は置き換えであるべきです");
    overrides.clear_package_override("pkg.a");
    overrides.clear_package_override("pkg.a");
    check(overrides.list_package_overrides().empty() && overrides.effective_profile_name("pkg.a") == "strict",
          "上書きの解除は冪等で、既定に戻るべきです");
    expect_code(
        SecurityProfileErrorCode::unknown_profile,
        [&overrides]() { overrides.set_package_override("pkg.c", "missing"); },
        "未登録のプロファイルはパッケージに割り当てられないべきです");
    expect_code(
        SecurityProfileErrorCode::invalid_value, [&overrides]() { overrides.set_package_override("-bad", "lab"); },
        "先頭が英数字でないパッケージ識別子は拒否されるべきです");
    expect_code(
        SecurityProfileErrorCode::invalid_value,
        [&overrides]() { overrides.set_package_override(std::string(65, 'a'), "standard"); },
        "65文字のパッケージ識別子は拒否されるべきです");
    check(overrides.list_package_overrides().empty(), "失敗した割り当ては状態を変えないべきです");

    SecurityProfileStore in_use;
    in_use.set_profile(make_uniform("lab", ProfileDecision::ask));
    in_use.set_package_override("pkg.a", "lab");
    in_use.set_package_override("pkg.b", "standard");
    expect_code(
        SecurityProfileErrorCode::profile_in_use, [&in_use]() { in_use.reset_profile("lab"); },
        "上書きに使われる利用者プロファイルは削除できないべきです");
    check(in_use.get_profile("lab").name == "lab", "拒否された削除は状態を変えないべきです");
    in_use.reset_profile("standard");
    check(in_use.package_override("pkg.b").value_or("") == "standard", "組み込みの reset は上書きを消さないべきです");
    in_use.clear_package_override("pkg.a");
    in_use.reset_profile("lab");
    check(in_use.list_profiles().size() == 3, "上書きを外せば利用者プロファイルを削除できるべきです");
    in_use.reset_all();
    check(in_use.list_package_overrides().empty(), "reset_all は上書きも工場出荷時の状態に戻すべきです");
    check(security_profile_error_name(SecurityProfileErrorCode::profile_in_use) == "profile_in_use" &&
              security_profile_error_name(SecurityProfileErrorCode::too_many_overrides) == "too_many_overrides",
          "新しい問題種類の語が一致するべきです");

    SecurityProfileStore full_overrides;
    for (std::size_t index = 0; index < kadoka::model_registry::kMaxPackageOverrides; ++index)
        full_overrides.set_package_override("pkg" + std::to_string(index), "standard");
    check(full_overrides.list_package_overrides().size() == kadoka::model_registry::kMaxPackageOverrides,
          "件数上限の直前までは割り当てられるべきです");
    expect_code(
        SecurityProfileErrorCode::too_many_overrides,
        [&full_overrides]() { full_overrides.set_package_override("extra", "standard"); },
        "件数上限を超える新規の割り当ては拒否されるべきです");
    full_overrides.set_package_override("pkg0", "strict");
    check(full_overrides.effective_profile_name("pkg0") == "strict",
          "上限到達後も既存の割り当ては置き換えられるべきです");

    SecurityProfileStore saved;
    saved.set_profile(make_uniform("lab", ProfileDecision::ask));
    saved.set_package_override("pkg.a", "lab");
    saved.set_package_override("pkg.b", "standard");
    saved.set_default_profile("lab");
    const std::string saved_json = saved.serialize();
    check(saved_json.find("\"package_overrides\": {") != std::string::npos,
          "上書きは package_overrides として保存されるべきです");
    const auto reloaded = SecurityProfileStore::deserialize(saved_json);
    check(reloaded.serialize() == saved_json, "上書きを含む状態はバイト単位で同一であるべきです");
    check(reloaded.list_package_overrides() == saved.list_package_overrides(), "上書きの内容が復元されるべきです");
    check(reloaded.effective_profile_name("pkg.a") == "lab" && reloaded.effective_profile_name("pkg.c") == "lab",
          "復元後も上書きと既定が適用されるべきです");
    check(SecurityProfileStore().serialize().find("package_overrides") == std::string::npos,
          "上書きが無い保存内容は旧版と同じく省略されるべきです");

    const auto with_overrides = [](const std::string& body) {
        return R"({"schema":"kadoka.model_hub_security_profile","version":1,"default_profile":"standard",)"
               R"("profiles":[],"package_overrides":)" +
               body + "}";
    };
    check(SecurityProfileStore::deserialize(with_overrides(R"({"pkg.a":"permissive"})"))
                  .effective_profile_name("pkg.a") == "permissive",
          "正しい package_overrides は読み込めるべきです");
    expect_error_from_json(with_overrides(R"({"pkg.a":"missing"})"), SecurityProfileErrorCode::unknown_profile,
                           "存在しないプロファイルへの上書きは拒否されるべきです");
    expect_error_from_json(with_overrides(R"({"-bad":"standard"})"), SecurityProfileErrorCode::invalid_value,
                           "不正なパッケージ識別子は拒否されるべきです");
    expect_error_from_json(with_overrides(R"({"pkg.a":1})"), SecurityProfileErrorCode::invalid_type,
                           "割り当て先が文字列でなければ拒否されるべきです");
    expect_error_from_json(with_overrides(R"([])"), SecurityProfileErrorCode::invalid_type,
                           "package_overrides が object でなければ拒否されるべきです");
    expect_error_from_json(with_overrides(R"({"pkg.a":"standard","pkg.a":"strict"})"),
                           SecurityProfileErrorCode::duplicate_entry, "重複したパッケージ識別子は拒否されるべきです");
    std::string many = "{";
    for (std::size_t index = 0; index <= kadoka::model_registry::kMaxPackageOverrides; ++index) {
        if (index > 0)
            many += ",";
        many += "\"pkg" + std::to_string(index) + "\":\"standard\"";
    }
    many += "}";
    expect_error_from_json(with_overrides(many), SecurityProfileErrorCode::too_many_overrides,
                           "上書きの件数上限を超える保存内容は拒否されるべきです");

    run_file_tests();

    return g_assertions;
}

} // namespace

/*
{
  "責務": {
    "main": "モデルHub Security Profileの検査を実行し、結果の終了コードを返す"
  },
  "処理": [
    "1: 全検査を実行する",
    "2: 失敗時は理由を表示して1を返す",
    "3: 成功時は件数を表示して0を返す"
  ],
  "引数": {},
  "戻り値": {
    "exit_code": "成功なら0、失敗なら1"
  },
  "副作用": {
    "出力": "標準出力と標準エラーへ結果を書く"
  },
  "エラー": {
    "runtime_error": "検査失敗は捕捉して終了コード1にする"
  }
}
*/
int main() {
    try {
        const int assertions = run_all_tests();
        std::cout << "PASS model_hub_security_profile_test assertions=" << assertions << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL model_hub_security_profile_test: " << error.what() << '\n';
        return 1;
    }
}
