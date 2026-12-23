/*
 * Copyright (c) 2025 Huawei Device Co., Ltd.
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
#include <cstdlib>
#include <string>
#include <unistd.h>
#include <vector>

#include "fuzz_data.h"
#include "font_define.h"
#include "font_hilog.h"
#include "font_manager_server.h"
#include "permission_common.h"

namespace OHOS {
namespace Global {
namespace FontManager {
namespace {
constexpr size_t HEADER_SIZE = 2;
constexpr uint8_t PERM_MODE_COUNT = 3;
constexpr uint8_t USERID_MODE_COUNT = 3;
constexpr uint8_t USE_TEMP_FD_BIT = 0x04;
constexpr size_t MAX_TEMP_PAYLOAD = 4096;
constexpr int32_t TEST_USER_ID = 100;
constexpr int32_t INVALID_USER_ID = -1;

sptr<FontManagerServer> GetFontManagerServer()
{
    static sptr<FontManagerServer> server = new (std::nothrow) FontManagerServer(FONT_SA_ID, false);
    return server;
}

// Creates a freshly owned unlinked temp file fd (fdsan tag == 0) so ScopedFd
// inside InstallFontWithUserId can safely close it without risking fdsan aborts.
int32_t CreateSafeTempFd(const uint8_t *payload, size_t payloadSize)
{
    char tmpl[] = "/data/local/tmp/font_fuzz_XXXXXX";
    int32_t fd = mkstemp(tmpl);
    if (fd < 0) {
        return -1;
    }
    (void)unlink(tmpl);
    if (payload != nullptr && payloadSize > 0) {
        size_t writeLen = std::min(payloadSize, MAX_TEMP_PAYLOAD);
        (void)write(fd, payload, writeLen);
        (void)lseek(fd, 0, SEEK_SET);
    }
    return fd;
}

void ApplyPermissionMode(uint8_t mode)
{
    PermissionCommon::ResetUid();
    switch (mode % PERM_MODE_COUNT) {
        case 0:
            // No permissions: exercises CheckPermission failure paths.
            PermissionCommon::RemovePermission();
            break;
        case 1:
            // Only UPDATE_FONT: exercises UninstallFontByFullName scope-permission failure.
            PermissionCommon::SetFontManagerPermission("ServiceFontWithUserIdFuzz");
            break;
        default:
            // Both UPDATE_FONT and UPDATE_SCOPE_FONT: reaches deep validation and FontManager.
            PermissionCommon::GrantPermission({
                "ohos.permission.MANAGE_LOCAL_ACCOUNTS",
                "ohos.permission.UPDATE_FONT",
                "ohos.permission.UPDATE_SCOPE_FONT",
            });
            PermissionCommon::SetUid();
            break;
    }
}
} // namespace

void ServiceFontWithUserIdFuzz(const uint8_t *input, size_t size)
{
    if (input == nullptr || size < HEADER_SIZE) {
        return;
    }
    auto server = GetFontManagerServer();
    if (server == nullptr) {
        FONT_LOGE("Server is null");
        return;
    }

    uint8_t permMode = input[0];
    uint8_t userIdMode = input[1];
    size_t offset = HEADER_SIZE;

    int32_t rawUserId = TEST_USER_ID;
    if (size - offset >= sizeof(int32_t)) {
        rawUserId = NewInt32(input + offset, size - offset);
        offset += sizeof(int32_t);
    }

    int32_t userId = TEST_USER_ID;
    switch (userIdMode % USERID_MODE_COUNT) {
        case 0:
            userId = (rawUserId < 0) ? rawUserId : INVALID_USER_ID;
            break;
        case 1:
            userId = TEST_USER_ID;
            break;
        default:
            userId = rawUserId;
            break;
    }

    const uint8_t *remain = (offset < size) ? (input + offset) : nullptr;
    size_t remainSize = (offset < size) ? (size - offset) : 0;
    std::string fontName = (remain != nullptr && remainSize > 0) ? NewString(remain, remainSize) : "";

    int32_t fd = ((userIdMode & USE_TEMP_FD_BIT) != 0) ? CreateSafeTempFd(remain, remainSize) : -1;

    ApplyPermissionMode(permMode);
    // ScopedFd inside InstallFontWithUserId always takes ownership and closes fd.
    (void)server->InstallFontWithUserId(fd, userId);
    (void)server->UninstallFontWithUserId(fontName, userId);
    (void)server->UninstallFontByFullName(fontName, userId);
    PermissionCommon::ResetTokenAndUid();
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *input, size_t size)
{
    ServiceFontWithUserIdFuzz(input, size);
    return 0;
}
} // namespace FontManager
} // namespace Global
} // namespace OHOS
