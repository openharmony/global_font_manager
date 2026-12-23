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

#include <climits>
#include <condition_variable>
#include <cstdint>
#include <fcntl.h>
#include <functional>
#include <memory>
#include <mutex>
#include <singleton.h>
#include <string>
#include <unistd.h>

#include "data_migration_cb_agent.h"
#include "fuzz_data.h"
#include "font_client_observer_agent.h"
#include "font_define.h"
#include "font_hilog.h"
#include "font_manager_inner_api.h"
#include "font_manager_kits.h"
#include "font_sa_load_callback.h"
#include "idata_migration_listener.h"
#include "ifont_client_observer.h"
#include "ifont_service.h"
#include "iremote_stub.h"
#include "iservice_registry.h"

// Grant access to private helpers such as PathToRealPath and InitStatus/LoadSa.
#define private public
#include "font_service_load_manager.h"
#include "font_manager_client.h"
#undef private

namespace OHOS {
namespace Global {
namespace FontManager {
namespace {
constexpr uint8_t EVENT_TYPE_COUNT = 3;
constexpr uint8_t VALID_LISTENER_BIT = 0x01;
constexpr uint8_t VALID_OBSERVER_BIT = 0x02;
constexpr uint8_t REPEAT_OBSERVER_BIT = 0x04;
constexpr int32_t INVALID_SA_ID = 999999;
constexpr int32_t TEST_USER_ID = 100;
const std::string DEV_NULL_PATH = "/dev/null";

class FuzzDataMigrationListener : public IDataMigrationListener {
public:
    void OnHandle(const EventData &eventData) override
    {
        (void)eventData;
    }
};

class FuzzClientObserver : public IRemoteStub<IFontClientObserver> {
public:
    ErrCode OnServiceDied() override
    {
        return ERR_OK;
    }
};

void FuzzLoadCallbacks()
{
    sptr<FontSALoadCallback> loadCb = new (std::nothrow) FontSALoadCallback();
    if (loadCb != nullptr) {
        loadCb->OnLoadSystemAbilitySuccess(FONT_SA_ID, nullptr);
        loadCb->OnLoadSystemAbilityFail(FONT_SA_ID);
    }

    auto loadMgr = FontServiceLoadManager::GetInstance();
    if (loadMgr != nullptr) {
        loadMgr->InitStatus();
        loadMgr->OnLoadSystemAbilitySuccess();
        loadMgr->OnLoadSystemAbilityFail();
        (void)loadMgr->UnloadFontService(INVALID_SA_ID);
    }
}

// Covers DataMigrationCbAgent, FontClientObserverAgent, FontServiceDeathRecipient,
// FontSALoadCallback, and FontServiceLoadManager non-blocking paths.
void FuzzAgentsAndCallbacks(uint8_t flags, int32_t intArg)
{
    EventData eventData;
    eventData.event = static_cast<EventType>(flags % EVENT_TYPE_COUNT);
    eventData.progressPercentage = intArg;

    sptr<DataMigrationCbAgent> nullAgent = new (std::nothrow) DataMigrationCbAgent(nullptr);
    if (nullAgent != nullptr) {
        (void)nullAgent->Handle(eventData);
    }
    auto listener = std::make_shared<FuzzDataMigrationListener>();
    sptr<DataMigrationCbAgent> validAgent = new (std::nothrow) DataMigrationCbAgent(listener);
    if (validAgent != nullptr) {
        (void)validAgent->Handle(eventData);
    }

    sptr<FontClientObserverAgent> validObsAgent = new (std::nothrow) FontClientObserverAgent([]() {});
    if (validObsAgent != nullptr) {
        (void)validObsAgent->OnServiceDied();
    }
    sptr<FontClientObserverAgent> nullObsAgent = new (std::nothrow) FontClientObserverAgent(nullptr);
    if (nullObsAgent != nullptr) {
        (void)nullObsAgent->OnServiceDied();
    }

    sptr<IFontClientObserver> observer = new (std::nothrow) FuzzClientObserver();
    sptr<FontServiceDeathRecipient> validRecipient = new (std::nothrow) FontServiceDeathRecipient(observer);
    if (validRecipient != nullptr) {
        wptr<IRemoteObject> remote = nullptr;
        validRecipient->OnRemoteDied(remote);
    }
    sptr<FontServiceDeathRecipient> nullRecipient = new (std::nothrow) FontServiceDeathRecipient(nullptr);
    if (nullRecipient != nullptr) {
        wptr<IRemoteObject> remote = nullptr;
        nullRecipient->OnRemoteDied(remote);
    }

    FuzzLoadCallbacks();
}

void FuzzPathValidation(const std::string &fuzzStr, int32_t scope)
{
    auto &kits = FontManagerKits::GetInstance();
    auto &client = DelayedRefSingleton<FontManagerClient>::GetInstance();
    std::string realPath;
    (void)client.PathToRealPath("", realPath);
    std::string longPath(PATH_MAX, 'a');
    (void)client.PathToRealPath(longPath, realPath);
    (void)client.PathToRealPath(fuzzStr, realPath);
    (void)client.PathToRealPath(DEV_NULL_PATH, realPath);

    int outValue = 0;
    (void)kits.InstallFont("", outValue);
    (void)kits.InstallFont(fuzzStr, outValue);
    (void)kits.InstallScopeFont("", scope, outValue);
    (void)kits.InstallScopeFont(fuzzStr, scope, outValue);

    (void)FontManagerInnerApi::InstallFont("", TEST_USER_ID);
    (void)FontManagerInnerApi::InstallFont(fuzzStr, TEST_USER_ID);
    (void)FontManagerInnerApi::InstallFontByFd(-1, TEST_USER_ID);
    (void)FontManagerInnerApi::InstallFontByFd(0, -1);
    (void)FontManagerInnerApi::UninstallFontByFullName(fuzzStr, -1);
}

void FuzzServiceBackedClientApis(const std::string &fuzzStr, int32_t scope, int32_t userId, uint8_t flags)
{
    auto &kits = FontManagerKits::GetInstance();
    int outValue = 0;

    (void)kits.InstallFont(DEV_NULL_PATH, outValue);
    (void)kits.UninstallFont(fuzzStr, outValue);

    auto listener = ((flags & VALID_LISTENER_BIT) != 0) ? std::make_shared<FuzzDataMigrationListener>() : nullptr;
    (void)kits.DataMigration(listener);

    sptr<IFontClientObserver> observer = new (std::nothrow) FuzzClientObserver();
    (void)kits.OnFontObserver(((flags & VALID_OBSERVER_BIT) != 0) ? observer : nullptr);
    if ((flags & REPEAT_OBSERVER_BIT) != 0 && observer != nullptr) {
        (void)kits.OnFontObserver(observer);
    }
    (void)kits.OffFontObserver();

    (void)kits.InstallScopeFont(DEV_NULL_PATH, scope, outValue);
    (void)kits.UninstallScopeFont(fuzzStr, outValue);
    (void)kits.GetFontScope(fuzzStr, outValue);

    int32_t validUserId = (userId < 0) ? TEST_USER_ID : userId;
    (void)FontManagerInnerApi::InstallFont(DEV_NULL_PATH, validUserId);
    (void)FontManagerInnerApi::UninstallFont(fuzzStr, validUserId);
    int fd = open(DEV_NULL_PATH.c_str(), O_RDONLY);
    if (fd >= 0) {
        (void)FontManagerInnerApi::InstallFontByFd(fd, validUserId);
        (void)close(fd);
    }
    (void)FontManagerInnerApi::UninstallFontByFullName(fuzzStr, validUserId);
}
} // namespace

void ClientApiFuzz(const uint8_t *input, size_t size)
{
    if (input == nullptr || size < 1) {
        return;
    }

    uint8_t flags = input[0];
    size_t offset = 1;
    int32_t scope = FONT_SCOPE_APP;
    if (size - offset >= sizeof(int32_t)) {
        scope = NewInt32(input + offset, size - offset);
        offset += sizeof(int32_t);
    }
    int32_t userId = TEST_USER_ID;
    if (size - offset >= sizeof(int32_t)) {
        userId = NewInt32(input + offset, size - offset);
        offset += sizeof(int32_t);
    }
    std::string fuzzStr = (offset < size) ? NewString(input + offset, size - offset) : "";

    FuzzAgentsAndCallbacks(flags, scope);
    FuzzPathValidation(fuzzStr, scope);

    // Probe SA reachability once so we cover LoadSa/GetFontServiceAbility and all
    // client service-backed paths without repeatedly hitting the 5s LoadSa timeout
    // in environments where the font_manager_server SA is unavailable.
    static bool probed = false;
    static bool saReachable = false;
    if (!probed) {
        probed = true;
        auto loadMgr = FontServiceLoadManager::GetInstance();
        if (loadMgr != nullptr) {
            (void)loadMgr->LoadSa(INVALID_SA_ID);
            saReachable = (loadMgr->GetFontServiceAbility(FONT_SA_ID) != nullptr);
        }
        FuzzServiceBackedClientApis(fuzzStr, scope, userId, flags);
    } else if (saReachable) {
        FuzzServiceBackedClientApis(fuzzStr, scope, userId, flags);
    }
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *input, size_t size)
{
    ClientApiFuzz(input, size);
    return 0;
}
} // namespace FontManager
} // namespace Global
} // namespace OHOS
