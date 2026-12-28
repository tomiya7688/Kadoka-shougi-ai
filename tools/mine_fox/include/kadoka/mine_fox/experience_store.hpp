#pragma once

#include "kadoka/position.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace kadoka::shogi::mine_fox {

/*
{
  "責務": { "make_position_key": "局面を、途中経路を含まない正準キーへ変換する" },
  "処理": [
    "Position の SFEN を作り、盤面・手番・持ち駒の3項目だけを残す",
    "手数（ply）は経路に依存するため捨てる"
  ],
  "引数": { "position": "キー化する局面" },
  "戻り値": { "key": "盤面（成り・先後を含む）・手番・持ち駒を空白で区切った文字列。同一局面なら同一文字列" },
  "補足": ["ハッシュではなく内容そのものなので衝突しない。タブと改行を含まない"]
}
*/
[[nodiscard]] std::string make_position_key(const Position& position);

/*
{
  "責務": { "ExperienceSource": "経験の出自（provenance）を表す" },
  "フィールド": { "SelfPlay": "自分達のAIが生成した対局。主軸", "External": "外部棋譜。補助であり絶対的な正解として扱わない" }
}
*/
enum class ExperienceSource : std::uint8_t { SelfPlay = 0, External = 1 };

inline constexpr std::size_t kSourceCount = 2;

/*
{
  "責務": { "Estimate": "ある出自の経験から得た期待値の平均と回数を保持する" },
  "フィールド": { "mean": "手番側から見た期待値 [0,1]。回数 0 の間は事前値 0.5", "visits": "累積した試行回数（visit_count の和）" }
}
*/
struct Estimate {
    double mean{0.5};
    std::uint64_t visits{0};
};

/*
{
  "責務": { "SourceWeights": "出自ごとの重みを保持し、出自を分離して合成できるようにする" },
  "フィールド": {
    "self_play": "自己生成データの重み（暫定 preset、#504）",
    "external": "外部棋譜の重み。自己生成より小さく置く（暫定 preset、#504）"
  }
}
*/
struct SourceWeights {
    double self_play{1.0};
    double external{0.25};
};

/*
{
  "責務": { "Blended": "出自の重みで合成した期待値・有効試行回数・確信度を保持する" },
  "フィールド": {
    "value": "合成した期待値 [0,1]。経験が無ければ 0.5",
    "effective_visits": "重み付き試行回数",
    "confidence": "n/(n+k) で表す確信度 [0,1]",
    "uncertainty": "1 - confidence"
  }
}
*/
struct Blended {
    double value{0.5};
    double effective_visits{0.0};
    double confidence{0.0};
    double uncertainty{1.0};
};

/*
{
  "責務": { "ActionRecord": "ある局面での1つの着手の Q 値を出自別に保持する" },
  "フィールド": { "by_source": "出自ごとの Estimate" }
}
*/
struct ActionRecord {
    std::array<Estimate, kSourceCount> by_source{};
};

/*
{
  "責務": { "PositionRecord": "ある局面の V 値と、各着手の Q 値を保持する" },
  "フィールド": { "value": "局面の V(s) を出自別に保持", "actions": "USI 着手から Q(s,a) への表（順序付きで保存が安定）" }
}
*/
struct PositionRecord {
    std::array<Estimate, kSourceCount> value{};
    std::map<std::string, ActionRecord> actions{};
};

/*
{
  "責務": { "blend": "出自別の Estimate を重みで合成する" },
  "処理": [
    "有効試行回数 = 出自ごとの 重み×試行回数 の和",
    "期待値 = 重み×試行回数で重み付けした平均。有効試行回数が 0 なら 0.5",
    "確信度 = n/(n+confidence_k)"
  ],
  "引数": { "estimates": "出自別の Estimate", "weights": "出自の重み", "confidence_k": "確信度の半飽和回数（暫定 preset、#504）" },
  "戻り値": { "blended": "合成結果" }
}
*/
[[nodiscard]] Blended blend(const std::array<Estimate, kSourceCount>& estimates, const SourceWeights& weights,
                            double confidence_k);

/*
{
  "責務": { "StoreMetrics": "経験の再利用効率と記憶量を測る指標を保持する" },
  "フィールド": {
    "positions": "記録した局面数",
    "action_entries": "記録した (局面,着手) の数",
    "experiences": "取り込んだ経験の総数",
    "reused_experiences": "取り込み時にすでに知っていた局面へ入った経験の数",
    "aggregation_ratio": "experiences / positions。同一局面へ経験が集約された度合い",
    "reuse_ratio": "reused_experiences / experiences",
    "approx_bytes": "キー文字列と記録の概算バイト数。湯のみコウモリとの比較に使う"
  }
}
*/
struct StoreMetrics {
    std::size_t positions{0};
    std::size_t action_entries{0};
    std::uint64_t experiences{0};
    std::uint64_t reused_experiences{0};
    double aggregation_ratio{0.0};
    double reuse_ratio{0.0};
    std::size_t approx_bytes{0};
};

/*
{
  "責務": { "ExperienceStore": "局面キー単位で V・Q・訪問回数を保持するハッシュ表（tabular）。経路は保持しない" },
  "処理": [
    "異なる棋譜から同一局面へ来た経験を同じ PositionRecord へ集約する",
    "出自別に平均と回数を分けて持ち、重みで合成して読む",
    "世代とモデル版を持ち、checkpoint として保存・復元できる"
  ],
  "フィールド": {
    "records_": "局面キーから PositionRecord への表",
    "model_version_": "checkpoint のモデル版名",
    "generation_": "自己対局の世代番号",
    "experiences_": "取り込んだ経験の総数",
    "reused_": "既知局面へ入った経験の数"
  }
}
*/
class ExperienceStore {
  public:
    /*
    {
      "責務": { "ExperienceStore": "空の store を作る" },
      "引数": { "model_version": "モデル版名。空・タブ・改行は不可" },
      "エラー": { "std::invalid_argument": "model_version が不正" }
    }
    */
    explicit ExperienceStore(std::string model_version = "v1");

    /*
    {
      "責務": { "find": "局面キーの記録を読む" },
      "引数": { "key": "局面キー" },
      "戻り値": { "record": "記録。無ければ nullptr" }
    }
    */
    [[nodiscard]] const PositionRecord* find(const std::string& key) const;

    /*
    {
      "責務": { "record_experience": "1件の経験の到着を数え、局面の記録を用意する" },
      "処理": ["既知局面なら reused を増やす", "経験総数を増やす", "未知なら空の記録を作る"],
      "引数": { "key": "局面キー" },
      "戻り値": { "record": "更新対象の記録" },
      "副作用": { "experiences_": "増える", "reused_": "既知局面なら増える", "records_": "未知なら追加" }
    }
    */
    PositionRecord& record_experience(const std::string& key);

    /*
    {
      "責務": { "update_estimate": "Estimate を重み付き逐次平均で更新する" },
      "処理": [
        "n_new = n + weight とし、学習率 = max(weight×confidence/n_new, min_learning_rate×confidence) を 1 で頭打ちにする",
        "mean += 学習率 × (target - mean)、visits = n_new"
      ],
      "引数": {
        "estimate": "更新対象",
        "target": "教師値 [0,1]",
        "weight": "試行回数としての重み（visit_count）",
        "confidence": "教師値の確信度 [0,1]",
        "min_learning_rate": "学習率の下限。0 なら純粋な標本平均（暫定 preset、#504）"
      },
      "副作用": { "estimate": "mean と visits が変わる" }
    }
    */
    static void update_estimate(Estimate& estimate, double target, std::uint64_t weight, double confidence,
                                double min_learning_rate);

    /*
    {
      "責務": { "state_value": "局面の V(s) を重みで合成して返す" },
      "引数": { "key": "局面キー", "weights": "出自の重み", "confidence_k": "確信度の半飽和回数" },
      "戻り値": { "blended": "未知局面は 0.5・確信度 0" }
    }
    */
    [[nodiscard]] Blended state_value(const std::string& key, const SourceWeights& weights, double confidence_k) const;

    /*
    {
      "責務": { "action_value": "局面の着手 Q(s,a) を重みで合成して返す" },
      "引数": { "key": "局面キー", "move_usi": "USI 着手", "weights": "出自の重み", "confidence_k": "確信度の半飽和回数" },
      "戻り値": { "blended": "未知の (局面,着手) は 0.5・確信度 0" }
    }
    */
    [[nodiscard]] Blended action_value(const std::string& key, const std::string& move_usi,
                                       const SourceWeights& weights, double confidence_k) const;

    /*
    {
      "責務": { "metrics": "再利用効率と記憶量の指標を計算する" },
      "戻り値": { "metrics": "StoreMetrics" }
    }
    */
    [[nodiscard]] StoreMetrics metrics() const;

    /*
    {
      "責務": { "model_version": "モデル版名を返す" },
      "戻り値": { "version": "モデル版名" }
    }
    */
    [[nodiscard]] const std::string& model_version() const noexcept;

    /*
    {
      "責務": { "set_model_version": "モデル版名を変更する" },
      "引数": { "version": "新しい版名。空・タブ・改行は不可" },
      "副作用": { "model_version_": "更新される" },
      "エラー": { "std::invalid_argument": "version が不正" }
    }
    */
    void set_model_version(std::string version);

    /*
    {
      "責務": { "generation": "自己対局の世代番号を返す" },
      "戻り値": { "generation": "世代番号" }
    }
    */
    [[nodiscard]] std::uint64_t generation() const noexcept;

    /*
    {
      "責務": { "advance_generation": "世代番号を 1 進める" },
      "副作用": { "generation_": "1 増える" }
    }
    */
    void advance_generation() noexcept;

    /*
    {
      "責務": { "records": "全記録を読み取り専用で返す（保存・検査用）" },
      "戻り値": { "records": "局面キーから記録への表" }
    }
    */
    [[nodiscard]] const std::map<std::string, PositionRecord>& records() const noexcept;

    /*
    {
      "責務": { "restore": "checkpoint 復元用に内部状態を一括設定する" },
      "引数": { "records": "記録", "generation": "世代", "experiences": "経験総数", "reused": "再利用数" },
      "副作用": { "全フィールド": "置き換わる" }
    }
    */
    void restore(std::map<std::string, PositionRecord> records, std::uint64_t generation, std::uint64_t experiences,
                 std::uint64_t reused);

    /*
    {
      "責務": { "experiences": "取り込んだ経験の総数を返す" },
      "戻り値": { "count": "経験総数" }
    }
    */
    [[nodiscard]] std::uint64_t experiences() const noexcept;

    /*
    {
      "責務": { "reused": "既知局面へ入った経験の数を返す" },
      "戻り値": { "count": "再利用数" }
    }
    */
    [[nodiscard]] std::uint64_t reused() const noexcept;

  private:
    std::map<std::string, PositionRecord> records_{};
    std::string model_version_{};
    std::uint64_t generation_{0};
    std::uint64_t experiences_{0};
    std::uint64_t reused_{0};
};

/*
{
  "責務": { "serialize_checkpoint": "store を version 付きテキストの checkpoint へ変換する" },
  "処理": [
    "ヘッダ・モデル版・世代・経験総数・再利用数を書く",
    "局面を P 行、その着手を A 行として、キー順・USI 順に出力する",
    "実数は std::to_chars の最短表現で書き、復元で同じ値になる"
  ],
  "引数": { "store": "保存対象" },
  "戻り値": { "text": "同じ store なら常に同じバイト列" }
}
*/
[[nodiscard]] std::string serialize_checkpoint(const ExperienceStore& store);

/*
{
  "責務": { "deserialize_checkpoint": "checkpoint を検証して store へ復元する" },
  "引数": { "text": "serialize_checkpoint の出力" },
  "戻り値": { "store": "復元した store" },
  "エラー": { "std::invalid_argument": "ヘッダ不一致・列数不正・数値不正・A 行が P 行より前・局面の重複・末尾の LF 欠落" }
}
*/
[[nodiscard]] ExperienceStore deserialize_checkpoint(std::string_view text);

/*
{
  "責務": { "save_checkpoint_file": "store の checkpoint をファイルへ保存する" },
  "処理": ["path に .tmp を付けた一時ファイルへ全文を書く", "書き込みに成功してから path へ改名し、途中失敗で既存ファイルを壊さない"],
  "引数": { "store": "保存対象", "path": "保存先" },
  "戻り値": "なし",
  "副作用": { "ファイル": "path を置き換える" },
  "エラー": { "std::runtime_error": "書き込みまたは改名に失敗" }
}
*/
void save_checkpoint_file(const ExperienceStore& store, const std::string& path);

/*
{
  "責務": { "load_checkpoint_file": "checkpoint ファイルから store を復元する" },
  "引数": { "path": "save_checkpoint_file が作ったファイル" },
  "戻り値": { "store": "復元した store" },
  "エラー": { "std::runtime_error": "開けない・読めない", "std::invalid_argument": "内容が不正" }
}
*/
[[nodiscard]] ExperienceStore load_checkpoint_file(const std::string& path);

} // namespace kadoka::shogi::mine_fox
