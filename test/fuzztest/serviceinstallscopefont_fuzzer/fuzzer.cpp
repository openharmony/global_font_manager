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
#include <cstdint>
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
constexpr uint8_t USE_TEMP_FD_BIT = 0x01;
constexpr size_t MAX_TEMP_PAYLOAD = 4096;
constexpr int32_t INVALID_FD = -1;

// Local instantiation (no SAMgr/IPC): create the service in-process and call
// its methods directly, following the ecosystem fuzz pattern used by imf.
sptr<FontManagerServer> GetFontManagerServer()
{
    static sptr<FontManagerServer> server = new (std::nothrow) FontManagerServer(FONT_SA_ID, false);
    return server;
}

// Creates a freshly owned unlinked temp file fd (fdsan tag == 0) so ScopedFd
// inside InstallScopeFontInner can safely take ownership and close it without
// closing arbitrary process-owned descriptors (e.g. /dev/binder).
int32_t CreateSafeTempFd(const uint8_t *payload, size_t payloadSize)
{
    char tmpl[] = "/data/local/tmp/font_scope_fuzz_XXXXXX";
    int32_t fd = mkstemp(tmpl);
    if (fd < 0) {
        return INVALID_FD;
    }
    (void)unlink(tmpl);
    if (payload != nullptr && payloadSize > 0) {
        size_t writeLen = std::min(payloadSize, MAX_TEMP_PAYLOAD);
        (void)write(fd, payload, writeLen);
        (void)lseek(fd, 0, SEEK_SET);
    }
    return fd;
}
} // namespace

void ServiceInstallScopeFontFuzz(const uint8_t *input, size_t size)
{
    size_t headerSize = sizeof(uint8_t) + sizeof(int32_t);
    if (input == nullptr || size < headerSize) {
        return;
    }
    auto server = GetFontManagerServer();
    if (server == nullptr) {
        FONT_LOGE("Server is null");
        return;
    }

    uint8_t flags = input[0];
    size_t offset = sizeof(uint8_t);
    int32_t scope = NewInt32(input + offset, size - offset);
    offset += sizeof(int32_t);

    const uint8_t *remain = (offset < size) ? (input + offset) : nullptr;
    size_t remainSize = (offset < size) ? (size - offset) : 0;
    std::string srcPath = (remain != nullptr && remainSize > 0) ? NewString(remain, remainSize) : "";
    int32_t fd = ((flags & USE_TEMP_FD_BIT) != 0) ? CreateSafeTempFd(remain, remainSize) : INVALID_FD;

    std::string processName = "ServiceInstallScopeFontFuzz";
    PermissionCommon::SetFontManagerPermission(processName);
    // Reset to ROOT_UID before GrantPermission so ReloadNativeTokenInfo succeeds,
    // and retain MANAGE_LOCAL_ACCOUNTS + UPDATE_SCOPE_FONT for deeper server paths.
    PermissionCommon::ResetUid();
    PermissionCommon::GrantPermission({
        "ohos.permission.MANAGE_LOCAL_ACCOUNTS",
        "ohos.permission.UPDATE_SCOPE_FONT",
    });
    PermissionCommon::SetUid();

    int32_t result = ERR_OK;
    // ScopedFd inside InstallScopeFontInner always takes ownership and closes fd.
    (void)server->InstallScopeFont(fd, scope, srcPath, result);
    PermissionCommon::ResetTokenAndUid();
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *input, size_t size)
{
    ServiceInstallScopeFontFuzz(input, size);
    return 0;
}
} // namespace FontManager
} // namespace Global
} // namespace OHOS
