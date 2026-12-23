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
#include "permission_common.h"
#include "idata_migration_callback.h"
#include "event_handler.h"

// Grant access to the private handler_ so the locally instantiated server can
// post the migration task (OnStart is never called in the fuzz process).
#define private public
#include "font_manager_server.h"
#undef private

namespace OHOS {
namespace Global {
namespace FontManager {

class FuzzCallback : public IRemoteStub<IDataMigrationCallback> {
public:
    ErrCode Handle(const EventData& eventData) override
    {
        return ERR_OK;
    }
};

namespace {
// Local instantiation (no SAMgr/IPC): create the service in-process and call
// its methods directly, following the ecosystem fuzz pattern used by imf.
sptr<FontManagerServer> GetFontManagerServer()
{
    static sptr<FontManagerServer> server = new (std::nothrow) FontManagerServer(FONT_SA_ID, false);
    return server;
}
}

void ServiceDataMigrationFuzz(const uint8_t *data, size_t size)
{
    if (data == nullptr || size == 0) {
        return;
    }
    std::string processName = "ServiceDataMigrationFuzz";
    PermissionCommon::SetFontManagerPermission(processName);
    sptr<IDataMigrationCallback> cb = new (std::nothrow) FuzzCallback();
    if (cb == nullptr) {
        return;
    }
    auto server = GetFontManagerServer();
    if (server == nullptr) {
        FONT_LOGE("Server is null");
        return;
    }
    if (server->handler_ == nullptr) {
        server->handler_ = std::make_shared<AppExecFwk::EventHandler>(AppExecFwk::EventRunner::Create(true));
    }
    if (server->handler_ == nullptr) {
        FONT_LOGE("Handler is null");
        return;
    }
    (void)server->DataMigration(cb);
    PermissionCommon::ResetTokenAndUid();
}

/* Fuzzer entry point */
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* input, size_t size)
{
    ServiceDataMigrationFuzz(input, size);
    return 0;
}
} // namespace FontManager
} // namespace Global
} // namespace OHOS
