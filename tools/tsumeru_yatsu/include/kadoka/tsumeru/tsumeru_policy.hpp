#pragma once

/*
{
  "責務": "つめるやつ（Issue #196）の時間・ノード打切り、合法fallback、守備専用依存の検査、登録情報を、局面や合法手生成に依存しない純粋関数として提供する",
  "依存": ["標準ライブラリのみ"]
}
*/

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::tsumeru {

/* 登録ID（Registry ID）。設計書の作業名 tsumeru_yatsu（doc/ai/tsumeru_yatsu/INTEGRATION_V1.md）に合わせる。#196 */
inline constexpr const char* kTsumeruYatsuId = "tsumeru_yatsu";

/*
{
  "責務": { "TsumeruLimits": "1手の探索の打切り条件（ノード数と時間）を保持する" },
  "フィールド": {
    "node_limit": "探索ノード数の上限（1以上）。既定は 20000。既存の pure_tabu_search（#485）の既定に合わせる。#196",
    "time_limit_ms": "探索時間の上限（ミリ秒、1以上）。空なら時間制限なし。既定は 10000（1手 10 秒。TIME_CONTROL_V1 に合わせる）。#196"
  },
  "補足": ["既定値は Issue #196 で確定していない。実測後に #196 の完了条件で見直す"]
}
*/
struct TsumeruLimits {
    std::int64_t node_limit = 20000; /* 既定値。既存の pure_tabu_search（#485）に合わせる。#196 */
    std::optional<std::int64_t> time_limit_ms{10000}; /* 既定値は1手10秒（TIME_CONTROL_V1）。#196 */
};

/*
{
  "責務": { "StopReason": "探索を続けるか、どの上限で止まったかを表す" },
  "値": {
    "Running": "どの上限にも達していない。探索を続けてよい",
    "NodeLimit": "探索ノード数が node_limit に達した",
    "TimeLimit": "経過時間が time_limit_ms に達した（ノード上限に達していない時だけ使う）"
  }
}
*/
enum class StopReason : std::uint8_t {
    Running,
    NodeLimit,
    TimeLimit,
};

/*
{
  "責務": { "decide_stop": "探索の途中の使用量から、探索を続けるか止めるかを決める" },
  "処理": [
    "limits の node_limit が1未満、または time_limit_ms が指定されて1未満なら例外を送出する",
    "nodes または elapsed_ms が負なら例外を送出する",
    "nodes が node_limit 以上なら NodeLimit を返す（ノード上限を優先する）",
    "elapsed_ms が time_limit_ms 以上なら TimeLimit を返す",
    "どちらにも達していなければ Running を返す"
  ],
  "引数": {
    "nodes": "これまでに使った探索ノード数",
    "elapsed_ms": "探索の開始からの経過時間（ミリ秒）",
    "limits": "打切り条件"
  },
  "戻り値": { "reason": "探索を続けるか、止まった理由" },
  "副作用": ["なし"],
  "エラー": {
    "std::invalid_argument": "上限が1未満、または使用量が負の時"
  }
}
*/
[[nodiscard]] StopReason decide_stop(std::int64_t nodes, std::int64_t elapsed_ms, const TsumeruLimits& limits);

/*
{
  "責務": { "LegalityCheck": "候補番号を受け取り、その候補が合法手かを返す関数" },
  "引数": { "candidate_index": "0以上候補数未満の候補番号" },
  "戻り値": { "legal": "合法手なら true" },
  "副作用": ["判定器の内部状態は変わり得る"],
  "補足": ["局面と合法手生成は Core 側の判定器に任せる。本モジュールは Core に依存しない"]
}
*/
using LegalityCheck = std::function<bool(std::size_t candidate_index)>;

/*
{
  "責務": { "choose_legal_fallback": "候補を番号の小さい順に調べ、最初の合法手の番号を返す（合法fallback）" },
  "処理": [
    "is_legal が空なら例外を送出する",
    "候補番号 0 から candidate_count - 1 まで順に is_legal を呼ぶ",
    "最初に合法と判定された番号を返す。1つも無ければ空を返す"
  ],
  "引数": {
    "candidate_count": "候補の数。王手を受けた局面では応手の候補だけを渡す",
    "is_legal": "候補番号の合法性を判定する関数"
  },
  "戻り値": { "index": "最初の合法候補の番号。合法候補が無ければ空" },
  "副作用": ["is_legal を最大 candidate_count 回呼ぶ"],
  "エラー": {
    "std::invalid_argument": "is_legal が空の関数の時"
  },
  "補足": ["候補が0なら空を返す。王手の判定は呼び出し側が行い、本関数は合法性だけを見る"]
}
*/
[[nodiscard]] std::optional<std::size_t> choose_legal_fallback(std::size_t candidate_count,
                                                               const LegalityCheck& is_legal);

/*
{
  "責務": { "DependencyReport": "依存一覧の検査結果を保持する" },
  "フィールド": {
    "independent": "守備専用の依存を含まなければ true",
    "forbidden": "依存一覧に含まれていた守備専用の依存タグの一覧（順序は依存一覧の順）"
  }
}
*/
struct DependencyReport {
    bool independent = true;
    std::vector<std::string> forbidden{};
};

/*
{
  "責務": { "forbidden_dependency_tags": "つめるやつに混入させない守備専用の依存タグの一覧を返す" },
  "戻り値": { "tags": "守備専用の依存タグ（katai・defense_only）" },
  "副作用": ["なし"],
  "補足": ["防御特化AI（かたいやつ）の評価器を取り込まないための境界。#196 の非対象に対応する"]
}
*/
[[nodiscard]] const std::vector<std::string>& forbidden_dependency_tags();

/*
{
  "責務": { "check_independent_dependencies": "依存一覧に守備専用の依存タグが含まれないかを検査する" },
  "処理": [
    "dependencies の各要素を守備専用の依存タグと比べる",
    "一致したものを forbidden に入れる",
    "forbidden が空なら independent を true にする"
  ],
  "引数": { "dependencies": "つめるやつが依存するモジュールの名前やタグの一覧" },
  "戻り値": { "report": "独立性の検査結果" },
  "副作用": ["なし"],
  "エラー": {
    "なし": "例外は送出しない"
  }
}
*/
[[nodiscard]] DependencyReport check_independent_dependencies(const std::vector<std::string>& dependencies);

/*
{
  "責務": { "TsumeruRegistration": "Registry に登録するつめるやつの個体情報を保持する" },
  "フィールド": {
    "registry_id": "登録ID（kTsumeruYatsuId と同じ）",
    "display_name": "表示名",
    "objective": "AIの目的。攻撃（詰み・必至・寄せ）に限る",
    "requires_learning": "学習を必須にするか。非学習型のため false",
    "dependencies": "依存モジュール。守備専用の依存を含んではならない"
  },
  "補足": ["共通 Registry の個体は tsumeru_player.hpp の make_tsumeru_participant が作る。本構造体は登録情報の純粋な部分だけを持つ"]
}
*/
struct TsumeruRegistration {
    std::string registry_id{};
    std::string display_name{};
    std::string objective{};
    bool requires_learning = false;
    std::vector<std::string> dependencies{};
};

/*
{
  "責務": { "make_tsumeru_registration": "つめるやつの登録情報を作る" },
  "戻り値": { "registration": "登録ID・表示名・目的・非学習・依存を設定した登録情報" },
  "副作用": ["なし"],
  "エラー": {
    "なし": "例外は送出しない"
  }
}
*/
[[nodiscard]] TsumeruRegistration make_tsumeru_registration();

} /* namespace kadoka::tsumeru */
