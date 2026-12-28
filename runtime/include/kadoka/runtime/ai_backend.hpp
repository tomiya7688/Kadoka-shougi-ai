#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/runtime/interaction.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <utility>

namespace kadoka::shogi::runtime {

enum class AIBackendKind : std::uint8_t {
    Native,
    DynamicLibrary,
    ExternalProcess,
    Script,
    Network,
};

// Runtime-facing AI boundary. Backends only propose a SearchResult; they never
// mutate the authoritative Position. TurnRunner validates the proposed move.
class AIBackend {
  public:
    virtual ~AIBackend() = default;

    [[nodiscard]] virtual AIBackendKind kind() const noexcept = 0;
    [[nodiscard]] virtual std::string name() const = 0;
    [[nodiscard]] virtual SearchResult decide(const Position& position, const SearchLimits& limits) = 0;

    [[nodiscard]] virtual MutualImpasseResponse respond_to_mutual_impasse_offer(const Position&) {
        return MutualImpasseResponse::Decline;
    }

    /*
    {
      "責務": { "decide_within": "期限と中断要求の下で着手を決める" },
      "処理": ["既定では期限を無視して decide を呼ぶ。期限超過は runner が判定する"],
      "引数": { "position": "局面", "limits": "探索の制限", "context": "期限と中断要求" },
      "戻り値": { "result": "決定" },
      "エラー": { "InteractionTimeoutError": "応答が無い", "InteractionCancelledError": "中断した" }
    }
    */
    [[nodiscard]] virtual SearchResult decide_within(const Position& position, const SearchLimits& limits,
                                                     const InteractionContext& context) {
        static_cast<void>(context);
        return decide(position, limits);
    }

    /*
    {
      "責務": { "respond_within": "期限と中断要求の下で合意持将棋の申し出へ応答する" },
      "処理": ["既定では respond_to_mutual_impasse_offer を呼ぶ"],
      "引数": { "position": "局面", "context": "期限と中断要求" },
      "戻り値": { "response": "承諾または拒否" }
    }
    */
    [[nodiscard]] virtual MutualImpasseResponse respond_within(const Position& position,
                                                               const InteractionContext& context) {
        static_cast<void>(context);
        return respond_to_mutual_impasse_offer(position);
    }
};

/*
{
  "責務": { "CooperativeEngine": "期限と中断要求を確認できる native engine が追加で実装する口" },
  "補足": ["Engine と併せて継承する。実装しない engine は従来どおり呼ばれる"]
}
*/
class CooperativeEngine {
  public:
    virtual ~CooperativeEngine() = default;

    /*
    {
      "責務": { "search_within": "期限と中断要求を確認しながら探索する" },
      "引数": { "position": "局面", "limits": "探索の制限", "context": "期限と中断要求" },
      "戻り値": { "result": "探索結果" }
    }
    */
    [[nodiscard]] virtual SearchResult search_within(const Position& position, const SearchLimits& limits,
                                                     const InteractionContext& context) = 0;

    /*
    {
      "責務": { "answer_within": "期限と中断要求の下で合意持将棋へ応答する" },
      "引数": { "position": "局面", "context": "期限と中断要求" },
      "戻り値": { "response": "承諾または拒否" }
    }
    */
    [[nodiscard]] virtual MutualImpasseResponse answer_within(const Position& position,
                                                              const InteractionContext& context) = 0;
};

// Fast adapter for existing in-process Engine implementations.
class NativeEngineBackend final : public AIBackend {
  public:
    explicit NativeEngineBackend(Engine& engine) noexcept : engine_(&engine) {}

    [[nodiscard]] AIBackendKind kind() const noexcept override {
        return AIBackendKind::Native;
    }

    [[nodiscard]] std::string name() const override;

    [[nodiscard]] SearchResult decide(const Position& position, const SearchLimits& limits) override;

    [[nodiscard]] MutualImpasseResponse respond_to_mutual_impasse_offer(const Position& position) override;

    /*
    {
      "責務": { "decide_within": "CooperativeEngine なら期限と中断要求を渡して探索する" },
      "引数": { "position": "局面", "limits": "探索の制限", "context": "期限と中断要求" },
      "戻り値": { "result": "探索結果" }
    }
    */
    [[nodiscard]] SearchResult decide_within(const Position& position, const SearchLimits& limits,
                                             const InteractionContext& context) override;

    /*
    {
      "責務": { "respond_within": "CooperativeEngine なら期限と中断要求を渡して応答を得る" },
      "引数": { "position": "局面", "context": "期限と中断要求" },
      "戻り値": { "response": "承諾または拒否" }
    }
    */
    [[nodiscard]] MutualImpasseResponse respond_within(const Position& position,
                                                       const InteractionContext& context) override;

  private:
    Engine* engine_;
};

// Small adapter used by runtime integrations whose transport is implemented
// elsewhere (process/script/dynamic-library/network). The transport supplies a
// callable and TurnRunner keeps authority over legality/state transition.
class FunctionAIBackend final : public AIBackend {
  public:
    using DecideFunction = std::function<SearchResult(const Position&, const SearchLimits&)>;
    using MutualImpasseResponseFunction = std::function<MutualImpasseResponse(const Position&)>;

    FunctionAIBackend(AIBackendKind kind, std::string name, DecideFunction decide,
                      MutualImpasseResponseFunction mutual_impasse_response = {});

    [[nodiscard]] AIBackendKind kind() const noexcept override {
        return kind_;
    }
    [[nodiscard]] std::string name() const override {
        return name_;
    }

    [[nodiscard]] SearchResult decide(const Position& position, const SearchLimits& limits) override;

    [[nodiscard]] MutualImpasseResponse respond_to_mutual_impasse_offer(const Position& position) override;

  private:
    AIBackendKind kind_;
    std::string name_;
    DecideFunction decide_;
    MutualImpasseResponseFunction mutual_impasse_response_;
};

[[nodiscard]] const char* ai_backend_kind_name(AIBackendKind kind) noexcept;

} // namespace kadoka::shogi::runtime
