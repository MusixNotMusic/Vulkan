#include "ImageIO.h"

#include <wincodec.h>
#include <wrl/client.h>

#include <cstdio>

using Microsoft::WRL::ComPtr;

namespace {

std::string hresultText(HRESULT result) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "0x%08lX", static_cast<unsigned long>(result));
    return buffer;
}

}  // namespace

namespace imageio {

bool loadRgba8(const std::filesystem::path& path, std::vector<uint8_t>& outPixels, uint32_t& outWidth,
               uint32_t& outHeight, std::string& error) {
    outPixels.clear();
    outWidth = 0;
    outHeight = 0;

    ComPtr<IWICImagingFactory> factory;
    HRESULT result = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(factory.GetAddressOf()));
    if (FAILED(result)) {
        error = "CoCreateInstance(WICImagingFactory) failed: " + hresultText(result);
        return false;
    }

    ComPtr<IWICBitmapDecoder> decoder;
    result = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad,
                                                decoder.GetAddressOf());
    if (FAILED(result)) {
        error = "WIC could not open the image: " + hresultText(result);
        return false;
    }

    ComPtr<IWICBitmapFrameDecode> frame;
    result = decoder->GetFrame(0, frame.GetAddressOf());
    if (FAILED(result)) {
        error = "WIC could not decode the first frame: " + hresultText(result);
        return false;
    }

    UINT width = 0;
    UINT height = 0;
    result = frame->GetSize(&width, &height);
    if (FAILED(result) || width == 0 || height == 0) {
        error = "WIC returned an empty image.";
        return false;
    }
    if (width > 16384 || height > 16384) {
        error = "Image dimensions are too large.";
        return false;
    }

    ComPtr<IWICFormatConverter> converter;
    result = factory->CreateFormatConverter(converter.GetAddressOf());
    if (FAILED(result)) {
        error = "WIC CreateFormatConverter failed: " + hresultText(result);
        return false;
    }

    result = converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                   WICBitmapPaletteTypeCustom);
    if (FAILED(result)) {
        error = "WIC pixel format conversion failed: " + hresultText(result);
        return false;
    }

    const size_t byteCount = static_cast<size_t>(width) * height * 4;
    outPixels.resize(byteCount);
    result = converter->CopyPixels(nullptr, width * 4, static_cast<UINT>(byteCount), outPixels.data());
    if (FAILED(result)) {
        error = "WIC CopyPixels failed: " + hresultText(result);
        outPixels.clear();
        return false;
    }

    outWidth = static_cast<uint32_t>(width);
    outHeight = static_cast<uint32_t>(height);
    return true;
}

}  // namespace imageio
