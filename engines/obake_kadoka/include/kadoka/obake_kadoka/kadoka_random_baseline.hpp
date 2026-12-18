#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/movegen.hpp"

#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace kadoka::shogi::obake_kadoka {

/* {
  "責務": { "RandomBaselineEngine": "Core の合法手から一様に1手を選ぶ基準 Engine。かどかの勝ち越しを測る相手（Random 側の baseline）" },
  "フィールド": { "rng": "seed から決まる乱数（決定的）" },
  "処理": [
    "Core の合法手生成で合法手を列挙する",
    "一様な乱数で1手を選ぶ",
    "合法手が無ければ投了を返す"
  ],
  "補足": [
    "Random は合法手だけを出すため、違法手による拒否は起きない",
    "league の参加者 family は random_baseline として登録する（#305 の実登録とは別）"
  ]
} */
class RandomBaselineEngine final : public Engine {
  public:
    /* {
      "責務": { "RandomBaselineEngine": "seed を受け取り、乱数列を初期化する" },
      "引数": { "seed": "乱数の種" }
    } */
    explicit RandomBaselineEngine(std::uint64_t seed) : rng_(seed) {}

    /* {
      "責務": { "name": "Engine の名前を返す" },
      "戻り値": { "name": "random_baseline" }
    } */
    [[nodiscard]] std::string name() const override {
        return "random_baseline";
    }

    /* {
      "責務": { "search": "合法手の中から一様に1手を選ぶ" },
      "処理": [
        "Core の合法手生成で合法手を求める",
        "合法手が無ければ投了を返す",
        "一様な添字で1手を選ぶ"
      ],
      "引数": { "position": "現在の局面", "limits": "制限（使わない）" },
      "戻り値": { "result": "選んだ手。合法手が無ければ投了" },
      "副作用": { "rng": "合法手がある時は乱数を1つ消費する" }
    } */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits&) override {
        const std::vector<Move> moves = generate_legal_moves(position);
        SearchResult result{};
        if (moves.empty()) {
            result.action = EngineAction::Resign;
            return result;
        }
        std::uniform_int_distribution<std::size_t> pick(0, moves.size() - 1U);
        result.best_move = moves[pick(rng_)];
        result.depth = 1;
        return result;
    }

  private:
    std::mt19937_64 rng_;
};

} // namespace kadoka::shogi::obake_kadoka
