#pragma once

#include "kadoka/ai_package/observation.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::shogi::ai_package {

enum class ObservationPixelFormat : std::uint8_t {
    Gray8,
    Rgb8,
    Rgba8,
    Bgra8,
};

/*
{
  "責務": "外部観測（画面キャプチャ等）から得た1フレームの画素データを保持する",
  "フィールド": {
    "width": "幅（画素数）",
    "height": "高さ（画素数）",
    "row_stride_bytes": "1行の占有バイト数。詰め物を含むため幅×画素サイズ以上であること",
    "pixel_format": "画素の並び方式",
    "pixels": "画素データの生バイト列"
  },
  "補足": ["Issue #86: 画面キャプチャ実装は非対象のため、呼び出し側が画素を用意する前提とする"]
}
*/
struct ObservationFrame {
    std::uint32_t width{0};
    std::uint32_t height{0};
    std::size_t row_stride_bytes{0};
    ObservationPixelFormat pixel_format{ObservationPixelFormat::Rgba8};
    std::vector<std::uint8_t> pixels{};
};

enum class ObservationCaptureFailure : std::uint8_t {
    None,
    Unavailable,
    PermissionDenied,
    EndOfStream,
    InvalidFrame,
    Other,
};

/*
{
  "責務": "観測源からのキャプチャ結果（成功時のフレームまたは失敗理由）を保持する",
  "フィールド": {
    "frame": "取得したフレーム。失敗時は空",
    "failure": "失敗理由。成功時は None",
    "message": "診断用の説明文"
  }
}
*/
struct ObservationCaptureResult {
    std::optional<ObservationFrame> frame{};
    ObservationCaptureFailure failure{ObservationCaptureFailure::None};
    std::string message{};

    /*
    {
      "責務": "フレームがあり、失敗理由が None であることを判定する",
      "処理": ["frame の有無を確認する", "failure が None であることを確認する"],
      "引数": {},
      "戻り値": {
        "succeeded": "キャプチャが成功していれば true"
      },
      "エラー": {},
      "補足": ["例外は投げない"]
    }
    */
    [[nodiscard]] bool succeeded() const noexcept {
        return frame.has_value()
            && failure == ObservationCaptureFailure::None;
    }
};

/*
{
  "責務": "画面キャプチャ等の外部観測源から、1フレームを取得する抽象境界を定義する",
  "補足": [
    "Issue #86: 特定GUI向けの実装はAI Packageに含めず、この境界を実装した Adapter を外側に置く",
    "ゲームCoreには画面認識機能を入れない"
  ]
}
*/
class ObservationSource {
public:
    virtual ~ObservationSource() = default;

    /*
    {
      "責務": "観測源からフレームを1つ取得する",
      "処理": ["観測源へフレームを要求する", "成功または失敗の理由を結果にまとめて返す"],
      "引数": {},
      "戻り値": {
        "result": "キャプチャ結果。失敗時は failure と message に理由を入れる"
      },
      "エラー": {
        "（例外）": "実装は例外を投げてよい。observe_into が CaptureFailed として扱う"
      },
      "補足": ["副作用は実装ごとに異なる"]
    }
    */
    [[nodiscard]] virtual ObservationCaptureResult capture() = 0;
};

/*
{
  "責務": "認識結果の信頼度（総合値と、盤面・持ち駒・手番・時計ごとの値）を保持する",
  "フィールド": {
    "overall": "総合信頼度。0以上1以下",
    "board": "盤面の信頼度。提供されない場合は nullopt",
    "hands": "持ち駒の信頼度。提供されない場合は nullopt",
    "side_to_move": "手番の信頼度。提供されない場合は nullopt",
    "clock": "時計の信頼度。提供されない場合は nullopt"
  },
  "補足": ["Issue #86: 認識手法を特定しない共通I/Fのため、値の意味は手法ごとに異なる"]
}
*/
struct RecognitionConfidence {
    double overall{0.0};
    std::optional<double> board{};
    std::optional<double> hands{};
    std::optional<double> side_to_move{};
    std::optional<double> clock{};
};

enum class BoardRecognitionFailure : std::uint8_t {
    None,
    BoardNotFound,
    AmbiguousBoard,
    MissingSideToMove,
    InvalidState,
    UnsupportedFrame,
    Other,
};

/*
{
  "責務": "盤面認識の結果（正規化前の観測状態、信頼度、失敗理由）を保持する",
  "フィールド": {
    "state": "認識された観測状態。失敗時は空",
    "confidence": "認識の信頼度",
    "failure": "失敗理由。成功時は None",
    "message": "診断用の説明文"
  }
}
*/
struct BoardRecognitionResult {
    std::optional<ObservedGameState> state{};
    RecognitionConfidence confidence{};
    BoardRecognitionFailure failure{BoardRecognitionFailure::None};
    std::string message{};

    /*
    {
      "責務": "状態があり、失敗理由が None であることを判定する",
      "処理": ["state の有無を確認する", "failure が None であることを確認する"],
      "引数": {},
      "戻り値": {
        "succeeded": "認識が成功していれば true"
      },
      "エラー": {},
      "補足": ["信頼度の閾値判定は行わない。閾値は RecognitionAcceptancePolicy で扱う"]
    }
    */
    [[nodiscard]] bool succeeded() const noexcept {
        return state.has_value()
            && failure == BoardRecognitionFailure::None;
    }
};

/*
{
  "責務": "フレームを観測状態へ変換する盤面認識 Adapter の抽象境界を定義する",
  "補足": ["Issue #86: 画像認識モデル本体は非対象であり、この境界の外に置く"]
}
*/
class BoardRecognitionAdapter {
public:
    virtual ~BoardRecognitionAdapter() = default;

    /*
    {
      "責務": "1フレームから盤面・持ち駒・手番・時計の観測状態を認識する",
      "処理": ["フレームを解析する", "観測状態と信頼度を結果にまとめる"],
      "引数": {
        "frame": "認識対象のフレーム。observe_into は is_valid_observation_frame を満たすものだけを渡す"
      },
      "戻り値": {
        "result": "認識結果。失敗時は failure と message に理由を入れる"
      },
      "エラー": {
        "（例外）": "実装は例外を投げてよい。observe_into が RecognitionFailed として扱う"
      },
      "補足": ["同じフレームに対する結果は実装の決定性に依存する"]
    }
    */
    [[nodiscard]] virtual BoardRecognitionResult recognize(
        const ObservationFrame& frame
    ) = 0;
};

/*
{
  "責務": "認識結果を内部盤面へ採用してよいかを判定する閾値を保持する",
  "フィールド": {
    "minimum_overall_confidence": "総合信頼度の下限。既定値 0.0 は要求しないことを意味する",
    "minimum_board_confidence": "盤面信頼度の下限。nullopt は要求しないことを意味する",
    "minimum_hands_confidence": "持ち駒信頼度の下限。nullopt は要求しないことを意味する",
    "minimum_side_to_move_confidence": "手番信頼度の下限。nullopt は要求しないことを意味する",
    "minimum_clock_confidence": "時計信頼度の下限。nullopt は要求しないことを意味する"
  },
  "補足": [
    "Issue #86: 既定値の理由は doc/ai/integration/BOARD_RECOGNITION_ADAPTER.md の「既定値と実装状況」を参照する",
    "UI 用途と無人エンジン用途で必要な信頼度が異なるため、呼び出し側が設定する"
  ]
}
*/
struct RecognitionAcceptancePolicy {
    // Kept caller-configurable because a UI helper and an unattended engine
    // may choose different confidence requirements.
    double minimum_overall_confidence{0.0};

    // A component threshold means that component confidence is required and
    // must meet the configured value. nullopt means the caller does not
    // require a confidence score for that component.
    std::optional<double> minimum_board_confidence{};
    std::optional<double> minimum_hands_confidence{};
    std::optional<double> minimum_side_to_move_confidence{};
    std::optional<double> minimum_clock_confidence{};
};

enum class ObservationPipelineStatus : std::uint8_t {
    Converted,
    CaptureFailed,
    RecognitionFailed,
    LowConfidence,
    ConversionFailed,
};

/*
{
  "責務": "観測から内部盤面への変換パイプラインの結果（段階、失敗理由、観測状態）を保持する",
  "フィールド": {
    "status": "どの段階で終わったか。Converted のときだけ内部盤面へ反映済み",
    "capture_failure": "キャプチャ段階の失敗理由",
    "recognition_failure": "認識段階の失敗理由",
    "state": "認識された観測状態。取得できなかった場合は空",
    "confidence": "認識の信頼度",
    "message": "診断用の説明文"
  }
}
*/
struct ObservationPipelineResult {
    ObservationPipelineStatus status{
        ObservationPipelineStatus::CaptureFailed
    };
    ObservationCaptureFailure capture_failure{
        ObservationCaptureFailure::None
    };
    BoardRecognitionFailure recognition_failure{
        BoardRecognitionFailure::None
    };
    std::optional<ObservedGameState> state{};
    RecognitionConfidence confidence{};
    std::string message{};

    /*
    {
      "責務": "パイプラインが内部盤面への変換まで完了したかを判定する",
      "処理": ["status が Converted かを確認する"],
      "引数": {},
      "戻り値": {
        "converted": "内部盤面へ反映済みであれば true"
      },
      "エラー": {},
      "補足": []
    }
    */
    [[nodiscard]] bool converted() const noexcept {
        return status == ObservationPipelineStatus::Converted;
    }
};

/*
{
  "責務": "画素形式から1画素あたりのバイト数を返す",
  "処理": ["形式ごとの画素サイズを返す"],
  "引数": {
    "format": "画素形式"
  },
  "戻り値": {
    "bytes": "1画素のバイト数。Gray8 は 1、Rgb8 は 3、Rgba8 と Bgra8 は 4"
  },
  "エラー": {},
  "補足": ["未知の形式は 0 を返し、呼び出し側で不正として扱う"]
}
*/
[[nodiscard]] std::size_t bytes_per_pixel(
    ObservationPixelFormat format
) noexcept;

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
  "補足": ["オーバーフローを避けるため、乗算の前に上限を確認する"]
}
*/
[[nodiscard]] bool is_valid_observation_frame(
    const ObservationFrame& frame
) noexcept;

/*
{
  "責務": "認識信頼度の値がすべて 0 以上 1 以下の有限値かを判定する",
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
[[nodiscard]] bool is_valid_recognition_confidence(
    const RecognitionConfidence& confidence
) noexcept;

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
  "補足": [
    "Issue #86: API observation と画面認識は同じ ObservedGameState を経由して同じ内部盤面へ合流する",
    "hidden/internal game data を入力に使わない"
  ]
}
*/
[[nodiscard]] ObservationPipelineResult observe_into(
    ObservationSource& source,
    BoardRecognitionAdapter& recognition,
    InternalBoardConverter& converter,
    const RecognitionAcceptancePolicy& policy = {}
);

} // namespace kadoka::shogi::ai_package
