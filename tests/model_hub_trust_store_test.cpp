#include "kadoka/model_registry/model_hub_trust_store.hpp"

#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

using namespace kadoka::model_registry;

namespace {

int g_assertions = 0;
int g_failures = 0;

/*
{
  "責務": {
    "expect": "条件を1件の検証として数え、失敗を行番号付きで報告する"
  },
  "処理": [
    "1: 検証件数を増やす",
    "2: 条件が偽なら失敗件数を増やし、式と行番号を標準エラーへ出す"
  ],
  "引数": {
    "condition": "検証する条件",
    "text": "条件の文字列",
    "line": "呼び出し行"
  },
  "副作用": {
    "標準エラー": "失敗時に診断行を書く"
  }
}
*/
void expect(bool condition, const char* text, int line) {
    ++g_assertions;
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL line " << line << ": " << text << "\n";
    }
}

#define EXPECT(condition) expect((condition), #condition, __LINE__)

/*
{
  "責務": {
    "make_record": "テスト用の信頼状態を、level に必要な参照つきで作る"
  },
  "引数": {
    "id": "パッケージID",
    "version": "パッケージの版",
    "hash_char": "内容のハッシュを作る16進の1文字",
    "level": "信頼状態"
  },
  "戻り値": {
    "record": "検査を通る信頼状態"
  }
}
*/
TrustRecord make_record(std::string id, std::string version, char hash_char, TrustLevel level) {
    TrustRecord record;
    record.package_id = std::move(id);
    record.package_version = std::move(version);
    record.content_sha256 = std::string(64, hash_char);
    record.level = level;
    if (level == TrustLevel::official || level == TrustLevel::verified)
        record.publisher_ref = "publisher:example-lab";
    if (level == TrustLevel::official)
        record.signature_ref = "signature:key-2026";
    record.reason = "配布物の内容を確認したため";
    record.updated_at = "2026-12-05T09:30:00Z";
    return record;
}

/*
{
  "責務": {
    "throws_code": "関数を実行し、投げられた TrustStoreError のコードが期待と一致するかを判定する"
  },
  "引数": {
    "fn": "実行する処理",
    "expected": "期待するエラーコード"
  },
  "戻り値": {
    "matched": "期待コードの TrustStoreError を投げたら true"
  },
  "処理": [
    "TrustStoreError 以外の例外、または例外なしは false とする"
  ]
}
*/
template <typename Fn> bool throws_code(Fn&& fn, TrustStoreErrorCode expected) {
    try {
        fn();
    } catch (const TrustStoreError& error) {
        return error.code() == expected;
    } catch (...) {
        return false;
    }
    return false;
}

/*
{
  "責務": {
    "replace_once": "JSON文字列中の1か所を書き換え、見つからなければテストを失敗させる"
  },
  "引数": {
    "text": "元の文字列",
    "from": "探す文字列",
    "to": "置き換える文字列"
  },
  "戻り値": {
    "replaced": "置き換えた文字列"
  },
  "副作用": {
    "標準エラー": "見つからない場合に診断行を書く"
  }
}
*/
std::string replace_once(std::string text, const std::string& from, const std::string& to) {
    const std::size_t at = text.find(from);
    if (at == std::string::npos) {
        ++g_failures;
        std::cerr << "FAIL: 置換対象が見つかりません: " << from << "\n";
        return text;
    }
    text.replace(at, from.size(), to);
    return text;
}

/*
{
  "責務": {
    "test_set_get_list": "set・get・list の基本動作を確認する"
  },
  "処理": [
    "登録と取得を比べ、一覧の件数と順序、level による絞り込みを確認する"
  ]
}
*/
void test_set_get_list() {
    ModelHubTrustStore store;
    const TrustRecord official = make_record("shogi-engine-a", "1.0.0", 'a', TrustLevel::official);
    const TrustRecord unverified = make_record("candidate-b", "0.3.0", 'b', TrustLevel::unverified);
    const TrustRecord verified = make_record("candidate-c", "2.1.0", 'c', TrustLevel::verified);

    store.set(unverified);
    store.set(official);
    store.set(verified);

    const auto got = store.get("shogi-engine-a", "1.0.0");
    EXPECT(got.has_value());
    EXPECT(got && *got == official);
    EXPECT(!store.get("shogi-engine-a", "9.9.9").has_value());
    EXPECT(store.size() == 3);

    const auto all = store.list();
    EXPECT(all.size() == 3);
    // キー順（package_id → package_version）に並ぶことを確認する。
    EXPECT(all.size() == 3 && all[0].package_id == "candidate-b");
    EXPECT(all.size() == 3 && all[2].package_id == "shogi-engine-a");
    EXPECT(store.list(TrustLevel::official).size() == 1);
    EXPECT(store.list(TrustLevel::blocked).empty());
}

/*
{
  "責務": {
    "test_audit_and_validation": "理由必須・層ごとの参照必須・識別子・ハッシュ・時刻の拒否を確認する"
  },
  "処理": [
    "不正な入力ごとに期待するエラーコードで拒否されることを確認する"
  ]
}
*/
void test_audit_and_validation() {
    ModelHubTrustStore store;

    TrustRecord no_reason = make_record("candidate-a", "1.0.0", 'a', TrustLevel::unverified);
    no_reason.reason.clear();
    EXPECT(throws_code([&] { store.set(no_reason); }, TrustStoreErrorCode::missing_reason));

    TrustRecord blank_reason = make_record("candidate-a", "1.0.0", 'a', TrustLevel::unverified);
    blank_reason.reason = "   ";
    EXPECT(throws_code([&] { store.set(blank_reason); }, TrustStoreErrorCode::missing_reason));

    TrustRecord control_reason = make_record("candidate-a", "1.0.0", 'a', TrustLevel::unverified);
    control_reason.reason = "改行\nを含む";
    EXPECT(throws_code([&] { store.set(control_reason); }, TrustStoreErrorCode::invalid_text));

    TrustRecord no_signature = make_record("official-x", "1.0.0", 'd', TrustLevel::official);
    no_signature.signature_ref.clear();
    EXPECT(throws_code([&] { store.set(no_signature); }, TrustStoreErrorCode::missing_signature_reference));

    TrustRecord no_publisher = make_record("verified-y", "1.0.0", 'e', TrustLevel::verified);
    no_publisher.publisher_ref.clear();
    EXPECT(throws_code([&] { store.set(no_publisher); }, TrustStoreErrorCode::missing_publisher_reference));

    TrustRecord short_hash = make_record("candidate-a", "1.0.0", 'a', TrustLevel::unverified);
    short_hash.content_sha256 = "abc";
    EXPECT(throws_code([&] { store.set(short_hash); }, TrustStoreErrorCode::invalid_content_hash));

    TrustRecord upper_hash = make_record("candidate-a", "1.0.0", 'a', TrustLevel::unverified);
    upper_hash.content_sha256 = std::string(64, 'A');
    EXPECT(throws_code([&] { store.set(upper_hash); }, TrustStoreErrorCode::invalid_content_hash));

    TrustRecord traversal = make_record("../escape", "1.0.0", 'a', TrustLevel::unverified);
    EXPECT(throws_code([&] { store.set(traversal); }, TrustStoreErrorCode::invalid_package_id));

    TrustRecord bad_version = make_record("candidate-a", "1..0", 'a', TrustLevel::unverified);
    EXPECT(throws_code([&] { store.set(bad_version); }, TrustStoreErrorCode::invalid_package_version));

    TrustRecord bad_time = make_record("candidate-a", "1.0.0", 'a', TrustLevel::unverified);
    bad_time.updated_at = "2026-13-05T09:30:00Z";
    EXPECT(throws_code([&] { store.set(bad_time); }, TrustStoreErrorCode::invalid_timestamp));

    // 検査に失敗した登録は表へ残らない。
    EXPECT(store.size() == 0);
    EXPECT(!store.get("candidate-a", "1.0.0").has_value());
}

/*
{
  "責務": {
    "test_revoke_and_relock": "revoke、遮断後の再信頼の拒否、新しい版での再登録を確認する"
  },
  "処理": [
    "遮断して理由と時刻が残ることを確認し、同じ版の再信頼が拒否され、新しい版は登録できることを確認する"
  ]
}
*/
void test_revoke_and_relock() {
    ModelHubTrustStore store;
    store.set(make_record("candidate-a", "1.0.0", 'a', TrustLevel::verified));

    store.revoke("candidate-a", "1.0.0", "脆弱性が見つかったため", "2026-12-06T10:00:00Z");
    const auto revoked = store.get("candidate-a", "1.0.0");
    EXPECT(revoked && revoked->level == TrustLevel::blocked);
    EXPECT(revoked && revoked->reason == "脆弱性が見つかったため");
    EXPECT(revoked && revoked->updated_at == "2026-12-06T10:00:00Z");
    EXPECT(revoked && revoked->content_sha256 == std::string(64, 'a'));
    EXPECT(store.list(TrustLevel::blocked).size() == 1);

    // 遮断済みの版は、同じ版では verified へ戻せない。
    EXPECT(throws_code([&] { store.set(make_record("candidate-a", "1.0.0", 'a', TrustLevel::verified)); },
                       TrustStoreErrorCode::revoked_locked));
    EXPECT(throws_code([&] { store.set(make_record("candidate-a", "1.0.0", 'a', TrustLevel::unverified)); },
                       TrustStoreErrorCode::revoked_locked));

    // 遮断のまま理由だけ更新するのは許す。
    TrustRecord still_blocked = make_record("candidate-a", "1.0.0", 'a', TrustLevel::blocked);
    still_blocked.reason = "追加の調査結果を記録";
    store.set(still_blocked);
    EXPECT(store.get("candidate-a", "1.0.0")->reason == "追加の調査結果を記録");
    // 参照は遮断時の値のまま残ること（理由以外は書き換えない）
    EXPECT(store.get("candidate-a", "1.0.0")->content_sha256 == std::string(64, 'a'));
    TrustRecord no_refs = make_record("candidate-a", "1.0.0", 'a', TrustLevel::blocked);
    no_refs.publisher_ref.clear();
    no_refs.reason = "参照なしで再登録";
    store.set(no_refs);
    EXPECT(store.get("candidate-a", "1.0.0")->publisher_ref == "publisher:example-lab");
    // 空白だけの理由（タブ）は missing_reason として拒否する
    TrustRecord tab_reason = make_record("candidate-a", "1.0.0", 'a', TrustLevel::blocked);
    tab_reason.reason = "\t";
    EXPECT(throws_code([&] { store.set(tab_reason); }, TrustStoreErrorCode::missing_reason));

    // 新しい版なら同じパッケージを信頼状態つきで登録できる。
    store.set(make_record("candidate-a", "1.0.1", 'f', TrustLevel::verified));
    EXPECT(store.get("candidate-a", "1.0.1")->level == TrustLevel::verified);
    EXPECT(store.size() == 2);

    EXPECT(throws_code([&] { store.revoke("candidate-a", "9.9.9", "存在しない版", "2026-12-06T10:00:00Z"); },
                       TrustStoreErrorCode::not_found));
    EXPECT(throws_code([&] { store.revoke("candidate-a", "1.0.1", "  ", "2026-12-06T10:00:00Z"); },
                       TrustStoreErrorCode::missing_reason));
    EXPECT(throws_code([&] { store.set(make_record("candidate-a", "1.0.1", 'e', TrustLevel::verified)); },
                       TrustStoreErrorCode::content_hash_mismatch));
}

/*
{
  "責務": {
    "test_round_trip": "serialize と deserialize の往復がバイト単位で一致することを確認する"
  },
  "処理": [
    "複数件と特殊文字を含む理由を往復させ、再度直列化して同じ文字列になることを確認する"
  ]
}
*/
void test_round_trip() {
    ModelHubTrustStore store;
    TrustRecord quoted = make_record("candidate-b", "1.0.0", 'b', TrustLevel::unverified);
    quoted.reason = "監査: \"確認\"済み\\記録 ✓";
    store.set(make_record("official-a", "1.0.0", 'a', TrustLevel::official));
    store.set(quoted);
    store.revoke("official-a", "1.0.0", "期限切れのため遮断", "2026-12-06T10:00:00Z");

    const std::string first = store.serialize();
    EXPECT(first.find("\"schema\": \"kadoka.model_hub_trust_store\"") != std::string::npos);
    EXPECT(first.find("\"version\": 1") != std::string::npos);

    const ModelHubTrustStore restored = ModelHubTrustStore::deserialize(first);
    const std::string second = restored.serialize();
    EXPECT(first == second);
    EXPECT(restored.size() == 2);
    EXPECT(restored.get("candidate-b", "1.0.0") && *restored.get("candidate-b", "1.0.0") == quoted);
    EXPECT(restored.get("official-a", "1.0.0")->level == TrustLevel::blocked);

    // 挿入順が違っても、同じ内容なら同じバイト列になる。
    ModelHubTrustStore reversed;
    reversed.set(quoted);
    reversed.set(make_record("official-a", "1.0.0", 'a', TrustLevel::official));
    reversed.revoke("official-a", "1.0.0", "期限切れのため遮断", "2026-12-06T10:00:00Z");
    EXPECT(reversed.serialize() == first);

    // 空のストアも同じように往復する。
    const std::string empty = ModelHubTrustStore{}.serialize();
    EXPECT(empty.find("\"records\": []") != std::string::npos);
    EXPECT(ModelHubTrustStore::deserialize(empty).serialize() == empty);
}

/*
{
  "責務": {
    "load": "JSONを復元し、結果を捨てる（例外の有無だけを検査に使う）"
  },
  "引数": {
    "json": "復元するJSON文字列"
  },
  "副作用": {
    "例外": "復元に失敗したら TrustStoreError を外へ投げる"
  }
}
*/
void load(std::string_view json) {
    static_cast<void>(ModelHubTrustStore::deserialize(json));
}

/*
{
  "責務": {
    "test_strict_deserialize": "未対応の版・未知の信頼状態・構造の不備を、構造化されたコードで拒否することを確認する"
  },
  "処理": [
    "正しいJSONから1か所だけ壊し、期待するエラーコードで拒否されるかを確認する"
  ]
}
*/
void test_strict_deserialize() {
    ModelHubTrustStore store;
    store.set(make_record("candidate-a", "1.0.0", 'a', TrustLevel::unverified));
    const std::string valid = store.serialize();

    EXPECT(throws_code([&] { load(replace_once(valid, "\"version\": 1", "\"version\": 2")); },
                       TrustStoreErrorCode::unsupported_version));
    EXPECT(throws_code([&] { load(replace_once(valid, "\"version\": 1", "\"version\": \"1\"")); },
                       TrustStoreErrorCode::invalid_type));
    EXPECT(throws_code([&] { load(replace_once(valid, "kadoka.model_hub_trust_store", "kadoka.other_store")); },
                       TrustStoreErrorCode::unsupported_schema));
    EXPECT(throws_code(
        [&] { load(replace_once(valid, "\"trust_level\": \"unverified\"", "\"trust_level\": \"trusted\"")); },
        TrustStoreErrorCode::unknown_trust_level));
    EXPECT(throws_code([&] { load(replace_once(valid, "\"version\": 1,", "\"version\": 1,\n  \"extra\": 0,")); },
                       TrustStoreErrorCode::unknown_field));
    EXPECT(throws_code([&] { load(replace_once(valid, "  \"records\"", "  \"other\"")); },
                       TrustStoreErrorCode::unknown_field));
    EXPECT(throws_code([&] { load(replace_once(valid, "\"version\": 1,", "")); }, TrustStoreErrorCode::missing_field));
    EXPECT(throws_code([&] { load(valid.substr(0, valid.size() - 5)); }, TrustStoreErrorCode::invalid_json));
    EXPECT(throws_code([&] { load(valid + "x"); }, TrustStoreErrorCode::invalid_json));

    // 同じ版のレコードが2回あれば拒否する。
    const std::string record_start = "    {\n";
    const std::size_t begin = valid.find(record_start);
    const std::size_t end = valid.find("    }\n", begin) + std::string("    }\n").size();
    const std::string one_record = valid.substr(begin, end - begin);
    std::string duplicated = valid;
    duplicated.insert(begin, one_record.substr(0, one_record.size() - 1) + ",\n");
    EXPECT(throws_code([&] { load(duplicated); }, TrustStoreErrorCode::duplicate_record));

    // 正しいJSONは同じ内容として復元できる。
    EXPECT(ModelHubTrustStore::deserialize(valid).get("candidate-a", "1.0.0").has_value());
}

/*
{
  "責務": {
    "test_trust_level_names": "信頼状態の名前と変換の対応を確認する"
  },
  "処理": [
    "4種類の名前が往復し、未知の名前は受け付けないことを確認する"
  ]
}
*/
void test_trust_level_names() {
    EXPECT(trust_level_name(TrustLevel::official) == "official");
    EXPECT(trust_level_name(TrustLevel::verified) == "verified");
    EXPECT(trust_level_name(TrustLevel::unverified) == "unverified");
    EXPECT(trust_level_name(TrustLevel::blocked) == "blocked");
    EXPECT(parse_trust_level("verified") == TrustLevel::verified);
    EXPECT(!parse_trust_level("Reviewed").has_value());
    EXPECT(!parse_trust_level("Trusted").has_value());
}

} // namespace

int main() {
    test_set_get_list();
    test_audit_and_validation();
    test_revoke_and_relock();
    test_round_trip();
    test_strict_deserialize();
    test_trust_level_names();

    if (g_failures != 0) {
        std::cerr << g_failures << " of " << g_assertions << " assertions failed\n";
        return 1;
    }
    std::cout << "model_hub_trust_store_test: " << g_assertions << " assertions passed\n";
    return 0;
}
