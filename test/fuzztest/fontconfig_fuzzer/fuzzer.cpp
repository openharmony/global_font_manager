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
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>
#include <vector>

#include "font_config.h"
#include "font_define.h"
#include "font_manager_utils.h"
#include "fuzz_data.h"

namespace OHOS {
namespace Global {
namespace FontManager {
namespace {
constexpr size_t MIN_INPUT_SIZE = 2;
constexpr uint8_t SEED_MODE_COUNT = 6;
constexpr uint8_t SEED_MODE_V7 = 0;
constexpr uint8_t SEED_MODE_V1 = 1;
constexpr uint8_t SEED_MODE_NO_VERSION = 2;
constexpr uint8_t SEED_MODE_BAD_LIST = 3;
constexpr uint8_t SEED_MODE_RAW_FUZZ = 4;
constexpr uint8_t EMPTY_OPT_FIELDS_BIT = 0x01;
constexpr uint8_t LOW_LIMIT_BIT = 0x02;
constexpr size_t MAX_TOKEN_LEN = 48;
constexpr size_t MAX_SAMPLE_FONT_SIZE = 512 * 1024;
constexpr int32_t MAX_LIMIT_LOW = 1;
constexpr int32_t MAX_LIMIT_HIGH = 10;
constexpr char PRINTABLE_MIN = ' ';
constexpr char PRINTABLE_MAX = '~';

void WriteTextFile(const std::string &path, const std::string &content)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (out.is_open()) {
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
    }
}

std::string FindSmallSystemFont()
{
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
            std::string path = entry.path().string();
            auto fileSize = entry.file_size(ec);
            if (ec || fileSize == 0 || fileSize > MAX_SAMPLE_FONT_SIZE) {
                continue;
            }
            if (!FontManagerUtils::GetFullNamesByPath(path).empty()) {
                return path;
            }
        }
    }
    return "";
}

struct ConfigEnvGuard {
    std::string workDir;
    std::string configPath;

    ConfigEnvGuard()
    {
        workDir = "/data/local/tmp/font_config_fuzz_" + std::to_string(getpid()) + "/";
        configPath = workDir + FONT_CONFIG_FILE;
        std::error_code ec;
        std::filesystem::create_directories(workDir, ec);
        std::string sysFont = FindSmallSystemFont();
        if (!sysFont.empty()) {
            std::filesystem::copy_file(sysFont, workDir + "sample.ttf",
                std::filesystem::copy_options::overwrite_existing, ec);
        }
    }

    ~ConfigEnvGuard()
    {
        std::error_code ec;
        std::filesystem::remove_all(workDir, ec);
    }
};

const ConfigEnvGuard &GetEnv()
{
    static ConfigEnvGuard env;
    return env;
}

std::string SanitizeToken(const std::string &raw, const std::string &fallback)
{
    std::string out;
    out.reserve(std::min(raw.size(), MAX_TOKEN_LEN));
    for (size_t i = 0; i < raw.size() && out.size() < MAX_TOKEN_LEN; ++i) {
        char ch = raw[i];
        if (ch >= PRINTABLE_MIN && ch <= PRINTABLE_MAX && ch != '"' && ch != '\\' && ch != '/') {
            out.push_back(ch);
        }
    }
    return out.empty() ? fallback : out;
}

void SeedConfigFile(const std::string &configPath, uint8_t mode, const std::string &rawPayload)
{
    const std::string samplePath = INSTALL_PATH_APP + "sample.ttf";
    switch (mode % SEED_MODE_COUNT) {
        case SEED_MODE_V7:
            WriteTextFile(configPath, "{\"fontlist\":[],\"version\":\"7.0\"}");
            break;
        case SEED_MODE_V1:
            WriteTextFile(configPath,
                "{\"fontlist\":[{\"fontfullpath\":\"" + samplePath +
                "\",\"fullname\":[\"LegacyFont\"]},{\"fullname\":[\"NoPathFont\"]},"
                "{\"fontfullpath\":123}],\"version\":1}");
            break;
        case SEED_MODE_NO_VERSION:
            WriteTextFile(configPath,
                "{\"fontlist\":[{\"fontfullpath\":\"" + samplePath +
                "\",\"fullname\":[\"NoVerFont\"]}]}");
            break;
        case SEED_MODE_BAD_LIST:
            WriteTextFile(configPath, "{\"fontlist\":123,\"version\":\"7.0\"}");
            break;
        case SEED_MODE_RAW_FUZZ:
            WriteTextFile(configPath, rawPayload);
            break;
        default:
            (void)FontManagerUtils::RemoveFile(configPath);
            break;
    }
}

void ExerciseUserRecords(FontConfig &config, const std::string &token, uint8_t flags)
{
    std::string pathA = INSTALL_PATH_APP + token + "_a.ttf";
    std::string pathB = INSTALL_PATH_APP + token + "_b.ttf";
    std::string nameA = "FontA_" + token;
    std::string nameB = "FontB_" + token;
    int32_t limit = ((flags & LOW_LIMIT_BIT) != 0) ? MAX_LIMIT_LOW : MAX_LIMIT_HIGH;

    (void)config.InsertFontRecord(pathA, { nameA });
    // Duplicate path hits early-return branch.
    (void)config.InsertFontRecord(pathA, { nameA });
    (void)config.InsertFontRecordIfUnderLimit(pathA, { nameA }, limit);
    (void)config.InsertFontRecordIfUnderLimit(pathB, { nameB }, limit);

    (void)config.GetInstalledFontsNum();
    (void)config.GetFontFileByName(nameA);
    (void)config.GetFontFileByName("NoPathFont");
    (void)config.GetFontFileByName("missing_" + token);
    (void)config.GetFontRecordByName(nameA);
    (void)config.GetFontRecordByName("missing_" + token);

    (void)config.DeleteFontRecord(pathA);
    (void)config.DeleteFontRecord("missing_" + pathA);
    (void)config.DeleteFontRecord(pathB);
}

void ExerciseScopeRecords(FontConfig &config, const std::string &token, uint8_t flags)
{
    FontRecordInfo appRec;
    appRec.fontPath = INSTALL_PATH_APP + "app_100/" + token + ".ttf";
    appRec.fullNames = { "ScopeApp_" + token };
    appRec.scope = FONT_SCOPE_APP;
    appRec.srcPath = "file://app/" + token + ".ttf";
    appRec.appIdentifier = "app_100";
    appRec.bundleName = "com.fuzz." + token;

    FontRecordInfo sessionRec;
    sessionRec.fontPath = INSTALL_PATH_APP + "session_100/" + token + ".ttf";
    sessionRec.fullNames = { "ScopeSession_" + token };
    if ((flags & EMPTY_OPT_FIELDS_BIT) == 0) {
        sessionRec.scope = FONT_SCOPE_SESSION;
        sessionRec.srcPath = "file://session/" + token + ".ttf";
        sessionRec.appIdentifier = "session_100";
        sessionRec.bundleName = "com.fuzz." + token;
    }

    (void)config.InsertScopeFontRecord(appRec);
    (void)config.InsertScopeFontRecord(sessionRec);
    (void)config.GetFontRecordByUrl(appRec.srcPath);
    (void)config.GetFontRecordByUrl("file://missing/" + token);
    (void)config.GetFontRecordByName("ScopeApp_" + token);
    (void)config.GetFontRecordsByAppId(appRec.appIdentifier);
    (void)config.GetScopeFontRecords();
    (void)config.GetAppScopeFontRecords();
    (void)config.GetTotalInstalledFontsNum();

    (void)config.DeleteScopeFontRecordByUrl(sessionRec.srcPath);
    (void)config.DeleteScopeFontRecordByUrl("file://missing/" + token);
    (void)config.DeleteScopeFontRecordByAppId(appRec.appIdentifier);
    (void)config.DeleteScopeFontRecordByAppId("app_missing");
}
} // namespace

void FontConfigFuzz(const uint8_t *input, size_t size)
{
    if (input == nullptr || size < MIN_INPUT_SIZE) {
        return;
    }
    const auto &env = GetEnv();
    uint8_t mode = input[0];
    uint8_t flags = input[1];
    std::string raw = (size > MIN_INPUT_SIZE)
        ? NewString(input + MIN_INPUT_SIZE, size - MIN_INPUT_SIZE) : "";
    std::string token = SanitizeToken(raw, "default");

    SeedConfigFile(env.configPath, mode, raw);

    FontConfig initial(env.configPath);
    FontConfig moved(std::move(initial));
    FontConfig config("");
    config = std::move(moved);

    (void)config.CheckAndUpdateFontRecord();
    // Second call hits the already-v7 fast path.
    (void)config.CheckAndUpdateFontRecord();
    ExerciseUserRecords(config, token, flags);
    ExerciseScopeRecords(config, token, flags);
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *input, size_t size)
{
    FontConfigFuzz(input, size);
    return 0;
}
} // namespace FontManager
} // namespace Global
} // namespace OHOS
