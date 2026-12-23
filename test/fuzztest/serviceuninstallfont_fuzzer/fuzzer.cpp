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

void ServiceUnInstallFuzz(const std::string& fontName)
{
    std::string processName = "ServiceUnInstallFuzz";
    PermissionCommon::SetFontManagerPermission(processName);
    auto server = GetFontManagerServer();
    if (server == nullptr) {
        FONT_LOGE("Server is null");
        return;
    }
    int32_t result;
    (void)server->UninstallFont(fontName, result);
    PermissionCommon::ResetTokenAndUid();
}

/* Fuzzer entry point */
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* input, size_t size)
{
    std::string fontName = NewString(input, size);
    ServiceUnInstallFuzz(fontName);

    return 0;
}
} // namespace FontManager
} // namespace Global
} // namespace OHOS
