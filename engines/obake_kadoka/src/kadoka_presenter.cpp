#include "kadoka/obake_kadoka/kadoka_presenter.hpp"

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

} // namespace kadoka::shogi::obake_kadoka
