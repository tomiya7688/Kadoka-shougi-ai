#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/obake_kadoka/kadoka_brain.hpp"
#include "kadoka/obake_kadoka/kadoka_candidate_generator.hpp"
#include "kadoka/obake_kadoka/kadoka_config.hpp"
#include "kadoka/obake_kadoka/kadoka_distraction.hpp"
#include "kadoka/obake_kadoka/kadoka_episode_memory.hpp"
#include "kadoka/obake_kadoka/kadoka_random.hpp"
#include "kadoka/obake_kadoka/kadoka_retry_state.hpp"
#include "kadoka/obake_kadoka/kadoka_thought_trace.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::shogi::obake_kadoka {

/* {
  "責務": { "KadokaEngineStats": "対局の観測値（提案数・受理・拒否・無駄な推論・記憶の利用）を数える" },
  "フィールド": {
    "proposals": "提案を作った回数（拒否後の再提出も含む）",
    "accepted": "Core に受理された回数（次の局面で確認した分）",
    "illegal": "Core に拒否された回数（同じ局面での再提出で確認した分）",
    "distractions": "無駄な推論が起きた回数",
    "memory_hits": "選んだ手の鍵に一局の経験があった回数",
    "resigns": "候補が尽きて投了を返した回数",
    "games": "開始した対局の数（初期局面を見た回数）"
  },
  "補足": ["IllegalMove 率、記憶の利用率、無駄な推論の発生率の集計に使う（#216 の League 観測）"]
} */
struct KadokaEngineStats {
    std::uint64_t proposals{0};
    std::uint64_t accepted{0};
    std::uint64_t illegal{0};
    std::uint64_t distractions{0};
    std::uint64_t memory_hits{0};
    std::uint64_t resigns{0};
    std::uint64_t games{0};
};

/* {
  "責務": { "KadokaRejectedRecord": "Core に拒否された提案1件の記録。legal game data とは別の telemetry に使う" },
  "フィールド": {
    "decision_cycle": "拒否された提案の番号",
    "retry_index": "同じ局面での拒否の番号",
    "game_index": "拒否が起きた対局の番号（0始まり）",
    "ply": "拒否された局面の手数",
    "usi": "拒否された手（USI）"
  },
  "補足": ["この記録は対局の合法手列へ入れない（#216 の分離要件）"]
} */
struct KadokaRejectedRecord {
    std::uint64_t game_index{0};
    std::uint64_t decision_cycle{0};
    std::uint32_t retry_index{0};
    std::uint32_t ply{0};
    std::string usi{};
};

/* {
  "責務": { "KadokaEngine": "知覚した局面だけから1手を提案する、不完全な Player 用の Engine。違法手を出すことがあり、その時は Runtime が拒否し同じ手番で再計算させる" },
  "フィールド": {
    "config": "かどかの設定（構築時に検査する）",
    "rng": "対局開始ごとに seed から作り直す乱数",
    "retry": "同じ局面で拒否された候補を覚える短期状態",
    "memory": "一局限定の経験記憶。対局開始と終局で空にする",
    "trace": "直近の提案の思考の軌跡",
    "stats": "観測値の集計",
    "rejected_log": "拒否された提案の telemetry",
    "pending": "直前の提案（受理・拒否の判定に使う）",
    "cycle": "提案の番号（対局ごと）"
  },
  "処理": [
    "同じ局面が来たら直前の提案は拒否されたと判断し、拒否の経験を記録する",
    "別の局面が来たら直前の提案は受理されたと判断し、受理の経験を記録する",
    "初期局面なら対局を新しく始め、記憶と乱数を初期化する",
    "知覚から候補を作り、拒否済みを除き、無駄な推論の影響を反映して1手を選ぶ",
    "候補が尽きたら投了を返す"
  ],
  "副作用": {
    "memory": "受理・拒否のたびに経験を増やし、対局開始時に空にする",
    "retry": "局面が変わると記録を捨て、拒否された手を覚える",
    "rng": "提案ごとに乱数を消費する",
    "rejected_log": "拒否の度に追記する"
  },
  "エラー": { "std::invalid_argument": "構築時の設定が範囲外の時" },
  "補足": [
    "Engine::search は履歴を受け取らないため、拒否は同じ局面での再呼び出しで判定する（Runtime の変更は行わない）",
    "Core の合法手生成は使わない。受理の判定は Runtime（TurnRunner）が行い、Kadoka は結果を見るだけ"
  ]
} */
class KadokaEngine final : public Engine {
  public:
    /* {
      "責務": { "KadokaEngine": "設定を検査し、対局開始前の状態を作る" },
      "処理": ["validate_kadoka_config で設定を検査する", "乱数・記憶・拒否記録を初期化する"],
      "引数": { "config": "かどかの設定" },
      "エラー": { "std::invalid_argument": "設定が範囲外の時" }
    } */
    explicit KadokaEngine(KadokaConfig config = {});

    /* {
      "責務": { "name": "Engine の名前を返す" },
      "戻り値": { "name": "obake_kadoka" }
    } */
    [[nodiscard]] std::string name() const override;

    /* {
      "責務": { "search": "知覚した局面から1手を提案する（Runtime から呼ばれる）" },
      "処理": [
        "直前の提案が拒否されたか、受理されたかを局面の変化で判定する",
        "初期局面なら対局を新しく始める",
        "候補を作り、拒否済みを除き、無駄な推論の影響を反映して1手を選ぶ",
        "trace と提案の記録を更新する"
      ],
      "引数": {
        "position": "現在の局面（観測のみに使う）",
        "limits": "時間・ノード・深さの制限（かどかは使わない）"
      },
      "戻り値": { "result": "提案した手。候補が尽きた時は投了" },
      "副作用": {
        "memory": "直前の提案の受理・拒否の経験を記録し、新しい対局で空にする",
        "retry": "局面が変わると拒否記録を捨てる",
        "trace": "直近の思考の軌跡を書き換える",
        "rejected_log": "拒否の時に追記する"
      },
      "補足": ["同じ局面での再呼び出しは、Runtime が直前の手を拒否した合図として扱う"]
    } */
    [[nodiscard]] SearchResult search(const Position& position, const SearchLimits& limits) override;

    /* {
      "責務": { "config": "設定を返す（provenance 用）" },
      "戻り値": { "config": "かどかの設定" }
    } */
    [[nodiscard]] const KadokaConfig& config() const noexcept {
        return config_;
    }

    /* {
      "責務": { "last_trace": "直近の提案の思考の軌跡を返す" },
      "戻り値": { "trace": "直近の trace" }
    } */
    [[nodiscard]] const KadokaThoughtTrace& last_trace() const noexcept {
        return trace_;
    }

    /* {
      "責務": { "stats": "観測値の集計を返す" },
      "戻り値": { "stats": "集計" }
    } */
    [[nodiscard]] const KadokaEngineStats& stats() const noexcept {
        return stats_;
    }

    /* {
      "責務": { "rejected_log": "拒否された提案の telemetry を返す" },
      "戻り値": { "records": "拒否の記録の列（合法手列とは別）" }
    } */
    [[nodiscard]] const std::vector<KadokaRejectedRecord>& rejected_log() const noexcept {
        return rejected_log_;
    }

    /* {
      "責務": { "memory": "一局の経験記憶を読み取り専用で返す（分析用）" },
      "戻り値": { "memory": "記憶" }
    } */
    [[nodiscard]] const KadokaEpisodeMemory& memory() const noexcept {
        return memory_;
    }

  private:
    /* {
      "責務": { "Pending": "直前の提案を覚え、次の呼び出しで受理・拒否を判定するために使う" },
      "フィールド": {
        "position": "提案した時の局面",
        "move": "提案した手",
        "candidate": "提案した候補（記憶の鍵を作るため）",
        "cycle": "提案の番号"
      }
    } */
    struct Pending {
        Position position;
        Move move;
        KadokaCandidate candidate;
        std::uint64_t cycle;
    };

    /* {
      "責務": { "start_game": "対局を新しく始め、記憶・乱数・拒否記録・直前の提案を初期化する" },
      "処理": ["記憶を空にする", "乱数を seed から作り直す", "直前の提案と拒否記録を捨てる", "提案の番号を0に戻す"],
      "副作用": { "memory": "空にする", "rng": "seed から作り直す", "pending": "捨てる", "cycle": "0に戻す" }
    } */
    void start_game();

    KadokaConfig config_;
    KadokaRandom rng_;
    KadokaRetryState retry_{};
    KadokaEpisodeMemory memory_{};
    KadokaThoughtTrace trace_{};
    KadokaEngineStats stats_{};
    std::vector<KadokaRejectedRecord> rejected_log_{};
    std::optional<Pending> pending_{};
    std::uint64_t cycle_{0};
};

} // namespace kadoka::shogi::obake_kadoka
