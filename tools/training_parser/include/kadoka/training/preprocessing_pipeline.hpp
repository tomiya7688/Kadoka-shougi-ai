#pragma once

#include "kadoka/training/parser.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace kadoka::shogi::training {

inline constexpr std::string_view kPreprocessingConfigSchema = "kadoka.training_preprocessing_pipeline";
inline constexpr std::uint32_t kPreprocessingConfigVersion = 1;

inline constexpr std::string_view kExcludeInvalidPreprocessorId = "exclude_invalid";
inline constexpr std::string_view kNormalizeSidePreprocessorId = "normalize_side_to_move";
inline constexpr std::string_view kExpandFileMirrorPreprocessorId = "expand_file_mirror";
inline constexpr std::string_view kDeduplicatePreprocessorId = "deduplicate";

/* {
   "責務": "前処理の構成を保持する",
   "フィールド": "steps: 実行順に並べた前処理ID"
} */
struct PreprocessingPipelineConfig {
    std::vector<std::string> steps{};
};

/* {
   "責務": "前処理の件数を集計する",
   "フィールド": "入力・出力・不正・重複・展開・転送エラーの件数"
} */
struct PreprocessingSummary {
    std::size_t input_records{0};
    std::size_t emitted_records{0};
    std::size_t invalid_records{0};
    std::size_t duplicate_records{0};
    std::size_t expanded_records{0};
    std::size_t forwarded_errors{0};
};

/* {
   "責務": "1つの段の実行状態を保持する",
   "フィールド": "seen_records: その段が受理した重複判定キー、summary: 共有の集計先",
   "補足": "パイプラインは段ごとに別の状態を持つ"
} */
struct PreprocessorContext {
    std::unordered_set<std::string> seen_records{};
    PreprocessingSummary* summary{nullptr};
};

/* {
   "責務": "差し替え可能な前処理の段の境界"
} */
class Preprocessor {
  public:
    /* {
       "責務": "派生した段を基底型から破棄する"
    } */
    virtual ~Preprocessor() = default;

    /* {
       "責務": "段の識別子を返す",
       "戻り値": "設定に保存する安定したID"
    } */
    [[nodiscard]] virtual std::string_view id() const noexcept = 0;
    /* {
       "責務": "1件を変換する",
       "処理": "除外、素通し、複数件の出力のいずれかを行う",
       "引数": "input: 入力、output: 出力の追加先、context: この段の状態",
       "戻り値": "なし"
    } */
    virtual void apply(const ParsedRecord& input, std::vector<ParsedRecord>& output,
                       PreprocessorContext& context) const = 0;
};

/* {
   "責務": "前処理IDと生成関数を対応づける"
} */
class PreprocessorRegistry {
  public:
    using Factory = std::function<std::shared_ptr<const Preprocessor>()>;

    /* {
       "責務": "生成関数を登録する",
       "引数": "id: 前処理ID、factory: 生成関数",
       "戻り値": "なし",
       "エラー": "空または重複の指定は std::invalid_argument"
    } */
    void add(std::string id, Factory factory);
    /* {
       "責務": "IDから段を生成する",
       "引数": "id: 前処理ID",
       "戻り値": "段。未登録なら空",
       "エラー": "生成結果が不正なら std::logic_error"
    } */
    [[nodiscard]] std::shared_ptr<const Preprocessor> create(std::string_view id) const;

  private:
    std::map<std::string, Factory> factories_{};
};

/* {
   "責務": "標準の4段を登録した登録表を作る",
   "戻り値": "登録表"
} */
[[nodiscard]] PreprocessorRegistry make_reference_preprocessor_registry();
/* {
   "責務": "標準の実行順を持つ設定を作る",
   "戻り値": "設定"
} */
[[nodiscard]] PreprocessingPipelineConfig make_reference_preprocessing_pipeline_config();

/* {
   "責務": "設定をJSON文字列にする",
   "引数": "config: 設定",
   "戻り値": "版付きJSON",
   "エラー": "空の前処理IDは std::invalid_argument"
} */
[[nodiscard]] std::string serialize_preprocessing_pipeline_config(const PreprocessingPipelineConfig& config);
/* {
   "責務": "JSON文字列から設定を読む",
   "引数": "json: 版付きJSON",
   "戻り値": "設定",
   "エラー": "形式・版の不一致は std::invalid_argument"
} */
[[nodiscard]] PreprocessingPipelineConfig deserialize_preprocessing_pipeline_config(std::string_view json);

/* {
   "責務": "設定をファイルへ保存する",
   "処理": "同じ場所の一時ファイルに書いてから置き換える",
   "引数": "path: 保存先、config: 設定",
   "戻り値": "なし",
   "副作用": "path と path.tmp を書き換える",
   "エラー": "書込みや置換の失敗は std::runtime_error または std::filesystem::filesystem_error"
} */
void save_preprocessing_pipeline_config(const std::filesystem::path& path, const PreprocessingPipelineConfig& config);
/* {
   "責務": "設定ファイルを読む",
   "引数": "path: 読込み元",
   "戻り値": "設定",
   "エラー": "開けないか読めなければ std::runtime_error、内容が不正なら std::invalid_argument"
} */
[[nodiscard]] PreprocessingPipelineConfig load_preprocessing_pipeline_config(const std::filesystem::path& path);

/* {
   "責務": "ParsedRecordに段を順に適用して下流へ渡す",
   "補足": "下流は利用側が所有する。自身はコピーと移動をしない"
} */
class PreprocessingPipeline final : public ParsedRecordSink {
  public:
    /* {
       "責務": "設定から段を組み立てる",
       "引数": "config: 設定、registry: 登録表、downstream: 出力先",
       "戻り値": "なし",
       "エラー": "未登録のIDは std::invalid_argument"
    } */
    PreprocessingPipeline(const PreprocessingPipelineConfig& config, const PreprocessorRegistry& registry,
                          ParsedRecordSink& downstream);

    /* {
       "責務": "段の状態が集計先を指すため、コピーを禁止する"
    } */
    PreprocessingPipeline(const PreprocessingPipeline&) = delete;
    /* {
       "責務": "コピー代入を禁止する"
    } */
    PreprocessingPipeline& operator=(const PreprocessingPipeline&) = delete;

    /* {
       "責務": "1件を前処理して下流へ渡す",
       "引数": "record: 入力",
       "戻り値": "なし",
       "エラー": "不正なSFENを変換段が受けると std::invalid_argument"
    } */
    void on_record(ParsedRecord record) override;
    /* {
       "責務": "解析エラーをそのまま下流へ渡す",
       "引数": "error: 解析エラー",
       "戻り値": "なし"
    } */
    void on_error(ParseError error) override;

    /* {
       "責務": "集計を参照する",
       "戻り値": "現在の件数"
    } */
    [[nodiscard]] const PreprocessingSummary& summary() const noexcept {
        return summary_;
    }

    /* {
       "責務": "集計と重複判定の状態を消す",
       "戻り値": "なし"
    } */
    void reset();

  private:
    std::vector<std::shared_ptr<const Preprocessor>> steps_{};
    ParsedRecordSink* downstream_{nullptr};
    std::vector<PreprocessorContext> contexts_{};
    PreprocessingSummary summary_{};
};

} // namespace kadoka::shogi::training
