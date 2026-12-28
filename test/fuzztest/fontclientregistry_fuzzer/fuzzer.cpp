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
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "font_client_registry.h"
#include "font_define.h"
#include "font_manager_utils.h"
#include "fuzz_data.h"
#include "ifont_client_observer.h"
#include "iremote_stub.h"

namespace OHOS {
namespace Global {
namespace FontManager {
namespace {
constexpr size_t MIN_INPUT_SIZE = 2;
constexpr size_t MAX_BUNDLE_LEN = 48;
constexpr int32_t INVALID_USER_ID = -1;
constexpr int32_t SAFE_FUZZ_USER_ID = 99998;
constexpr int32_t TOKEN_BASE = 80000;
constexpr int32_t TOKEN_MOD = 1000;
constexpr int32_t UNREGISTERED_TOKEN_OFFSET = 5000;
constexpr uint8_t SET_CALLBACK_BIT = 0x01;

class FuzzObserverOk : public IRemoteStub<IFontClientObserver> {
public:
    ErrCode OnServiceDied() override
    {
        return ERR_OK;
    }
    bool AddDeathRecipient(const sptr<DeathRecipient> &recipient) override
    {
        (void)recipient;
        return true;
    }
    bool RemoveDeathRecipient(const sptr<DeathRecipient> &recipient) override
    {
        (void)recipient;
        return true;
    }
};

class FuzzObserverFail : public IRemoteStub<IFontClientObserver> {
public:
    ErrCode OnServiceDied() override
    {
        return ERR_OK;
    }
    bool AddDeathRecipient(const sptr<DeathRecipient> &recipient) override
    {
        (void)recipient;
        return false;
    }
    bool RemoveDeathRecipient(const sptr<DeathRecipient> &recipient) override
    {
        (void)recipient;
        return false;
    }
};

struct RegistryEnvGuard {
    std::string userRoot;
    std::string installPath;

    RegistryEnvGuard()
    {
        userRoot = INSTALL_PATH_PREFIX + std::to_string(SAFE_FUZZ_USER_ID);
        installPath = userRoot + INSTALL_PATH_SUFFIX;
        std::error_code ec;
        std::filesystem::create_directories(installPath, ec);
        (void)FontManagerUtils::CheckAndInitInstallPath(installPath);
    }

    ~RegistryEnvGuard()
    {
        std::error_code ec;
        std::filesystem::remove_all(userRoot, ec);
    }
};

const RegistryEnvGuard &GetEnv()
{
    static RegistryEnvGuard env;
    return env;
}

std::string SanitizeBundleName(const std::string &raw)
{
    std::string out;
    out.reserve(std::min(raw.size(), MAX_BUNDLE_LEN));
    for (size_t i = 0; i < raw.size() && out.size() < MAX_BUNDLE_LEN; ++i) {
        char ch = raw[i];
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '.' || ch == '_') {
            out.push_back(ch);
        }
    }
    return out.empty() ? "com.fuzz.observer" : out;
}

void ExerciseErrorPaths(const std::shared_ptr<FontClientRegistry> &reg,
    const std::string &bundleName, int32_t baseToken)
{
    sptr<FuzzObserverOk> okObserver = new (std::nothrow) FuzzObserverOk();
    sptr<FuzzObserverFail> failObserver = new (std::nothrow) FuzzObserverFail();
    if (okObserver == nullptr || failObserver == nullptr) {
        return;
    }
    (void)reg->RegisterClient(okObserver->AsObject(), bundleName, INVALID_USER_ID, baseToken);
    (void)reg->RegisterClient(nullptr, bundleName, SAFE_FUZZ_USER_ID, baseToken);
    (void)reg->RegisterClient(failObserver->AsObject(), bundleName, SAFE_FUZZ_USER_ID, baseToken);

    int32_t missingToken = baseToken + UNREGISTERED_TOKEN_OFFSET;
    (void)reg->IsClientRegistered(missingToken);
    (void)reg->UnregisterClient(missingToken);
    reg->OnClientDied(missingToken);
}

void ExerciseRegistrationAndDeath(const std::shared_ptr<FontClientRegistry> &reg,
    const std::string &bundleName, int32_t baseToken, uint8_t flags)
{
    if ((flags & SET_CALLBACK_BIT) != 0) {
        reg->SetClientDiedCallback([]() {});
    } else {
        reg->SetClientDiedCallback(nullptr);
    }

    std::vector<sptr<FuzzObserverOk>> observers;
    observers.reserve(MAX_SCOPE_FONT_APP_NUM + 1);
    for (int32_t i = 0; i <= MAX_SCOPE_FONT_APP_NUM; ++i) {
        sptr<FuzzObserverOk> obs = new (std::nothrow) FuzzObserverOk();
        if (obs == nullptr) {
            continue;
        }
        observers.push_back(obs);
        (void)reg->RegisterClient(obs->AsObject(), bundleName, SAFE_FUZZ_USER_ID, baseToken + i);
    }
    // Duplicate token hits ERR_SCOPE_FONT_REPEATED_REGISTER.
    if (!observers.empty()) {
        (void)reg->RegisterClient(observers[0]->AsObject(), bundleName, SAFE_FUZZ_USER_ID, baseToken);
    }
    (void)reg->IsClientRegistered(baseToken);
    (void)reg->GetClientCount();

    // Trigger FontClientDeathRecipient::OnRemoteDied -> OnClientDied for the first token.
    FontClientDeathRecipient recipient(baseToken);
    recipient.OnRemoteDied(nullptr);

    // Unregister remaining tokens to keep registry clean across iterations.
    for (int32_t i = 0; i <= MAX_SCOPE_FONT_APP_NUM; ++i) {
        (void)reg->UnregisterClient(baseToken + i);
    }
    reg->SetClientDiedCallback(nullptr);
}
} // namespace

void FontClientRegistryFuzz(const uint8_t *input, size_t size)
{
    if (input == nullptr || size < MIN_INPUT_SIZE) {
        return;
    }
    (void)GetEnv();
    auto reg = FontClientRegistry::GetInstance();
    if (reg == nullptr) {
        return;
    }
    uint8_t flags = input[0];
    size_t offset = sizeof(uint8_t);
    int32_t rawToken = 0;
    if (size - offset >= sizeof(int32_t)) {
        rawToken = NewInt32(input + offset, size - offset);
        offset += sizeof(int32_t);
    }
    int32_t safeOffset = (rawToken == INT32_MIN) ? 0 : (std::abs(rawToken) % TOKEN_MOD);
    int32_t baseToken = TOKEN_BASE + safeOffset;
    std::string raw = (offset < size) ? NewString(input + offset, size - offset) : "";
    std::string bundleName = SanitizeBundleName(raw);

    ExerciseErrorPaths(reg, bundleName, baseToken);
    ExerciseRegistrationAndDeath(reg, bundleName, baseToken, flags);
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *input, size_t size)
{
    FontClientRegistryFuzz(input, size);
    return 0;
}
} // namespace FontManager
} // namespace Global
} // namespace OHOS
