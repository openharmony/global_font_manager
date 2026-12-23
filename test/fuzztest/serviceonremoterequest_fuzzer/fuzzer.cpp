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

#include <cstdint>
#include <string>
#include <vector>

#include "fuzz_data.h"
#include "font_define.h"
#include "font_hilog.h"
#include "font_manager_server.h"
#include "message_option.h"
#include "message_parcel.h"
#include "permission_common.h"

namespace OHOS {
namespace Global {
namespace FontManager {
namespace {
// IFontService defines 11 IPC methods (codes 1..11); modulo 13 also exercises
// invalid code 0 and out-of-range code 12.
constexpr uint32_t MAX_IPC_CODE_RANGE = 13;
constexpr size_t HEADER_SIZE = 2;
constexpr uint8_t VALID_DESCRIPTOR_BIT = 0x01;
constexpr uint8_t GRANT_PERM_BIT = 0x02;

sptr<FontManagerServer> GetFontManagerServer()
{
    static sptr<FontManagerServer> server = new (std::nothrow) FontManagerServer(FONT_SA_ID, false);
    return server;
}
} // namespace

void ServiceOnRemoteRequestFuzz(const uint8_t *input, size_t size)
{
    if (input == nullptr || size < HEADER_SIZE) {
        return;
    }
    auto server = GetFontManagerServer();
    if (server == nullptr) {
        FONT_LOGE("Server is null");
        return;
    }

    uint8_t flags = input[0];
    uint32_t code = static_cast<uint32_t>(input[1]) % MAX_IPC_CODE_RANGE;

    PermissionCommon::ResetUid();
    if ((flags & GRANT_PERM_BIT) == 0) {
        PermissionCommon::RemovePermission();
    } else {
        PermissionCommon::GrantPermission({
            "ohos.permission.MANAGE_LOCAL_ACCOUNTS",
            "ohos.permission.UPDATE_FONT",
            "ohos.permission.UPDATE_SCOPE_FONT",
        });
        PermissionCommon::SetUid();
    }

    MessageParcel data;
    MessageParcel reply;
    MessageOption option;
    if ((flags & VALID_DESCRIPTOR_BIT) != 0) {
        data.WriteInterfaceToken(FontServiceStub::GetDescriptor());
    } else {
        data.WriteInterfaceToken(u"invalid.font.service.descriptor");
    }
    if (size > HEADER_SIZE) {
        data.WriteBuffer(input + HEADER_SIZE, size - HEADER_SIZE);
    }
    data.RewindRead(0);

    (void)server->OnRemoteRequest(code, data, reply, option);
    PermissionCommon::ResetTokenAndUid();
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *input, size_t size)
{
    ServiceOnRemoteRequestFuzz(input, size);
    return 0;
}
} // namespace FontManager
} // namespace Global
} // namespace OHOS
