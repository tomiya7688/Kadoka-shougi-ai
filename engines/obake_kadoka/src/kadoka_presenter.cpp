#include "kadoka/obake_kadoka/kadoka_presenter.hpp"

#include <string>

namespace kadoka::shogi::obake_kadoka {

std::string KadokaPresenter::speech(KadokaSpeechEvent event, const KadokaConfig& config) {
    if (!config.presentation_enabled) {
        return {};
    }
    switch (event) {
    case KadokaSpeechEvent::Move:
        return "ここ";
    case KadokaSpeechEvent::Win:
        return "かった うれしい";
    case KadokaSpeechEvent::Lose:
        return "まけた";
    }
    return {};
}

std::string KadokaPresenter::thought_text(KadokaReason reason) {
    switch (reason) {
    case KadokaReason::SelectedHere:
        return "....ここ";
    case KadokaReason::CanCapture:
        return "取れる";
    case KadokaReason::ManyPlaces:
        return "これ沢山動く";
    case KadokaReason::MikanFound:
        return "みかんある";
    case KadokaReason::MikanEat:
        return "みかん食べる";
    case KadokaReason::MikanTasty:
        return "おいしい";
    case KadokaReason::NoCandidate:
        return {};
    }
    return {};
}

bool KadokaPresenter::image_visible(const KadokaConfig& config) {
    return config.presentation_enabled;
}

KadokaPresentationFrame KadokaPresenter::frame_for_turn(const KadokaThoughtTrace& trace, KadokaSpeechEvent event,
                                                        const KadokaConfig& config) {
    KadokaPresentationFrame frame{};
    frame.speech = speech(event, config);
    frame.image_visible = image_visible(config);
    // 理由と無駄な推論を、記録された順に言葉へ直す（空の言葉は表示しない）
    auto add = [&frame](KadokaReason reason) {
        const std::string text = thought_text(reason);
        if (!text.empty()) {
            frame.thoughts.push_back(text);
        }
    };
    for (const KadokaReason reason : trace.reasons) {
        add(reason);
    }
    for (const KadokaReason reason : trace.distraction_reasons) {
        add(reason);
    }
    return frame;
}

} // namespace kadoka::shogi::obake_kadoka
