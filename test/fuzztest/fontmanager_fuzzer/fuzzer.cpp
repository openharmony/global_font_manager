/*
 * Copyright (c) 2026 Huawei Device Co., Ltd.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#include "fuzzer.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <unistd.h>
#include <vector>

#include "font_config.h"
#include "font_define.h"
#include "font_event_publish.h"
#include "font_manager.h"
#include "font_manager_utils.h"
#include "fuzz_data.h"
#include "hisysevent_adapter.h"
#include "storage_manager_adapter.h"

namespace OHOS {
namespace Global {
namespace FontManager {
namespace {
constexpr size_t MIN_INPUT_SIZE = 2;
constexpr size_t MAX_PAYLOAD_LEN = 4096;
constexpr size_t MAX_TOKEN_LEN = 32;
constexpr size_t MAX_SAMPLE_FONTS = 2;
constexpr size_t MAX_SAMPLE_FONT_SIZE = 512 * 1024;
constexpr int32_t INVALID_FD = -1;
constexpr int32_t INVALID_USER_ID = -1;
constexpr int32_t SAFE_FUZZ_USER_ID = 99998;
constexpr int32_t MISSING_USER_ID = 99997;
constexpr int32_t TEST_TOKEN_APP = 70001;
constexpr int32_t TEST_TOKEN_SESSION = 70002;
constexpr int32_t WRONG_TOKEN_ID = 79999;
constexpr uint8_t MODE_COUNT = 4;
constexpr uint8_t MODE_USER_FLOW = 0;
constexpr uint8_t MODE_SCOPE_FLOW = 1;
constexpr uint8_t MODE_CLEANUP_AND_EDGE = 2;
constexpr uint8_t STALE_DUP_BIT = 0x01;
constexpr uint8_t INVALID_SCOPE_VAL = 99;

class FuzzScopedFd {
public:
    explicit FuzzScopedFd(int32_t fd) : fd_(fd) {}
    ~FuzzScopedFd()
    {
        if (fd_ >= 0) {
            (void)close(fd_);
        }
    }
    FuzzScopedFd(const FuzzScopedFd &) = delete;
    FuzzScopedFd &operator=(const FuzzScopedFd &) = delete;

    int32_t Get() const
    {
        return fd_;
    }
private:
    int32_t fd_ = INVALID_FD;
};

struct SampleFont {
    std::string path;
    std::string fullName;
};

void WriteTextFile(const std::string &path, const std::string &content)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (out.is_open()) {
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
    }
}

std::vector<SampleFont> DiscoverSampleFonts()
{
    std::vector<SampleFont> fonts;
    std::error_code ec;
    const std::vector<std::string> searchDirs = { "/system/fonts", "/data/test" };
    for (const auto &dir : searchDirs) {
        if (!std::filesystem::exists(dir, ec)) {
            continue;
        }
        for (const auto &entry : std::filesystem::directory_iterator(dir, ec)) {
            if (!entry.is_regular_file(ec)) {
                continue;
            }
            auto fileSize = entry.file_size(ec);
            if (ec || fileSize == 0 || fileSize > MAX_SAMPLE_FONT_SIZE) {
                continue;
            }
            std::string path = entry.path().string();
            auto names = FontManagerUtils::GetFullNamesByPath(path);
            if (names.empty()) {
                continue;
            }
            fonts.push_back({ path, names[0] });
            if (fonts.size() >= MAX_SAMPLE_FONTS) {
                return fonts;
            }
        }
    }
    return fonts;
}

std::string BuildMaxCountConfigJson()
{
    std::string json = R"({"fontlist":[)";
    for (int32_t i = 0; i < DEFAULT_MAX_INSTALL_NUM; ++i) {
        if (i > 0) {
            json += ",";
        }
        json += R"({"fontfullpath":"/data/service/el1/public/for-all-app/fonts/f)" +
            std::to_string(i) + R"(.ttf","fullname":["MaxFont)" + std::to_string(i) + R"("]})";
    }
    json += R"(],"version":"7.0"})";
    return json;
}

struct FontMgrEnvGuard {
    std::string userRoot;
    std::string installPath;
    std::string configPath;
    std::string maxCountJson;
    std::vector<SampleFont> samples;

    FontMgrEnvGuard()
    {
        userRoot = INSTALL_PATH_PREFIX + std::to_string(SAFE_FUZZ_USER_ID);
        installPath = userRoot + INSTALL_PATH_SUFFIX;
        configPath = installPath + FONT_CONFIG_FILE;
        std::error_code ec;
        std::filesystem::create_directories(installPath, ec);
        samples = DiscoverSampleFonts();
        maxCountJson = BuildMaxCountConfigJson();
    }

    void ResetClean() const
    {
        std::error_code ec;
        if (std::filesystem::is_directory(installPath, ec)) {
            FontManagerUtils::DeleteDir(installPath, false);
        } else {
            std::filesystem::create_directories(installPath, ec);
        }
        (void)FontManagerUtils::CheckAndInitInstallPath(installPath);
    }

    ~FontMgrEnvGuard()
    {
        std::error_code ec;
        std::filesystem::remove_all(userRoot, ec);
    }
};

const FontMgrEnvGuard &GetEnv()
{
    static FontMgrEnvGuard env;
    return env;
}

std::string SanitizeToken(const std::string &raw)
{
    std::string out;
    out.reserve(std::min(raw.size(), MAX_TOKEN_LEN));
    for (size_t i = 0; i < raw.size() && out.size() < MAX_TOKEN_LEN; ++i) {
        char ch = raw[i];
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '_' || ch == '-') {
            out.push_back(ch);
        }
    }
    return out.empty() ? "fuzz" : out;
}

int32_t CreateTempPayloadFd(const uint8_t *payload, size_t payloadSize)
{
    char tmpl[] = "/data/local/tmp/font_mgr_fuzz_XXXXXX";
    int32_t fd = mkstemp(tmpl);
    if (fd < 0) {
        return INVALID_FD;
    }
    (void)unlink(tmpl);
    if (payload != nullptr && payloadSize > 0) {
        size_t len = std::min(payloadSize, MAX_PAYLOAD_LEN);
        (void)write(fd, payload, len);
        (void)lseek(fd, 0, SEEK_SET);
    }
    return fd;
}

void ExerciseUserFontFlow(const FontMgrEnvGuard &env, const uint8_t *payload, size_t payloadSize, uint8_t flags)
{
    auto mgr = FontManager::GetInstance();
    if (mgr == nullptr) {
        return;
    }
    env.ResetClean();

    FuzzScopedFd payloadFd(CreateTempPayloadFd(payload, payloadSize));
    (void)mgr->InstallFont(INVALID_FD, SAFE_FUZZ_USER_ID);
    (void)mgr->InstallFont(payloadFd.Get(), MISSING_USER_ID);
    (void)mgr->InstallFont(payloadFd.Get(), SAFE_FUZZ_USER_ID);

    if (!env.samples.empty()) {
        const auto &sample = env.samples[0];
        FuzzScopedFd fontFd(open(sample.path.c_str(), O_RDONLY | O_CLOEXEC));
        (void)mgr->InstallFont(fontFd.Get(), SAFE_FUZZ_USER_ID);
        // Duplicate install hits ERR_INSTALLED_ALRADY.
        (void)mgr->InstallFont(fontFd.Get(), SAFE_FUZZ_USER_ID);
        if ((flags & STALE_DUP_BIT) != 0) {
            FontConfig cfg(env.configPath);
            std::string recPath = cfg.GetFontFileByName(sample.fullName);
            if (!recPath.empty()) {
                (void)FontManagerUtils::RemoveFile(env.installPath + FontManagerUtils::GetFileName(recPath));
                // Stale config record (missing on disk) hits cleanup-and-reinstall branch.
                (void)mgr->InstallFont(fontFd.Get(), SAFE_FUZZ_USER_ID);
            }
        }
        (void)mgr->UninstallFont(sample.fullName, SAFE_FUZZ_USER_ID);
    }

    (void)mgr->UninstallFont("", SAFE_FUZZ_USER_ID);
    (void)mgr->UninstallFont("MissingFont", INVALID_USER_ID);
    (void)mgr->UninstallFont("MissingFont", SAFE_FUZZ_USER_ID);
}

void ExerciseScopeQueryAndUninstall(const std::shared_ptr<FontManager> &mgr,
    const std::string &installedUrl, const std::string &bundleName, const std::string &fullName)
{
    (void)mgr->GetFontScope("file://missing", bundleName, TEST_TOKEN_APP, SAFE_FUZZ_USER_ID);
    (void)mgr->GetFontScope(installedUrl, "com.wrong", TEST_TOKEN_APP, SAFE_FUZZ_USER_ID);
    (void)mgr->GetFontScope(installedUrl, bundleName, WRONG_TOKEN_ID, SAFE_FUZZ_USER_ID);
    (void)mgr->GetFontScope(installedUrl, bundleName, TEST_TOKEN_APP, SAFE_FUZZ_USER_ID);
    // User-level UninstallFont must reject scope font.
    (void)mgr->UninstallFont(fullName, SAFE_FUZZ_USER_ID);
    (void)mgr->UninstallScopeFont("", bundleName, TEST_TOKEN_APP, SAFE_FUZZ_USER_ID);
    (void)mgr->UninstallScopeFont("file://missing", bundleName, TEST_TOKEN_APP, SAFE_FUZZ_USER_ID);
    (void)mgr->UninstallScopeFont(installedUrl, "com.wrong", TEST_TOKEN_APP, SAFE_FUZZ_USER_ID);
    (void)mgr->UninstallScopeFont(installedUrl, bundleName, WRONG_TOKEN_ID, SAFE_FUZZ_USER_ID);
    (void)mgr->UninstallScopeFont(installedUrl, bundleName, TEST_TOKEN_APP, SAFE_FUZZ_USER_ID);
}

void ExerciseScopeInstallAndQuery(const FontMgrEnvGuard &env, const std::string &token,
    const uint8_t *payload, size_t payloadSize)
{
    auto mgr = FontManager::GetInstance();
    if (mgr == nullptr) {
        return;
    }
    env.ResetClean();
    // Write legacy v1 config so InstallScopeFont exercises v1 -> 7.0 upgrade.
    WriteTextFile(env.configPath, R"({"fontlist":[],"version":1})");

    ScopeFontInstallInfo badInfo;
    badInfo.scope = INVALID_SCOPE_VAL;
    badInfo.userId = SAFE_FUZZ_USER_ID;
    (void)mgr->InstallScopeFont(badInfo);

    FuzzScopedFd payloadFd(CreateTempPayloadFd(payload, payloadSize));
    ScopeFontInstallInfo info;
    info.fd = payloadFd.Get();
    info.scope = FONT_SCOPE_APP;
    info.srcPath = "file://fuzz/" + token + ".ttf";
    info.bundleName = "com.fuzz." + token;
    info.appIdentifier = FontManagerUtils::MakeAppIdentifier(FONT_SCOPE_APP, TEST_TOKEN_APP);
    info.userId = SAFE_FUZZ_USER_ID;
    (void)mgr->InstallScopeFont(info);

    if (env.samples.empty()) {
        return;
    }
    FuzzScopedFd fontFd(open(env.samples[0].path.c_str(), O_RDONLY | O_CLOEXEC));
    info.fd = fontFd.Get();
    (void)mgr->InstallScopeFont(info);
    // Duplicate srcPath hits ValidateScopeFontForInstall ERR_INSTALLED_ALRADY.
    (void)mgr->InstallScopeFont(info);
    // Different srcPath with same font fullName hits CheckScopeFontNameConflicts.
    info.srcPath = "file://fuzz/other_" + token + ".ttf";
    (void)mgr->InstallScopeFont(info);

    std::string installedUrl = "file://fuzz/" + token + ".ttf";
    ExerciseScopeQueryAndUninstall(mgr, installedUrl, info.bundleName, env.samples[0].fullName);

    // Also install a session-scope font to exercise FONT_SCOPE_SESSION success path.
    info.scope = FONT_SCOPE_SESSION;
    info.srcPath = "file://session/" + token + ".ttf";
    info.appIdentifier = FontManagerUtils::MakeAppIdentifier(FONT_SCOPE_SESSION, TEST_TOKEN_SESSION);
    (void)mgr->InstallScopeFont(info);
    (void)mgr->GetFontScope(info.srcPath, info.bundleName, TEST_TOKEN_SESSION, SAFE_FUZZ_USER_ID);
    (void)mgr->UninstallScopeFont(info.srcPath, info.bundleName, TEST_TOKEN_SESSION, SAFE_FUZZ_USER_ID);
}

void SeedSyntheticRecordsForCleanup(const FontMgrEnvGuard &env, const std::string &token)
{
    FontConfig cfg(env.configPath);
    std::string appId = FontManagerUtils::MakeAppIdentifier(FONT_SCOPE_APP, TEST_TOKEN_APP);
    std::string sessId = FontManagerUtils::MakeAppIdentifier(FONT_SCOPE_SESSION, TEST_TOKEN_SESSION);
    std::error_code ec;
    std::filesystem::create_directories(env.installPath + appId, ec);
    std::filesystem::create_directories(env.installPath + sessId, ec);
    WriteTextFile(env.installPath + "plain.ttf", "dummy");
    WriteTextFile(env.installPath + appId + "/a.ttf", "dummy");
    WriteTextFile(env.installPath + sessId + "/s.ttf", "dummy");

    // Non-sandbox path & traversal path exercise SandBoxPathToRealPath and ValidateAndResolveRealPath.
    (void)cfg.InsertFontRecord("plain.ttf", { "Plain_" + token });
    (void)cfg.InsertFontRecord(INSTALL_PATH_APP + "../escape.ttf", { "Escape_" + token });
    (void)cfg.InsertFontRecord(INSTALL_PATH_APP + "..", { "DotDot_" + token });

    FontRecordInfo appRec;
    appRec.fontPath = INSTALL_PATH_APP + appId + "/a.ttf";
    appRec.fullNames = { "AppSyn_" + token };
    appRec.scope = FONT_SCOPE_APP;
    appRec.srcPath = "file://syn_app/" + token;
    appRec.appIdentifier = appId;
    appRec.bundleName = "com.fuzz." + token;
    (void)cfg.InsertScopeFontRecord(appRec);

    FontRecordInfo sessRec;
    sessRec.fontPath = INSTALL_PATH_APP + sessId + "/s.ttf";
    sessRec.fullNames = { "SessSyn_" + token };
    sessRec.scope = FONT_SCOPE_SESSION;
    sessRec.srcPath = "file://syn_sess/" + token;
    sessRec.appIdentifier = sessId;
    sessRec.bundleName = "com.fuzz." + token;
    (void)cfg.InsertScopeFontRecord(sessRec);
}

void ExerciseCleanupAndEdgePaths(const FontMgrEnvGuard &env, const std::string &token)
{
    auto mgr = FontManager::GetInstance();
    if (mgr == nullptr) {
        return;
    }
    env.ResetClean();
    SeedSyntheticRecordsForCleanup(env, token);

    (void)mgr->UninstallFont("Escape_" + token, SAFE_FUZZ_USER_ID);
    (void)mgr->UninstallFont("DotDot_" + token, SAFE_FUZZ_USER_ID);
    (void)mgr->UninstallFont("Plain_" + token, SAFE_FUZZ_USER_ID);
    (void)mgr->UninstallFontByFullName("AppSyn_" + token, SAFE_FUZZ_USER_ID);

    SeedSyntheticRecordsForCleanup(env, token);
    std::string appId = FontManagerUtils::MakeAppIdentifier(FONT_SCOPE_APP, TEST_TOKEN_APP);
    (void)mgr->CleanupAppScopeFonts(appId, SAFE_FUZZ_USER_ID);

    SeedSyntheticRecordsForCleanup(env, token);
    (void)mgr->CleanupAppScopeFontsByUser(SAFE_FUZZ_USER_ID);
    (void)mgr->CleanupScopeFontsByUser(SAFE_FUZZ_USER_ID);
}

void ExerciseMaxCountAndAdapters(const FontMgrEnvGuard &env, const std::string &token)
{
    auto mgr = FontManager::GetInstance();
    if (mgr == nullptr) {
        return;
    }
    env.ResetClean();
    WriteTextFile(env.configPath, env.maxCountJson);

    if (!env.samples.empty()) {
        FuzzScopedFd fontFd(open(env.samples[0].path.c_str(), O_RDONLY | O_CLOEXEC));
        (void)mgr->InstallFont(fontFd.Get(), SAFE_FUZZ_USER_ID);

        ScopeFontInstallInfo info;
        info.fd = fontFd.Get();
        info.scope = FONT_SCOPE_SESSION;
        info.srcPath = "file://max/" + token;
        info.bundleName = "com.fuzz." + token;
        info.appIdentifier = FontManagerUtils::MakeAppIdentifier(FONT_SCOPE_SESSION, TEST_TOKEN_SESSION);
        info.userId = SAFE_FUZZ_USER_ID;
        (void)mgr->InstallScopeFont(info);
    }

    (void)FontEventPublish::PublishFontUpdate(FontEventType::INSTALL, token, SAFE_FUZZ_USER_ID);
    (void)FontEventPublish::PublishFontUpdate(FontEventType::UNINSTALL, token, SAFE_FUZZ_USER_ID);
    auto storageAdapter = StorageManagerAdapter::GetInstance();
    if (storageAdapter != nullptr) {
        (void)storageAdapter->ReportFontBundleStats(SAFE_FUZZ_USER_ID, env.installPath);
    }
    auto hisysAdapter = HisyseventAdapter::GetInstance();
    if (hisysAdapter != nullptr) {
        (void)hisysAdapter->CollectUserDataSize(env.installPath);
    }
}
} // namespace

void FontManagerFuzz(const uint8_t *input, size_t size)
{
    if (input == nullptr || size < MIN_INPUT_SIZE) {
        return;
    }
    const auto &env = GetEnv();
    uint8_t mode = input[0];
    uint8_t flags = input[1];
    const uint8_t *remain = (size > MIN_INPUT_SIZE) ? (input + MIN_INPUT_SIZE) : nullptr;
    size_t remainSize = (size > MIN_INPUT_SIZE) ? (size - MIN_INPUT_SIZE) : 0;
    std::string raw = (remain != nullptr && remainSize > 0) ? NewString(remain, remainSize) : "";
    std::string token = SanitizeToken(raw);

    switch (mode % MODE_COUNT) {
        case MODE_USER_FLOW:
            ExerciseUserFontFlow(env, remain, remainSize, flags);
            break;
        case MODE_SCOPE_FLOW:
            ExerciseScopeInstallAndQuery(env, token, remain, remainSize);
            break;
        case MODE_CLEANUP_AND_EDGE:
            ExerciseCleanupAndEdgePaths(env, token);
            break;
        default:
            ExerciseMaxCountAndAdapters(env, token);
            break;
    }
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *input, size_t size)
{
    FontManagerFuzz(input, size);
    return 0;
}
} // namespace FontManager
} // namespace Global
} // namespace OHOS
