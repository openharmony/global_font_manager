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
// Only the reference is queued; no ani_vm* is retained, so a destroyed VM cannot
// leave a dangling pointer in this queue. Deletion always uses the caller's env.
std::vector<ani_ref> g_pendingAniGlobalRefs;
std::mutex g_pendingAniGlobalRefsMutex;
} // namespace

void DeferAniGlobalRefDelete(ani_ref ref)
{
    if (ref == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_pendingAniGlobalRefsMutex);
    g_pendingAniGlobalRefs.push_back(ref);
}

void CleanupDeferredAniGlobalRefs(ani_env *env)
{
    if (env == nullptr) {
        return;
    }
    std::vector<ani_ref> refs;
    {
        std::lock_guard<std::mutex> lock(g_pendingAniGlobalRefsMutex);
        refs.swap(g_pendingAniGlobalRefs);
    }
    for (ani_ref ref : refs) {
        if (ref != nullptr) {
            env->GlobalReference_Delete(ref);
        }
    }
}
} // namespace FontManager
} // namespace Global
} // namespace OHOS