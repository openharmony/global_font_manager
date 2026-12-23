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

#include "fuzz_data.h"
#include "font_define.h"
#include "font_hilog.h"
#include "font_manager_server.h"
#include "permission_common.h"

namespace OHOS {
namespace Global {
namespace FontManager {
namespace {
// Local instantiation (no SAMgr/IPC): create the service in-process and call
// its methods directly, following the ecosystem fuzz pattern used by imf.
sptr<FontManagerServer> GetFontManagerServer()
{
    static sptr<FontManagerServer> server = new (std::nothrow) FontManagerServer(FONT_SA_ID, false);
    return server;
}
}

void ServiceInstallScopeFontFuzz(const int32_t fd, const int32_t scope, const std::string &srcPath)
{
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
    auto server = GetFontManagerServer();
    if (server == nullptr) {
        FONT_LOGE("Server is null");
        return;
    }
    int32_t result;
    (void)server->InstallScopeFont(fd, scope, srcPath, result);
    PermissionCommon::ResetTokenAndUid();
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* input, size_t size)
{
    size_t needed = sizeof(int32_t) + sizeof(int32_t);
    if (size < needed) {
        return 0;
    }
    size_t offset = 0;
    int32_t fd = NewInt32(input + offset, size - offset);
    offset += sizeof(int32_t);
    int32_t scope = NewInt32(input + offset, size - offset);
    offset += sizeof(int32_t);
    std::string srcPath = NewString(input + offset, size - offset);

    ServiceInstallScopeFontFuzz(fd, scope, srcPath);
    return 0;
}
} // namespace FontManager
} // namespace Global
} // namespace OHOS
