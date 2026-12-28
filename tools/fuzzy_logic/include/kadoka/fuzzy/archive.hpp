#pragma once

// {
//   責務: [知恵袋archive（過去の知識・採否理由・棋譜由来・世代）の保存と、Champion の昇格・rollback を提供する（#440）],
//   依存: [kadoka/fuzzy/knowledge.hpp, kadoka/fuzzy/learning.hpp]
// }

#include "kadoka/fuzzy/knowledge.hpp"
#include "kadoka/fuzzy/learning.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::fuzzy {

/*
{
  "責務": { "PromotionCriteria": "事前に固定する昇格の条件を保持する" },
  "フィールド": {
    "min_games": "対局数の下限（0 は未設定として常に拒否する）",
    "min_score_rate": "現 Champion に対する得点率の下限",
    "max_loss": "独立標本の誤差が現 Champion より悪化してよい量",
    "max_rules": "規則数の上限",
    "max_conflicts": "矛盾の組の上限",
    "max_eval_micros": "1局面の評価時間の上限（マイクロ秒）"
  },
  "補足": ["閾値の確定値は持たない。pilot の後に呼び出し側が固定する（#440）"]
}
*/
struct PromotionCriteria {
    std::uint64_t min_games = 0;
    double min_score_rate = 1.0;
    double max_loss = 0.0;
    std::size_t max_rules = 0;
    std::size_t max_conflicts = 0;
    double max_eval_micros = 0.0;
};

/*
{
  "責務": { "PromotionEvidence": "候補の昇格判断に使う測定値を保持する" },
  "フィールド": {
    "games": "現 Champion との対局数（対局実行側から受け取る）",
    "score_rate": "候補の得点率（同上）",
    "candidate": "候補の独立標本の測定値",
    "champion": "現 Champion の同じ標本の測定値",
    "eval_micros": "候補の1局面の評価時間"
  }
}
*/
struct PromotionEvidence {
    std::uint64_t games = 0;
    double score_rate = 0.0;
    KnowledgeReport candidate;
    KnowledgeReport champion;
    double eval_micros = 0.0;
};

// {
//   責務: [judge_promotion: 条件を全て満たすか判定する],
//   引数: [evidence: 測定値] [criteria: 条件],
//   戻り値: [満たせば "promote"、満たさなければ最初に外れた条件の固定名]
// }
std::string judge_promotion(const PromotionEvidence& evidence, const PromotionCriteria& criteria);

/*
{
  "責務": { "ArchiveRecord": "1候補の知識と採否を保持する" },
  "フィールド": { "knowledge": "知識", "accepted": "採用したか", "reason": "理由", "games": "由来の対局ID" }
}
*/
struct ArchiveRecord {
    KnowledgeSet knowledge;
    bool accepted = false;
    std::string reason;
    std::vector<std::string> games;
};

/*
{
  "責務": { "KnowledgeArchive": "知恵袋。全候補の記録と Champion の履歴を持ち、記録は消さない" },
  "フィールド": { "records_": "追加順の記録", "champions_": "Champion の版の履歴（末尾が現 Champion）" }
}
*/
class KnowledgeArchive {
  public:
    // {
    //   責務: [add: 候補の記録を追加し、採用なら Champion にする],
    //   引数: [record: 記録],
    //   エラー: [不正な知識、版の重複、理由や対局IDの不正な文字は std::invalid_argument]
    // }
    void add(ArchiveRecord record);

    // {
    //   責務: [champion: 現 Champion の知識を返す],
    //   戻り値: [無ければ nullptr]
    // }
    [[nodiscard]] const KnowledgeSet* champion() const;

    // {
    //   責務: [rollback: 直前の Champion に戻す],
    //   戻り値: [戻せれば true。Champion が1件以下なら false],
    //   副作用: [記録は残し、履歴の末尾だけを外す]
    // }
    bool rollback();

    // {
    //   責務: [records: 全記録を追加順で参照する],
    //   戻り値: [記録の列]
    // }
    [[nodiscard]] const std::vector<ArchiveRecord>& records() const;

    // {
    //   責務: [serialize: archive を版付きテキストにする],
    //   戻り値: [kadoka.fuzzy_archive.v1 の文書]
    // }
    [[nodiscard]] std::string serialize() const;

    // {
    //   責務: [deserialize: 保存した archive を復元する],
    //   引数: [text: 文書],
    //   戻り値: [archive。不正なら nullopt]
    // }
    static std::optional<KnowledgeArchive> deserialize(std::string_view text);

  private:
    std::vector<ArchiveRecord> records_;
    std::vector<std::string> champions_;
};

} // namespace kadoka::fuzzy
