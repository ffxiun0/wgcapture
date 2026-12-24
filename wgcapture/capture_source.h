#pragma once

#include "objects.h"

namespace wgcapture
{
    struct SourceOptions
    {
        bool showBorder = false;
        bool captureCursor = false;
        bool hdr = false; // フレームを FP16 (scRGB) で受け取る
    };

    struct CaptureRequest
    {
        DWORD region = WGC_REGION_WINDOW;
        DWORD format = WGC_FORMAT_BGRA8; // 出力形式
        bool waitNewFrame = false;
        DWORD timeoutMs = 1000;
    };

    // 1 つのウィンドウに対するキャプチャセッション。
    // セッションを常駐させ、届いたフレームを GPU 上の自前テクスチャ (latest_) にコピーして保持する。
    // FrameArrived ハンドラーは weak_ptr で自身を参照するため、shared_ptr で管理すること。
    class CaptureSource : public std::enable_shared_from_this<CaptureSource>
    {
    public:
        // セッションを開始する。失敗時は status / hr に理由を入れて nullptr を返す
        static std::shared_ptr<CaptureSource> Create(HWND hwnd, const SourceOptions& options, DWORD& status, HRESULT& hr);

        // プライマリモニターの GraphicsCaptureItem をプロセス内に 1 つ保持する (セッションは作らないのでキャプチャはしない)。
        // item が 1 つもないと OS は IsSupported / CreateForWindow のたびに初期化し直し、低性能機では各 40〜50ms かかり、
        // 1 回ごとにハンドルが 2 つ増える。MTA スレッドから呼ぶこと。失敗しても何もしない
        static void KeepServiceWarm();

        // GraphicsCaptureSession::IsSupported の結果 (初回のみ問い合わせる)。MTA スレッドから呼ぶこと
        static bool IsSupported();

        // プロセスに 1 回だけ必要な初期化 (上の 2 つと共有 GPU デバイスの作成) を済ませる。WGC 非対応なら false。
        // MTA スレッドから呼ぶこと。GPU デバイスを作れなければ例外を投げる
        static bool WarmUp();

        ~CaptureSource();
        CaptureSource(const CaptureSource&) = delete;
        CaptureSource& operator=(const CaptureSource&) = delete;

        // セッションを停止する (複数回呼んでもよい)
        void Close();

        // 現在の状態 (WGC_STATUS_OK / WINDOW_CLOSED / DEVICE_LOST、セッションの作り直しに失敗していればその理由)
        DWORD Status();
        HRESULT LastHResult();

        // 最新フレームを image に読み出す。結果は image.status に入る
        void Capture(const CaptureRequest& request, WGC_Image& image);

        // この source の画像が解放された (Unmap 済み) ときに呼ぶ。次の Capture に備えて先読みを始める。
        // Capture 直後ではなく解放後に行うのは、呼び出し元の CopyTo (CPU の読み出し) と GPU のコピーが
        // メモリ帯域を取り合わないようにするため (共有メモリの GPU で CopyTo が 2〜3 倍遅くなった)
        void OnImageReleased();

    private:
        explicit CaptureSource(HWND hwnd, bool hdr);

        // item / pool / session を作って開始する。MTA スレッドから呼ぶこと (Create 中、または closeMutex_ 保持中)
        bool Start(DWORD& status, HRESULT& hr);
        // 見えない枠の幅がセッション開始時と変わっていたら (開始後の最大化・復元など)、またはフレームがプールに収まらなくなったら、
        // セッションを作り直す。作り直しに失敗したらその理由を返し、hr に詳細を入れる。作り直しが不要だったときや成功したときは WGC_STATUS_OK
        DWORD RestartIfNeeded(HRESULT& hr);
        // 見えない枠の幅がセッション開始時と変わっているか (変わっているとフレームの内容がずれる)。device_->Mutex() 保持中に呼ぶ
        bool FrameMoved() const;
        void OnFrameArrived(const winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool& pool, uint64_t generation);
        void OnItemClosed();
        void MarkDeviceLost(HRESULT hr);
        // GPU デバイスが失われていれば記録して true を返す。device_->Mutex() 保持中に呼ぶ
        bool CheckDeviceLost();
        // 作り直しに失敗した理由 (OK にはならない)。restartFailed_ のとき、device_->Mutex() 保持中に呼ぶ
        DWORD RestartFailedStatus() const;
        // latest_ の box の範囲を ready_ へコピーする (GPU に発行するだけで完了は待たない)。device_->Mutex() 保持中に呼ぶ
        void StageReady(const D3D11_BOX& box);

        HWND hwnd_;
        SourceOptions options_;
        const bool hdr_;
        const winrt::Windows::Graphics::DirectX::DirectXPixelFormat poolFormat_;
        const DXGI_FORMAT textureFormat_;
        std::shared_ptr<GpuDevice> device_;
        winrt::Windows::Graphics::Capture::GraphicsCaptureItem item_{nullptr};
        winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool pool_{nullptr};
        winrt::Windows::Graphics::Capture::GraphicsCaptureSession session_{nullptr};
        winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool::FrameArrived_revoker frameArrived_;
        winrt::Windows::Graphics::Capture::GraphicsCaptureItem::Closed_revoker itemClosed_;
        std::mutex closeMutex_;

        // 以下は device_->Mutex() で保護する
        std::condition_variable frameCv_;
        winrt::com_ptr<ID3D11Texture2D> latest_;
        UINT latestTexWidth_ = 0;
        UINT latestTexHeight_ = 0;
        UINT latestWidth_ = 0;
        UINT latestHeight_ = 0;
        float latestWhiteScale_ = 1.0f; // latest_ が届いたときの SDR 白レベル (HDR のみ)
        uint64_t frameCount_ = 0;
        uint64_t generation_ = 0;    // セッションの世代 (作り直すたびに増える。古いセッションのフレームを捨てるため)
        uint64_t restartFrame_ = 0;  // 作り直した時点の frameCount_ (これ以下のフレームは古いセッションのもの)
        POINT startBorder_{};        // セッション開始時の見えない枠の幅
        bool hasStartBorder_ = false;
        std::chrono::steady_clock::time_point restartDeadline_{}; // 作り直した後、最初のフレームを少なくともこの時刻まで待つ
        bool restartPending_ = false; // 古いセッションは終了したが、まだ作り直せていない (次の Capture でまた試す)
        bool restartFailed_ = false;  // 作り直しに失敗し、もう試さない (以後の Capture はエラー)
        // 先読み: 直前の Capture と同じ範囲を、フレーム到着時と画像の解放時 (OnImageReleased) にステージングへコピーしておく。
        // 次の Capture は GPU コピーの完了を待たずに Map できる (低性能 GPU では 4K のコピーに 13〜18ms かかる)
        winrt::com_ptr<ID3D11Texture2D> ready_;
        D3D11_BOX readyBox_{};
        uint64_t readyFrame_ = 0;       // ready_ の内容のフレーム番号 (frameCount_ と同じなら最新)
        float readyWhiteScale_ = 1.0f;
        std::chrono::steady_clock::time_point stageUntil_{}; // この時刻まではフレーム到着時に先読みする (最後の Capture から一定時間)
        winrt::Windows::Graphics::SizeInt32 poolSize_{}; // 次にフレームプールを作るときの大きさ (下限)
        bool poolTooSmall_ = false; // 最新のフレームがプールに収まらず、切り詰められた (次の Capture で作り直す)
        bool closed_ = false;      // 対象ウィンドウが閉じられた
        bool stopped_ = false;     // Close() 済み
        bool deviceLost_ = false;
        HRESULT lastHResult_ = S_OK;
    };
}
