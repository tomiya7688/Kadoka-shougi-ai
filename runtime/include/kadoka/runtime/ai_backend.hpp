#pragma once

#include "kadoka/engine.hpp"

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
    [[nodiscard]] virtual SearchResult decide(
        const Position& position,
        const SearchLimits& limits
    ) = 0;

    /*
    {
      "責務": { "decide": "履歴つきの探索要求から指し手の提案を得る。既定は履歴を捨てて decide(position, limits) へ委譲する" },
      "処理": ["request.position と request.limits で既存の decide を呼ぶ"],
      "引数": { "request": "探索対象の局面、制限、Runtime の履歴（読み取り専用）" },
      "戻り値": { "result": "提案された探索結果" },
      "補足": [
        "既定の委譲では履歴を使わないため、履歴を使う AI は override して Engine の search(request) へ渡す",
        "局面の正本は Runtime が持ち、提案側は変更できない"
      ]
    }
    */
    [[nodiscard]] virtual SearchResult decide(const SearchRequest& request) {
        return decide(request.position, request.limits);
    }

    [[nodiscard]] virtual MutualImpasseResponse respond_to_mutual_impasse_offer(
        const Position&
    ) {
        return MutualImpasseResponse::Decline;
    }
};

// Fast adapter for existing in-process Engine implementations.
class NativeEngineBackend final : public AIBackend {
public:
    explicit NativeEngineBackend(Engine& engine) noexcept : engine_(&engine) {}

    [[nodiscard]] AIBackendKind kind() const noexcept override {
        return AIBackendKind::Native;
    }

    [[nodiscard]] std::string name() const override;

    [[nodiscard]] SearchResult decide(
        const Position& position,
        const SearchLimits& limits
    ) override;

    /*
    {
      "責務": { "decide": "履歴つきの探索要求を Engine::search(request) へ渡す" },
      "処理": ["engine_->search(request) を呼ぶ（履歴の検査は Engine 側の既定の処理に従う）"],
      "引数": { "request": "探索対象の局面、制限、Runtime の履歴（読み取り専用）" },
      "戻り値": { "result": "Engine の探索結果" },
      "エラー": { "std::invalid_argument": "履歴が空、または末尾が request.position と一致しない（Engine 側）" }
    }
    */
    [[nodiscard]] SearchResult decide(const SearchRequest& request) override;

    [[nodiscard]] MutualImpasseResponse respond_to_mutual_impasse_offer(
        const Position& position
    ) override;

private:
    Engine* engine_;
};

// Small adapter used by runtime integrations whose transport is implemented
// elsewhere (process/script/dynamic-library/network). The transport supplies a
// callable and TurnRunner keeps authority over legality/state transition.
class FunctionAIBackend final : public AIBackend {
public:
    using DecideFunction = std::function<SearchResult(const Position&, const SearchLimits&)>;
    using MutualImpasseResponseFunction =
        std::function<MutualImpasseResponse(const Position&)>;

    FunctionAIBackend(
        AIBackendKind kind,
        std::string name,
        DecideFunction decide,
        MutualImpasseResponseFunction mutual_impasse_response = {}
    );

    [[nodiscard]] AIBackendKind kind() const noexcept override { return kind_; }
    [[nodiscard]] std::string name() const override { return name_; }

    // 基底の履歴つき decide を隠さないため、名前を持ち込む
    using AIBackend::decide;

    [[nodiscard]] SearchResult decide(
        const Position& position,
        const SearchLimits& limits
    ) override;

    [[nodiscard]] MutualImpasseResponse respond_to_mutual_impasse_offer(
        const Position& position
    ) override;

private:
    AIBackendKind kind_;
    std::string name_;
    DecideFunction decide_;
    MutualImpasseResponseFunction mutual_impasse_response_;
};

[[nodiscard]] const char* ai_backend_kind_name(AIBackendKind kind) noexcept;

} // namespace kadoka::shogi::runtime
