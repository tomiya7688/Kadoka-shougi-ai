#pragma once

#include "kadoka/runtime/ai_backend.hpp"

#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace kadoka::shogi::runtime {

struct PersistentProcessBackendConfig {
    AIBackendKind kind{AIBackendKind::ExternalProcess};
    std::string name{"external-ai"};
    std::string executable;
    std::vector<std::string> arguments;
    std::chrono::milliseconds response_timeout{5000};
};

// Long-lived stdin/stdout transport for external executable and script AIs.
// The child process is created once per backend instance and reused across
// decisions. Core game state remains authoritative in TurnRunner.
class PersistentProcessAIBackend final : public AIBackend {
  public:
    explicit PersistentProcessAIBackend(PersistentProcessBackendConfig config);
    ~PersistentProcessAIBackend() override;

    PersistentProcessAIBackend(PersistentProcessAIBackend&&) noexcept;
    PersistentProcessAIBackend& operator=(PersistentProcessAIBackend&&) noexcept;

    PersistentProcessAIBackend(const PersistentProcessAIBackend&) = delete;
    PersistentProcessAIBackend& operator=(const PersistentProcessAIBackend&) = delete;

    [[nodiscard]] AIBackendKind kind() const noexcept override;
    [[nodiscard]] std::string name() const override;

    [[nodiscard]] SearchResult decide(const Position& position, const SearchLimits& limits) override;

    [[nodiscard]] MutualImpasseResponse respond_to_mutual_impasse_offer(const Position& position) override;

    /*
    {
      "責務": { "decide_within": "期限と中断要求の下で子プロセスへ着手を問い合わせる" },
      "処理": [
        "応答全体の期限を response_timeout と context の期限の早い方にする",
        "応答枠の失敗・超過・中断では子プロセスを強制終了し、次の対話で起動し直す"
      ],
      "引数": { "position": "局面", "limits": "探索の制限", "context": "期限と中断要求" },
      "戻り値": { "result": "決定" },
      "エラー": {
        "InteractionTimeoutError": "期限までに応答が揃わない",
        "InteractionCancelledError": "中断が要求された",
        "std::runtime_error": "切断や不正な応答"
      }
    }
    */
    [[nodiscard]] SearchResult decide_within(const Position& position, const SearchLimits& limits,
                                             const InteractionContext& context) override;

    /*
    {
      "責務": { "respond_within": "期限と中断要求の下で子プロセスへ合意持将棋を問い合わせる" },
      "引数": { "position": "局面", "context": "期限と中断要求" },
      "戻り値": { "response": "承諾または拒否" },
      "エラー": { "std::runtime_error": "decide_within と同じ" }
    }
    */
    [[nodiscard]] MutualImpasseResponse respond_within(const Position& position,
                                                       const InteractionContext& context) override;

  private:
    class Impl;

    PersistentProcessBackendConfig config_;
    std::unique_ptr<Impl> impl_;
    std::size_t next_request_id_{1};
};

} // namespace kadoka::shogi::runtime
