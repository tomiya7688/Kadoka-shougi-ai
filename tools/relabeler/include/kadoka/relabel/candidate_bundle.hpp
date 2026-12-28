#pragma once

#include "kadoka/relabel/relabeler.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace kadoka::relabel {

// {
//   "責務": "CpScore: 手番側から見た centipawn 評価を表す",
//   "フィールド": {"cp": "大きいほど手番側に有利な評価値"}
// }
struct CpScore {
    std::int32_t cp = 0;
};

// {
//   "責務": "MateScore: 手番側から見た詰み手数を表す",
//   "フィールド": {"plies": "正は手番側が詰ます手数、負は詰まされる手数。0 は不正"}
// }
struct MateScore {
    std::int32_t plies = 0;
};

// {
//   "責務": "WdlScore: 手番側から見た勝ち・引き分け・負けの度数を表す",
//   "フィールド": {"win": "勝ちの度数", "draw": "引き分けの度数", "loss": "負けの度数"},
//   "補足": "各度数は 1000000 以下で、合計は 1 以上とする。千分率もそのまま渡せる"
// }
struct WdlScore {
    std::uint32_t win = 0;
    std::uint32_t draw = 0;
    std::uint32_t loss = 0;
};

// {
//   "責務": "TeacherScore: 尺度を保ったまま教師の評価値を保持する"
// }
using TeacherScore = std::variant<CpScore, MateScore, WdlScore>;

// {
//   "責務": "TeacherCandidate: 教師が評価した候補手 1 件を表す",
//   "フィールド": {"move_usi": "USI 形式の着手", "score": "尺度付きの評価値"}
// }
struct TeacherCandidate {
    std::string move_usi;
    TeacherScore score;
};

// {
//   "責務": "TeacherStatus: 教師の評価が得られたか、欠損か、失敗かを区別する",
//   "フィールド": {
//     "completed": "候補手の評価が得られた",
//     "missing": "エラーではないが評価が無い (未実施、対象外、候補なし)",
//     "failed": "評価を試みて失敗した (backend エラー、違法手)"
//   }
// }
enum class TeacherStatus : std::uint8_t { completed, missing, failed };

// {
//   "責務": "TeacherObservation: 1 教師の 1 局面に対する集約前の入力を保持する",
//   "フィールド": {
//     "teacher_id": "教師の一意な ID",
//     "status": "評価の状態",
//     "candidates": "completed の時の候補手。空なら missing として扱う",
//     "error": "失敗や欠損の説明 (任意)"
//   }
// }
struct TeacherObservation {
    std::string teacher_id;
    TeacherStatus status = TeacherStatus::missing;
    std::vector<TeacherCandidate> candidates;
    std::optional<std::string> error;
};

// {
//   "責務": "RankedCandidate: 教師内の順位と尺度別 regret を付けた候補手を表す",
//   "フィールド": {
//     "move_usi": "USI 形式の着手",
//     "score": "入力の評価値",
//     "rank": "教師内順位 (1 が最善。同点は同順位で次の順位は飛ぶ)",
//     "cp_regret": "同じ教師の最善 cp との差 (cp の手だけ)",
//     "mate_ply_regret": "同じ勝敗側の最善の詰みから失った手数 (詰みの手だけ)",
//     "wdl_regret": "同じ教師の最善の期待得点との差 (WDL の手だけ)"
//   }
// }
struct RankedCandidate {
    std::string move_usi;
    TeacherScore score;
    std::size_t rank = 0;
    std::optional<std::int64_t> cp_regret;
    std::optional<std::int64_t> mate_ply_regret;
    std::optional<double> wdl_regret;
};

// {
//   "責務": "TeacherRanking: 1 教師の順位付け結果と状態を保持する",
//   "フィールド": {
//     "teacher_id": "教師 ID",
//     "status": "評価の状態 (候補なしの completed は missing)",
//     "candidates": "順位、着手の順に並べた候補手",
//     "error": "入力の説明"
//   }
// }
struct TeacherRanking {
    std::string teacher_id;
    TeacherStatus status = TeacherStatus::missing;
    std::vector<RankedCandidate> candidates;
    std::optional<std::string> error;
};

// {
//   "責務": "MoveSupport: 着手ごとの支持数と欠損の内訳を保持する",
//   "フィールド": {
//     "move_usi": "USI 形式の着手",
//     "rated": "この手を評価した教師数",
//     "unrated": "評価は完了したがこの手を含まない教師数",
//     "missing": "評価が欠損した教師数",
//     "failed": "評価に失敗した教師数",
//     "top_support": "この手を順位 1 にした教師数"
//   },
//   "補足": "rated + unrated + missing + failed は教師数に一致する"
// }
struct MoveSupport {
    std::string move_usi;
    std::size_t rated = 0;
    std::size_t unrated = 0;
    std::size_t missing = 0;
    std::size_t failed = 0;
    std::size_t top_support = 0;
};

// {
//   "責務": "BundleAudit: 教師と (教師, 着手) の組の欠損を数える",
//   "フィールド": {
//     "teachers": "教師数",
//     "completed_teachers": "評価が得られた教師数",
//     "missing_teachers": "欠損の教師数",
//     "failed_teachers": "失敗の教師数",
//     "rated_cells": "評価がある組の数",
//     "unrated_cells": "完了した教師が含めなかった組の数",
//     "missing_cells": "欠損の教師による組の数",
//     "failed_cells": "失敗の教師による組の数"
//   }
// }
struct BundleAudit {
    std::size_t teachers = 0;
    std::size_t completed_teachers = 0;
    std::size_t missing_teachers = 0;
    std::size_t failed_teachers = 0;
    std::size_t rated_cells = 0;
    std::size_t unrated_cells = 0;
    std::size_t missing_cells = 0;
    std::size_t failed_cells = 0;
};

// {
//   "責務": "TopAgreement: 最善手の合意度を整数の分子と分母で表す",
//   "フィールド": {
//     "moves": "支持が最大の着手 (同数は全て、着手順)",
//     "supporters": "その着手 1 つを順位 1 にした教師数",
//     "ranking_teachers": "順位を持つ教師数 (欠損と失敗は含めない)"
//   }
// }
struct TopAgreement {
    std::vector<std::string> moves;
    std::size_t supporters = 0;
    std::size_t ranking_teachers = 0;

    // {
    //   "責務": "value: 合意度を割合で返す",
    //   "戻り値": "supporters / ranking_teachers。順位を持つ教師が 2 未満なら空"
    // }
    [[nodiscard]] std::optional<double> value() const {
        if (ranking_teachers < 2)
            return std::nullopt;
        return static_cast<double>(supporters) / static_cast<double>(ranking_teachers);
    }
};

// {
//   "責務": "CandidateBundle: 1 局面の教師候補手の集約結果を保持する",
//   "フィールド": {
//     "teachers": "教師 ID 順の順位付け結果",
//     "moves": "着手順の支持と欠損の内訳",
//     "audit": "全体の欠損の数",
//     "agreement": "最善手の合意度"
//   }
// }
struct CandidateBundle {
    std::vector<TeacherRanking> teachers;
    std::vector<MoveSupport> moves;
    BundleAudit audit;
    TopAgreement agreement;
};

// {
//   "責務": "build_candidate_bundle: 尺度の異なる教師候補手を平均せずに集約する",
//   "処理": ["入力を検証する", "教師内の順位と尺度別 regret を求める", "支持・欠損・合意度を数える"],
//   "引数": {"observations": "1 局面に対する教師ごとの入力 (順序は結果に影響しない)"},
//   "戻り値": "CandidateBundle",
//   "エラー": "空の一覧、空や重複の ID と着手、詰み 0、不正な WDL、WDL と他の尺度の混在、completed 以外の候補は std::invalid_argument"
// }
[[nodiscard]] CandidateBundle build_candidate_bundle(std::span<const TeacherObservation> observations);

// {
//   "責務": "observations_from_record: 既存の RelabelRecord を集約の入力へ変換する",
//   "処理": [
//     "失敗した評価は failed にする (合法手なしは missing)",
//     "着手を返した評価は cp の候補 1 件にする",
//     "投了などの着手以外は missing にする"
//   ],
//   "引数": {"record": "再評価の記録 (変更しない)"},
//   "戻り値": "教師ごとの入力。教師 ID は participant ID",
//   "補足": "SearchResult は候補手 1 件と cp だけを持つ。複数候補と詰み・WDL の受け口は Issue #47 の出力を接続する時に追加する"
// }
[[nodiscard]] std::vector<TeacherObservation> observations_from_record(const RelabelRecord& record);

} // namespace kadoka::relabel
