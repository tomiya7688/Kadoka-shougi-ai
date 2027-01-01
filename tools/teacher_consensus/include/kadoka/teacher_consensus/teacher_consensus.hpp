#pragma once

/*
{
  "責務": "複数教師（評価器）の候補手評価を、尺度を混ぜずに教師内順位・尺度別regret・合意度へ変換する（Issue #563）",
  "依存": ["標準ライブラリのみ"],
  "補足": [
    "cp・詰み・WDLの値は生平均しない。比較は教師内の順位と、教師内の最良値からの差（尺度ごとの単位）だけで行う",
    "評価欠損（候補の値が無い）と教師の失敗（評価全体が無い）を区別し、どちらも0で埋めない"
  ]
}
*/

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::teacher_consensus {

/*
{
  "責務": { "ScaleKind": "教師の評価値が属する尺度を識別する。尺度ごとにregretを分けて記録し、混ぜない" },
  "補足": [
    "cp: センチポーン（大きいほど良い）",
    "mate: 詰み評価を手番側の大きいほど良い値に写したもの（写し方は呼び出し側が決める）",
    "wdl: 勝率相当の値（0以上1以下、大きいほど良い）"
  ]
}
*/
enum class ScaleKind : std::uint8_t { cp, mate, wdl };

/*
{
  "責務": { "TeacherColumn": "1教師分の候補手ごとの評価値と、教師全体の失敗の有無を保持する" },
  "フィールド": {
    "teacher_id": "教師の安定ID（空でない・入力内で一意）",
    "scale": "この教師の評価値の尺度",
    "failed": "教師の評価全体が失敗したか（真なら values は全て欠損でなければならない）",
    "values": "候補手の添字順の評価値。nullopt は評価欠損"
  }
}
*/
struct TeacherColumn {
    std::string teacher_id;
    ScaleKind scale = ScaleKind::cp;
    bool failed = false;
    std::vector<std::optional<double>> values;
};

/*
{
  "責務": { "ConsensusInput": "候補手数と教師列をまとめた、合意計算の入力を保持する" },
  "フィールド": {
    "candidate_count": "候補手の数（1以上）",
    "teachers": "教師ごとの列（1件以上）"
  }
}
*/
struct ConsensusInput {
    std::size_t candidate_count = 0;
    std::vector<TeacherColumn> teachers;
};

/*
{
  "責務": { "TeacherResult": "1教師の教師内順位と尺度別regretを保持する" },
  "フィールド": {
    "teacher_id": "教師ID（入力と同じ）",
    "scale": "尺度（入力と同じ）",
    "failed": "教師の評価全体が失敗したか",
    "ranks": "候補手ごとの教師内順位（1始まり、同点は同順位、欠損と失敗はnullopt）",
    "regrets": "候補手ごとの尺度別regret（教師内最良値との差、尺度の単位。欠損と失敗はnullopt）",
    "top_candidates": "教師内順位1位の候補手の添字（同点は複数）"
  }
}
*/
struct TeacherResult {
    std::string teacher_id;
    ScaleKind scale = ScaleKind::cp;
    bool failed = false;
    std::vector<std::optional<std::size_t>> ranks;
    std::vector<std::optional<double>> regrets;
    std::vector<std::size_t> top_candidates;
};

/*
{
  "責務": { "ConsensusReport": "教師ごとの結果と、非失敗教師の合意度を保持する" },
  "フィールド": {
    "teachers": "入力と同じ順の教師ごとの結果",
    "consensus_candidate": "1位に入った教師数が最大の候補手（同数なら添字の小さい方。評価教師が無ければnullopt）",
    "evaluated_teachers": "失敗していない教師の数",
    "failed_teachers": "失敗した教師の数",
    "agreeing_teachers": "1位集合に consensus_candidate を含む評価教師の数",
    "agreement": "agreeing_teachers / evaluated_teachers（合意候補が無ければnullopt）"
  }
}
*/
struct ConsensusReport {
    std::vector<TeacherResult> teachers;
    std::optional<std::size_t> consensus_candidate;
    std::size_t evaluated_teachers = 0;
    std::size_t failed_teachers = 0;
    std::size_t agreeing_teachers = 0;
    std::optional<double> agreement;
};

/*
{
  "責務": { "build_teacher_consensus": "教師列を検証し、教師内順位・尺度別regret・合意度を計算する" },
  "処理": [
    "1: 候補手数・教師数・教師IDの一意性を検証する",
    "2: 各教師の値の長さ・有限性・尺度の範囲を検証し、失敗教師は全て欠損であることを確かめる",
    "3: 教師ごとに同点を同順位とする教師内順位と、最良値からの尺度別regretを求める",
    "4: 評価教師の1位集合から最頻の候補手と合意度を求める"
  ],
  "引数": {
    "input": "候補手数と教師列"
  },
  "戻り値": {
    "report": "教師ごとの結果と合意度"
  },
  "副作用": { "なし": "入力を変更しない" },
  "エラー": {
    "invalid_argument": "候補手数0、教師0件、教師ID重複・空、値の長さ不一致、非有限値、wdlの範囲外、失敗教師に値がある場合"
  },
  "補足": [
    "教師の並び順は結果の意味を変えない（教師順を入れ替えても合意と順位は同じ）",
    "失敗教師は合意度の分母に入れない"
  ]
}
*/
[[nodiscard]] ConsensusReport build_teacher_consensus(const ConsensusInput& input);

} // namespace kadoka::teacher_consensus
