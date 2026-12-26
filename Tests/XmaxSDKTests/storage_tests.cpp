//
//  storage_tests.cpp
//  XmaxSDK
//
//  Author: 翁跃庭 (Yueting Weng)
//  GitHub: https://github.com/Xmax-AI/XmaxSDK-Windows
//
//  Copyright (c) 2026 XMAX.AI PTE. LTD.
//

#include "CAPI/ClientHandle.hpp"
#include "Core/Storage/XmaxStorageManager.hpp"
#include <xmax/xmax.hpp>
#include "Foundation/Crypto/Sha1.hpp"
#include "Foundation/Runtime/RuntimeInfo.hpp"
#include "Stream/Quality/QualityHistory.hpp"
#include "TestSupport.hpp"
#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <regex>

static bool is_storage_key(const std::string& key) {
    static const std::regex pattern(
        "uploads/[0-9]{13}_[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}");
    return std::regex_match(key, pattern);
}

struct StorageHttp : Http {
    std::mutex mutex;
    std::vector<HttpRequest> calls;
    std::atomic<bool> safe{true}, fail{false}, block{false}, uploading{false};
    std::atomic<int> transfers_started{0};
    bool invalid_endpoint = false;
    std::string sts_date;
    uint64_t streamed_size = 0;
    std::string streamed_prefix;
    HttpResponse request(const HttpRequest& input, const Cancel& cancel) override {
        {
            std::lock_guard<std::mutex> lock(mutex);
            calls.push_back(input);
            if (calls.back().upload)
                calls.back().upload->read = {};
        }
        const auto response = [](json data) -> HttpResponse {
            return {200, json{{"success", true}, {"data", std::move(data)}}.dump()};
        };
        if (input.url.find("/cos/sts") != std::string::npos) {
            auto sts = response(
                {{"bucket", "demo-123"},
                 {"region", "ap-test"},
                 {"prefix", "uploads/"},
                 {"endpoint", invalid_endpoint ? "http://insecure.test" : "https://cos.ap-test.myqcloud.com"},
                 {"credentials",
                  {{"accessKeyId", "id"}, {"secretAccessKey", "secret"}, {"sessionToken", "token"}}}});
            if (!sts_date.empty())
                sts.headers.emplace_back("dAtE", sts_date);
            return sts;
        }
        if (input.url.find("/cos/image/check") != std::string::npos) {
            CHECK(json::parse(input.body).contains("url"));
            return response({{"safe", safe.load()}, {"url", "https://approved.test/image.png"}});
        }
        uploading = true;
        ++transfers_started;
        if (input.progress)
            input.progress(1, input.body.empty() ? 4 : input.body.size());
        while (block && !cancel())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        require(!cancel(), XMAX_CANCELLED, "Cancelled by test");
        if (input.method == "GET") {
            CHECK(bool(input.receive));
            input.receive("data", 4);
            if (input.progress)
                input.progress(4, 4);
            return {fail ? 503 : 200, ""};
        }
        CHECK(input.method == "PUT");
        if (input.upload) {
            CHECK(input.body.empty());
            streamed_size = input.upload->size;
            streamed_prefix.resize(size_t(std::min<uint64_t>(streamed_size, 5)));
            input.upload->read(streamed_prefix.data(), streamed_prefix.size());
        }
        const std::string base = "https://demo-123.cos.ap-test.myqcloud.com/";
        CHECK(input.url.find(base) == 0 && is_storage_key(input.url.substr(base.size())));
        bool auth = false, token = false, leaked_key = false;
        for (const auto& h : input.headers) {
            if (h.first == "Authorization")
                auth = h.second.find("q-sign-algorithm=sha1&q-ak=id") == 0 &&
                       h.second.find("q-signature=") != std::string::npos;
            if (h.first == "x-cos-security-token")
                token = h.second == "token";
            if (h.first == "X-Api-Key")
                leaked_key = true;
        }
        CHECK(auth && token && !leaked_key);
        return {fail ? 500 : 200, "", {{"ETag", "test-etag"}}};
    }
};
static std::shared_ptr<ApiService> api(const std::shared_ptr<Http>& http) {
    Config config;
    config.key = "secret-xmax-key";
    return std::make_shared<ApiService>(config, http);
}
static void crypto_vectors() {
    CHECK(sha1_hex("abc") == "a9993e364706816aba3e25717850c26c9cd0d89d");
    CHECK(hmac_sha1_hex(std::string(20, '\x0b'), "Hi There") == "b617318655057264e28bc0b6fb378c8ef146be00");
    CHECK(hmac_sha1_hex("Jefe", "what do ya want for nothing?") ==
          "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79");
}
static void upload_signing_time() {
    for (auto environment : {XMAX_ENVIRONMENT_CHINA, XMAX_ENVIRONMENT_GLOBAL}) {
        auto http = std::make_shared<StorageHttp>();
        Config config;
        config.key = "offline-test";
        config.environment = environment;
        XmaxStorageManager storage(std::make_shared<ApiService>(config, http));
        const uint8_t bytes[]{0, 1, 2, 3};
        const auto sign_time = [&](const std::string& date) {
            http->sts_date = date;
            const auto count = http->calls.size();
            storage.upload_data(bytes, sizeof(bytes), "reference.png", "", false);
            CHECK(http->calls.size() == count + 2);
            CHECK(http->calls[count].url == config.base_url() + "/cos/sts");
            const auto& headers = http->calls.back().headers;
            const auto it = std::find_if(headers.begin(), headers.end(), [](const auto& field) {
                return field.first == "Authorization";
            });
            CHECK(it != headers.end());
            std::smatch match;
            const std::regex window("q-sign-time=([0-9]+);([0-9]+)&q-key-time=([0-9]+);([0-9]+)&");
            CHECK(std::regex_search(it->second, match, window));
            CHECK(match[1].str() == match[3].str() && match[2].str() == match[4].str());
            const auto start = std::stoll(match[1].str());
            CHECK(std::stoll(match[2].str()) - start == 960);
            return start + 60;
        };
        CHECK(sign_time("Sat, 26 Dec 2026 05:54:08 GMT") == 1798264448);
        CHECK(sign_time("Thu, 29 Feb 2024 00:00:00 GMT") == 1709164800);
        for (const auto* date : {"", "invalid", "Fri, 31 Feb 2023 12:34:56 GMT"}) {
            const auto before = std::time(nullptr);
            const auto used = sign_time(date);
            CHECK(used >= before && used <= std::time(nullptr));
        }
    }
}

static void upload_and_safety() {
    auto http = std::make_shared<StorageHttp>();
    XmaxStorageManager storage(api(http));
    const uint8_t bytes[]{0, 1, 0, 255};
    std::vector<uint64_t> progress;
    auto file = storage.upload_data(bytes, sizeof(bytes), "reference.png", "", true,
        [&](uint64_t completed, uint64_t total) {
            CHECK(total == sizeof(bytes) && storage.progress().transferred == completed);
            progress.push_back(completed);
        });
    auto unicode = storage.upload_data(bytes, sizeof(bytes), u8"\u53c2\u8003 #?%& 2.png", "", false);
    CHECK(is_storage_key(unicode.object_key) && unicode.object_key != file.object_key);
    CHECK(unicode.url == "https://demo-123.cos.ap-test.myqcloud.com/" + unicode.object_key);
    CHECK(!progress.empty() && progress.front() == 1 && progress.back() == sizeof(bytes));
    CHECK(file.url == "https://approved.test/image.png" && file.etag == "test-etag");
    CHECK(is_storage_key(file.object_key));
    CHECK(storage.progress().state == XMAX_TRANSFER_SUCCEEDED && storage.progress().transferred == 4);
    CHECK(http->calls[1].body.size() == 4 && http->calls[1].body[2] == 0);
    http->safe = false;
    expect_error(XMAX_UNSAFE_IMAGE, [&] { storage.upload_data(bytes, 4, "a.png", "", true); });
    CHECK(storage.progress().state == XMAX_TRANSFER_FAILED);
    const auto count = http->calls.size();
    expect_error(XMAX_INVALID_ARGUMENT, [&] { storage.upload_data(bytes, 4, "a.txt", "", false); });
    expect_error(XMAX_INVALID_ARGUMENT, [&] { storage.upload_data(bytes, 4, "a.mp4", "video/mp4", true); });
    CHECK(http->calls.size() == count);
    http->invalid_endpoint = true;
    expect_error(XMAX_INVALID_ARGUMENT, [&] { storage.upload_data(bytes, 4, "a.png", "", false); });
    CHECK(http->calls.size() == count + 1); // Only STS; no credentials sent to the invalid endpoint.
}
struct Folder {
    std::filesystem::path path =
        std::filesystem::temp_directory_path() / std::filesystem::u8path("xmax-tests-" + random_id());
    Folder() { std::filesystem::create_directory(path); }
    ~Folder() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};
static void check_jpeg(const HttpRequest& request, unsigned width, unsigned height) {
    CHECK(std::find(request.headers.begin(), request.headers.end(),
                    std::make_pair(std::string("Content-Type"), std::string("image/jpeg"))) != request.headers.end());
    const auto& body = request.body;
    CHECK(body.size() > 4 && body.compare(0, 2, "\xff\xd8") == 0);
    const auto sof = body.find("\xff\xc0");
    CHECK(sof != std::string::npos && sof + 9 < body.size());
    const auto word = [&](size_t offset) {
        return uint8_t(body[sof + offset]) * 256u + uint8_t(body[sof + offset + 1]);
    };
    CHECK(word(5) == height && word(7) == width);
}

static void video_upload_headers() {
    using namespace std::string_literals;
    auto http = std::make_shared<StorageHttp>();
    Config config;
    config.key = "offline-test";
    xmax::client client("");
    client.get()->client = XmaxClient(config, http);
    auto storage = client.create_storage();
    const auto check_type = [&](const std::string& type) {
        const auto& headers = http->calls.back().headers;
        CHECK(std::find(headers.begin(), headers.end(), std::make_pair(std::string("Content-Type"), type)) != headers.end());
    };
    const auto upload = [&](const std::string& bytes) {
        storage.upload_video(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    };
    const auto iso = [](const std::string& brand) { return "\0\0\0\x10" "ftyp"s + brand + std::string(4, '\0'); };
    for (const auto& pair : std::vector<std::pair<std::string, std::string>>{
        {"isom", "video/mp4"}, {"qt  ", "video/quicktime"}, {"M4V ", "video/x-m4v"},
        {"3gp4", "video/3gpp"}, {"3g2a", "video/3gpp2"}}) {
        upload(iso(pair.first));
        check_type(pair.second);
        CHECK(http->calls.back().body == iso(pair.first));
    }
    upload("\x1a\x45\xdf\xa3\x87\x42\x82\x84" "webm"s);
    check_type("video/webm");
    upload("\x1a\x45\xdf\xa3\x8b\x42\x82\x88" "matroska"s);
    check_type("video/x-matroska");
    std::string ts(3 * 188, '\0');
    for (size_t i = 0; i < ts.size(); i += 188) { ts[i] = 'G'; ts[i + 3] = 0x10; }
    upload(ts);
    check_type("video/mp2t");
    Folder folder;
    const auto path = folder.path / "misleading.mp4";
    std::ofstream(path, std::ios::binary) << "RIFF1234AVI ";
    storage.upload_video(path.u8string());
    check_type("video/x-msvideo");
    CHECK(http->streamed_prefix == "RIFF1");
    const auto calls = http->calls.size();
    for (const auto& bytes : {iso("avif"), iso("M4A "), "bogus"s, "\x1a\x45\xdf\xa3\x80"s}) {
        try { upload(bytes); CHECK(false); }
        catch (const xmax::error& e) { CHECK(e.code() == XMAX_MEDIA_ERROR); }
    }
    CHECK(http->calls.size() == calls);
}

static void image_upload_options() {
    auto http = std::make_shared<StorageHttp>();
    Config config;
    config.key = "offline-test";
    xmax::client client("");
    client.get()->client = XmaxClient(config, http);
    auto storage = client.create_storage();
    // A 24-bit 2048x1152 BMP with a DWORD-aligned row stride.
    std::vector<uint8_t> bmp(54 + 2048 * 1152 * 3);
    bmp[0] = 'B'; bmp[1] = 'M';
    bmp[2] = 54; bmp[4] = 108;
    bmp[10] = 54; bmp[14] = 40; bmp[19] = 8;
    bmp[22] = 128; bmp[23] = 4; bmp[26] = 1; bmp[28] = 24;
    storage.upload_image(bmp.data(), bmp.size());
    CHECK(http->calls.size() == 2);
    check_jpeg(http->calls.back(), 1920, 1080);
    auto jpeg = http->calls.back().body;
    // EXIF orientation 6 means display the JPEG rotated 90 degrees clockwise.
    const uint8_t exif[]{0xff,0xe1,0,34,'E','x','i','f',0,0,'I','I',42,0,8,0,0,0,
                         1,0,0x12,1,3,0,1,0,0,0,6,0,0,0,0,0,0,0};
    jpeg.insert(2, reinterpret_cast<const char*>(exif), sizeof(exif));
    Folder folder;
    const auto path = folder.path / "photo #1.png";
    std::ofstream(path, std::ios::binary).write(jpeg.data(), jpeg.size());
    storage.upload_image(path.u8string(), true);
    CHECK(http->calls.size() == 5 && http->calls.back().url.find("/cos/image/check") != std::string::npos);
    check_jpeg(http->calls[3], 1080, 1920);
    storage.upload_image(reinterpret_cast<const uint8_t*>(jpeg.data()), jpeg.size(), false, false);
    CHECK(http->calls.size() == 7 && http->calls.back().body == jpeg);
    check_jpeg(http->calls.back(), 1920, 1080);
    storage.upload_image(path.u8string(), true, false);
    CHECK(http->calls.size() == 10 && http->streamed_size == jpeg.size());
    CHECK(http->streamed_prefix == jpeg.substr(0, 5));
    const auto& headers = http->calls[8].headers;
    CHECK(std::find(headers.begin(), headers.end(),
                    std::make_pair(std::string("Content-Type"), std::string("image/jpeg"))) != headers.end());
    // A fully transparent black PNG should produce the same JPEG as opaque white.
    const uint8_t transparent[]{
        137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82, 0, 0,
        0, 1, 0, 0, 0, 1, 8, 6, 0, 0, 0, 31, 21, 196, 137, 0, 0, 0,
        11, 73, 68, 65, 84, 120, 156, 99, 96, 0, 2, 0, 0, 5, 0, 1, 122, 94,
        171, 63, 0, 0, 0, 0, 73, 69, 78, 68, 174, 66, 96, 130};
    const uint8_t white[]{
        137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82, 0, 0,
        0, 1, 0, 0, 0, 1, 8, 6, 0, 0, 0, 31, 21, 196, 137, 0, 0, 0,
        11, 73, 68, 65, 84, 120, 156, 99, 248, 15, 4, 0, 9, 251, 3, 253, 251, 94,
        107, 43, 0, 0, 0, 0, 73, 69, 78, 68, 174, 66, 96, 130};
    storage.upload_image(transparent, sizeof(transparent));
    check_jpeg(http->calls.back(), 1, 1);
    const auto flattened = http->calls.back().body;
    storage.upload_image(white, sizeof(white));
    CHECK(http->calls.back().body == flattened);
    const auto extensionless = folder.path / "reference";
    std::ofstream(extensionless, std::ios::binary).write(reinterpret_cast<const char*>(white), sizeof(white));
    storage.upload_image(extensionless.u8string());
    check_jpeg(http->calls.back(), 1, 1);
    storage.upload_image(extensionless.u8string(), false, false);
    CHECK(http->streamed_size == sizeof(white));
    storage.upload_image(white, sizeof(white), false, false);
    CHECK(http->calls.back().body == std::string(reinterpret_cast<const char*>(white), sizeof(white)));
    for (size_t i : {http->calls.size() - 3, http->calls.size() - 1}) {
        const auto& fields = http->calls[i].headers;
        CHECK(std::find(fields.begin(), fields.end(),
                        std::make_pair(std::string("Content-Type"), std::string("image/png"))) != fields.end());
    }
    const auto count = http->calls.size();
    const uint8_t invalid[]{0, 1, 2};
    try {
        storage.upload_image(invalid, sizeof(invalid), false, false);
        CHECK(false);
    } catch (const xmax::error& error) {
        CHECK(error.code() == XMAX_MEDIA_ERROR);
    }
    CHECK(http->calls.size() == count);
}

static void upload_file_and_atomic_download() {
    Folder folder;
    const auto source = folder.path / "input.png";
    {
        std::ofstream f(source, std::ios::binary);
        f << "image";
    }
    auto http = std::make_shared<StorageHttp>();
    XmaxStorageManager storage(api(http));
    CHECK(!storage.upload_file(source.u8string(), "", "", false).url.empty());
    CHECK(http->streamed_size == 5 && http->streamed_prefix == "image");
    constexpr uint64_t large_size = 256 * 1024 * 1024 + 1;
    const auto large_source = folder.path / "large.mp4";
    {
        std::ofstream video(large_source, std::ios::binary);
        video << "video";
        video.seekp(large_size - 1);
        video.put('\0');
        CHECK(bool(video));
    }
    CHECK(!storage.upload_file(large_source.u8string(), "", " Video/MP4 ", false).url.empty());
    CHECK(http->streamed_size == large_size && http->streamed_prefix == "video");
    CHECK(storage.progress().transferred == large_size);
    const auto destination = folder.path / "result.png";
    CHECK(storage.download("https://files.test/result.png", destination.u8string()) == 4);
    std::ifstream stream(destination, std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(stream), {}};
    CHECK(text == "data");
    stream.close();
    expect_error(XMAX_IO_ERROR, [&] { storage.download("https://files.test/a", destination.u8string()); });
    {
        std::ofstream original(destination, std::ios::binary | std::ios::trunc);
        original << "old";
    }
    http->fail = true;
    expect_error(XMAX_DOWNLOAD_ERROR, [&] {
        storage.download("https://files.test/a", destination.u8string(), {}, {}, true);
    });
    {
        std::ifstream original(destination, std::ios::binary);
        CHECK((std::string{std::istreambuf_iterator<char>(original), {}} == "old"));
    }
    http->fail = false;
    CHECK(storage.download("http://files.test/a", destination.u8string(), {}, {}, true) == 4);
    {
        std::ifstream replacement(destination, std::ios::binary);
        CHECK((std::string{std::istreambuf_iterator<char>(replacement), {}} == "data"));
    }
    http->fail = true;
    const auto failed = folder.path / "failed.png";
    try {
        storage.download("https://files.test/a", failed.u8string());
        CHECK(false);
    } catch (const Error& error) {
        CHECK(error.code == XMAX_DOWNLOAD_ERROR && error.http_status == 503);
    }
    CHECK(!std::filesystem::exists(failed));
    for (const auto& entry : std::filesystem::directory_iterator(folder.path))
        CHECK(entry.path().filename().u8string().find(".part-") == std::string::npos);
}
static void quality_history() {
    Folder folder;
    auto store = make_preference_store(folder.path);
    QualityHistory current("x2.1", store), isolated("test-model", store);
    CHECK(current.read(false, 1000) == 2);
    current.write(4, false, 1000);
    current.write(3, true, 1001);
    CHECK(current.read(false, 1002) == 4 && current.read(true, 1002) == 3);
    CHECK(isolated.read(false, 1002) == 2);
    QualityHistory restarted("x2.1", make_preference_store(folder.path));
    CHECK(restarted.read(false, 1002) == 4);
    CHECK(restarted.read(false, 999) == 2 && restarted.read(false, 4600) == 2);
    store->write("quality-agora-x2.1-uplink", "{corrupt");
    CHECK(restarted.read(false, 1002) == 2);
    store->write("quality-agora-x2.1-uplink", R"({"level":99,"time":1000})");
    CHECK(restarted.read(false, 1002) == 2);
    store->write("../escape", "invalid");
    CHECK(!store->read("../escape"));
    for (const auto& entry : std::filesystem::directory_iterator(folder.path))
        CHECK(entry.path().filename().u8string().find(".pending-") != 0);
}
static void cancel_transfer() {
    auto http = std::make_shared<StorageHttp>();
    http->block = true;
    XmaxStorageManager storage(api(http));
    const uint8_t data[]{1, 2, 3, 4};
    auto operation = std::async(std::launch::async, [&] {
        expect_error(XMAX_CANCELLED, [&] { storage.upload_data(data, 4, "a.png", "", false); });
    });
    const auto deadline = Clock::now() + std::chrono::seconds(2);
    while (!http->uploading && Clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(http->uploading);
    expect_error(XMAX_INVALID_STATE, [&] { storage.upload_data(data, 4, "b.png", "", false); });
    storage.cancel();
    operation.get();
    CHECK(storage.progress().state == XMAX_TRANSFER_CANCELLED);
    http->block = false;
    CHECK(!storage.upload_data(data, 4, "again.png", "", false).url.empty());
    CHECK(storage.progress().state == XMAX_TRANSFER_SUCCEEDED);
}

static void parallel_transfers_cancel_independently() {
    auto http = std::make_shared<StorageHttp>();
    http->block = true;
    XmaxStorageManager storage(api(http));
    const uint8_t data[]{1, 2, 3, 4};
    std::atomic<bool> cancel_first{false};
    auto first = std::async(std::launch::async, [&] {
        expect_error(XMAX_CANCELLED, [&] {
            storage.upload_data(data, 4, "first.png", "", false, {}, [&] { return cancel_first.load(); }, true);
        });
    });
    const auto deadline = Clock::now() + std::chrono::seconds(3);
    while (http->transfers_started < 1 && Clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    auto second = std::async(std::launch::async, [&] {
        return storage.upload_data(data, 4, "second.png", "", false, {}, {}, true);
    });
    while (http->transfers_started < 2 && Clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    cancel_first = true;
    http->block = false;
    first.get();
    CHECK(http->transfers_started == 2 && !second.get().url.empty());
    CHECK(storage.progress().state == XMAX_TRANSFER_SUCCEEDED);
}
int main() {
    int failures = 0;
    for (auto test : std::vector<std::pair<const char*, void (*)()>>{
             {"SHA1 and HMAC standard vectors", crypto_vectors},
             {"COS signing uses per-request STS time", upload_signing_time},
             {"upload and image safety", upload_and_safety},
             {"video container detection", video_upload_headers},
             {"image upload options", image_upload_options},
             {"file upload and atomic download", upload_file_and_atomic_download},
             {"cancellation and busy admission", cancel_transfer},
             {"parallel transfers cancel independently", parallel_transfers_cancel_independently},
             {"persistent quality history and expiry", quality_history}}) {
        try {
            test.second();
            std::cout << "PASS " << test.first << '\n';
        } catch (const std::exception& e) {
            ++failures;
            std::cerr << "FAIL " << test.first << ": " << e.what() << '\n';
        }
    }
    return failures ? 1 : 0;
}
