#include "Foundation/Media/UploadImage.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#ifdef _WIN32
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#else
#include <ImageIO/ImageIO.h>
#include <cstring>
#endif

namespace xmax::detail {
namespace {
constexpr unsigned pixel_limit = 1080 * 1920;
constexpr float jpeg_quality = 0.90f;

std::pair<unsigned, unsigned> target_size(unsigned width, unsigned height) {
    require(width && height, XMAX_MEDIA_ERROR, "Invalid upload image dimensions");
    const double scale = std::min(1.0, std::sqrt(pixel_limit / (double(width) * height)));
    const auto w = std::clamp(unsigned(width * scale), 1u, pixel_limit);
    return {w, std::clamp(unsigned(height * scale), 1u, pixel_limit / w)};
}

#ifdef _WIN32
using Microsoft::WRL::ComPtr;

void check_image(HRESULT result) {
    require(SUCCEEDED(result), XMAX_MEDIA_ERROR, "Cannot decode or encode upload image");
}

struct Apartment {
    HRESULT status = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Apartment() { if (SUCCEEDED(status)) CoUninitialize(); }
};

WICBitmapTransformOptions orientation(IWICBitmapFrameDecode* frame) {
    ComPtr<IWICMetadataQueryReader> reader;
    if (FAILED(frame->GetMetadataQueryReader(&reader)))
        return WICBitmapTransformRotate0;
    for (auto key : {L"/app1/ifd/{ushort=274}", L"/ifd/{ushort=274}", L"/eXIf/ifd/{ushort=274}"}) {
        PROPVARIANT value{};
        const HRESULT status = reader->GetMetadataByName(key, &value);
        const auto tag = SUCCEEDED(status) && value.vt == VT_UI2 ? value.uiVal : 0;
        PropVariantClear(&value);
        switch (tag) {
        case 1: return WICBitmapTransformRotate0;
        case 2: return WICBitmapTransformFlipHorizontal;
        case 3: return WICBitmapTransformRotate180;
        case 4: return WICBitmapTransformFlipVertical;
        case 5: return WICBitmapTransformOptions(WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal);
        case 6: return WICBitmapTransformRotate90;
        case 7: return WICBitmapTransformOptions(WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal);
        case 8: return WICBitmapTransformRotate270;
        }
    }
    return WICBitmapTransformRotate0;
}

std::string encode(IWICImagingFactory* factory, IWICBitmapSource* source) {
    UINT width, height;
    check_image(source->GetSize(&width, &height));
    ComPtr<IWICFormatConverter> converter;
    check_image(factory->CreateFormatConverter(&converter));
    check_image(converter->Initialize(source, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                      nullptr, 0, WICBitmapPaletteTypeCustom));
    std::vector<BYTE> pixels(width * height * 4);
    check_image(converter->CopyPixels(nullptr, width * 4, UINT(pixels.size()), pixels.data()));
    // Composite premultiplied pixels over white and pack BGR in place.
    for (size_t i = 0, j = 0; i < pixels.size(); i += 4) {
        const int white = 255 - pixels[i + 3];
        for (size_t c = 0; c < 3; ++c)
            pixels[j++] = BYTE(std::min(255, pixels[i + c] + white));
    }

    ComPtr<IStream> output;
    check_image(CreateStreamOnHGlobal(nullptr, TRUE, &output));
    ComPtr<IWICBitmapEncoder> encoder;
    check_image(factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &encoder));
    check_image(encoder->Initialize(output.Get(), WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> options;
    check_image(encoder->CreateNewFrame(&frame, &options));
    PROPBAG2 property{};
    wchar_t key[] = L"ImageQuality";
    property.pstrName = key;
    VARIANT value{};
    value.vt = VT_R4;
    value.fltVal = jpeg_quality;
    check_image(options->Write(1, &property, &value));
    check_image(frame->Initialize(options.Get()));
    check_image(frame->SetSize(width, height));
    auto format = GUID_WICPixelFormat24bppBGR;
    check_image(frame->SetPixelFormat(&format));
    require(format == GUID_WICPixelFormat24bppBGR, XMAX_MEDIA_ERROR, "Unsupported JPEG pixel format");
    check_image(frame->WritePixels(height, width * 3, width * height * 3, pixels.data()));
    check_image(frame->Commit());
    check_image(encoder->Commit());
    STATSTG stat{};
    check_image(output->Stat(&stat, STATFLAG_NONAME));
    require(!stat.cbSize.HighPart && stat.cbSize.LowPart, XMAX_MEDIA_ERROR, "Invalid JPEG size");
    std::string result(stat.cbSize.LowPart, 0);
    check_image(output->Seek({}, STREAM_SEEK_SET, nullptr));
    ULONG read = 0;
    check_image(output->Read(result.data(), stat.cbSize.LowPart, &read));
    require(read == result.size(), XMAX_MEDIA_ERROR, "Incomplete JPEG output");
    return result;
}
#endif
} // namespace

#ifdef _WIN32
std::string encode_upload_jpeg(const char* path, const uint8_t* data, size_t length, const Cancel& cancel) {
    Apartment apartment;
    if (apartment.status != RPC_E_CHANGED_MODE)
        check_image(apartment.status);
    ComPtr<IWICImagingFactory> factory;
    check_image(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
    ComPtr<IWICStream> stream;
    check_image(factory->CreateStream(&stream));
    if (path) {
        require(SUCCEEDED(stream->InitializeFromFilename(std::filesystem::u8path(path).c_str(), GENERIC_READ)),
                XMAX_IO_ERROR, "Cannot open upload image");
    } else {
        require(length <= MAXDWORD, XMAX_INVALID_ARGUMENT, "Image buffer exceeds WIC limit");
        check_image(stream->InitializeFromMemory(const_cast<BYTE*>(data), DWORD(length)));
    }
    ComPtr<IWICBitmapDecoder> decoder;
    check_image(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder));
    ComPtr<IWICBitmapFrameDecode> frame;
    check_image(decoder->GetFrame(0, &frame));
    UINT width, height;
    check_image(frame->GetSize(&width, &height));
    const auto [w, h] = target_size(width, height);
    ComPtr<IWICBitmapSource> source = frame;
    if (width != w || height != h) {
        ComPtr<IWICBitmapScaler> scaler;
        check_image(factory->CreateBitmapScaler(&scaler));
        check_image(scaler->Initialize(source.Get(), w, h, WICBitmapInterpolationModeFant));
        source = scaler;
    }
    const auto transform = orientation(frame.Get());
    if (transform != WICBitmapTransformRotate0) {
        ComPtr<IWICBitmapFlipRotator> rotator;
        check_image(factory->CreateBitmapFlipRotator(&rotator));
        check_image(rotator->Initialize(source.Get(), transform));
        source = rotator;
    }
    require(!cancel(), XMAX_CANCELLED, "Upload cancelled");
    return encode(factory.Get(), source.Get());
}
#else
namespace {
template<class T>
auto owned(T value) {
    require(value != nullptr, XMAX_MEDIA_ERROR, "Cannot process upload image");
    return std::unique_ptr<std::remove_pointer_t<T>, decltype(&CFRelease)>(value, CFRelease);
}
}

std::string encode_upload_jpeg(const char* path, const uint8_t* data, size_t length, const Cancel& cancel) {
    if (path) {
        std::error_code error;
        require(std::filesystem::file_size(path, error) && !error, XMAX_IO_ERROR, "Cannot open upload image");
    }
    auto source = [&] {
        if (path) {
            auto url = owned(CFURLCreateFromFileSystemRepresentation(
                nullptr, reinterpret_cast<const UInt8*>(path), std::strlen(path), false));
            return owned(CGImageSourceCreateWithURL(url.get(), nullptr));
        }
        auto bytes = owned(CFDataCreateWithBytesNoCopy(nullptr, data, length, kCFAllocatorNull));
        return owned(CGImageSourceCreateWithData(bytes.get(), nullptr));
    }();
    auto properties = owned(CGImageSourceCopyPropertiesAtIndex(source.get(), 0, nullptr));
    const auto dimension = [&](CFStringRef key) {
        auto number = static_cast<CFNumberRef>(CFDictionaryGetValue(properties.get(), key));
        int value = 0;
        require(number && CFNumberGetValue(number, kCFNumberIntType, &value) && value > 0,
                XMAX_MEDIA_ERROR, "Invalid upload image dimensions");
        return unsigned(value);
    };
    auto [w, h] = target_size(dimension(kCGImagePropertyPixelWidth), dimension(kCGImagePropertyPixelHeight));
    const int edge = int(std::max(w, h));
    auto limit = owned(CFNumberCreate(nullptr, kCFNumberIntType, &edge));
    const void* keys[] = {kCGImageSourceCreateThumbnailFromImageAlways, kCGImageSourceCreateThumbnailWithTransform,
                          kCGImageSourceThumbnailMaxPixelSize};
    const void* values[] = {kCFBooleanTrue, kCFBooleanTrue, limit.get()};
    auto options = owned(CFDictionaryCreate(nullptr, keys, values, 3, nullptr, nullptr));
    auto image = owned(CGImageSourceCreateThumbnailAtIndex(source.get(), 0, options.get()));
    if ((CGImageGetWidth(image.get()) > CGImageGetHeight(image.get())) != (w > h))
        std::swap(w, h);
    require(!cancel(), XMAX_CANCELLED, "Upload cancelled");
    auto rgb = owned(CGColorSpaceCreateDeviceRGB());
    auto context = owned(CGBitmapContextCreate(nullptr, w, h, 8, w * 4, rgb.get(), kCGImageAlphaNoneSkipLast));
    const CGRect bounds = CGRectMake(0, 0, w, h);
    CGContextSetRGBFillColor(context.get(), 1, 1, 1, 1);
    CGContextFillRect(context.get(), bounds);
    CGContextDrawImage(context.get(), bounds, image.get());
    auto opaque = owned(CGBitmapContextCreateImage(context.get()));
    auto bytes = owned(CFDataCreateMutable(nullptr, 0));
    auto output = owned(CGImageDestinationCreateWithData(bytes.get(), CFSTR("public.jpeg"), 1, nullptr));
    auto quality = owned(CFNumberCreate(nullptr, kCFNumberFloatType, &jpeg_quality));
    const void* key = kCGImageDestinationLossyCompressionQuality;
    const void* value = quality.get();
    auto settings = owned(CFDictionaryCreate(nullptr, &key, &value, 1, nullptr, nullptr));
    CGImageDestinationAddImage(output.get(), opaque.get(), settings.get());
    require(CGImageDestinationFinalize(output.get()), XMAX_MEDIA_ERROR, "Cannot encode upload JPEG");
    return {reinterpret_cast<const char*>(CFDataGetBytePtr(bytes.get())), size_t(CFDataGetLength(bytes.get()))};
}
#endif
} // namespace xmax::detail
