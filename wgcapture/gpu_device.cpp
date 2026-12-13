#include "pch.h"
#include "gpu_device.h"

namespace wgcapture
{
    namespace
    {
        // プールに残すステージングテクスチャの上限 (全ウィンドウで共有)。
        // 4K では BGRA で 1 枚約 33MB、FP16 で約 66MB。共有デバイスはプロセス終了まで残るので、
        // x86 のメモリを圧迫しないよう枚数と合計バイト数の両方で制限する (4K BGRA なら 2 枚、4K FP16 なら 1 枚)
        constexpr size_t kMaxPooledStaging = 2;
        constexpr uint64_t kMaxPooledBytes = 3840ull * 2160 * 8;

        uint64_t TextureBytes(ID3D11Texture2D* t)
        {
            D3D11_TEXTURE2D_DESC d;
            t->GetDesc(&d);
            const uint64_t bpp = d.Format == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8 : 4;
            return static_cast<uint64_t>(d.Width) * d.Height * bpp;
        }
    }

    std::shared_ptr<GpuDevice> GpuDevice::Shared()
    {
        // デバイスの作成は 50ms 前後かかるため、WGC_Session ごとに作らず使い回す (都度作成する使い方での Create 短縮)。
        // 保持はプロセス終了まで。終了時 (ローダーロック中) に D3D オブジェクトを解放しないよう、意図的に破棄しない
        static std::mutex mutex;
        static auto* cached = new std::shared_ptr<GpuDevice>();
        std::lock_guard lock(mutex);
        if (!*cached || (*cached)->IsLost())
            *cached = Create();
        return *cached;
    }

    std::shared_ptr<GpuDevice> GpuDevice::Create()
    {
        std::shared_ptr<GpuDevice> d(new GpuDevice());

        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
        HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                       levels, ARRAYSIZE(levels), D3D11_SDK_VERSION, d->device_.put(), nullptr, d->context_.put());
        if (FAILED(hr))
        {
            // ハードウェアが使えない環境 (リモートデスクトップ等) 向けに WARP を試す
            winrt::check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                                   levels, ARRAYSIZE(levels), D3D11_SDK_VERSION, d->device_.put(), nullptr, d->context_.put()));
        }

        // FrameArrived (スレッドプール) と Capture (呼び出し元スレッド) から使うため保護を有効にする
        d->device_.as<ID3D11Multithread>()->SetMultithreadProtected(TRUE);

        auto dxgi = d->device_.as<IDXGIDevice>();
        winrt::com_ptr<::IInspectable> inspectable;
        winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(), inspectable.put()));
        d->winrtDevice_ = inspectable.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();
        return d;
    }

    winrt::com_ptr<ID3D11Texture2D> GpuDevice::AcquireStaging(UINT width, UINT height, DXGI_FORMAT format)
    {
        for (auto it = stagingPool_.begin(); it != stagingPool_.end(); ++it)
        {
            D3D11_TEXTURE2D_DESC desc;
            (*it)->GetDesc(&desc);
            if (desc.Width == width && desc.Height == height && desc.Format == format)
            {
                auto tex = std::move(*it);
                stagingPool_.erase(it);
                return tex;
            }
        }

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = width;
        desc.Height = height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = format;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        winrt::com_ptr<ID3D11Texture2D> tex;
        winrt::check_hresult(device_->CreateTexture2D(&desc, nullptr, tex.put()));
        return tex;
    }

    void GpuDevice::ReturnStaging(winrt::com_ptr<ID3D11Texture2D> texture)
    {
        if (!texture)
            return;
        const uint64_t bytes = TextureBytes(texture.get());
        if (bytes > kMaxPooledBytes)
            return; // 上限より大きいものは残さない
        // 古いものから捨てて、枚数とバイト数を上限内に収める
        uint64_t total = bytes;
        for (auto& t : stagingPool_)
            total += TextureBytes(t.get());
        while (!stagingPool_.empty() && (stagingPool_.size() >= kMaxPooledStaging || total > kMaxPooledBytes))
        {
            total -= TextureBytes(stagingPool_.front().get());
            stagingPool_.erase(stagingPool_.begin());
        }
        stagingPool_.push_back(std::move(texture));
    }
}
