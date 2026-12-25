#include "kadoka/ai_package/board_recognition.hpp"

#include <cmath>
#include <exception>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::shogi::ai_package {
namespace {

/*
{
  "責務": "信頼度の値が有限かつ 0 以上 1 以下かを判定する",
  "処理": ["有限性を確認する", "範囲 [0, 1] に入るかを確認する"],
  "引数": {
    "value": "検査する値"
  },
  "戻り値": {
    "valid": "有効であれば true"
  },
  "エラー": {},
  "補足": ["Issue #86: 信頼度は手法に依らず [0, 1] に正規化された値として扱う"]
}
*/
bool valid_confidence(double value) noexcept {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/*
{
  "責務": "任意の信頼度が未指定、または有効な値であることを判定する",
  "処理": ["未指定なら有効とする", "値があれば valid_confidence で検査する"],
  "引数": {
    "value": "検査する任意の信頼度"
  },
  "戻り値": {
    "valid": "未指定または有効な値なら true"
  },
  "エラー": {},
  "補足": []
}
*/
bool valid_optional_confidence(
    const std::optional<double>& value) noexcept {
    return !value.has_value() || valid_confidence(*value);
}

/*
{
  "責務": "任意の閾値が指定されている場合に [0, 1] の範囲にあることを保証する",
  "処理": ["値が指定されていれば範囲を確認する", "範囲外なら invalid_argument を投げる"],
  "引数": {
    "value": "検査する任意の閾値",
    "name": "エラーメッセージに出す閾値の名前"
  },
  "戻り値": {},
  "エラー": {
    "std::invalid_argument": "指定された閾値が [0, 1] の外、または非有限値のとき"
  },
  "補足": []
}
*/
void validate_threshold(
    const std::optional<double>& value,
    const char* name) {
    if (value.has_value() && !valid_confidence(*value)) {
        throw std::invalid_argument(
            std::string(name) + " must be within [0, 1]"
        );
    }
}

/*
{
  "責務": "採用方針の全閾値が [0, 1] の範囲にあることを保証する",
  "処理": ["総合閾値を確認する", "盤面・持ち駒・手番・時計の各閾値を確認する"],
  "引数": {
    "policy": "検査する採用方針"
  },
  "戻り値": {},
  "エラー": {
    "std::invalid_argument": "いずれかの閾値が [0, 1] の外、または非有限値のとき"
  },
  "補足": []
}
*/
void validate_policy(const RecognitionAcceptancePolicy& policy) {
    if (!valid_confidence(policy.minimum_overall_confidence)) {
        throw std::invalid_argument(
            "minimum_overall_confidence must be within [0, 1]"
        );
    }
    validate_threshold(
        policy.minimum_board_confidence,
        "minimum_board_confidence"
    );
    validate_threshold(
        policy.minimum_hands_confidence,
        "minimum_hands_confidence"
    );
    validate_threshold(
        policy.minimum_side_to_move_confidence,
        "minimum_side_to_move_confidence"
    );
    validate_threshold(
        policy.minimum_clock_confidence,
        "minimum_clock_confidence"
    );
}

/*
{
  "責務": "成分の信頼度が採用閾値を満たすかを判定する",
  "処理": [
    "閾値が未指定なら満たすとする",
    "閾値があるのに成分の信頼度が無い場合は満たさないとする",
    "信頼度が閾値以上かを比較する"
  ],
  "引数": {
    "confidence": "成分の信頼度。提供されない場合は nullopt",
    "threshold": "要求する下限。nullopt は要求なし"
  },
  "戻り値": {
    "meets": "採用閾値を満たせば true"
  },
  "エラー": {},
  "補足": ["Issue #86: 信頼度が提供されない成分は、閾値を設定した時だけ不採用になる"]
}
*/
bool meets_component_threshold(
    const std::optional<double>& confidence,
    const std::optional<double>& threshold) noexcept {
    if (!threshold.has_value()) return true;
    return confidence.has_value() && *confidence >= *threshold;
}

/*
{
  "責務": "信頼度が採用方針を満たさない場合に、不足した項目を説明する文を作る",
  "処理": [
    "総合信頼度を確認する",
    "盤面・持ち駒・手番・時計の順に成分閾値を確認する",
    "最初に満たさない項目の文言を返す"
  ],
  "引数": {
    "confidence": "検査する認識信頼度",
    "policy": "採用方針"
  },
  "戻り値": {
    "message": "不足した項目の説明。すべて満たす場合は空文字列"
  },
  "エラー": {},
  "補足": ["判定順は盤面、持ち駒、手番、時計とし、診断メッセージを安定させる"]
}
*/
std::string low_confidence_message(
    const RecognitionConfidence& confidence,
    const RecognitionAcceptancePolicy& policy) {
    if (confidence.overall < policy.minimum_overall_confidence) {
        return "overall recognition confidence below threshold";
    }
    if (!meets_component_threshold(
            confidence.board,
            policy.minimum_board_confidence)) {
        return "board recognition confidence below threshold or missing";
    }
    if (!meets_component_threshold(
            confidence.hands,
            policy.minimum_hands_confidence)) {
        return "hands recognition confidence below threshold or missing";
    }
    if (!meets_component_threshold(
            confidence.side_to_move,
            policy.minimum_side_to_move_confidence)) {
        return "side-to-move recognition confidence below threshold or missing";
    }
    if (!meets_component_threshold(
            confidence.clock,
            policy.minimum_clock_confidence)) {
        return "clock recognition confidence below threshold or missing";
    }
    return {};
}

/*
{
  "責務": "パイプラインの失敗結果を、各段階の情報を揃えて組み立てる",
  "処理": ["引数をそのまま ObservationPipelineResult の各フィールドへ入れる"],
  "引数": {
    "status": "終了した段階",
    "message": "診断用の説明文",
    "capture_failure": "キャプチャ段階の失敗理由。既定は None",
    "recognition_failure": "認識段階の失敗理由。既定は None",
    "confidence": "認識の信頼度。既定は空",
    "state": "認識された観測状態。既定は空"
  },
  "戻り値": {
    "result": "組み立てたパイプライン結果"
  },
  "エラー": {},
  "補足": []
}
*/
ObservationPipelineResult pipeline_failure(
    ObservationPipelineStatus status,
    std::string message,
    ObservationCaptureFailure capture_failure =
        ObservationCaptureFailure::None,
    BoardRecognitionFailure recognition_failure =
        BoardRecognitionFailure::None,
    RecognitionConfidence confidence = {},
    std::optional<ObservedGameState> state = std::nullopt) {
    return ObservationPipelineResult{
        status,
        capture_failure,
        recognition_failure,
        std::move(state),
        std::move(confidence),
        std::move(message),
    };
}

} // namespace

/*
{
  "責務": "画素形式から1画素あたりのバイト数を返す",
  "処理": ["形式ごとの画素サイズを switch で返す"],
  "引数": {
    "format": "画素形式"
  },
  "戻り値": {
    "bytes": "1画素のバイト数。未知の形式は 0"
  },
  "エラー": {},
  "補足": []
}
*/
std::size_t bytes_per_pixel(
    ObservationPixelFormat format) noexcept {
    switch (format) {
    case ObservationPixelFormat::Gray8:
        return 1;
    case ObservationPixelFormat::Rgb8:
        return 3;
    case ObservationPixelFormat::Rgba8:
    case ObservationPixelFormat::Bgra8:
        return 4;
    }
    return 0;
}

/*
{
  "責務": "フレームの寸法・行幅・画素データ長が整合しているかを判定する",
  "処理": [
    "幅と高さが 0 でないことを確認する",
    "画素形式から1画素のバイト数を求める",
    "行幅が幅×画素サイズ以上であることを確認する",
    "行幅×高さが画素データ長以下であることを確認する"
  ],
  "引数": {
    "frame": "検査するフレーム"
  },
  "戻り値": {
    "valid": "整合していれば true"
  },
  "エラー": {},
  "補足": ["乗算の前に除算で上限を確認し、オーバーフローを避ける"]
}
*/
bool is_valid_observation_frame(
    const ObservationFrame& frame) noexcept {
    if (frame.width == 0 || frame.height == 0) {
        return false;
    }

    const std::size_t bpp = bytes_per_pixel(frame.pixel_format);
    if (bpp == 0) return false;

    const std::size_t width =
        static_cast<std::size_t>(frame.width);
    const std::size_t height =
        static_cast<std::size_t>(frame.height);

    if (width > std::numeric_limits<std::size_t>::max() / bpp) {
        return false;
    }
    const std::size_t minimum_stride = width * bpp;
    if (frame.row_stride_bytes < minimum_stride) {
        return false;
    }
    if (frame.row_stride_bytes == 0
        || height
            > std::numeric_limits<std::size_t>::max()
                / frame.row_stride_bytes) {
        return false;
    }

    const std::size_t required_bytes =
        frame.row_stride_bytes * height;
    return frame.pixels.size() >= required_bytes;
}

/*
{
  "責務": "認識信頼度の値がすべて有効な範囲にあるかを判定する",
  "処理": ["総合値を確認する", "提供されている成分値をそれぞれ確認する"],
  "引数": {
    "confidence": "検査する信頼度"
  },
  "戻り値": {
    "valid": "すべて有効であれば true"
  },
  "エラー": {},
  "補足": ["nullopt の成分は検査対象外とする"]
}
*/
bool is_valid_recognition_confidence(
    const RecognitionConfidence& confidence) noexcept {
    return valid_confidence(confidence.overall)
        && valid_optional_confidence(confidence.board)
        && valid_optional_confidence(confidence.hands)
        && valid_optional_confidence(confidence.side_to_move)
        && valid_optional_confidence(confidence.clock);
}

/*
{
  "責務": "観測源から取得し、認識・検証・閾値判定を経て、内部盤面へ変換する",
  "処理": [
    "採用方針を検証する",
    "観測源からフレームを取得する",
    "フレームの整合性を検証する",
    "認識Adapterでフレームを認識する",
    "認識結果と信頼度を検証する",
    "観測状態を正規化検証する",
    "採用閾値で信頼度を判定する",
    "内部盤面へ観測状態を反映する"
  ],
  "引数": {
    "source": "フレームを取得する観測源",
    "recognition": "フレームを観測状態へ変換する認識Adapter",
    "converter": "観測状態を内部盤面へ反映する変換先",
    "policy": "採用する信頼度の閾値"
  },
  "戻り値": {
    "result": "段階と失敗理由を含むパイプライン結果"
  },
  "エラー": {
    "std::invalid_argument": "policy の閾値が [0, 1] の外、または非有限値のとき。観測源は呼ばれない",
    "（段階の例外）": "各段階の例外は捕捉し、対応する Status の結果として返す"
  },
  "副作用": {
    "converter": "Converted のときだけ assign_observed_state により内部盤面が更新される"
  },
  "補足": ["Issue #86: API observation と画面認識は同じ ObservedGameState を経由して同じ内部盤面へ合流する"]
}
*/
ObservationPipelineResult observe_into(
    ObservationSource& source,
    BoardRecognitionAdapter& recognition,
    InternalBoardConverter& converter,
    const RecognitionAcceptancePolicy& policy) {
    validate_policy(policy);

    ObservationCaptureResult capture;
    try {
        capture = source.capture();
    } catch (const std::exception& error) {
        return pipeline_failure(
            ObservationPipelineStatus::CaptureFailed,
            std::string("observation capture threw: ") + error.what(),
            ObservationCaptureFailure::Other
        );
    } catch (...) {
        return pipeline_failure(
            ObservationPipelineStatus::CaptureFailed,
            "observation capture threw unknown exception",
            ObservationCaptureFailure::Other
        );
    }

    if (!capture.succeeded()) {
        return pipeline_failure(
            ObservationPipelineStatus::CaptureFailed,
            capture.message.empty()
                ? "observation capture failed"
                : capture.message,
            capture.failure
        );
    }
    if (!is_valid_observation_frame(*capture.frame)) {
        return pipeline_failure(
            ObservationPipelineStatus::CaptureFailed,
            "observation source returned invalid frame",
            ObservationCaptureFailure::InvalidFrame
        );
    }

    BoardRecognitionResult recognized;
    try {
        recognized = recognition.recognize(*capture.frame);
    } catch (const std::exception& error) {
        return pipeline_failure(
            ObservationPipelineStatus::RecognitionFailed,
            std::string("board recognition threw: ") + error.what(),
            ObservationCaptureFailure::None,
            BoardRecognitionFailure::Other
        );
    } catch (...) {
        return pipeline_failure(
            ObservationPipelineStatus::RecognitionFailed,
            "board recognition threw unknown exception",
            ObservationCaptureFailure::None,
            BoardRecognitionFailure::Other
        );
    }

    if (!recognized.succeeded()) {
        return pipeline_failure(
            ObservationPipelineStatus::RecognitionFailed,
            recognized.message.empty()
                ? "board recognition failed"
                : recognized.message,
            ObservationCaptureFailure::None,
            recognized.failure,
            recognized.confidence,
            recognized.state
        );
    }
    if (!is_valid_recognition_confidence(recognized.confidence)) {
        return pipeline_failure(
            ObservationPipelineStatus::RecognitionFailed,
            "board recognition returned invalid confidence",
            ObservationCaptureFailure::None,
            BoardRecognitionFailure::InvalidState,
            recognized.confidence,
            recognized.state
        );
    }

    try {
        validate_observed_game_state(*recognized.state);
    } catch (const std::exception& error) {
        return pipeline_failure(
            ObservationPipelineStatus::RecognitionFailed,
            std::string("recognized game state is invalid: ")
                + error.what(),
            ObservationCaptureFailure::None,
            BoardRecognitionFailure::InvalidState,
            recognized.confidence,
            recognized.state
        );
    }

    const std::string low_message =
        low_confidence_message(recognized.confidence, policy);
    if (!low_message.empty()) {
        return pipeline_failure(
            ObservationPipelineStatus::LowConfidence,
            low_message,
            ObservationCaptureFailure::None,
            BoardRecognitionFailure::None,
            recognized.confidence,
            recognized.state
        );
    }

    try {
        converter.assign_observed_state(*recognized.state);
    } catch (const std::exception& error) {
        return pipeline_failure(
            ObservationPipelineStatus::ConversionFailed,
            std::string("internal board conversion failed: ")
                + error.what(),
            ObservationCaptureFailure::None,
            BoardRecognitionFailure::None,
            recognized.confidence,
            recognized.state
        );
    } catch (...) {
        return pipeline_failure(
            ObservationPipelineStatus::ConversionFailed,
            "internal board conversion failed with unknown exception",
            ObservationCaptureFailure::None,
            BoardRecognitionFailure::None,
            recognized.confidence,
            recognized.state
        );
    }

    return ObservationPipelineResult{
        ObservationPipelineStatus::Converted,
        ObservationCaptureFailure::None,
        BoardRecognitionFailure::None,
        std::move(recognized.state),
        recognized.confidence,
        {},
    };
}

} // namespace kadoka::shogi::ai_package
