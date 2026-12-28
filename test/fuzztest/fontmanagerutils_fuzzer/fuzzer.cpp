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
#include <string>
#include <unistd.h>
#include <vector>

#include "font_define.h"
#include "font_manager_utils.h"
#include "fuzz_data.h"
#include "permission_common.h"

namespace OHOS {
namespace Global {
namespace FontManager {
namespace {
constexpr size_t MIN_INPUT_SIZE = 2;
constexpr size_t MAX_PAYLOAD_LEN = 4096;
constexpr size_t MAX_NAME_LEN = 32;
constexpr size_t MAX_SAMPLE_FONT_SIZE = 512 * 1024;
constexpr int32_t INVALID_FD = -1;
constexpr uint8_t RUN_SAMPLE_FONT_BIT = 0x01;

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

struct UtilsEnvGuard {
    std::string workDir;
    std::string sampleFontPath;

    UtilsEnvGuard()
    {
        workDir = "/data/local/tmp/font_utils_fuzz_" + std::to_string(getpid()) + "/";
        std::error_code ec;
        std::filesystem::create_directories(workDir, ec);
        sampleFontPath = FindSmallSystemFont();
        PermissionCommon::GrantPermission({ "ohos.permission.MANAGE_LOCAL_ACCOUNTS" });
    }

    ~UtilsEnvGuard()
    {
        PermissionCommon::ResetTokenAndUid();
        std::error_code ec;
        std::filesystem::remove_all(workDir, ec);
    }
};

const UtilsEnvGuard &GetEnv()
{
    static UtilsEnvGuard env;
    return env;
}

std::string SanitizeFileName(const std::string &raw)
{
    std::string out;
    out.reserve(std::min(raw.size(), MAX_NAME_LEN));
    for (size_t i = 0; i < raw.size() && out.size() < MAX_NAME_LEN; ++i) {
        char ch = raw[i];
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '_' || ch == '-') {
            out.push_back(ch);
        }
    }
    return out.empty() ? "item" : out;
}

int32_t CreateTempPayloadFd(const uint8_t *payload, size_t payloadSize)
{
    char tmpl[] = "/data/local/tmp/font_utils_payload_XXXXXX";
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

void ExercisePathHelpers(const std::string &raw, int32_t tokenId)
{
    (void)FontManagerUtils::CheckPathExist("");
    (void)FontManagerUtils::CheckPathExist(raw);
    (void)FontManagerUtils::GetFileName(raw);
    (void)FontManagerUtils::GetFileName("plain_font.ttf");
    (void)FontManagerUtils::GetFileDirectory(raw);
    (void)FontManagerUtils::GetFileDirectory("plain_font.ttf");
    (void)FontManagerUtils::GetFileTime();
    (void)FontManagerUtils::MakeAppIdentifier(FONT_SCOPE_APP, tokenId);
    (void)FontManagerUtils::MakeAppIdentifier(FONT_SCOPE_SESSION, tokenId);
}

void ExerciseDirAndFileOps(const std::string &workDir, const std::string &safeName)
{
    std::string installDir = workDir + "inst_" + safeName + "/";
    std::string scopeDir = workDir + "scope_" + safeName + "/";
    (void)FontManagerUtils::CheckAndInitInstallPath(installDir);
    (void)FontManagerUtils::CheckAndInitInstallPath(installDir);
    (void)FontManagerUtils::CheckAndInitScopeFontPath(scopeDir);
    (void)FontManagerUtils::CheckAndInitScopeFontPath(scopeDir);

    // Invalid directory paths hit rejection branches safely.
    (void)FontManagerUtils::CreateDirWithPermission("");
    (void)FontManagerUtils::CreateDirWithPermission(workDir + "./bad");
    (void)FontManagerUtils::CreateDirWithPermission(workDir + "/.bad");

    std::string srcFile = installDir + "src.bin";
    std::string dstFile = installDir + "dst.bin";
    std::ofstream out(srcFile, std::ios::binary);
    out << "abc";
    out.close();

    (void)FontManagerUtils::RenameFile(installDir + "missing.bin", dstFile);
    (void)FontManagerUtils::RenameFile(srcFile, dstFile);
    (void)FontManagerUtils::RenameFile(dstFile, workDir + "no_such_dir/dst.bin");
    (void)FontManagerUtils::RemoveFile(dstFile);
    (void)FontManagerUtils::RemoveFile(dstFile);

    // Only pass a verified directory to DeleteDir(..., false) to avoid throwing on non-dirs.
    FontManagerUtils::DeleteDir(workDir + "nonexistent_dir", true);
    FontManagerUtils::DeleteDir(installDir, false);
    FontManagerUtils::DeleteDir(installDir, true);
    FontManagerUtils::DeleteDir(scopeDir, true);
}

void ExerciseFdAndParsing(const UtilsEnvGuard &env, const uint8_t *payload, size_t payloadSize, uint8_t flags)
{
    FuzzScopedFd emptyFd(CreateTempPayloadFd(nullptr, 0));
    FuzzScopedFd payloadFd(CreateTempPayloadFd(payload, payloadSize));
    FuzzScopedFd dirFd(open(env.workDir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));

    (void)FontManagerUtils::IsValidFontFd(INVALID_FD);
    (void)FontManagerUtils::IsValidFontFd(dirFd.Get());
    (void)FontManagerUtils::IsValidFontFd(emptyFd.Get());
    (void)FontManagerUtils::IsValidFontFd(payloadFd.Get());

    (void)FontManagerUtils::GetFilePathByFd(INVALID_FD);
    (void)FontManagerUtils::GetFilePathByFd(payloadFd.Get());

    std::string copiedFile = env.workDir + "copied.bin";
    (void)FontManagerUtils::CopyFile(INVALID_FD, copiedFile);
    (void)FontManagerUtils::CopyFile(payloadFd.Get(), copiedFile);
    (void)FontManagerUtils::CopyFile(payloadFd.Get(), env.workDir + "missing_dir/out.bin");

    std::string tempPath;
    (void)FontManagerUtils::CreatePrivateTempCopy(INVALID_FD, env.workDir, tempPath);
    (void)FontManagerUtils::CreatePrivateTempCopy(payloadFd.Get(), env.workDir + "missing_dir/", tempPath);
    {
        FuzzScopedFd privFd(FontManagerUtils::CreatePrivateTempCopy(payloadFd.Get(), env.workDir, tempPath));
        (void)FontManagerUtils::GetFullNamesByPrivateFd(INVALID_FD);
        (void)FontManagerUtils::GetFullNamesByPrivateFd(privFd.Get());
    }
    (void)FontManagerUtils::RemoveFile(tempPath);

    (void)FontManagerUtils::GetFullNamesByPath(env.workDir + "missing.ttf");
    (void)FontManagerUtils::GetFullNamesByPath(copiedFile);
    (void)FontManagerUtils::RemoveFile(copiedFile);

    if ((flags & RUN_SAMPLE_FONT_BIT) != 0 && !env.sampleFontPath.empty()) {
        (void)FontManagerUtils::GetFullNamesByPath(env.sampleFontPath);
        std::string sampleTemp;
        {
            FuzzScopedFd sampleFd(open(env.sampleFontPath.c_str(), O_RDONLY | O_CLOEXEC));
            FuzzScopedFd copyFd(FontManagerUtils::CreatePrivateTempCopy(sampleFd.Get(), env.workDir, sampleTemp));
            (void)FontManagerUtils::GetFullNamesByPrivateFd(copyFd.Get());
        }
        (void)FontManagerUtils::RemoveFile(sampleTemp);
    }
}

void ExerciseGlobalDirCleanupsOnce()
{
    static bool initialized = false;
    if (initialized) {
        return;
    }
    initialized = true;
    auto userIds = FontManagerUtils::GetAllCreatedUserIds();
    for (const auto &userId : userIds) {
        std::string userDir = INSTALL_PATH_PREFIX + std::to_string(userId) + INSTALL_PATH_SUFFIX;
        if (!FontManagerUtils::CheckPathExist(userDir)) {
            continue;
        }
        std::error_code ec;
        std::filesystem::create_directories(userDir + TEMP_FILE, ec);
        std::filesystem::create_directories(userDir + "app_fuzz_tmp/" + TEMP_FILE, ec);
        std::filesystem::create_directories(userDir + "session_fuzz_tmp/" + TEMP_FILE, ec);
    }
    FontManagerUtils::ClearAllTempFileDir();
    FontManagerUtils::CleanupScopeFontDirs();
    for (const auto &userId : userIds) {
        std::string userDir = INSTALL_PATH_PREFIX + std::to_string(userId) + INSTALL_PATH_SUFFIX;
        if (!FontManagerUtils::CheckPathExist(userDir)) {
            continue;
        }
        std::error_code ec;
        std::filesystem::create_directories(userDir + "app_fuzz_tmp", ec);
        std::filesystem::create_directories(userDir + "session_fuzz_tmp", ec);
    }
    FontManagerUtils::CleanupAppScopeFontDirs();
    FontManagerUtils::CleanupAllScopeFontDirs();
}
} // namespace

void FontManagerUtilsFuzz(const uint8_t *input, size_t size)
{
    if (input == nullptr || size < MIN_INPUT_SIZE) {
        return;
    }
    const auto &env = GetEnv();
    ExerciseGlobalDirCleanupsOnce();

    uint8_t flags = input[0];
    size_t offset = sizeof(uint8_t);
    int32_t tokenId = 0;
    if (size - offset >= sizeof(int32_t)) {
        tokenId = NewInt32(input + offset, size - offset);
        offset += sizeof(int32_t);
    }
    const uint8_t *remain = (offset < size) ? (input + offset) : nullptr;
    size_t remainSize = (offset < size) ? (size - offset) : 0;
    std::string raw = (remain != nullptr && remainSize > 0) ? NewString(remain, remainSize) : "";
    std::string safeName = SanitizeFileName(raw);

    ExercisePathHelpers(raw, tokenId);
    ExerciseDirAndFileOps(env.workDir, safeName);
    ExerciseFdAndParsing(env, remain, remainSize, flags);
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *input, size_t size)
{
    FontManagerUtilsFuzz(input, size);
    return 0;
}
} // namespace FontManager
} // namespace Global
} // namespace OHOS
