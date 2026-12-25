/*
 * Copyright (c) 2024-2025 Huawei Device Co., Ltd.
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

#include "font_manager_addon.h"

#include <atomic>

#include "font_define.h"
#include "font_hilog.h"
#include "font_manager_kits.h"
#include "font_client_observer_agent.h"
#include "js_data_migration_listener.h"

namespace OHOS {
namespace Global {
namespace FontManager {
using namespace AbilityRuntime;
namespace {
static const std::unordered_map<uint32_t, std::string> g_DataMigrationErrMsgMap = {
    {ERR_NO_PERMISSION, "Permission verification failed. The application does not "
        "have the permission required to call the API."},
    {ERR_NOT_SYSTEM_APP, "Permission verification failed. A non-system application calls a system API."},
    {ERR_DATA_MIGRATIONING, "Data migration is in progress."},
    {ERR_SYSTEM_ERROR, "Call failed due to system error."}
};
static const std::unordered_map<uint32_t, std::string> g_ScopeFontErrMsgMap = {
    {ERR_NO_PERMISSION, "Permission verification failed. The application does not "
        "have the permission required to call the API."},
    {ERR_NOT_SYSTEM_APP, "Permission verification failed. A non-system application calls a system API."},
    {ERR_INVALID_PARAM, "Parameter error."},
    {ERR_FILE_NOT_EXISTS, "The font does not exist."},
    {ERR_FILE_VERIFY_FAIL, "The font is not supported."},
    {ERR_COPY_FAIL, "Failed to copy the font file."},
    {ERR_INSTALLED_ALRADY, "The font file is installed."},
    {ERR_MAX_FILE_COUNT, "Exceeded the maximum number of installed files."},
    {ERR_INSTALL_FAIL, "The system ability works abnormally."},
    {ERR_UNINSTALL_FILE_NOT_EXISTS, "The font file does not exist."},
    {ERR_UNINSTALL_REMOVE_FAIL, "Failed to delete the font file."},
    {ERR_UNINSTALL_FAIL, "The system ability works abnormally."},
    {ERR_SYSTEM_ERROR, "Call failed due to system error."},
    {ERR_DATA_MIGRATIONING, "Data migration is in progress."},
    {ERR_SCOPE_FONT_NOT_FOUND, "The scope font is not found."},
    {ERR_SCOPE_FONT_REPEATED_REGISTER, "The font observer is already registered."},
    {ERR_SCOPE_FONT_EXCEED_REGISTER_LIMIT, "The maximum number of font observers has been reached."},
    {ERR_SCOPE_FONT_NOT_REGISTERED, "The font observer is not registered."}
};
static constexpr int32_t ARRAY_SUBCRIPTOR_ZERO = 0;
static constexpr int32_t ARGS_ZERO = 0;
static constexpr int32_t ARGS_SIZE_ONE = 1;
static constexpr int32_t ARGS_SIZE_TWO = 2;
}
FontManagerAddon::FontManagerAddon()
{
}
FontManagerAddon::~FontManagerAddon()
{
}

napi_value FontManagerAddonInit(napi_env env, napi_value exports)
{
    FONT_LOGI("FontManagerAddon::Init");
    if (env == nullptr || exports == nullptr) {
        FONT_LOGI("FontManagerAddon::Init env or exports is null.");
        return CreateJsUndefined(env);
    }
    std::unique_ptr<FontManagerAddon> JsCMManager = std::make_unique<FontManagerAddon>();
    napi_wrap(env, exports, JsCMManager.release(), FontManagerAddon::Finalizer, nullptr, nullptr);
    const char *moduleName = "FontManagerAddon";
    BindNativeFunction(env, exports, "installFont", moduleName, FontManagerAddon::InstallFont);
    BindNativeFunction(env, exports, "uninstallFont", moduleName, FontManagerAddon::UninstallFont);
    BindNativeFunction(env, exports, "dataMigration", moduleName, FontManagerAddon::DataMigration);
    BindNativeFunction(env, exports, "onFontObserver", moduleName, FontManagerAddon::OnFontObserver);
    BindNativeFunction(env, exports, "offFontObserver", moduleName, FontManagerAddon::OffFontObserver);
    BindNativeFunction(env, exports, "installScopeFont", moduleName, FontManagerAddon::InstallScopeFont);
    BindNativeFunction(env, exports, "uninstallScopeFont", moduleName, FontManagerAddon::UninstallScopeFont);
    BindNativeFunction(env, exports, "getFontScope", moduleName, FontManagerAddon::GetFontScope);
    napi_value fontScope = FontManagerAddon::CreateFontScopeEnum(env);
    napi_set_named_property(env, exports, "FontScope", fontScope);
    return CreateJsUndefined(env);
}

void FontManagerAddon::Finalizer(napi_env env, void* data, void* hint)
{
    FONT_LOGI("FontManagerAddon::Finalizer");
    FontManagerKits::GetInstance().OffFontObserver();
    std::unique_ptr<FontManagerAddon>(static_cast<FontManagerAddon*>(data));
    (void)hint;
    (void)env;
}

napi_value GetCallbackErrorCode(napi_env env, const int32_t errCode, const std::string &errMsg)
{
    napi_value error = nullptr;
    if (napi_create_object(env, &error) != napi_ok || error == nullptr) {
        FONT_LOGE("GetCallbackErrorCode: create error object failed");
        napi_get_undefined(env, &error);
        return error;
    }
    napi_value eCode = nullptr;
    if (napi_create_int32(env, errCode, &eCode) == napi_ok && eCode != nullptr) {
        napi_set_named_property(env, error, "code", eCode);
    }
    napi_value eMsg = nullptr;
    if (napi_create_string_utf8(env, errMsg.c_str(), NAPI_AUTO_LENGTH, &eMsg) == napi_ok && eMsg != nullptr) {
        napi_set_named_property(env, error, "message", eMsg);
    }
    return error;
}

void FontManagerAddon::Complete(napi_env env, napi_status status, void* data)
{
    if (data == nullptr) {
        return;
    }
    FontNapiCallback *fontNapiCallback = static_cast<FontNapiCallback*>(data);
    if (fontNapiCallback == nullptr) {
        return;
    }

    napi_value finalResult = nullptr;
    if (fontNapiCallback->isQuery_ && fontNapiCallback->success_) {
        napi_create_int32(env, fontNapiCallback->queryResult_, &finalResult);
    } else if (fontNapiCallback->isVoidResult_ && fontNapiCallback->success_) {
        napi_get_undefined(env, &finalResult);
    } else {
        napi_status ret = napi_create_int32(env, fontNapiCallback->errCode_, &finalResult);
        if (ret != napi_ok) {
            FONT_LOGE("create int result failed");
            fontNapiCallback->success_ = false;
        }
    }

    napi_value result[] = { nullptr, nullptr };
    if (fontNapiCallback->success_) {
        napi_get_undefined(env, &result[0]);
        result[1] = finalResult;
    } else {
        result[0] = GetCallbackErrorCode(env, fontNapiCallback->errCode_, fontNapiCallback->errMsg_.c_str());
        napi_get_undefined(env, &result[1]);
    }
    ProcessPromiseResult(env, fontNapiCallback, result);
    napi_delete_async_work(env, fontNapiCallback->work_);
    delete fontNapiCallback;
};

void FontManagerAddon::ProcessPromiseResult(napi_env env, FontNapiCallback *fontCallback, napi_value (&result)[2])
{
    if (fontCallback == nullptr) {
        return;
    }

    if (fontCallback->success_) {
        if (napi_resolve_deferred(env, fontCallback->deferred_, result[1]) != napi_ok) {
            FONT_LOGE("napi_resolve_deferred failed");
        }
    } else {
        if (napi_reject_deferred(env, fontCallback->deferred_, result[0]) != napi_ok) {
            FONT_LOGE("napi_reject_deferred failed");
        }
    }
}

static void RejectDeferredOnError(napi_env env, const std::unique_ptr<FontNapiCallback> &callback)
{
    if (callback == nullptr || callback->deferred_ == nullptr) {
        return;
    }
    napi_value error = GetCallbackErrorCode(env, ERR_SYSTEM_ERROR, "Call failed due to system error.");
    if (napi_reject_deferred(env, callback->deferred_, error) != napi_ok) {
        FONT_LOGE("RejectDeferredOnError: reject deferred failed");
    }
    callback->deferred_ = nullptr;
}

napi_value FontManagerAddon::GetResult(napi_env env, std::unique_ptr<FontNapiCallback> &callback,
    const std::string &name, napi_async_execute_callback execute)
{
    napi_value result = nullptr;
    if (callback == nullptr) {
        return result;
    }
    if (napi_create_promise(env, &callback->deferred_, &result) != napi_ok) {
        FONT_LOGE("Failed to create promise for %{public}s", name.c_str());
        return nullptr;
    }

    napi_value resource = nullptr;
    if (napi_create_string_utf8(env, name.c_str(), NAPI_AUTO_LENGTH, &resource) != napi_ok) {
        FONT_LOGE("Failed to create resource name for %{public}s", name.c_str());
        RejectDeferredOnError(env, callback);
        return result;
    }
    if (napi_create_async_work(env, nullptr, resource, execute, FontManagerAddon::Complete,
        static_cast<void*>(callback.get()), &callback->work_) != napi_ok) {
        FONT_LOGE("Failed to create async work for %{public}s", name.c_str());
        RejectDeferredOnError(env, callback);
        return result;
    }
    if (napi_queue_async_work_with_qos(env, callback->work_, napi_qos_user_initiated) != napi_ok) {
        FONT_LOGE("Failed to queue async work for %{public}s", name.c_str());
        napi_delete_async_work(env, callback->work_);
        callback->work_ = nullptr;
        RejectDeferredOnError(env, callback);
        return result;
    }
    callback.release();
    return result;
}
 
auto installFontFunc = [](napi_env env, void* data) {
    if (data == nullptr) {
        return;
    }

    FontNapiCallback *callback = static_cast<FontNapiCallback*>(data);
    if (callback->value_.empty()) {
        callback->SetErrorMsg("The font does not exist.", ERR_FILE_NOT_EXISTS);
        return;
    }
    int ret = FontManagerKits::GetInstance().InstallFont(callback->value_, callback->errCode_);
    if (ret != ERR_OK) {
        callback->SetErrorMsg("The system ability works abnormally.", ERR_INSTALL_FAIL);
    }
    if (callback->errCode_ != ERR_OK) {
        std::string msg = "";
        switch (callback->errCode_) {
            case ERR_NO_PERMISSION :
                msg = "Permission verification failed. The application does not "
                    "have the permission required to call the API.";
                break;
            case ERR_NOT_SYSTEM_APP :
                msg = "Permission verification failed. A non-system application calls a system API.";
                break;
            case ERR_FILE_NOT_EXISTS :
                msg = "The font does not exist.";
                break;
            case ERR_FILE_VERIFY_FAIL :
                msg = "The font is not supported.";
                break;
            case ERR_COPY_FAIL :
                msg = "Failed to copy the font file.";
                break;
            case ERR_INSTALLED_ALRADY :
                msg = "The font file is installed.";
                break;
            case ERR_MAX_FILE_COUNT :
                msg = "Exceeded the maximum number of installed files.";
                break;
            case ERR_INSTALL_FAIL :
                msg = "The system ability works abnormally.";
                break;
            default:
                msg = "Other error.";
        }
        callback->SetErrorMsg(msg, callback->errCode_);
    }
    return;
};

napi_value FontManagerAddon::InstallFont(napi_env env, napi_callback_info info)
{
    return ProcessFontByValue(env, info, "InstallFont", installFontFunc);
}

auto uninstallFontFunc = [](napi_env env, void* data) {
    if (data == nullptr) {
        return;
    }

    FontNapiCallback *callback = static_cast<FontNapiCallback*>(data);
    if (callback->value_.empty()) {
        callback->SetErrorMsg("The font file does not exist.", ERR_UNINSTALL_FILE_NOT_EXISTS);
        return;
    }
    int ret = FontManagerKits::GetInstance().UninstallFont(callback->value_, callback->errCode_);
    if (ret != ERR_OK) {
        callback->SetErrorMsg("The system ability works abnormally.", ERR_UNINSTALL_FAIL);
    }
    if (callback->errCode_ != ERR_OK) {
        std::string msg = "";
        switch (callback->errCode_) {
            case ERR_NO_PERMISSION :
                msg = "Permission verification failed. The application does not "
                    "have the permission required to call the API.";
                break;
            case ERR_NOT_SYSTEM_APP :
                msg = "Permission verification failed. A non-system application calls a system API.";
                break;
            case ERR_UNINSTALL_FILE_NOT_EXISTS :
                msg = "The font file does not exist.";
                break;
            case ERR_UNINSTALL_REMOVE_FAIL :
                msg = "Failed to delete the font file.";
                break;
            case ERR_UNINSTALL_FAIL :
                msg = "The system ability works abnormally.";
                break;
            default:
                msg = "Other error.";
        }
        callback->SetErrorMsg(msg, callback->errCode_);
    }
    return;
};

napi_value FontManagerAddon::UninstallFont(napi_env env, napi_callback_info info)
{
    return ProcessFontByValue(env, info, "UninstallFont", uninstallFontFunc);
}

napi_value FontManagerAddon::ProcessFontByValue(
    napi_env env, napi_callback_info info, const std::string &name, napi_async_execute_callback execute)
{
    FONT_LOGI("ProcessFontByValue, func:%{public}s", name.c_str());
    size_t argc = ARGS_SIZE_ONE;
    napi_value argv[ARGS_SIZE_ONE] = {nullptr};
    napi_value thisVar = nullptr;
    void *data = nullptr;
    if (napi_get_cb_info(env, info, &argc, argv, &thisVar, &data) != napi_ok) {
        argc = 0;
    }
    std::unique_ptr<FontNapiCallback> callback = std::make_unique<FontNapiCallback>();
    callback->value_ = GetResNameOrPath(env, argc, argv);
    FONT_LOGD("ProcessFontByValue callback->value_= %{public}s", callback->value_.c_str());
    return GetResult(env, callback, name, execute);
}

std::string FontManagerAddon::GetResNameOrPath(napi_env env, size_t argc, napi_value *argv)
{
    if (argc == 0 || argv == nullptr) {
        return "";
    }

    napi_valuetype valuetype = napi_undefined;
    if (napi_typeof(env, argv[ARRAY_SUBCRIPTOR_ZERO], &valuetype) != napi_ok || valuetype != napi_string) {
        FONT_LOGE("Invalid param, not string");
        return "";
    }
    size_t len = 0;
    napi_status status = napi_get_value_string_utf8(
        env, argv[ARRAY_SUBCRIPTOR_ZERO], nullptr, ARRAY_SUBCRIPTOR_ZERO, &len);
    if (status != napi_ok) {
        FONT_LOGE("Failed to get font path length");
        return "";
    }
    std::vector<char> buf(len + 1);
    status = napi_get_value_string_utf8(env, argv[ARRAY_SUBCRIPTOR_ZERO], buf.data(), len + 1, &len);
    if (status != napi_ok) {
        FONT_LOGE("Failed to get font file path");
        return "";
    }
    return buf.data();
}

napi_value FontManagerAddon::DataMigration(napi_env env, napi_callback_info info)
{
    GET_NAPI_INFO_AND_CALL(env, info, FontManagerAddon, DataMigrationInner);
}

napi_value FontManagerAddon::DataMigrationInner(napi_env env, AbilityRuntime::NapiCallbackInfo& info)
{
    FONT_LOGI("FontManagerAddon DataMigrationInner enter.");
    if (info.argc != ARGS_SIZE_ONE) {
        FONT_LOGE("Argc is invalid:%{public}zu", info.argc);
        napi_throw(env, CreateJsError(env, static_cast<int32_t>(ERR_INVALID_PARAM)));
        return CreateJsUndefined(env);
    }
    napi_value value = info.argv[ARGS_ZERO];
    napi_valuetype valuetype = napi_undefined;
    napi_status ret = napi_typeof(env, value, &valuetype);
    if (ret != napi_ok || valuetype != napi_object) {
        FONT_LOGE("Callback(info->argv[0]) is not object.");
        napi_throw(env, CreateJsError(env, static_cast<int32_t>(ERR_INVALID_PARAM)));
        return CreateJsUndefined(env);
    }
    napi_value onHeartBeatValue = nullptr;
    NAPI_CALL(env, napi_get_named_property(env, value, "onHeartBeat", &onHeartBeatValue));
    auto heartBeatCallback = std::make_shared<JsFuncRefHolder>(env, onHeartBeatValue);
    napi_value onProgressValue = nullptr;
    NAPI_CALL(env, napi_get_named_property(env, value, "onProgress", &onProgressValue));
    auto progressCallback = std::make_shared<JsFuncRefHolder>(env, onProgressValue);
    napi_value onResultValue = nullptr;
    NAPI_CALL(env, napi_get_named_property(env, value, "onResult", &onResultValue));
    auto resultCallback = std::make_shared<JsFuncRefHolder>(env, onResultValue);
    auto listener = std::make_shared<JsDataMigrationListener>(env, heartBeatCallback, progressCallback,
        resultCallback);
    int32_t result = FontManagerKits::GetInstance().DataMigration(std::move(listener));
    if (result != ERR_OK) {
        napi_throw(env, CreateJsError(env, result, GetDataMigrationErrMsg(result)));
        return CreateJsUndefined(env);
    } else {
        napi_value ret = nullptr;
        napi_create_int32(env, result, &ret);
        return ret;
    }
}

std::string FontManagerAddon::GetDataMigrationErrMsg(int32_t errCode)
{
    auto it = g_DataMigrationErrMsgMap.find(errCode);
    if (it != g_DataMigrationErrMsgMap.end()) {
        return g_DataMigrationErrMsgMap.at(errCode);
    }
    return g_DataMigrationErrMsgMap.at(ERR_SYSTEM_ERROR);
}

static std::string GetScopeFontErrMsg(int32_t errCode)
{
    auto it = g_ScopeFontErrMsgMap.find(errCode);
    if (it != g_ScopeFontErrMsgMap.end()) {
        return g_ScopeFontErrMsgMap.at(errCode);
    }
    return g_ScopeFontErrMsgMap.at(ERR_SYSTEM_ERROR);
}

napi_value FontManagerAddon::CreateFontScopeEnum(napi_env env)
{
    napi_value result = nullptr;
    if (napi_create_object(env, &result) != napi_ok || result == nullptr) {
        FONT_LOGE("CreateFontScopeEnum: create object failed");
        return CreateJsUndefined(env);
    }
    napi_value appVal = nullptr;
    napi_value sessionVal = nullptr;
    if (napi_create_int32(env, FONT_SCOPE_APP, &appVal) == napi_ok && appVal != nullptr) {
        napi_set_named_property(env, result, "APP", appVal);
    }
    if (napi_create_int32(env, FONT_SCOPE_SESSION, &sessionVal) == napi_ok && sessionVal != nullptr) {
        napi_set_named_property(env, result, "SESSION", sessionVal);
    }
    return result;
}

// TSFN context: holds the threadsafe function handle.
// Destructor releases the agent's reference so the TSFN is freed
// only after both the env cleanup hook and the agent release it.
struct FontObserverTsfnCtx {
    // Written by the env cleanup thread and read by the death-callback binder thread.
    std::atomic<napi_threadsafe_function> tsfn {nullptr};
    ~FontObserverTsfnCtx()
    {
        // Claim the handle atomically so the env cleanup hook and the agent never
        // release the same TSFN twice.
        napi_threadsafe_function handle = tsfn.exchange(nullptr, std::memory_order_acq_rel);
        if (handle != nullptr) {
            napi_release_threadsafe_function(handle, napi_tsfn_release);
        }
    }
};

// Heap-allocated wrapper passed to napi_add_env_cleanup_hook.
// Holds a shared_ptr so the cleanup callback always has a valid context.
struct FontObserverCleanupData {
    std::shared_ptr<FontObserverTsfnCtx> ctx;
};

// Called on the JS thread by NAPI with a guaranteed-valid env.
static void FontObserverTsfnCallJs(napi_env env, napi_value jsCb, void* /*context*/, void* /*data*/)
{
    if (env == nullptr || jsCb == nullptr) {
        return;
    }
    napi_call_function(env, nullptr, jsCb, 0, nullptr, nullptr);
}

// Env cleanup: aborts the TSFN and frees the heap-allocated wrapper.
// Must be a named function so napi_remove_env_cleanup_hook can match it.
static void FontObserverEnvCleanup(void* data)
{
    auto* p = static_cast<FontObserverCleanupData*>(data);
    if (p->ctx) {
        // napi_tsfn_abort destroys the TSFN regardless of the remaining thread
        // count. Claim it atomically so ~FontObserverTsfnCtx and the agent
        // callback cannot release/use an already-destroyed handle.
        napi_threadsafe_function handle = p->ctx->tsfn.exchange(nullptr, std::memory_order_acq_rel);
        if (handle != nullptr) {
            napi_release_threadsafe_function(handle, napi_tsfn_abort);
        }
    }
    delete p;
}

// Parse and validate the onServiceDied callback from JS args.
static bool ParseOnServiceDiedCallback(napi_env env, napi_callback_info info, napi_value& onDied)
{
    size_t argc = ARGS_SIZE_ONE;
    napi_value argv[ARGS_SIZE_ONE] = {nullptr};
    napi_value thisVar = nullptr;
    void *data = nullptr;
    if (napi_get_cb_info(env, info, &argc, argv, &thisVar, &data) != napi_ok || argc != ARGS_SIZE_ONE) {
        napi_throw(env, CreateJsError(env, ERR_INVALID_PARAM, GetScopeFontErrMsg(ERR_INVALID_PARAM)));
        return false;
    }
    napi_valuetype argType = napi_undefined;
    if (napi_typeof(env, argv[ARRAY_SUBCRIPTOR_ZERO], &argType) != napi_ok || argType != napi_object) {
        napi_throw(env, CreateJsError(env, ERR_INVALID_PARAM, GetScopeFontErrMsg(ERR_INVALID_PARAM)));
        return false;
    }
    if (napi_get_named_property(env, argv[ARRAY_SUBCRIPTOR_ZERO], "onServiceDied", &onDied) != napi_ok) {
        napi_throw(env, CreateJsError(env, ERR_INVALID_PARAM, GetScopeFontErrMsg(ERR_INVALID_PARAM)));
        return false;
    }
    napi_valuetype type = napi_undefined;
    if (napi_typeof(env, onDied, &type) != napi_ok || type != napi_function) {
        napi_throw(env, CreateJsError(env, ERR_INVALID_PARAM, GetScopeFontErrMsg(ERR_INVALID_PARAM)));
        return false;
    }
    return true;
}

static napi_threadsafe_function CreateObserverTsfn(napi_env env, napi_value onDied)
{
    napi_value workName = nullptr;
    if (napi_create_string_utf8(env, "FontServiceDied", NAPI_AUTO_LENGTH, &workName) != napi_ok) {
        FONT_LOGE("OnFontObserver: create workName failed");
        return nullptr;
    }
    napi_threadsafe_function newTsfn = nullptr;
    napi_status status = napi_create_threadsafe_function(
        env, onDied, nullptr, workName, 0, 1,
        nullptr, nullptr, nullptr,
        FontObserverTsfnCallJs, &newTsfn);
    if (status != napi_ok || newTsfn == nullptr) {
        FONT_LOGE("OnFontObserver: napi_create_threadsafe_function failed: %{public}d", status);
        return nullptr;
    }
    if (napi_acquire_threadsafe_function(newTsfn) != napi_ok) {
        FONT_LOGE("OnFontObserver: napi_acquire_threadsafe_function failed");
        napi_release_threadsafe_function(newTsfn, napi_tsfn_release);
        return nullptr;
    }
    return newTsfn;
}

// Create TSFN from the JS callback, acquire an extra reference, and build
// the death-recipient agent. Returns nullptr on failure (error already thrown).
static sptr<FontClientObserverAgent> CreateFontObserverAgent(
    napi_env env, napi_value onDied, std::shared_ptr<FontObserverTsfnCtx>& outCtx)
{
    napi_threadsafe_function newTsfn = CreateObserverTsfn(env, onDied);
    if (newTsfn == nullptr) {
        napi_throw(env, CreateJsError(env, ERR_SYSTEM_ERROR, GetScopeFontErrMsg(ERR_SYSTEM_ERROR)));
        return nullptr;
    }
    outCtx = std::make_shared<FontObserverTsfnCtx>();
    outCtx->tsfn = newTsfn;
    auto agent = sptr<FontClientObserverAgent>::MakeSptr(
        [ctx = outCtx]() {
            // The env cleanup hook may have already claimed and destroyed the TSFN.
            napi_threadsafe_function handle = ctx->tsfn.load(std::memory_order_acquire);
            if (handle == nullptr) {
                return;
            }
            napi_status s = napi_call_threadsafe_function(handle, nullptr, napi_tsfn_nonblocking);
            if (s != napi_ok && s != napi_closing) {
                FONT_LOGE("OnFontObserver: napi_call_threadsafe_function failed: %{public}d", s);
            }
        });
    if (agent == nullptr) {
        napi_release_threadsafe_function(newTsfn, napi_tsfn_release);
        napi_release_threadsafe_function(newTsfn, napi_tsfn_release);
        outCtx->tsfn = nullptr;
        napi_throw(env, CreateJsError(env, ERR_SYSTEM_ERROR, GetScopeFontErrMsg(ERR_SYSTEM_ERROR)));
        return nullptr;
    }
    return agent;
}

napi_value FontManagerAddon::OnFontObserver(napi_env env, napi_callback_info info)
{
    napi_value onDied = nullptr;
    if (!ParseOnServiceDiedCallback(env, info, onDied)) {
        return CreateJsUndefined(env);
    }
    std::shared_ptr<FontObserverTsfnCtx> ctx;
    auto agent = CreateFontObserverAgent(env, onDied, ctx);
    if (agent == nullptr) {
        return CreateJsUndefined(env);
    }
    auto* cleanupData = new (std::nothrow) FontObserverCleanupData{ctx};
    if (cleanupData == nullptr) {
        FONT_LOGE("OnFontObserver: alloc cleanupData failed");
        napi_threadsafe_function handle = ctx->tsfn.exchange(nullptr, std::memory_order_acq_rel);
        if (handle != nullptr) {
            napi_release_threadsafe_function(handle, napi_tsfn_abort);
        }
        napi_throw(env, CreateJsError(env, ERR_SYSTEM_ERROR, GetScopeFontErrMsg(ERR_SYSTEM_ERROR)));
        return CreateJsUndefined(env);
    }
    napi_status hookStatus = napi_add_env_cleanup_hook(env, FontObserverEnvCleanup, cleanupData);
    if (hookStatus != napi_ok) {
        FONT_LOGE("OnFontObserver: napi_add_env_cleanup_hook failed: %{public}d", hookStatus);
        FontObserverEnvCleanup(cleanupData);
        napi_throw(env, CreateJsError(env, ERR_SYSTEM_ERROR, GetScopeFontErrMsg(ERR_SYSTEM_ERROR)));
        return CreateJsUndefined(env);
    }
    int32_t ret = FontManagerKits::GetInstance().OnFontObserver(agent);
    if (ret != ERR_OK) {
        if (napi_remove_env_cleanup_hook(env, FontObserverEnvCleanup, cleanupData) == napi_ok) {
            FontObserverEnvCleanup(cleanupData);
        }
        napi_throw(env, CreateJsError(env, ret, GetScopeFontErrMsg(ret)));
        return CreateJsUndefined(env);
    }
    return CreateJsUndefined(env);
}

napi_value FontManagerAddon::OffFontObserver(napi_env env, napi_callback_info info)
{
    int32_t ret = FontManagerKits::GetInstance().OffFontObserver();
    if (ret != ERR_OK) {
        napi_throw(env, CreateJsError(env, ret, GetScopeFontErrMsg(ret)));
        return CreateJsUndefined(env);
    }
    return CreateJsUndefined(env);
}

napi_value FontManagerAddon::ProcessScopeFont(napi_env env, napi_callback_info info,
    const std::string &name, napi_async_execute_callback execute, bool hasScopeArg)
{
    size_t argc = hasScopeArg ? ARGS_SIZE_TWO : ARGS_SIZE_ONE;
    napi_value argv[ARGS_SIZE_TWO] = {nullptr, nullptr};
    napi_value thisVar = nullptr;
    void *data = nullptr;
    if (napi_get_cb_info(env, info, &argc, argv, &thisVar, &data) != napi_ok) {
        argc = 0;
    }
    std::unique_ptr<FontNapiCallback> callback = std::make_unique<FontNapiCallback>();
    callback->isVoidResult_ = true;
    callback->value_ = GetResNameOrPath(env, argc, argv);
    if (callback->value_.empty() && argc > 0) {
        callback->SetErrorMsg(GetScopeFontErrMsg(ERR_INVALID_PARAM), ERR_INVALID_PARAM);
    }
    if (hasScopeArg && argc >= ARGS_SIZE_TWO) {
        napi_valuetype type = napi_undefined;
        if (napi_typeof(env, argv[ARGS_SIZE_ONE], &type) == napi_ok && type == napi_number) {
            napi_get_value_int32(env, argv[ARGS_SIZE_ONE], &callback->scope_);
        }
    }
    return GetResult(env, callback, name, execute);
}

napi_value FontManagerAddon::InstallScopeFont(napi_env env, napi_callback_info info)
{
    auto execute = [](napi_env env, void* data) {
        auto *callback = static_cast<FontNapiCallback*>(data);
        if (callback == nullptr || callback->value_.empty()) {
            if (callback) callback->SetErrorMsg(GetScopeFontErrMsg(ERR_INVALID_PARAM), ERR_INVALID_PARAM);
            return;
        }
        int32_t outValue = 0;
        int32_t ret = FontManagerKits::GetInstance().InstallScopeFont(
            callback->value_, callback->scope_, outValue);
        if (ret != ERR_OK) {
            callback->SetErrorMsg(GetScopeFontErrMsg(ret), ret);
        } else if (outValue != ERR_OK) {
            callback->SetErrorMsg(GetScopeFontErrMsg(outValue), outValue);
        }
    };
    return ProcessScopeFont(env, info, "InstallScopeFont", execute, true);
}

napi_value FontManagerAddon::UninstallScopeFont(napi_env env, napi_callback_info info)
{
    auto execute = [](napi_env env, void* data) {
        auto *callback = static_cast<FontNapiCallback*>(data);
        if (callback == nullptr || callback->value_.empty()) {
            if (callback) callback->SetErrorMsg(GetScopeFontErrMsg(ERR_INVALID_PARAM), ERR_INVALID_PARAM);
            return;
        }
        int32_t outValue = 0;
        int32_t ret = FontManagerKits::GetInstance().UninstallScopeFont(callback->value_, outValue);
        if (ret != ERR_OK) {
            callback->SetErrorMsg(GetScopeFontErrMsg(ret), ret);
        } else if (outValue != ERR_OK) {
            callback->SetErrorMsg(GetScopeFontErrMsg(outValue), outValue);
        }
    };
    return ProcessScopeFont(env, info, "UninstallScopeFont", execute, false);
}

napi_value FontManagerAddon::ProcessScopeFontQuery(napi_env env, napi_callback_info info,
    const std::string &name, napi_async_execute_callback execute)
{
    size_t argc = ARGS_SIZE_ONE;
    napi_value argv[ARGS_SIZE_ONE] = {nullptr};
    napi_value thisVar = nullptr;
    void *data = nullptr;
    if (napi_get_cb_info(env, info, &argc, argv, &thisVar, &data) != napi_ok) {
        argc = 0;
    }
    std::unique_ptr<FontNapiCallback> callback = std::make_unique<FontNapiCallback>();
    callback->isQuery_ = true;
    callback->value_ = GetResNameOrPath(env, argc, argv);
    if (callback->value_.empty() && argc > 0) {
        callback->SetErrorMsg(GetScopeFontErrMsg(ERR_INVALID_PARAM), ERR_INVALID_PARAM);
    }
    return GetResult(env, callback, name, execute);
}

napi_value FontManagerAddon::GetFontScope(napi_env env, napi_callback_info info)
{
    auto execute = [](napi_env env, void* data) {
        auto *callback = static_cast<FontNapiCallback*>(data);
        if (callback == nullptr || callback->value_.empty()) {
            if (callback) callback->SetErrorMsg(GetScopeFontErrMsg(ERR_INVALID_PARAM), ERR_INVALID_PARAM);
            return;
        }
        int32_t outValue = 0;
        int32_t ret = FontManagerKits::GetInstance().GetFontScope(callback->value_, outValue);
        if (ret != ERR_OK) {
            callback->SetErrorMsg(GetScopeFontErrMsg(ret), ret);
        } else {
            callback->queryResult_ = outValue;
        }
    };
    return ProcessScopeFontQuery(env, info, "GetFontScope", execute);
}
} // namespace FontManager
} // namespace Global
} // namespace OHOS