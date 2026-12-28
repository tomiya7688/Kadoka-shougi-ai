#pragma once

// {
//   責務: [条件付き応手を含む戦略（根の手と、相手の各応手への自分の返し手）を解とするTabu Searchの純粋アルゴリズムを提供する],
//   依存: [標準ライブラリのみ。局面と合法手は呼び出し側のcallbackで与える]
// }

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace kadoka::tabu {

/*
{
  "責務": { "StrategyReply": "根の手に対する相手の応手1つと、それに返せる自分の手を表す" },
  "フィールド": {
    "key": "応手の識別子。根の手を変えた時に返し手を引き継ぐ照合に使う",
    "answer_keys": "返し手の識別子の列（合法手だけ）",
    "terminal": "応手の時点で終局する時の評価値（根の手番側の視点）。終局しなければ空"
  },
  "補足": ["answer_keys が空の時は terminal を必ず設定する"]
}
*/
struct StrategyReply {
    std::uint64_t key = 0;
    std::vector<std::uint64_t> answer_keys{};
    std::optional<int> terminal{};
};

/*
{
  "責務": { "StrategyRoot": "根の手1つを指した後の相手の応手の一覧を表す" },
  "フィールド": {
    "replies": "相手の合法な応手の全件",
    "terminal": "根の手の時点で終局する時の評価値（根の手番側の視点）。終局しなければ空"
  }
}
*/
struct StrategyRoot {
    std::vector<StrategyReply> replies{};
    std::optional<int> terminal{};
};

/*
{
  "責務": { "StrategyProblem": "探索対象の戦略空間を呼び出し側から与える" },
  "フィールド": {
    "root_count": "根の合法手の数",
    "expand": "根の手の番号から応手一覧を返す。予算切れはnullptr。返す参照先は探索の終了まで有効であること",
    "leaf": "(根, 応手, 返し手) の3手後の評価値（根の手番側の視点）を返す。予算切れはnullopt",
    "related": "2つの根の手が構造的に近いか（同じ駒を動かす、または同じ升を使う）",
    "should_stop": "時間上限などで止めるべきか。空なら確認しない"
  },
  "補足": ["相手の応手は必ず全件を最小値に含めるため、相手の協力を前提にしない"]
}
*/
struct StrategyProblem {
    std::size_t root_count = 0;
    std::function<const StrategyRoot*(std::size_t root)> expand{};
    std::function<std::optional<int>(std::size_t root, std::size_t reply, std::size_t answer)> leaf{};
    std::function<bool(std::size_t lhs, std::size_t rhs)> related{};
    std::function<bool()> should_stop{};
};

/*
{
  "責務": { "StrategyMode": "比較する探索方式を表す" },
  "値": {
    "StructuredTabu": "現在の戦略に依存する近傍とtabu",
    "NoTabu": "同じ近傍でtabuだけを使わない",
    "RandomWithoutReplacement": "根を一様に選び、未評価の葉を非復元で無作為に評価する"
  }
}
*/
enum class StrategyMode : std::uint8_t { StructuredTabu, NoTabu, RandomWithoutReplacement };

/*
{
  "責務": { "StrategyConfig": "戦略探索の設定を保持する" },
  "フィールド": {
    "mode": "探索方式",
    "seed": "根・応手・返し手の順を決める乱数seed",
    "answer_neighborhood": "最も悪い応手への返し手を1反復で比較する数（1以上。暫定値 #542）",
    "root_neighborhood": "返し手で改善できない時に比較する別の根の数（暫定値 #542）",
    "answer_tenure": "外した返し手 (根, 応手, 返し手) へ戻ることを禁じる反復数（暫定値 #542）",
    "root_tenure": "離れた根へ戻ることを禁じる反復数（暫定値 #542）",
    "aspiration": "戻ると訪れた戦略の最良を超える時は禁止を解除する",
    "stall_limit": "最良が改善しない反復がこの数に達したら、訪問の少ない根へ移る。0なら移らない（暫定値 #542）",
    "idle_limit": "新しい評価が無い反復がこの数に達したら止める（暫定値 #542）",
    "max_iterations": "反復の上限（暫定値 #542）"
  }
}
*/
struct StrategyConfig {
    StrategyMode mode = StrategyMode::StructuredTabu;
    std::uint64_t seed = 0;
    std::size_t answer_neighborhood = 4; // 暫定値 #542
    std::size_t root_neighborhood = 1;   // 暫定値 #542
    std::size_t answer_tenure = 7;       // 暫定値 #542
    std::size_t root_tenure = 3;         // 暫定値 #542
    bool aspiration = true;
    std::size_t stall_limit = 8;         // 暫定値 #542
    std::size_t idle_limit = 256;        // 暫定値 #542
    std::size_t max_iterations = 100000; // 暫定値 #542
};

/*
{
  "責務": { "StrategyStop": "戦略探索が止まった理由を表す" },
  "値": {
    "IterationLimit": "反復上限",
    "BudgetExhausted": "ノード予算切れ",
    "TimeLimit": "should_stop が真",
    "SpaceExhausted": "新しい評価が無い反復が続いた、または評価する葉が残っていない",
    "NoCandidates": "根の手が無い"
  }
}
*/
enum class StrategyStop : std::uint8_t { IterationLimit, BudgetExhausted, TimeLimit, SpaceExhausted, NoCandidates };

/*
{
  "責務": { "StrategyResult": "戦略探索の結果と比較用の指標を保持する" },
  "フィールド": {
    "best_root": "全応手に返し手を評価できた根のうち保証値が最大の根。無ければ空（未評価の根は含めない）",
    "best_value": "best_root の保証値（全応手の最小値）。空なら0",
    "first_value": "最初に保証値が定まった時の値",
    "evaluations": "葉を評価した回数",
    "iterations": "反復数",
    "revisits": "訪れたことのある戦略へ戻った回数",
    "escapes": "悪化する移動の後に最良を更新した回数（局所最適からの脱出）",
    "diversifications": "停滞で別の根へ移った回数",
    "aspirations": "禁止を解除して採用した回数",
    "stop": "停止理由"
  }
}
*/
struct StrategyResult {
    std::optional<std::size_t> best_root{};
    int best_value = 0;
    int first_value = 0;
    std::size_t evaluations = 0;
    std::size_t iterations = 0;
    std::size_t revisits = 0;
    std::size_t escapes = 0;
    std::size_t diversifications = 0;
    std::size_t aspirations = 0;
    StrategyStop stop = StrategyStop::IterationLimit;
};

// {
//   責務: [run_strategy_search: 戦略空間を指定の方式で探索し、保証値が最大の根の手を返す],
//   処理: [1: 方式ごとに戦略を作り、近傍へ移動する] [2: 評価済みの葉の表から根ごとの保証値を更新する],
//   引数: [problem: 戦略空間] [config: 探索の設定],
//   戻り値: [result: 最良の根・保証値・指標・停止理由],
//   副作用: [problem のcallbackを呼ぶ。葉は1つにつき高々1回評価する],
//   エラー: [answer_neighborhood が0、または必須callbackが空ならinvalid_argument]
// }
[[nodiscard]] StrategyResult run_strategy_search(const StrategyProblem& problem, const StrategyConfig& config);

} // namespace kadoka::tabu
