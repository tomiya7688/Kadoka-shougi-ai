#pragma once

#include "kadoka/amber_forest/engine.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::amber_forest {

// {"責務": {"GameSource": "対局の出所（TRAINING_DATA_SOURCES_V1 の 3 種類）"}}
enum class GameSource { League, Generated, External };

/*
{
  "責務": { "GameRecord": "1 局の局面列と結果を保持する" },
  "フィールド": {
    "id": "対局の識別子。検証用の分割に使う",
    "source": "出所",
    "positions": "手を指す前の局面の列",
    "winner": "勝者。引き分けは空"
  }
}
*/
struct GameRecord {
    std::string id;
    GameSource source{GameSource::League};
    std::vector<shogi::Position> positions;
    std::optional<shogi::Color> winner;
};

/*
{
  "責務": { "ChildScorer": "着手後の局面を、その手番側の視点の点（cp、詰みは ±kMateScore 付近）で返す。PVS などの探索をつなぐ口" }
}
*/
using ChildScorer = std::function<int(const shogi::Position&)>;

/*
{
  "責務": { "teacher_target": "指す側の視点の探索点を 0 から 1 の順位の目標値にする（#559）" },
  "処理": ["1/(1+exp(-score/600)) とする。詰みは 1 か 0 にする。600 は暫定値（#559）"],
  "引数": { "score": "指す側の視点の点" },
  "戻り値": { "target": "目標値" }
}
*/
[[nodiscard]] double teacher_target(int score);

/*
{
  "責務": { "alpha_beta_scorer": "駒価値の αβ 探索を使う基準の ChildScorer を作る" },
  "引数": { "depth": "探索の深さ。1 以上", "node_limit": "1 子あたりのノード上限。1 以上" },
  "戻り値": { "scorer": "ChildScorer" },
  "エラー": { "std::invalid_argument": "depth か node_limit が 0 以下（呼び出し時）" }
}
*/
[[nodiscard]] ChildScorer alpha_beta_scorer(int depth, std::int64_t node_limit);

/*
{
  "責務": { "RecipeOptions": "学習データの作り方を保持する" },
  "フィールド": {
    "external_ratio": "外部棋譜の対局数の上限（それ以外の対局数に対する比、暫定値 #428）",
    "heldout_modulus": "リーグ対局を id のハッシュでこの数に分け、余り 0 を検証用にする。2 以上（暫定値 #559）"
  }
}
*/
struct RecipeOptions {
    double external_ratio{0.25};      // 暫定値（#428）
    std::uint64_t heldout_modulus{5}; // 暫定値（#559）
};

/*
{
  "責務": { "is_heldout": "対局を検証用にするかを返す" },
  "処理": ["リーグ対局だけを対象に、id の FNV-1a ハッシュで決める"],
  "引数": { "game": "対局", "options": "分割の設定" },
  "戻り値": { "heldout": "検証用なら true" },
  "エラー": { "std::invalid_argument": "heldout_modulus が 2 未満" }
}
*/
[[nodiscard]] bool is_heldout(const GameRecord& game, const RecipeOptions& options);

/*
{
  "責務": { "build_samples": "対局から WDL と順位の学習データを作る" },
  "処理": [
    "外部棋譜は上限の対局数まで使う。外部棋譜だけの入力は拒否する",
    "WDL は各局面の手番側から見た対局結果にする",
    "順位は全合法手の着手特徴と scorer の点から作る。対局で指した手を正解にしない",
    "検証用のリーグ対局は heldout へ入れる"
  ],
  "引数": { "games": "対局", "scorer": "探索教師", "options": "設定" },
  "戻り値": { "samples": "学習データ" },
  "エラー": { "std::invalid_argument": "外部以外の対局が無い、scorer が空、または設定が不正" }
}
*/
[[nodiscard]] AmberForestSamples build_samples(const std::vector<GameRecord>& games, const ChildScorer& scorer,
                                               const RecipeOptions& options);

/*
{
  "責務": { "should_adopt": "再学習したモデルを検証データで採用するかを返す（#559）" },
  "処理": ["WDL の負対数尤度が下がり、順位の平均二乗誤差が悪化しないときだけ true"],
  "引数": { "current": "現行モデル", "candidate": "候補モデル", "samples": "heldout を持つ学習データ" },
  "戻り値": { "adopt": "採用するか。heldout が無ければ false" },
  "補足": ["棋力の採用判定はリーグの adoption_gate が行う"]
}
*/
[[nodiscard]] bool should_adopt(const AmberForestModel& current, const AmberForestModel& candidate,
                                const AmberForestSamples& samples);

/*
{
  "責務": { "MatchRecord": "1 局の結果と消費量を保持する" },
  "フィールド": { "game": "局面列と勝者", "nodes": "先手・後手のノード数", "time": "先手・後手の思考時間" }
}
*/
struct MatchRecord {
    GameRecord game;
    std::array<std::uint64_t, 2> nodes{};
    std::array<std::chrono::microseconds, 2> time{};
};

/*
{
  "責務": { "play_game": "同じ制限で 2 つの Engine を対局させる（自己対局と比較測定に使う）" },
  "処理": [
    "詰み・合法手なし・千日手（連続王手を含む）で終わる",
    "投了や非合法手を返した側は負け",
    "手数の上限に達したら引き分け"
  ],
  "引数": { "black": "先手", "white": "後手", "start": "開始局面", "limits": "両者共通の制限", "max_plies": "手数の上限", "id": "対局の識別子" },
  "戻り値": { "record": "結果" }
}
*/
[[nodiscard]] MatchRecord play_game(shogi::Engine& black, shogi::Engine& white, const shogi::Position& start,
                                    const shogi::SearchLimits& limits, std::size_t max_plies, const std::string& id);

/*
{
  "責務": { "Comparison": "第 1 の Engine から見た比較結果を保持する" },
  "フィールド": { "wins": "勝ち", "draws": "引き分け", "losses": "負け", "nodes": "第1・第2のノード数", "time": "第1・第2の思考時間" }
}
*/
struct Comparison {
    std::size_t wins{0};
    std::size_t draws{0};
    std::size_t losses{0};
    std::array<std::uint64_t, 2> nodes{};
    std::array<std::chrono::microseconds, 2> time{};
};

/*
{
  "責務": { "compare_engines": "各開始局面を先後交換して 2 局ずつ指し、同じ制限で比べる（#559）" },
  "引数": { "first": "評価する側", "second": "基準", "openings": "開始局面", "limits": "共通の制限", "max_plies": "手数の上限" },
  "戻り値": { "comparison": "集計" }
}
*/
[[nodiscard]] Comparison compare_engines(shogi::Engine& first, shogi::Engine& second,
                                         std::span<const shogi::Position> openings, const shogi::SearchLimits& limits,
                                         std::size_t max_plies);

} // namespace kadoka::amber_forest
