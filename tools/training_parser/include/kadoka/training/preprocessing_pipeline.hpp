#pragma once

#include "kadoka/training/parser.hpp"

#include <cstddef>
#include <cstdint>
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

/*
{
  "責務": {"PreprocessingPipelineConfig": "前処理段の並びを保持する設定。段の順序には意味がある"},
  "フィールド": {"steps": "実行する前処理段の安定ID。既定値は空"},
  "補足": ["serialize_preprocessing_pipeline_config と deserialize_preprocessing_pipeline_config で往復できる"]
}
*/
struct PreprocessingPipelineConfig {
    std::vector<std::string> steps{};
};

/*
{
  "責務": {"PreprocessingSummary": "前処理パイプラインの入出力と除外の件数を集計する"},
  "フィールド": {
    "input_records": "受け取ったレコード数",
    "emitted_records": "下流へ送ったレコード数",
    "invalid_records": "不正局面として除外した数",
    "duplicate_records": "重複除去で捨てた数",
    "expanded_records": "左右反転で追加したレコード数",
    "forwarded_errors": "下流へ転送した解析エラー数"
  }
}
*/
struct PreprocessingSummary {
    std::size_t input_records{0};
    std::size_t emitted_records{0};
    std::size_t invalid_records{0};
    std::size_t duplicate_records{0};
    std::size_t expanded_records{0};
    std::size_t forwarded_errors{0};
};

/*
{
  "責務": {"PreprocessorContext": "段をまたいで共有する重複判定の状態と集計先を保持する"},
  "フィールド": {
    "seen_records": "出現済みの正規化キー",
    "summary": "集計先。所有しない"
  },
  "副作用": {"apply": "seen_records と summary を更新する"}
}
*/
struct PreprocessorContext {
    std::unordered_set<std::string> seen_records{};
    PreprocessingSummary* summary{nullptr};
};

/*
{
  "責務": {"Preprocessor": "1 件のレコードを 0 件以上のレコードへ変換する前処理段の共通インターフェース"},
  "処理": ["id で安定IDを返す", "apply で残すレコードを出力へ追加する"],
  "補足": ["段は状態を持たない。状態は PreprocessorContext に置く"]
}
*/
class Preprocessor {
  public:
    virtual ~Preprocessor() = default;

    /*
    {
      "責務": {"id": "設定ファイルに書く安定IDを返す"},
      "処理": ["段が持つ固定のIDを返す"],
      "戻り値": {"段のID": "参照は段の寿命に従う"},
      "エラー": {}
    }
    */
    [[nodiscard]] virtual std::string_view id() const noexcept = 0;

    /*
    {
      "責務": {"apply": "入力 1 件を処理し、残すレコードを出力へ追加する"},
      "処理": ["入力を検査または変換する", "残すレコードを output へ追加する"],
      "引数": {
        "input": "処理対象のレコード",
        "output": "結果を追加する先。0件で除外、複数件で展開を表す",
        "context": "重複判定と集計の状態"
      },
      "戻り値": [],
      "副作用": {"context": "集計と重複判定の状態を更新する"},
      "エラー": {"std::invalid_argument": "変換できない局面。exclude_invalid を前段に置けば防げる"}
    }
    */
    virtual void apply(const ParsedRecord& input, std::vector<ParsedRecord>& output,
                       PreprocessorContext& context) const = 0;
};

/*
{
  "責務": {"PreprocessorRegistry": "安定IDから前処理段を生成する工場の登録簿"},
  "フィールド": {"factories_": "IDから工場への対応。std::map により列挙順が決まる"},
  "補足": ["同じIDの二重登録と空のIDは拒否する"]
}
*/
class PreprocessorRegistry {
  public:
    using Factory = std::function<std::shared_ptr<const Preprocessor>()>;

    /*
    {
      "責務": {"add": "安定IDに対応する工場を登録する"},
      "処理": ["空のIDと空の工場を拒否する", "重複したIDを拒否する", "工場を登録する"],
      "引数": {
        "id": "登録する安定ID",
        "factory": "段を生成する工場"
      },
      "戻り値": [],
      "副作用": {"factories_": "1 件追加する"},
      "エラー": {"std::invalid_argument": "IDが空、工場が空、またはIDが登録済み"}
    }
    */
    void add(std::string id, Factory factory);

    /*
    {
      "責務": {"create": "安定IDから前処理段を生成する"},
      "処理": ["登録されていなければ空を返す", "工場で段を生成する", "生成した段のIDを検査する"],
      "引数": {"id": "生成する段の安定ID"},
      "戻り値": {"段": "生成した段。未登録のIDでは空の shared_ptr"},
      "エラー": {"std::logic_error": "工場が返した段のIDが要求IDと違う"}
    }
    */
    [[nodiscard]] std::shared_ptr<const Preprocessor> create(std::string_view id) const;

  private:
    std::map<std::string, Factory> factories_{};
};

/*
{
  "責務": {"make_reference_preprocessor_registry": "参照の 4 段を登録した登録簿を作る"},
  "処理": ["exclude_invalid・normalize_side_to_move・expand_file_mirror・deduplicate を登録する"],
  "戻り値": {"登録簿": "参照の 4 段を持つ PreprocessorRegistry"},
  "エラー": {}
}
*/
[[nodiscard]] PreprocessorRegistry make_reference_preprocessor_registry();

/*
{
  "責務": {"make_reference_preprocessing_pipeline_config": "参照の既定順序（4 段）の設定を作る"},
  "戻り値": {"設定": "既定順序の PreprocessingPipelineConfig"},
  "エラー": {}
}
*/
[[nodiscard]] PreprocessingPipelineConfig make_reference_preprocessing_pipeline_config();

/*
{
  "責務": {"serialize_preprocessing_pipeline_config": "設定を版付きの JSON 文字列へ変換する"},
  "処理": ["schema・version・steps の順に JSON を組み立てる", "文字列はエスケープして書く"],
  "引数": {"config": "変換する設定"},
  "戻り値": {"json": "schema・version・steps を持つ JSON 文字列"},
  "エラー": {}
}
*/
[[nodiscard]] std::string serialize_preprocessing_pipeline_config(const PreprocessingPipelineConfig& config);

/*
{
  "責務": {"deserialize_preprocessing_pipeline_config": "版付き JSON 文字列を設定へ戻す"},
  "処理": ["JSON を厳密に読む", "未知または重複したフィールドを拒否する", "schema・version・steps を検査する", "空の段IDを拒否する"],
  "引数": {"json": "serialize_preprocessing_pipeline_config の出力"},
  "戻り値": {"config": "復元した PreprocessingPipelineConfig"},
  "エラー": {
    "std::invalid_argument": "不正な JSON、未知または重複したフィールド、未対応の schema や version、空の段ID"
  }
}
*/
[[nodiscard]] PreprocessingPipelineConfig deserialize_preprocessing_pipeline_config(std::string_view json);

/*
{
  "責務": {"PreprocessingPipeline": "設定の順に前処理段を通し、結果を下流の ParsedRecordSink へ送る"},
  "フィールド": {
    "steps_": "生成済みの段の列",
    "downstream_": "下流の出力先。所有しない",
    "context_": "重複判定と集計の状態",
    "summary_": "集計値"
  },
  "処理": ["コンストラクタで段を生成する", "on_record で段を順に適用する", "on_error で解析エラーを転送する"],
  "補足": ["context_.summary が summary_ を指すため、コピーと移動は禁止する"]
}
*/
class PreprocessingPipeline final : public ParsedRecordSink {
  public:
    /*
    {
      "責務": {"PreprocessingPipeline": "設定から段を生成し、下流の出力先を結びつける"},
      "処理": ["設定の段IDを登録簿から生成する", "未登録のIDを拒否する", "集計先を結びつける"],
      "引数": {
        "config": "段の順序",
        "registry": "段を生成する登録簿",
        "downstream": "結果の送り先。寿命は呼び出し側が保証する"
      },
      "副作用": {"steps_": "生成した段を保持する"},
      "エラー": {"std::invalid_argument": "未登録の段ID"}
    }
    */
    PreprocessingPipeline(PreprocessingPipelineConfig config, const PreprocessorRegistry& registry,
                          ParsedRecordSink& downstream);

    PreprocessingPipeline(const PreprocessingPipeline&) = delete;
    PreprocessingPipeline& operator=(const PreprocessingPipeline&) = delete;
    PreprocessingPipeline(PreprocessingPipeline&&) = delete;
    PreprocessingPipeline& operator=(PreprocessingPipeline&&) = delete;
    ~PreprocessingPipeline() override = default;

    /*
    {
      "責務": {"on_record": "1 件のレコードを段の順に通し、残った全件を下流へ送る"},
      "処理": ["入力件数を数える", "各段で 0 件以上へ変換する", "残りを下流へ送り、送信件数を数える"],
      "引数": {"record": "受け取るレコード"},
      "戻り値": [],
      "副作用": {
        "summary_": "件数を更新する",
        "context_": "重複判定の状態を更新する",
        "downstream": "on_record を呼ぶ"
      },
      "エラー": {"std::invalid_argument": "段が変換できない局面を受けた時。呼び出し元へ伝播する"}
    }
    */
    void on_record(ParsedRecord record) override;

    /*
    {
      "責務": {"on_error": "解析エラーを集計して下流へそのまま転送する"},
      "処理": ["forwarded_errors を増やす", "下流の on_error を呼ぶ"],
      "引数": {"error": "転送する解析エラー"},
      "戻り値": [],
      "副作用": {"summary_": "forwarded_errors を増やす", "downstream": "on_error を呼ぶ"},
      "エラー": {}
    }
    */
    void on_error(ParseError error) override;

    /*
    {
      "責務": {"summary": "現在の集計値を参照で返す"},
      "戻り値": {"summary": "PreprocessingSummary への const 参照"},
      "エラー": {}
    }
    */
    [[nodiscard]] const PreprocessingSummary& summary() const noexcept {
        return summary_;
    }

    /*
    {
      "責務": {"reset": "独立したデータセットで再利用するため、重複判定と集計を初期化する"},
      "処理": ["重複判定の状態を空にする", "集計値を既定値へ戻す"],
      "戻り値": [],
      "副作用": {"context_": "seen_records を空にする", "summary_": "既定値へ戻す"},
      "補足": ["段の設定は変えない"]
    }
    */
    void reset();

  private:
    std::vector<std::shared_ptr<const Preprocessor>> steps_{};
    ParsedRecordSink* downstream_{nullptr};
    PreprocessorContext context_{};
    PreprocessingSummary summary_{};
};

} // namespace kadoka::shogi::training
