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

#ifndef GLOBAL_FONT_MANAGER_ANI_GLOBAL_REF_CLEANUP_H
#define GLOBAL_FONT_MANAGER_ANI_GLOBAL_REF_CLEANUP_H

#include "ani.h"

namespace OHOS {
namespace Global {
namespace FontManager {
// Defer deletion of an ANI global reference when the current thread cannot obtain
// an ani_env (e.g. during VM shutdown). Only the reference is queued (no ani_vm*
// is retained), and it is deleted by a later CleanupDeferredAniGlobalRefs() call
// on an ANI-attached thread.
void DeferAniGlobalRefDelete(ani_ref ref);

// Delete all deferred ANI global references. Must be called with a valid ani_env.
void CleanupDeferredAniGlobalRefs(ani_env *env);
} // namespace FontManager
} // namespace Global
} // namespace OHOS
#endif // GLOBAL_FONT_MANAGER_ANI_GLOBAL_REF_CLEANUP_H