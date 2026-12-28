#include "kadoka/model_registry/model_hub_trust_store.hpp"
#include "kadoka/model_registry/model_hub_trust_store_file.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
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
    // 更新時刻は新しい登録の値になること（古い時刻を残さない）
    still_blocked.updated_at = "2026-12-07T09:00:00Z";
    store.set(still_blocked);
    EXPECT(store.get("candidate-a", "1.0.0")->updated_at == "2026-12-07T09:00:00Z");
    // 参照は遮断時の値のまま残ること（理由と時刻以外は書き換えない）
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

/*
{
  "責務": {
    "test_calendar_timestamp": "更新時刻が暦上に存在する日付だけを受け付けることを確認する"
  },
  "処理": [
    "存在しない日（月ごとの日数超過、平年の2月29日、100年の倍数の非うるう年）は invalid_timestamp で拒否し、うるう年の2月29日は受け付ける"
  ]
}
*/
void test_calendar_timestamp() {
    const auto timestamp_rejected = [](const char* updated_at) {
        ModelHubTrustStore store;
        TrustRecord record = make_record("candidate-a", "1.0.0", 'a', TrustLevel::unverified);
        record.updated_at = updated_at;
        return throws_code([&] { store.set(record); }, TrustStoreErrorCode::invalid_timestamp);
    };
    EXPECT(timestamp_rejected("2026-02-31T09:30:00Z"));
    EXPECT(timestamp_rejected("2026-04-31T09:30:00Z"));
    EXPECT(timestamp_rejected("2025-02-29T09:30:00Z"));
    EXPECT(timestamp_rejected("1900-02-29T00:00:00Z"));
    EXPECT(timestamp_rejected("2026-02-00T09:30:00Z"));

    ModelHubTrustStore store;
    TrustRecord leap = make_record("candidate-a", "1.0.0", 'a', TrustLevel::unverified);
    leap.updated_at = "2024-02-29T09:30:00Z";
    store.set(leap);
    TrustRecord leap400 = make_record("candidate-a", "2.0.0", 'b', TrustLevel::unverified);
    leap400.updated_at = "2000-02-29T00:00:00Z";
    store.set(leap400);
    TrustRecord year_end = make_record("candidate-a", "3.0.0", 'c', TrustLevel::unverified);
    year_end.updated_at = "2026-12-31T23:59:59Z";
    store.set(year_end);
    EXPECT(store.size() == 3);
}

/*
{
  "責務": {
    "test_leading_zero_integer": "整数の字句で先頭ゼロを拒否し、単独の0は受け付けることを確認する"
  },
  "処理": [
    "version を 01 や -01 にすると invalid_json で拒否し、0 は構文として通り unsupported_version になることを確認する"
  ]
}
*/
void test_leading_zero_integer() {
    ModelHubTrustStore store;
    store.set(make_record("candidate-a", "1.0.0", 'a', TrustLevel::unverified));
    const std::string valid = store.serialize();

    EXPECT(throws_code([&] { load(replace_once(valid, "\"version\": 1,", "\"version\": 01,")); },
                       TrustStoreErrorCode::invalid_json));
    EXPECT(throws_code([&] { load(replace_once(valid, "\"version\": 1,", "\"version\": -01,")); },
                       TrustStoreErrorCode::invalid_json));
    // 0 は単独の整数として構文上は正しいため、版の検査で拒否される。
    EXPECT(throws_code([&] { load(replace_once(valid, "\"version\": 1,", "\"version\": 0,")); },
                       TrustStoreErrorCode::unsupported_version));
}

/*
{
  "責務": {
    "test_reason_text_rules": "理由と参照の文字列の拒否規則（不正なUTF-8・U+202E・NUL・不可視文字）を確認する"
  },
  "処理": [
    "不正な文字列ごとに invalid_text で拒否されることを確認し、通常の日本語は受け付けることを確認する"
  ]
}
*/
void test_reason_text_rules() {
    ModelHubTrustStore store;

    TrustRecord invalid_utf8 = make_record("candidate-a", "1.0.0", 'a', TrustLevel::unverified);
    invalid_utf8.reason = "壊れた\xC3\x28文字";
    EXPECT(throws_code([&] { store.set(invalid_utf8); }, TrustStoreErrorCode::invalid_text));

    TrustRecord rlo = make_record("candidate-a", "1.0.0", 'a', TrustLevel::unverified);
    rlo.reason = "表示を偽装\xE2\x80\xAE文字";
    EXPECT(throws_code([&] { store.set(rlo); }, TrustStoreErrorCode::invalid_text));

    TrustRecord nul_reason = make_record("candidate-a", "1.0.0", 'a', TrustLevel::unverified);
    nul_reason.reason = std::string("途中") + std::string(1, '\0') + "で切れる";
    EXPECT(throws_code([&] { store.set(nul_reason); }, TrustStoreErrorCode::invalid_text));

    // 双方向制御文字・ゼロ幅文字・BOM は理由で拒否する（範囲の両端を含む）。
    const char* invisible[] = {"\xE2\x80\x8B", "\xE2\x80\x8F", "\xE2\x80\xAA", "\xE2\x80\xAE",
                               "\xE2\x81\xA6", "\xE2\x81\xA9", "\xEF\xBB\xBF"};
    for (const char* mark : invisible) {
        TrustRecord record = make_record("candidate-a", "1.0.0", 'a', TrustLevel::unverified);
        record.reason = std::string("理由") + mark + "の続き";
        EXPECT(throws_code([&] { store.set(record); }, TrustStoreErrorCode::invalid_text));
    }

    // 発行元参照にも同じ規則を適用する。
    TrustRecord bidi_publisher = make_record("verified-y", "1.0.0", 'e', TrustLevel::verified);
    bidi_publisher.publisher_ref = std::string("publisher\xE2\x80\xAE") + "lab";
    EXPECT(throws_code([&] { store.set(bidi_publisher); }, TrustStoreErrorCode::invalid_text));

    // 通常の日本語と記号は受け付ける（範囲外の近い符号位置）。
    TrustRecord normal = make_record("candidate-a", "1.0.0", 'a', TrustLevel::unverified);
    normal.reason = "確認済み・脆弱性なし（\xE2\x80\x8A細字空白は可）";
    store.set(normal);
    EXPECT(store.get("candidate-a", "1.0.0").has_value());

    // 復元時も同じ規則で拒否する（ルートの重複キーもここで確認する）。
    store.set(make_record("candidate-b", "1.0.0", 'b', TrustLevel::unverified));
    const std::string valid = store.serialize();
    EXPECT(throws_code([&] { load(replace_once(valid, "\"reason\": \"配布物", "\"reason\": \"\xE2\x80\xAE配布物")); },
                       TrustStoreErrorCode::invalid_text));
    EXPECT(throws_code([&] { load(replace_once(valid, "\"version\": 1,", "\"version\": 1,\n  \"version\": 1,")); },
                       TrustStoreErrorCode::duplicate_field));
}

/*
{
  "責務": {
    "test_input_size_limit": "信頼状態ストアのJSON入力サイズ上限を、境界と超過の両方で確認する"
  },
  "処理": [
    "上限ちょうどの入力（末尾の空白で埋める）は読み、1byte超過は読まずに too_large で拒否する"
  ]
}
*/
void test_input_size_limit() {
    ModelHubTrustStore store;
    store.set(make_record("candidate-a", "1.0.0", 'a', TrustLevel::unverified));
    const std::string valid = store.serialize();
    EXPECT(valid.size() < kMaxModelHubTrustStoreJsonBytes);

    const std::string at_limit = valid + std::string(kMaxModelHubTrustStoreJsonBytes - valid.size(), ' ');
    EXPECT(at_limit.size() == kMaxModelHubTrustStoreJsonBytes);
    EXPECT(!throws_code([&] { load(at_limit); }, TrustStoreErrorCode::too_large));
    EXPECT(ModelHubTrustStore::deserialize(at_limit).get("candidate-a", "1.0.0").has_value());

    const std::string over_limit = at_limit + " ";
    EXPECT(throws_code([&] { load(over_limit); }, TrustStoreErrorCode::too_large));
    EXPECT(throws_code([&] { load(std::string(kMaxModelHubTrustStoreJsonBytes + 1, ' ') + "{}"); },
                       TrustStoreErrorCode::too_large));
    EXPECT(std::string(trust_store_error_code_name(TrustStoreErrorCode::too_large)) == "too_large");

    // 登録で直列化が上限を超える場合は too_large で拒否し、登録前の状態を残す。
    // こうして作った店は、serialize した結果を必ず deserialize できる（往復の契約）
    ModelHubTrustStore full;
    int accepted = 0;
    for (int index = 0; index < 2000; ++index) {
        const std::string id = "pkg-" + std::to_string(index);
        const TrustRecord record = make_record(id, "1.0.0", 'a', TrustLevel::unverified);
        if (throws_code([&] { full.set(record); }, TrustStoreErrorCode::too_large))
            break;
        ++accepted;
    }
    EXPECT(accepted > 0);
    EXPECT(accepted < 2000);
    const std::string full_json = full.serialize();
    EXPECT(full_json.size() <= kMaxModelHubTrustStoreJsonBytes);
    EXPECT(ModelHubTrustStore::deserialize(full_json).serialize() == full_json);

    // 理由の中の ZWNJ（U+200C）と ZWJ（U+200D）は許可し、ZWSP（U+200B）は拒否する
    ModelHubTrustStore joiners;
    TrustRecord joined = make_record("candidate-joined", "1.0.0", 'a', TrustLevel::unverified);
    joined.reason = "結合\xE2\x80\x8C文字\xE2\x80\x8D確認";
    EXPECT(!throws_code([&] { joiners.set(joined); }, TrustStoreErrorCode::invalid_text));
    TrustRecord zero_width = make_record("candidate-zwsp", "1.0.0", 'b', TrustLevel::unverified);
    zero_width.reason = "見えない\xE2\x80\x8B文字";
    EXPECT(throws_code([&] { joiners.set(zero_width); }, TrustStoreErrorCode::invalid_text));

    // 遮断で直列化が上限を超える場合も too_large で拒否し、遮断前の状態を残す
    const std::string before_revoke = full.serialize();
    const std::string long_reason(512, 'x');
    EXPECT(throws_code([&] { full.revoke("pkg-0", "1.0.0", long_reason, "2026-01-01T00:00:00Z"); },
                       TrustStoreErrorCode::too_large));
    EXPECT(full.serialize() == before_revoke);
}

/*
{
  "責務": {
    "read_file": "テスト用にファイル全体を読む"
  },
  "引数": {
    "path": "読むファイル"
  },
  "戻り値": {
    "content": "ファイルの内容。開けなければ空"
  }
}
*/
std::string read_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

/*
{
  "責務": {
    "test_file_persistence": "ファイルへの保存と再読み込み、不正なファイルの拒否を確認する"
  },
  "処理": [
    "作業ディレクトリ配下で保存と読み込みを行い、未作成・壊れた内容・上限超過・ディレクトリを確認して後始末する"
  ],
  "副作用": {
    "ファイル": "trust_store_file_test ディレクトリを作り、終了時に削除する"
  }
}
*/
void test_file_persistence() {
    const std::filesystem::path directory = std::filesystem::current_path() / "trust_store_file_test";
    std::filesystem::remove_all(directory);
    const std::filesystem::path path = directory / "nested" / "trust_store.json";

    EXPECT(!load_model_hub_trust_store(path).has_value());

    ModelHubTrustStore store;
    store.set(make_record("candidate-a", "1.0.0", 'a', TrustLevel::verified));
    save_model_hub_trust_store(store, path);
    EXPECT(read_file(path) == store.serialize());
    EXPECT(!std::filesystem::exists(path.string() + ".tmp"));

    // 更新して上書きし、読み直すと同じ内容になる。
    store.set(make_record("candidate-b", "1.0.0", 'b', TrustLevel::unverified));
    save_model_hub_trust_store(store, path);
    const auto loaded = load_model_hub_trust_store(path);
    EXPECT(loaded && loaded->serialize() == store.serialize());

    // 壊れたファイルは読み込まず、上書きもしない。
    std::ofstream(path, std::ios::binary | std::ios::trunc) << "{broken";
    EXPECT(
        throws_code([&] { static_cast<void>(load_model_hub_trust_store(path)); }, TrustStoreErrorCode::invalid_json));
    EXPECT(throws_code([&] { save_model_hub_trust_store(store, path); }, TrustStoreErrorCode::invalid_json));
    EXPECT(read_file(path) == "{broken");

    std::ofstream(path, std::ios::binary | std::ios::trunc) << std::string(kMaxModelHubTrustStoreJsonBytes + 1, ' ');
    EXPECT(throws_code([&] { static_cast<void>(load_model_hub_trust_store(path)); }, TrustStoreErrorCode::too_large));

    // ディレクトリは信頼状態ストアのファイルとして扱わない。
    EXPECT(
        throws_code([&] { static_cast<void>(load_model_hub_trust_store(directory)); }, TrustStoreErrorCode::io_error));
    EXPECT(throws_code([&] { save_model_hub_trust_store(store, directory); }, TrustStoreErrorCode::io_error));

    // 親がファイルの場所には保存できない。
    EXPECT(throws_code([&] { save_model_hub_trust_store(store, path / "child.json"); }, TrustStoreErrorCode::io_error));
    EXPECT(std::string(trust_store_error_code_name(TrustStoreErrorCode::io_error)) == "io_error");

    std::filesystem::remove_all(directory);
}

/*
{
  "責務": {
    "test_blocked_persistence": "遮断が保存と再読み込みをまたいで維持されることを確認する"
  },
  "処理": [
    "遮断して保存し、読み直した後の再信頼の拒否と、遮断を消す保存・ハッシュを変える保存の拒否を確認する"
  ],
  "副作用": {
    "ファイル": "trust_store_blocked_test ディレクトリを作り、終了時に削除する"
  }
}
*/
void test_blocked_persistence() {
    const std::filesystem::path directory = std::filesystem::current_path() / "trust_store_blocked_test";
    std::filesystem::remove_all(directory);
    const std::filesystem::path path = directory / "trust_store.json";

    ModelHubTrustStore store;
    store.set(make_record("candidate-a", "1.0.0", 'a', TrustLevel::verified));
    store.set(make_record("candidate-b", "1.0.0", 'b', TrustLevel::unverified));
    save_model_hub_trust_store(store, path);
    store.revoke("candidate-a", "1.0.0", "脆弱性が見つかったため", "2026-12-06T10:00:00Z");
    save_model_hub_trust_store(store, path);
    const std::string saved = read_file(path);

    auto loaded = load_model_hub_trust_store(path);
    EXPECT(loaded && loaded->list(TrustLevel::blocked).size() == 1);
    EXPECT(loaded && throws_code([&] { loaded->set(make_record("candidate-a", "1.0.0", 'a', TrustLevel::official)); },
                                 TrustStoreErrorCode::revoked_locked));

    // 遮断を知らないストアを保存しても、遮断の記録は消えも戻りもしない。
    EXPECT(throws_code([&] { save_model_hub_trust_store(ModelHubTrustStore{}, path); },
                       TrustStoreErrorCode::revoked_locked));
    ModelHubTrustStore stale;
    stale.set(make_record("candidate-a", "1.0.0", 'a', TrustLevel::verified));
    EXPECT(throws_code([&] { save_model_hub_trust_store(stale, path); }, TrustStoreErrorCode::revoked_locked));
    EXPECT(read_file(path) == saved);

    // 保存済みの版の内容ハッシュは、別のストア経由でも差し替えられない。
    ModelHubTrustStore swapped = store;
    ModelHubTrustStore other_hash;
    other_hash.set(make_record("candidate-a", "1.0.0", 'c', TrustLevel::blocked));
    EXPECT(
        throws_code([&] { save_model_hub_trust_store(other_hash, path); }, TrustStoreErrorCode::content_hash_mismatch));
    EXPECT(read_file(path) == saved);

    // 遮断を保ったままの追加・再度の遮断は保存できる。
    swapped.revoke("candidate-a", "1.0.0", "追加の調査結果", "2026-12-07T10:00:00Z");
    swapped.set(make_record("candidate-a", "1.0.1", 'd', TrustLevel::verified));
    save_model_hub_trust_store(swapped, path);
    const auto updated = load_model_hub_trust_store(path);
    EXPECT(updated && updated->get("candidate-a", "1.0.0")->level == TrustLevel::blocked);
    EXPECT(updated && updated->get("candidate-a", "1.0.1")->level == TrustLevel::verified);

    std::filesystem::remove_all(directory);
}

/*
{
  "責務": {
    "test_failed_save_keeps_original": "保存が途中で失敗した場合に、保存先の元の内容が残ることを確認する"
  },
  "処理": [
    "一時ファイルの場所を空でないディレクトリにして保存を失敗させ、保存先を比較して後始末する"
  ],
  "副作用": {
    "ファイル": "trust_store_failed_save_test ディレクトリを作り、終了時に削除する"
  }
}
*/
void test_failed_save_keeps_original() {
    const std::filesystem::path directory = std::filesystem::current_path() / "trust_store_failed_save_test";
    std::filesystem::remove_all(directory);
    const std::filesystem::path path = directory / "trust_store.json";

    ModelHubTrustStore store;
    store.set(make_record("candidate-a", "1.0.0", 'a', TrustLevel::verified));
    save_model_hub_trust_store(store, path);
    const std::string saved = read_file(path);

    std::filesystem::create_directories(path.string() + ".tmp/occupied");
    store.revoke("candidate-a", "1.0.0", "脆弱性が見つかったため", "2026-12-06T10:00:00Z");
    EXPECT(throws_code([&] { save_model_hub_trust_store(store, path); }, TrustStoreErrorCode::io_error));
    EXPECT(read_file(path) == saved);

    std::filesystem::remove_all(directory);
}

} // namespace

int main() {
    test_file_persistence();
    test_failed_save_keeps_original();
    test_blocked_persistence();
    test_set_get_list();
    test_audit_and_validation();
    test_revoke_and_relock();
    test_round_trip();
    test_strict_deserialize();
    test_trust_level_names();
    test_calendar_timestamp();
    test_leading_zero_integer();
    test_reason_text_rules();
    test_input_size_limit();

    if (g_failures != 0) {
        std::cerr << g_failures << " of " << g_assertions << " assertions failed\n";
        return 1;
    }
    std::cout << "model_hub_trust_store_test: " << g_assertions << " assertions passed\n";
    return 0;
}
