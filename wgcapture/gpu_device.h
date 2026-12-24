#pragma once

#include <memory>
#include <mutex>
#include <vector>

namespace wgcapture
{
    // D3D11 デバイスとイミディエイトコンテキスト、ステージングテクスチャのプール。
    // プロセス内のすべての WGC_Session で 1 つを共有する (Shared)。デバイスロスト後は次の Shared で作り直す。
    // コンテキストへのアクセスはすべて Mutex() を保持して行うこと。
    // WGC_Image が Unmap のために参照するので shared_ptr で共有する。
    class GpuDevice
    {
    public:
        // 共有デバイスを返す。未作成、または失われている場合は作る。失敗時は winrt::hresult_error を投げる
        static std::shared_ptr<GpuDevice> Shared();

        // 失敗時は winrt::hresult_error を投げる
        static std::shared_ptr<GpuDevice> Create();

        // デバイスが失われていないか
        bool IsLost() const { return FAILED(device_->GetDeviceRemovedReason()); }

        // テクスチャの幅・高さの上限 (機能レベル 11 以上は 16384、10 は 8192)
        int32_t MaxTextureSize() const { return device_->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0 ? 16384 : 8192; }

        ID3D11Device* Device() const { return device_.get(); }
        ID3D11DeviceContext* Context() const { return context_.get(); }
        const winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice& WinRTDevice() const { return winrtDevice_; }
        std::mutex& Mutex() { return mutex_; }

        // CPU 読み出し用のステージングテクスチャを取得する (Mutex 保持中に呼ぶ)
        winrt::com_ptr<ID3D11Texture2D> AcquireStaging(UINT width, UINT height, DXGI_FORMAT format);

        // 使い終わったステージングテクスチャをプールに戻す (Mutex 保持中に呼ぶ)
        void ReturnStaging(winrt::com_ptr<ID3D11Texture2D> texture);

    private:
        GpuDevice() = default;

        winrt::com_ptr<ID3D11Device> device_;
        winrt::com_ptr<ID3D11DeviceContext> context_;
        winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice winrtDevice_{nullptr};
        std::mutex mutex_;
        std::vector<winrt::com_ptr<ID3D11Texture2D>> stagingPool_;
    };
}
