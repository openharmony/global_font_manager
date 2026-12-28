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

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "common_event_data.h"
#include "common_event_subscriber.h"
#include "event_handler.h"
#include "fuzz_data.h"
#include "font_client_registry.h"
#include "font_define.h"
#include "font_hilog.h"
#include "font_manager.h"
#include "font_service_stub.h"
#include "ifont_client_observer.h"
#include "iremote_stub.h"
#include "permission_common.h"
#include "system_ability.h"
#include "system_ability_ondemand_reason.h"
#include "want.h"

// Grant access to protected/private lifecycle and cleanup methods for in-process fuzzing.
#define private public
#define protected public
#include "font_manager_server.h"
#undef protected
#undef private

namespace OHOS {
namespace Global {
namespace FontManager {
namespace {
constexpr size_t MIN_INPUT_SIZE = 2;
constexpr uint8_t USER_STOPPING_ACTION_BIT = 0x01;
constexpr uint8_t GRANT_PERM_BIT = 0x01;
constexpr uint8_t NULL_OBSERVER_BIT = 0x02;
constexpr uint8_t REPEAT_OBSERVER_BIT = 0x04;
constexpr int32_t SAFE_TEST_USER_ID = 99999;
constexpr int32_t INVALID_USER_ID = -1;
const std::string REASON_BOOT_COMPLETED = "usual.event.BOOT_COMPLETED";
const std::string REASON_USER_STOPPING = "usual.event.USER_STOPPING";

class FuzzFontClientObserver : public IRemoteStub<IFontClientObserver> {
public:
    ErrCode OnServiceDied() override
    {
        return ERR_OK;
    }
};

void DrainAndStopHandler(std::shared_ptr<AppExecFwk::EventHandler> &handler)
{
    if (handler == nullptr) {
        return;
    }
    handler->RemoveAllEvents();
    handler->PostSyncTask([]() {});
    handler->RemoveAllEvents();
    auto runner = handler->GetEventRunner();
    if (runner != nullptr) {
        runner->Stop();
    }
    handler.reset();
}

struct ServerHolder {
    sptr<FontManagerServer> server;

    ServerHolder()
    {
        server = new (std::nothrow) FontManagerServer(FONT_SA_ID, false);
    }

    ~ServerHolder()
    {
        if (server == nullptr) {
            return;
        }
        SystemAbilityOnDemandReason stopReason;
        stopReason.SetName("fuzz_exit");
        server->OnStop(stopReason);
        DrainAndStopHandler(server->handler_);
    }
};

sptr<FontManagerServer> GetFontManagerServer()
{
    static ServerHolder holder;
    return holder.server;
}

sptr<FontManagerServer> GetNoHandlerServer()
{
    static sptr<FontManagerServer> server = new (std::nothrow) FontManagerServer(FONT_SA_ID, false);
    return server;
}

// Runs OnStart/OnStop/SubscribeCommonEvent once per process across all three
// on-demand reason branches to avoid creating unbounded EventRunner threads.
void ExerciseLifecycleOnce(const sptr<FontManagerServer> &server)
{
    static bool initialized = false;
    if (initialized || server == nullptr) {
        return;
    }
    initialized = true;

    SystemAbilityOnDemandReason bootReason;
    bootReason.SetName(REASON_BOOT_COMPLETED);
    server->OnStart(bootReason);
    // Calling SubscribeCommonEvent again hits the early-return path when subscriber_ != nullptr.
    server->SubscribeCommonEvent();
    server->OnStop(bootReason);
    DrainAndStopHandler(server->handler_);

    SystemAbilityOnDemandReason userStopReason;
    userStopReason.SetName(REASON_USER_STOPPING);
    userStopReason.SetValue(std::to_string(SAFE_TEST_USER_ID));
    server->OnStart(userStopReason);
    server->OnStop(userStopReason);
    DrainAndStopHandler(server->handler_);

    SystemAbilityOnDemandReason defaultReason;
    defaultReason.SetName("ipc_call");
    server->OnStart(defaultReason);
}

void ExerciseCommonEvent(const sptr<FontManagerServer> &server, uint8_t flags, int32_t safeUserId,
    const std::string &fuzzStr)
{
    if (server == nullptr || server->subscriber_ == nullptr) {
        return;
    }
    EventFwk::Want want;
    want.SetAction(((flags & USER_STOPPING_ACTION_BIT) != 0) ? REASON_USER_STOPPING : fuzzStr);
    EventFwk::CommonEventData eventData;
    eventData.SetWant(want);
    eventData.SetCode(safeUserId);
    server->subscriber_->OnReceiveEvent(eventData);
}

void ApplyObserverPermission(uint8_t permMode)
{
    PermissionCommon::ResetUid();
    if ((permMode & GRANT_PERM_BIT) == 0) {
        PermissionCommon::RemovePermission();
        return;
    }
    PermissionCommon::GrantPermission({
        "ohos.permission.MANAGE_LOCAL_ACCOUNTS",
        "ohos.permission.UPDATE_FONT",
        "ohos.permission.UPDATE_SCOPE_FONT",
    });
    PermissionCommon::SetUid();
}

void ExerciseObserverAndMigration(const sptr<FontManagerServer> &server, uint8_t flags, uint8_t permMode)
{
    ApplyObserverPermission(permMode);
    if ((flags & NULL_OBSERVER_BIT) != 0) {
        (void)server->OnFontObserver(nullptr);
    } else {
        sptr<IFontClientObserver> observer = new (std::nothrow) FuzzFontClientObserver();
        if (observer != nullptr) {
            (void)server->OnFontObserver(observer);
            if ((flags & REPEAT_OBSERVER_BIT) != 0) {
                (void)server->OnFontObserver(observer);
            }
        }
    }
    (void)server->OffFontObserver();

    auto noHandlerServer = GetNoHandlerServer();
    if (noHandlerServer != nullptr) {
        (void)noHandlerServer->DataMigration(nullptr);
    }
    PermissionCommon::ResetTokenAndUid();
}
} // namespace

void ServiceObserverFuzz(const uint8_t *input, size_t size)
{
    if (input == nullptr || size < MIN_INPUT_SIZE) {
        return;
    }
    auto server = GetFontManagerServer();
    if (server == nullptr) {
        FONT_LOGE("Server is null");
        return;
    }
    ExerciseLifecycleOnce(server);

    uint8_t flags = input[0];
    uint8_t permMode = input[1];
    size_t offset = MIN_INPUT_SIZE;

    int32_t rawUserId = INVALID_USER_ID;
    if (size - offset >= sizeof(int32_t)) {
        rawUserId = NewInt32(input + offset, size - offset);
        offset += sizeof(int32_t);
    }
    std::string fuzzStr = (offset < size) ? NewString(input + offset, size - offset) : "";

    SystemAbilityOnDemandReason reason;
    reason.SetName(REASON_USER_STOPPING);
    reason.SetValue(fuzzStr);
    (void)server->ParseUserIdFromReason(reason);

    int32_t safeUserId = (rawUserId < 0) ? rawUserId : SAFE_TEST_USER_ID;
    server->CleanupUserScopeFonts(safeUserId);
    ExerciseCommonEvent(server, flags, safeUserId, fuzzStr);
    ExerciseObserverAndMigration(server, flags, permMode);
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *input, size_t size)
{
    ServiceObserverFuzz(input, size);
    return 0;
}
} // namespace FontManager
} // namespace Global
} // namespace OHOS
