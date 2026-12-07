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

#include "ani_global_ref_cleanup.h"

#include <mutex>
#include <vector>

namespace OHOS {
namespace Global {
namespace FontManager {
namespace {
struct PendingAniGlobalRef {
    ani_vm *vm;
    ani_ref ref;
};

std::vector<PendingAniGlobalRef> g_pendingAniGlobalRefs;
std::mutex g_pendingAniGlobalRefsMutex;
} // namespace

void DeferAniGlobalRefDelete(ani_vm *vm, ani_ref ref)
{
    if (vm == nullptr || ref == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_pendingAniGlobalRefsMutex);
    g_pendingAniGlobalRefs.push_back({vm, ref});
}

void CleanupDeferredAniGlobalRefs(ani_env *env)
{
    if (env == nullptr) {
        return;
    }
    std::vector<PendingAniGlobalRef> refs;
    {
        std::lock_guard<std::mutex> lock(g_pendingAniGlobalRefsMutex);
        refs.swap(g_pendingAniGlobalRefs);
    }
    for (const auto &item : refs) {
        if (item.vm == nullptr || item.ref == nullptr) {
            continue;
        }
        ani_env *refEnv = nullptr;
        if (item.vm->GetEnv(ANI_VERSION_1, &refEnv) == ANI_OK && refEnv != nullptr) {
            refEnv->GlobalReference_Delete(item.ref);
        }
    }
}
} // namespace FontManager
} // namespace Global
} // namespace OHOS