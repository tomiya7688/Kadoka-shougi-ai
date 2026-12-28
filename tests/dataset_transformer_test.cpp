#include "kadoka/dataset/dataset_transformer.hpp"

#include <cstdint>
#include <filesystem>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::dataset::DatasetProvenance;
using kadoka::dataset::DatasetRecord;
using kadoka::dataset::DatasetRole;
using kadoka::dataset::DatasetSnapshot;
using kadoka::dataset::DatasetTransformer;
using kadoka::dataset::DatasetTransformerPipeline;
using kadoka::dataset::DatasetTransformerRegistry;
using kadoka::dataset::ParameterKind;
using kadoka::dataset::ParameterSpec;
using kadoka::dataset::PipelineStep;
using kadoka::dataset::TransformerContract;
using kadoka::dataset::TransformerParameters;
using kadoka::dataset::TransformOutput;

// 実行したチェック数と失敗数。最後に件数を表示して終了コードへ反映する。
int g_checks = 0;
int g_failures = 0;

/*
{
  "責務": {
    "check": "条件が偽なら失敗として記録する"
  },
  "処理": [
    "チェック数を増やす",
    "偽なら失敗名を標準エラーへ出す"
  ],
  "引数": {
    "condition": "検査する条件",
    "name": "失敗時に表示する名前"
  },
  "戻り値": {},
  "副作用": {
    "g_checks・g_failures": "件数を更新する"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
void check(bool condition, const char* name) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL: " << name << '\n';
    }
}

/*
{
  "責務": {
    "throws_invalid": "操作がstd::invalid_argumentを投げるかを判定する"
  },
  "処理": [
    "操作を実行する",
    "invalid_argumentなら真を返す"
  ],
  "引数": {
    "action": "検査する操作"
  },
  "戻り値": {
    "thrown": "invalid_argumentを投げた場合true"
  },
  "副作用": {
    "なし": "操作の副作用に従う"
  },
  "エラー": {
    "なし": "他の例外は偽として扱う"
  }
}
*/
template <typename Action> bool throws_invalid(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

/*
{
  "責務": {
    "throws_runtime": "操作がstd::runtime_errorを投げるかを判定する"
  },
  "処理": [
    "操作を実行する",
    "runtime_errorなら真を返す"
  ],
  "引数": {
    "action": "検査する操作"
  },
  "戻り値": {
    "thrown": "runtime_errorを投げた場合true"
  },
  "副作用": {
    "なし": "操作の副作用に従う"
  },
  "エラー": {
    "なし": "他の例外は偽として扱う"
  }
}
*/
template <typename Action> bool throws_runtime(Action action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

/*
{
  "責務": {
    "make_record": "キーとフィールドからレコードを作る"
  },
  "処理": [
    "引数をレコードへ詰める"
  ],
  "引数": {
    "key": "レコードキー",
    "fields": "フィールド写像"
  },
  "戻り値": {
    "record": "作成したレコード"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
DatasetRecord make_record(std::string key, std::map<std::string, std::string> fields) {
    return DatasetRecord{std::move(key), std::move(fields)};
}

/*
{
  "責務": {
    "make_raw": "テスト用のraw Datasetを作る（重複キーと欠落フィールドを含む）"
  },
  "処理": [
    "training用途のレコード列を組み立てる"
  ],
  "引数": {},
  "戻り値": {
    "snapshot": "raw Dataset"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
DatasetSnapshot make_raw() {
    DatasetSnapshot raw;
    raw.dataset_id = "raw_v1";
    raw.role = DatasetRole::training;
    raw.records = {
        make_record("k1", {{"kind", "tactical"}, {"moves", "12"}}),
        make_record("k2", {{"kind", "endgame"}, {"moves", "40"}}),
        make_record("k1", {{"kind", "tactical"}, {"moves", "99"}}),
        make_record("k3", {{"kind", "tactical"}, {"moves", "7"}}),
        make_record("k4", {{"moves", "5"}}),
    };
    return raw;
}

/*
{
  "責務": {
    "FakeTransformer": "契約と挙動を外から指定できるテスト用変換器"
  },
  "フィールド": {
    "id_": "変換器ID",
    "contract_": "返す契約",
    "output_role_": "出力用途",
    "flip_": "呼び出しごとに結果を変えるか（非決定の模擬）",
    "calls_": "呼び出し回数"
  },
  "処理": [
    "入力レコードをそのまま、または呼び出し回数に応じて変えて返す"
  ]
}
*/
class FakeTransformer final : public DatasetTransformer {
  public:
    /*
    {
      "責務": {
        "FakeTransformer": "テスト用変換器を組み立てる"
      },
      "引数": {
        "id": "変換器ID",
        "contract": "契約",
        "output_role": "出力用途",
        "flip": "非決定の模擬をするか"
      },
      "戻り値": {},
      "副作用": {
        "なし": "状態は呼び出し回数のみ"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    FakeTransformer(std::string id, TransformerContract contract, DatasetRole output_role, bool flip = false)
        : id_(std::move(id)), contract_(std::move(contract)), output_role_(output_role), flip_(flip) {}

    /*
    {
      "責務": {
        "id": "テスト用変換器のIDを返す"
      },
      "処理": [
        "保持しているIDを返す"
      ],
      "引数": {},
      "戻り値": {
        "id": "変換器ID"
      },
      "副作用": {
        "なし": "状態を変更しない"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    std::string id() const override {
        return id_;
    }

    /*
    {
      "責務": {
        "version": "テスト用変換器の版を返す"
      },
      "処理": [
        "固定の版1を返す"
      ],
      "引数": {},
      "戻り値": {
        "version": "1"
      },
      "副作用": {
        "なし": "状態を変更しない"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    std::string version() const override {
        return "1";
    }

    /*
    {
      "責務": {
        "contract": "保持している契約を返す"
      },
      "処理": [
        "契約の写しを返す"
      ],
      "引数": {},
      "戻り値": {
        "contract": "変換器の契約"
      },
      "副作用": {
        "なし": "状態を変更しない"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    TransformerContract contract() const override {
        return contract_;
    }

    /*
    {
      "責務": {
        "transform": "入力を複製して返し、非決定モードでは呼び出しごとに1件追加する"
      },
      "処理": [
        "入力レコードを複製する",
        "非決定モードなら呼び出し回数のキーを追加する"
      ],
      "引数": {
        "input": "入力Dataset",
        "parameters": "未使用"
      },
      "戻り値": {
        "output": "出力用途とレコード列"
      },
      "副作用": {
        "calls_": "呼び出し回数を増やす"
      },
      "エラー": {
        "なし": "例外を投げない"
      }
    }
    */
    TransformOutput transform(const DatasetSnapshot& input, const TransformerParameters&) const override {
        ++calls_;
        TransformOutput output;
        output.role = output_role_;
        output.records = input.records;
        if (flip_) {
            output.records.push_back(make_record("call_" + std::to_string(calls_), {}));
        }
        return output;
    }

  private:
    std::string id_;
    TransformerContract contract_;
    DatasetRole output_role_;
    bool flip_;
    mutable int calls_ = 0;
};

/*
{
  "責務": {
    "passthrough_contract": "用途と版に依存しない最小の契約を作る"
  },
  "処理": [
    "training入力とtraining出力の契約を組み立てる"
  ],
  "引数": {
    "output_roles": "出力用途の集合"
  },
  "戻り値": {
    "contract": "テスト用契約"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
TransformerContract passthrough_contract(std::vector<DatasetRole> output_roles) {
    TransformerContract contract;
    contract.input_roles = {DatasetRole::training};
    contract.output_roles = std::move(output_roles);
    contract.deterministic = true;
    return contract;
}

/*
{
  "責務": {
    "sample_provenance": "直列化テスト用のプロヴェナンスを作る"
  },
  "処理": [
    "既知の値で1件のプロヴェナンスを組み立てる"
  ],
  "引数": {},
  "戻り値": {
    "provenance": "テスト用プロヴェナンス"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
DatasetProvenance sample_provenance() {
    DatasetProvenance provenance;
    provenance.derived_dataset_id = "tactical_v1";
    provenance.derived_digest = std::string(64, 'a');
    provenance.input_dataset_ids = {"raw_v1"};
    provenance.input_digests = {std::string(64, 'b')};
    provenance.transformer_id = "field_filter";
    provenance.transformer_version = "1";
    provenance.deterministic = true;
    provenance.parameters = {{"field", "kind"}, {"op", "equals"}, {"value", "tactical"}};
    return provenance;
}

/*
{
  "責務": {
    "replace_once": "文字列内の最初の一致を置き換えて返す（一致しなければ元の文字列）"
  },
  "処理": [
    "一致位置を探す",
    "一致したら置換する"
  ],
  "引数": {
    "text": "元の文字列",
    "from": "探す文字列",
    "to": "置換後の文字列"
  },
  "戻り値": {
    "result": "置換後の文字列"
  },
  "副作用": {
    "なし": "純粋関数"
  },
  "エラー": {
    "なし": "例外を投げない"
  }
}
*/
std::string replace_once(std::string text, const std::string& from, const std::string& to) {
    const std::size_t at = text.find(from);
    if (at != std::string::npos) {
        text.replace(at, from.size(), to);
    }
    return text;
}

/*
{
  "責務": {
    "run_checks": "全テストを実行し、チェック数と失敗数を表示する"
  },
  "処理": [
    "SHA-256・ダイジェスト・検証・変換器・レジストリ・パイプライン・プロヴェナンスの順に検査する"
  ],
  "引数": {},
  "戻り値": {
    "failures": "失敗件数"
  },
  "副作用": {
    "標準出力": "結果を表示する"
  },
  "エラー": {
    "なし": "検査中の例外は失敗として扱う"
  }
}
*/
int run_checks() {
    // SHA-256 の既知解答（標準ベクタと hashlib による値）
    check(kadoka::dataset::sha256_hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
          "sha256 empty");
    check(kadoka::dataset::sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
          "sha256 abc");
    check(kadoka::dataset::sha256_hex("abcdbcdecdefdefgcdefghefghighijhijkijkljklmklmnlmnomnopnopq") ==
              "a859cd9791823d080e224cf6a118162b578f0fb027f06b0905f266cf8273d42d",
          "sha256 56 bytes");

    // ダイジェストは直列化の既知解答と一致し、内容だけで決まる
    DatasetSnapshot empty_training;
    empty_training.role = DatasetRole::training;
    check(kadoka::dataset::snapshot_digest(empty_training) ==
              "799fc59a0a4eb906b893d3c45484ddc8dd226608b2daccf4530384eb087836b4",
          "digest known answer");
    const DatasetSnapshot raw = make_raw();
    check(kadoka::dataset::snapshot_digest(raw).size() == 64, "digest length");
    check(kadoka::dataset::snapshot_digest(raw) == kadoka::dataset::snapshot_digest(make_raw()),
          "digest deterministic");
    DatasetSnapshot renamed = make_raw();
    renamed.dataset_id = "other_id";
    check(kadoka::dataset::snapshot_digest(raw) == kadoka::dataset::snapshot_digest(renamed),
          "digest ignores dataset_id");
    DatasetSnapshot other_role = make_raw();
    other_role.role = DatasetRole::validation;
    check(kadoka::dataset::snapshot_digest(raw) != kadoka::dataset::snapshot_digest(other_role), "digest covers role");
    DatasetSnapshot changed_value = make_raw();
    changed_value.records[0].fields["moves"] = "13";
    check(kadoka::dataset::snapshot_digest(raw) != kadoka::dataset::snapshot_digest(changed_value),
          "digest covers value");
    DatasetSnapshot reordered = make_raw();
    std::swap(reordered.records[0], reordered.records[1]);
    check(kadoka::dataset::snapshot_digest(raw) != kadoka::dataset::snapshot_digest(reordered),
          "digest order sensitive");
    DatasetSnapshot ambiguous_a;
    ambiguous_a.records = {make_record("a", {{"bc", "d"}})};
    DatasetSnapshot ambiguous_b;
    ambiguous_b.records = {make_record("ab", {{"c", "d"}})};
    check(kadoka::dataset::snapshot_digest(ambiguous_a) != kadoka::dataset::snapshot_digest(ambiguous_b),
          "length prefix avoids ambiguity");

    // 検証: 空キー・制御文字・契約の空や重複・パラメータ名の重複
    check(throws_invalid([] { kadoka::dataset::validate_records({make_record("", {})}); }), "empty key rejected");
    check(throws_invalid([] { kadoka::dataset::validate_records({make_record("k", {{"v", "a\tb"}})}); }),
          "control char rejected");
    check(!throws_invalid([&raw] { kadoka::dataset::validate_records(raw.records); }), "valid records accepted");
    TransformerContract empty_input;
    empty_input.output_roles = {DatasetRole::training};
    check(throws_invalid([&empty_input] { kadoka::dataset::validate_contract(empty_input); }),
          "empty input roles rejected");
    TransformerContract duplicate_role = passthrough_contract({DatasetRole::training, DatasetRole::training});
    check(throws_invalid([&duplicate_role] { kadoka::dataset::validate_contract(duplicate_role); }),
          "duplicate role rejected");
    TransformerContract duplicate_param = passthrough_contract({DatasetRole::training});
    duplicate_param.parameter_schema = {ParameterSpec{"n", ParameterKind::text, false, {}},
                                        ParameterSpec{"n", ParameterKind::text, false, {}}};
    check(throws_invalid([&duplicate_param] { kadoka::dataset::validate_contract(duplicate_param); }),
          "duplicate parameter rejected");

    // パラメータ検証: 必須・未宣言・整数・真偽値・許容値
    const std::vector<ParameterSpec> schema = {ParameterSpec{"need", ParameterKind::text, true, {}},
                                               ParameterSpec{"count", ParameterKind::integer, false, {}},
                                               ParameterSpec{"flag", ParameterKind::boolean, false, {}},
                                               ParameterSpec{"mode", ParameterKind::text, false, {"fast", "slow"}}};
    check(throws_invalid([&schema] { kadoka::dataset::validate_parameters(schema, {}); }), "missing required rejected");
    check(throws_invalid([&schema] { kadoka::dataset::validate_parameters(schema, {{"need", "x"}, {"extra", "y"}}); }),
          "undeclared parameter rejected");
    check(
        throws_invalid([&schema] { kadoka::dataset::validate_parameters(schema, {{"need", "x"}, {"count", "1.5"}}); }),
        "integer kind rejected");
    check(throws_invalid([&schema] { kadoka::dataset::validate_parameters(schema, {{"need", "x"}, {"flag", "yes"}}); }),
          "boolean kind rejected");
    check(throws_invalid(
              [&schema] { kadoka::dataset::validate_parameters(schema, {{"need", "x"}, {"mode", "medium"}}); }),
          "allowed values enforced");
    check(!throws_invalid([&schema] {
        kadoka::dataset::validate_parameters(schema,
                                             {{"need", "x"}, {"count", "-3"}, {"flag", "true"}, {"mode", "slow"}});
    }),
          "valid parameters accepted");

    // 参照変換器: dedupe_by_key
    const kadoka::dataset::DedupeByKeyTransformer dedupe;
    const TransformOutput first = dedupe.transform(raw, {});
    check(first.records.size() == 4 && first.records[0].fields.at("moves") == "12", "dedupe keeps first by default");
    const TransformOutput last = dedupe.transform(raw, {{"keep", "last"}});
    check(last.records.size() == 4 && last.records[1].key == "k1" && last.records[1].fields.at("moves") == "99",
          "dedupe keeps last in input order");
    check(throws_invalid([&dedupe, &raw] { (void)dedupe.transform(raw, {{"keep", "middle"}}); }),
          "dedupe rejects unknown keep");
    DatasetSnapshot validation_input = raw;
    validation_input.role = DatasetRole::validation;
    check(dedupe.transform(validation_input, {}).role == DatasetRole::validation, "dedupe preserves role");

    // 参照変換器: field_filter
    const kadoka::dataset::FieldFilterTransformer filter;
    check(filter.transform(raw, {{"field", "kind"}, {"op", "equals"}, {"value", "tactical"}}).records.size() == 3,
          "filter equals");
    check(filter.transform(raw, {{"field", "kind"}, {"op", "not_equals"}, {"value", "tactical"}}).records.size() == 1,
          "filter not_equals drops missing field");
    check(filter.transform(raw, {{"field", "moves"}, {"op", "at_least"}, {"value", "12"}}).records.size() == 3,
          "filter at_least integer");
    check(filter.transform(raw, {{"field", "moves"}, {"op", "at_most"}, {"value", "7"}}).records.size() == 2,
          "filter at_most integer");
    check(throws_invalid(
              [&filter, &raw] { (void)filter.transform(raw, {{"field", "kind"}, {"op", "between"}, {"value", "x"}}); }),
          "filter rejects unknown op");
    check(throws_invalid([&filter, &raw] {
              (void)filter.transform(raw, {{"field", "moves"}, {"op", "at_least"}, {"value", "many"}});
          }),
          "filter rejects non-integer operand");

    // レジストリ: 登録・検索・重複・null・版の列挙
    DatasetTransformerRegistry registry;
    registry.add(std::make_shared<kadoka::dataset::DedupeByKeyTransformer>());
    registry.add(std::make_shared<kadoka::dataset::FieldFilterTransformer>());
    check(registry.size() == 2 && registry.find("dedupe_by_key", "1") != nullptr, "registry add and find");
    check(registry.find("dedupe_by_key", "2") == nullptr && registry.find("missing", "1") == nullptr,
          "registry unknown is nullptr");
    check(throws_invalid([&registry] { registry.add(std::make_shared<kadoka::dataset::DedupeByKeyTransformer>()); }),
          "registry rejects duplicate id and version");
    check(throws_invalid([&registry] { registry.add(nullptr); }), "registry rejects null");
    check(registry.versions("dedupe_by_key") == std::vector<std::string>{"1"}, "versions lists registered version");
    DatasetTransformerRegistry versioned;
    versioned.add(std::make_shared<FakeTransformer>("tactical", passthrough_contract({DatasetRole::training}),
                                                    DatasetRole::training));
    versioned.add(std::make_shared<FakeTransformer>("tactical_v2", passthrough_contract({DatasetRole::training}),
                                                    DatasetRole::training));
    check(versioned.versions("tactical").size() == 1, "versions lists registered versions only");

    // パイプライン: 2手順の適用とプロヴェナンスの連鎖
    DatasetTransformerRegistry pipeline_registry;
    pipeline_registry.add(std::make_shared<kadoka::dataset::DedupeByKeyTransformer>());
    pipeline_registry.add(std::make_shared<kadoka::dataset::FieldFilterTransformer>());
    const DatasetTransformerPipeline pipeline(pipeline_registry);
    const std::vector<PipelineStep> steps = {
        PipelineStep{"dedupe_by_key", "1", {}, "deduped_v1"},
        PipelineStep{"field_filter", "1", {{"field", "kind"}, {"op", "equals"}, {"value", "tactical"}}, "tactical_v1"}};
    const auto result = pipeline.run(raw, steps);
    check(result.output.records.size() == 2 && result.output.dataset_id == "tactical_v1", "pipeline output");
    check(result.provenance.size() == 2, "pipeline provenance count");
    check(result.provenance[0].input_digests[0] == kadoka::dataset::snapshot_digest(raw),
          "provenance links raw digest");
    check(result.provenance[1].input_digests[0] == result.provenance[0].derived_digest, "provenance chain digests");
    check(result.provenance[1].input_dataset_ids[0] == "deduped_v1", "provenance parent dataset id");
    check(result.provenance[1].derived_digest == kadoka::dataset::snapshot_digest(result.output),
          "derived digest matches output");
    const auto untouched = pipeline.run(raw, {});
    check(untouched.provenance.empty() &&
              kadoka::dataset::snapshot_digest(untouched.output) == kadoka::dataset::snapshot_digest(raw),
          "empty pipeline passes input through");

    // パイプライン: 契約違反の拒否
    check(throws_invalid([&pipeline] { (void)pipeline.run(make_raw(), {PipelineStep{"missing", "1", {}, "x_v1"}}); }),
          "unregistered transformer rejected");
    DatasetTransformerRegistry contract_registry;
    contract_registry.add(std::make_shared<FakeTransformer>("bench_only", passthrough_contract({DatasetRole::training}),
                                                            DatasetRole::training));
    TransformerContract benchmark_input;
    benchmark_input.input_roles = {DatasetRole::benchmark};
    benchmark_input.output_roles = {DatasetRole::training};
    contract_registry.add(std::make_shared<FakeTransformer>("wrong_input", benchmark_input, DatasetRole::training));
    contract_registry.add(std::make_shared<FakeTransformer>(
        "wrong_output", passthrough_contract({DatasetRole::benchmark}), DatasetRole::training));
    // flaky は決定的と宣言して非決定に振る舞い、flaky_undeclared は非決定と宣言している
    contract_registry.add(std::make_shared<FakeTransformer>("flaky", passthrough_contract({DatasetRole::training}),
                                                            DatasetRole::training, true));
    TransformerContract nondeterministic = passthrough_contract({DatasetRole::training});
    nondeterministic.deterministic = false;
    contract_registry.add(
        std::make_shared<FakeTransformer>("flaky_undeclared", nondeterministic, DatasetRole::training, true));
    const DatasetTransformerPipeline checked(contract_registry);
    const DatasetTransformerPipeline unchecked(contract_registry, false);
    check(throws_invalid([&checked, &raw] { (void)checked.run(raw, {PipelineStep{"wrong_input", "1", {}, "a_v1"}}); }),
          "input role mismatch rejected");
    check(throws_invalid([&checked, &raw] { (void)checked.run(raw, {PipelineStep{"wrong_output", "1", {}, "b_v1"}}); }),
          "output role outside contract rejected");
    check(throws_runtime([&checked, &raw] { (void)checked.run(raw, {PipelineStep{"flaky", "1", {}, "c_v1"}}); }),
          "declared deterministic but flaky rejected");
    check(!throws_runtime(
              [&checked, &raw] { (void)checked.run(raw, {PipelineStep{"flaky_undeclared", "1", {}, "d_v1"}}); }),
          "undeclared flaky transformer accepted");
    check(!throws_runtime([&unchecked, &raw] { (void)unchecked.run(raw, {PipelineStep{"flaky", "1", {}, "e_v1"}}); }),
          "determinism check can be disabled");
    check(throws_invalid(
              [&checked, &raw] { (void)checked.run(raw, {PipelineStep{"dedupe_by_key", "1", {}, "Bad Id"}}); }),
          "derived id validated");

    // プロヴェナンス: 直列化・読み込み・拒否
    const DatasetProvenance sample = sample_provenance();
    const std::string json = kadoka::dataset::serialize_provenance(sample);
    check(json.find("\"schema\":\"kadoka.dataset_provenance\"") != std::string::npos &&
              json.find("\"version\":1") != std::string::npos,
          "serialized schema name and version");
    check(kadoka::dataset::serialize_provenance(kadoka::dataset::parse_provenance(json)) == json,
          "provenance round trip");
    // JSONの整数は先頭に0を付けられない。01・00は版番号として読み込みを拒否する
    check(throws_invalid([&json] {
              (void)kadoka::dataset::parse_provenance(replace_once(json, "\"version\":1", "\"version\":01"));
          }),
          "integer with a leading zero (01) is rejected");
    check(throws_invalid([&json] {
              (void)kadoka::dataset::parse_provenance(replace_once(json, "\"version\":1", "\"version\":00"));
          }),
          "integer with a leading zero (00) is rejected");
    check(throws_invalid([&json] {
              (void)kadoka::dataset::parse_provenance(replace_once(json, "\"version\":1", "\"version\":-01"));
          }),
          "negative integer with a leading zero (-01) is rejected");
    DatasetProvenance escaped = sample;
    escaped.parameters = {{"value", "a\"b\\c\n"}};
    const std::string escaped_json = kadoka::dataset::serialize_provenance(escaped);
    check(kadoka::dataset::parse_provenance(escaped_json).parameters.at("value") == "a\"b\\c\n",
          "escaped parameter round trip");
    check(throws_invalid([&json] {
              (void)kadoka::dataset::parse_provenance(replace_once(json, "\"version\":1", "\"version\":2"));
          }),
          "unknown version rejected");
    check(throws_invalid([&json] {
              (void)kadoka::dataset::parse_provenance(replace_once(json, "\"version\":1", "\"version\":1.0"));
          }),
          "decimal version rejected");
    check(throws_invalid([&json] {
              (void)kadoka::dataset::parse_provenance(replace_once(json, "kadoka.dataset_provenance", "other.schema"));
          }),
          "unknown schema rejected");
    check(throws_invalid(
              [&json] { (void)kadoka::dataset::parse_provenance(replace_once(json, "{", "{\"extra\":true,")); }),
          "unknown key rejected");
    check(throws_invalid(
              [&json] { (void)kadoka::dataset::parse_provenance(replace_once(json, "{", "{\"version\":1,")); }),
          "duplicate key rejected");
    check(throws_invalid([&json] { (void)kadoka::dataset::parse_provenance(json.substr(0, json.size() - 3)); }),
          "truncated json rejected");
    check(throws_invalid([] { (void)kadoka::dataset::parse_provenance("[1]"); }), "non object root rejected");
    DatasetProvenance bad_digest = sample;
    bad_digest.derived_digest = "ABC";
    check(throws_invalid([&bad_digest] { (void)kadoka::dataset::serialize_provenance(bad_digest); }),
          "invalid digest rejected on serialize");

    // 登録簿への接続: 親を登録簿に置き、派生プロヴェナンスの親IDと世代を登録簿で照合する
    const auto registry_dir = std::filesystem::temp_directory_path() / "kadoka_dataset_transformer_test_registry";
    std::filesystem::remove_all(registry_dir);
    {
        kadoka::dataset::DatasetRegistry registry(registry_dir);
        kadoka::dataset::DatasetMetadata raw_metadata;
        raw_metadata.dataset_id = "raw_v1";
        raw_metadata.source_type = "self_play";
        raw_metadata.created_at = "2026-01-01T00:00:00Z";
        raw_metadata.license = "internal-test";
        raw_metadata.role = DatasetRole::training;
        check(registry.add(raw_metadata), "raw parent registered");

        const DatasetProvenance registry_sample = sample_provenance();
        const auto derived = kadoka::dataset::to_registry_metadata(registry_sample, DatasetRole::training, 0,
                                                                   "2026-01-02T00:00:00Z", "internal-test");
        check(derived.dataset_id == "tactical_v1" && derived.source_type == "derived" &&
                  derived.parent_dataset_id == "raw_v1" && derived.generation == 1 &&
                  derived.role == DatasetRole::training,
              "registry metadata links parent and generation");
        check(registry.add(derived), "derived dataset registered with parent");
        const auto stored = registry.get("tactical_v1");
        check(stored.has_value() && stored->parent_dataset_id == "raw_v1" && stored->generation == 1,
              "registry keeps parent and generation");

        const auto grand = kadoka::dataset::to_registry_metadata(registry_sample, DatasetRole::league_eval, 1,
                                                                 "2026-01-03T00:00:00Z", "internal-test");
        check(grand.generation == 2 && grand.role == DatasetRole::league_eval, "generation follows parent");

        DatasetProvenance orphan = sample_provenance();
        orphan.derived_dataset_id = "orphan_v1";
        orphan.input_dataset_ids = {"missing_v1"};
        const auto orphan_metadata = kadoka::dataset::to_registry_metadata(orphan, DatasetRole::training, 0,
                                                                           "2026-01-02T00:00:00Z", "internal-test");
        check(throws_invalid([&registry, &orphan_metadata] { (void)registry.add(orphan_metadata); }),
              "unknown parent refused by registry");

        DatasetProvenance two_parents = sample_provenance();
        two_parents.input_dataset_ids = {"raw_v1", "tactical_v1"};
        two_parents.input_digests = {std::string(64, 'b'), std::string(64, 'c')};
        check(throws_invalid([&two_parents] {
                  (void)kadoka::dataset::to_registry_metadata(two_parents, DatasetRole::training, 0,
                                                              "2026-01-02T00:00:00Z", "internal-test");
              }),
              "two parents rejected");
        check(throws_invalid([&registry_sample] {
                  (void)kadoka::dataset::to_registry_metadata(registry_sample, DatasetRole::training,
                                                              std::numeric_limits<std::uint32_t>::max(),
                                                              "2026-01-02T00:00:00Z", "internal-test");
              }),
              "generation overflow rejected");
        check(throws_invalid([&registry_sample] {
                  (void)kadoka::dataset::to_registry_metadata(registry_sample, DatasetRole::training, 0,
                                                              "2026-01-02T00:00:00Z", "");
              }),
              "empty license rejected");
        check(throws_invalid([&registry_sample] {
                  (void)kadoka::dataset::to_registry_metadata(registry_sample, DatasetRole::training, 0,
                                                              "2026-01-02 00:00:00", "internal-test");
              }),
              "invalid created_at rejected");

        const auto entry = kadoka::dataset::to_recipe_catalog_entry(registry_sample, DatasetRole::training, 3);
        check(entry.dataset_id == "tactical_v1" && entry.digest == std::string(64, 'a') &&
                  entry.role == DatasetRole::training && entry.record_count == 3,
              "recipe catalog entry carries id, digest, role and count");
        DatasetProvenance empty_digest = sample_provenance();
        empty_digest.derived_digest.clear();
        check(throws_invalid([&empty_digest] {
                  (void)kadoka::dataset::to_recipe_catalog_entry(empty_digest, DatasetRole::training, 3);
              }),
              "recipe catalog entry rejects empty digest");

        kadoka::dataset::DatasetRecipe recipe;
        recipe.split_policy.role = DatasetRole::training;
        recipe.split_policy.require_pinned_digest = true;
        recipe.sources = {{"tactical_v1", std::string(64, 'a'), DatasetRole::training, 1.0, {}}};
        const std::vector<kadoka::dataset::DatasetCatalogEntry> catalog{entry};
        const auto resolved = kadoka::dataset::resolve_dataset_recipe(recipe, catalog);
        check(resolved.errors.empty() && resolved.plan.has_value() && resolved.plan->total_record_count == 3,
              "resolver accepts derived entry with pinned digest");
        recipe.sources.front().expected_digest = std::string(64, 'b');
        const auto mismatched = kadoka::dataset::resolve_dataset_recipe(recipe, catalog);
        check(!mismatched.plan.has_value() && mismatched.errors.size() == 1 &&
                  mismatched.errors.front().code == kadoka::dataset::DatasetResolveErrorCode::digest_mismatch,
              "resolver rejects derived entry with different digest");
    }
    std::filesystem::remove_all(registry_dir);

    std::cout << "dataset_transformer_test checks=" << g_checks << " failures=" << g_failures << '\n';
    return g_failures;
}

} // namespace

/*
{
  "責務": {
    "main": "dataset_transformer_test の全チェックを実行し、失敗があれば非0で終了する"
  },
  "処理": [
    "run_checks を呼ぶ",
    "失敗件数を終了コードにする"
  ],
  "引数": {},
  "戻り値": {
    "exit_code": "0で成功、非0で失敗"
  },
  "副作用": {
    "標準出力": "件数と結果を表示する"
  },
  "エラー": {
    "std::exception": "想定外の例外は報告して非0で終了する"
  }
}
*/
int main() {
    try {
        const int failures = run_checks();
        if (failures != 0) {
            std::cout << "dataset_transformer_test: FAIL\n";
            return 1;
        }
        std::cout << "dataset_transformer_test: PASS (" << g_checks << " checks)\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "dataset_transformer_test: unexpected exception: " << error.what() << '\n';
        return 1;
    }
}
