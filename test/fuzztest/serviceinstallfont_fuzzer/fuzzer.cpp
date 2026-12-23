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
// inside InstallFontInner can safely take ownership and close it without
// closing arbitrary process-owned descriptors (e.g. /dev/binder).
int32_t CreateSafeTempFd(const uint8_t *payload, size_t payloadSize)
{
    char tmpl[] = "/data/local/tmp/font_install_fuzz_XXXXXX";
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

void ServiceInstallFuzz(const uint8_t *input, size_t size)
{
    if (input == nullptr || size == 0) {
        return;
    }
    auto server = GetFontManagerServer();
    if (server == nullptr) {
        FONT_LOGE("Server is null");
        return;
    }
    const uint8_t *payload = (size > 1) ? (input + 1) : nullptr;
    size_t payloadSize = (size > 1) ? (size - 1) : 0;
    int32_t fd = ((input[0] & USE_TEMP_FD_BIT) != 0) ? CreateSafeTempFd(payload, payloadSize) : INVALID_FD;

    std::string processName = "ServiceInstallFuzz";
    PermissionCommon::SetFontManagerPermission(processName);
    int32_t result = ERR_OK;
    // ScopedFd inside InstallFontInner always takes ownership and closes fd.
    (void)server->InstallFont(fd, result);
    PermissionCommon::ResetTokenAndUid();
}

/* Fuzzer entry point */
extern "C" int LLVMFuzzerTestOneInput(const uint8_t *input, size_t size)
{
    ServiceInstallFuzz(input, size);
    return 0;
}
} // namespace FontManager
} // namespace Global
} // namespace OHOS
