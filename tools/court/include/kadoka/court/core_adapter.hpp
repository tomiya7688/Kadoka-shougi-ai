#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/court/court.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::court {

/* Registry 上の識別子 */
inline constexpr std::string_view kCourtRegistryId = "kadoka_court";

/*
{
  "責務": { "CoreCourtConfig": "Core を使う司法裁判所の設定。局面キーは SFEN を使う" },
  "フィールド": {
    "mate_plies": "証明と反証で読む詰みの手数（奇数）",
    "material_loss_cp": "反証成立とみなす駒損",
    "default_deadline_ms": "時間制限が無い時の論理時間予算",
    "default_importance": "王手されていない局面の重要度"
  },
  "補足": ["数値はすべて #333 の初期値。実測後に定義する"]
}
*/
struct CoreCourtConfig {
    unsigned mate_plies = 3;                  /* #333 初期値 */
    int material_loss_cp = 300;               /* #333 初期値 */
    std::uint64_t default_deadline_ms = 6000; /* #333 初期値 */
    double default_importance = 0.7;          /* #333 初期値 */
};

/*
{
  "責務": { "CoreClaimVerifier": "Core の合法手で主張の証拠を検証する" },
  "補足": ["evidence_ref は pv:<候補>[,<手>...]、no_mate:<候補>、material:<候補> のいずれか"]
}
*/
class CoreClaimVerifier final : public ClaimVerifier {
  public:
    /*
    {
      "責務": { "CoreClaimVerifier": "設定を受け取る" },
      "引数": { "config": "設定" }
    }
    */
    explicit CoreClaimVerifier(const CoreCourtConfig& config) : config_(config) {}

    /*
    {
      "責務": { "verify": "手順の合法性、詰まされないこと、駒損が無いことを判定する" },
      "引数": { "position_key": "SFEN", "claim": "主張" },
      "戻り値": { "status": "未知の形式は unverifiable、成り立たなければ refuted" }
    }
    */
    [[nodiscard]] ClaimStatus verify(const std::string& position_key, const Claim& claim) const override;

  private:
    CoreCourtConfig config_;
};

/*
{
  "責務": { "CoreRefutationVerifier": "反証の手順を盤面で再生する" },
  "補足": [
    "refutation_line は候補手の後の相手の手から始まる USI の空白区切り",
    "手順の一致ではなく、相手の初手の後に受け方の全応手を読み、強制詰みか駒損があれば proven"
  ]
}
*/
class CoreRefutationVerifier final : public RefutationVerifier {
  public:
    /*
    {
      "責務": { "CoreRefutationVerifier": "設定を受け取る" },
      "引数": { "config": "設定" }
    }
    */
    explicit CoreRefutationVerifier(const CoreCourtConfig& config) : config_(config) {}

    /*
    {
      "責務": { "replay": "反証を判定する" },
      "引数": { "position_key": "SFEN", "candidate": "候補", "objection": "異議" },
      "戻り値": { "status": "非合法な手を含めば invalid" }
    }
    */
    [[nodiscard]] RefutationStatus replay(const std::string& position_key, const Candidate& candidate,
                                          const Objection& objection) const override;

  private:
    CoreCourtConfig config_;
};

/*
{
  "責務": { "CourtEngine": "Core の役割で審理して着手する競技個体。審理記録を保持する" },
  "処理": [
    "Worker は駒得順に合法手を提案し、Explainer は詰みと駒損が無いことを主張し、Critic は相手の応手を反証に出す",
    "判決で手が出なければ合法な fallback を指す"
  ],
  "フィールド": { "config": "設定", "records": "審理ごとの Case Record" }
}
*/
class CourtEngine final : public kadoka::shogi::Engine {
  public:
    /*
    {
      "責務": { "CourtEngine": "設定を受け取る" },
      "引数": { "config": "設定" }
    }
    */
    explicit CourtEngine(const CoreCourtConfig& config = {}) : config_(config) {}

    /*
    {
      "責務": { "name": "個体名を返す" },
      "戻り値": { "name": "kadoka_court" }
    }
    */
    [[nodiscard]] std::string name() const override {
        return std::string(kCourtRegistryId);
    }

    /*
    {
      "責務": { "search": "1局面を審理して着手を返す" },
      "引数": { "position": "局面", "limits": "time_limit を論理時間予算に使う" },
      "戻り値": { "result": "合法手。合法手が無ければ投了。info は判決名" },
      "副作用": { "records": "記録を1件追加する" }
    }
    */
    [[nodiscard]] kadoka::shogi::SearchResult search(const kadoka::shogi::Position& position,
                                                     const kadoka::shogi::SearchLimits& limits) override;

    /*
    {
      "責務": { "records": "これまでの審理記録を返す" },
      "戻り値": { "records": "記録" }
    }
    */
    [[nodiscard]] const std::vector<CaseRecord>& records() const {
        return records_;
    }

  private:
    CoreCourtConfig config_;
    std::vector<CaseRecord> records_;
};

/*
{
  "責務": { "make_court_participant": "Registry へ登録する個体を作る" },
  "引数": { "config": "設定" },
  "戻り値": { "participant": "設定の hash と ID を持つ個体" }
}
*/
[[nodiscard]] kadoka::best::Participant make_court_participant(const CoreCourtConfig& config = {});

/*
{
  "責務": { "CourtEntrant": "対局へ出す個体と Engine の組" },
  "フィールド": { "participant": "個体", "engine": "Engine（寿命は呼び出し側が保証する）" }
}
*/
struct CourtEntrant {
    kadoka::best::Participant participant{};
    kadoka::shogi::Engine* engine{nullptr};
};

/*
{
  "責務": { "CourtGame": "1局の記録" },
  "フィールド": {
    "black_id": "先手の個体ID",
    "white_id": "後手の個体ID",
    "result": "対局結果",
    "plies": "手数",
    "illegal": "両者の不正出力の合計"
  }
}
*/
struct CourtGame {
    std::string black_id;
    std::string white_id;
    kadoka::shogi::runtime::GameResult result{};
    std::size_t plies{0};
    std::uint32_t illegal{0};
};

/*
{
  "責務": { "run_court_league": "個体を Registry へ登録し、League の計画どおりに対局する" },
  "引数": { "entrants": "2件以上の個体", "options": "対局計画", "limits": "対局上限", "opening": "開始局面" },
  "戻り値": { "games": "対局記録" },
  "副作用": { "Engine": "search を呼ぶ" },
  "エラー": { "std::invalid_argument": "個体が2件未満、Engine が空、登録できない個体" }
}
*/
[[nodiscard]] std::vector<CourtGame> run_court_league(const std::vector<CourtEntrant>& entrants,
                                                      const kadoka::league::SchedulerOptions& options,
                                                      const kadoka::shogi::runtime::MatchLimits& limits,
                                                      const kadoka::shogi::Position& opening);

} /* namespace kadoka::court */
