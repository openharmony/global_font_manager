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
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include "font_define.h"
#include "font_manager_utils.h"
#include "fuzz_data.h"
#include "hisysevent_adapter.h"
#include "idata_migration_callback.h"
#include "idata_migration_callback_event.h"
#include "iremote_stub.h"
#include "permission_common.h"
#include "singleton.h"

// Grant access to private DataMigrationManager helpers for isolated in-process fuzzing.
#define private public
#include "data_migration_manager.h"
#undef private

namespace OHOS {
namespace Global {
namespace FontManager {
namespace {
constexpr size_t MIN_INPUT_SIZE = 4;
constexpr size_t MAX_PAYLOAD_LEN = 2048;
constexpr int32_t SAFE_FUZZ_USER_ID = 99998;
constexpr int32_t MISSING_USER_ID = 99997;
constexpr uint32_t LARGE_TOTAL_COUNT = 250;
constexpr uint32_t SMALL_TOTAL_COUNT = 50;
constexpr uint32_t HEARTBEAT_START_WAIT_MS = 10;
constexpr uint8_t NULL_CALLBACK_BIT = 0x01;
constexpr uint8_t EMPTY_USERS_BIT = 0x02;

class FuzzMigrationCallback : public IRemoteStub<IDataMigrationCallback> {
public:
    ErrCode Handle(const EventData &eventData) override
    {
        (void)eventData;
        return ERR_OK;
    }
};

void WriteBytesFile(const std::string &path, const uint8_t *data, size_t len)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return;
    }
    if (data != nullptr && len > 0) {
        out.write(reinterpret_cast<const char *>(data), static_cast<std::streamsize>(len));
    } else {
        const char fallback[] = "fuzz";
        out.write(fallback, sizeof(fallback) - 1);
    }
}

struct MigrationEnvGuard {
    std::string userRoot;
    std::string installPath;
    std::string workDir;

    MigrationEnvGuard()
    {
        userRoot = INSTALL_PATH_PREFIX + std::to_string(SAFE_FUZZ_USER_ID);
        installPath = userRoot + INSTALL_PATH_SUFFIX;
        workDir = "/data/local/tmp/font_migrate_fuzz_" + std::to_string(getpid()) + "/";
        std::error_code ec;
        std::filesystem::create_directories(installPath, ec);
        std::filesystem::create_directories(workDir, ec);
        PermissionCommon::GrantPermission({ "ohos.permission.MANAGE_LOCAL_ACCOUNTS" });
    }

    ~MigrationEnvGuard()
    {
        auto mgr = DataMigrationManager::GetInstance();
        if (mgr != nullptr) {
            mgr->isDataMigrationing_ = false;
            if (mgr->heartBeatThread_.joinable()) {
                mgr->heartBeatThread_.join();
            }
            mgr->callback_ = nullptr;
        }
        PermissionCommon::ResetTokenAndUid();
        std::error_code ec;
        std::filesystem::remove_all(workDir, ec);
        std::filesystem::remove_all(userRoot, ec);
    }
};

const MigrationEnvGuard &GetEnv()
{
    static MigrationEnvGuard env;
    return env;
}

// Runs StartHeartBeatTask once per process and immediately stops/joins the
// thread so heartbeat paths are covered without adding 1s latency per iteration.
void ExerciseHeartBeatOnce(const std::shared_ptr<DataMigrationManager> &mgr,
    const sptr<IDataMigrationCallback> &cb)
{
    static bool done = false;
    if (done || mgr == nullptr) {
        return;
    }
    done = true;
    mgr->callback_ = cb;
    mgr->isDataMigrationing_ = true;
    mgr->StartHeartBeatTask();
    std::this_thread::sleep_for(std::chrono::milliseconds(HEARTBEAT_START_WAIT_MS));
    mgr->isDataMigrationing_ = false;
    if (mgr->heartBeatThread_.joinable()) {
        mgr->heartBeatThread_.join();
    }
    mgr->callback_ = nullptr;
}

void ExerciseProgressAndEvents(const std::shared_ptr<DataMigrationManager> &mgr,
    const sptr<IDataMigrationCallback> &cb, const uint8_t *input, size_t size)
{
    uint8_t flags = input[0];
    uint32_t rawIdx = static_cast<uint32_t>(NewInt32(input + 1, size - 1));
    uint32_t smallIdx = rawIdx % SMALL_TOTAL_COUNT;
    uint32_t largeIdx = rawIdx % LARGE_TOTAL_COUNT;
    uint32_t idSize = static_cast<uint32_t>(input[1]);
    int32_t resultCode = static_cast<int32_t>(input[MIN_INPUT_SIZE - 1]);

    mgr->callback_ = ((flags & NULL_CALLBACK_BIT) != 0) ? nullptr : cb;
    (void)mgr->IsShouldUpdateProgress(smallIdx, SMALL_TOTAL_COUNT);
    (void)mgr->IsShouldUpdateProgress(largeIdx, LARGE_TOTAL_COUNT);
    mgr->EventDataProgress(0, SMALL_TOTAL_COUNT, idSize);
    mgr->EventDataProgress(largeIdx, LARGE_TOTAL_COUNT, idSize);
    mgr->EventDataResult(resultCode);
    mgr->EventDataHeartBeat();
    mgr->callback_ = nullptr;
}

void ExerciseIsolatedCopyAndConfig(const std::shared_ptr<DataMigrationManager> &mgr,
    const MigrationEnvGuard &env, const uint8_t *payload, size_t payloadSize)
{
    mgr->userIds_ = { MISSING_USER_ID };
    (void)mgr->CheckAllUserDir();

    mgr->userIds_ = { SAFE_FUZZ_USER_ID };
    (void)mgr->CheckAllUserDir();
    FontManagerUtils::DeleteDir(env.installPath + TEMP_FILE, true);
    (void)mgr->InitDataMigrationTempDir();
    (void)mgr->InitDataMigrationTempDir();

    std::string srcFile = env.workDir + "mig_item.ttf";
    std::string destFile = env.installPath + "mig_item.ttf";
    size_t writeLen = std::min(payloadSize, MAX_PAYLOAD_LEN);
    WriteBytesFile(srcFile, payload, writeLen);

    (void)FontManagerUtils::RemoveFile(destFile);
    (void)mgr->CopyFileForDataMigration(env.workDir + "missing.ttf", SAFE_FUZZ_USER_ID);
    (void)mgr->CopyFileForDataMigration(srcFile, SAFE_FUZZ_USER_ID);
    // Second copy hits already-exists fast path.
    (void)mgr->CopyFileForDataMigration(srcFile, SAFE_FUZZ_USER_ID);
    (void)FontManagerUtils::RemoveFile(destFile);

    // StartOneFileCopyTask copies to userIds_ and removes srcFile.
    (void)mgr->StartOneFileCopyTask(srcFile);
    (void)FontManagerUtils::RemoveFile(destFile);

    {
        std::ofstream cfgOut(env.installPath + FONT_CONFIG_FILE, std::ios::trunc);
        if (cfgOut.is_open()) {
            cfgOut << "{\"fontlist\":[],\"version\":1}";
        }
    }
    mgr->CheckAndUpdateAllFontRecord();
}

void ExerciseMigrationEntryAndHisysevent(const std::shared_ptr<DataMigrationManager> &mgr,
    const sptr<IDataMigrationCallback> &cb, const MigrationEnvGuard &env, uint8_t flags, int32_t resultCode)
{
    // Exercise concurrent re-entrancy guard without blocking.
    mgr->isDataMigrationing_ = true;
    mgr->DataMigration(cb);
    mgr->isDataMigrationing_ = false;

    // When INSTALL_PATH_APP is empty, DataMigration completes quickly in-process.
    if (FontManagerUtils::CheckPathExist(INSTALL_PATH_APP)) {
        std::error_code ec;
        bool isEmpty = std::filesystem::is_empty(INSTALL_PATH_APP, ec);
        if (!ec && isEmpty) {
            mgr->DataMigration(cb);
        }
    } else {
        mgr->DataMigration(cb);
    }

    auto adapter = HisyseventAdapter::GetInstance();
    if (adapter != nullptr) {
        (void)adapter->CollectUserDataSize(env.installPath);
        std::vector<int32_t> users = ((flags & EMPTY_USERS_BIT) != 0)
            ? std::vector<int32_t>{}
            : std::vector<int32_t>{ SAFE_FUZZ_USER_ID };
        (void)adapter->CollectDataMigrationState(users, resultCode);
    }
}
} // namespace

void DataMigrationManagerFuzz(const uint8_t *input, size_t size)
{
    if (input == nullptr || size < MIN_INPUT_SIZE) {
        return;
    }
    const auto &env = GetEnv();
    auto mgr = DataMigrationManager::GetInstance();
    sptr<IDataMigrationCallback> cb = new (std::nothrow) FuzzMigrationCallback();
    if (mgr == nullptr || cb == nullptr) {
        return;
    }
    ExerciseHeartBeatOnce(mgr, cb);
    ExerciseProgressAndEvents(mgr, cb, input, size);

    const uint8_t *remain = (size > MIN_INPUT_SIZE) ? (input + MIN_INPUT_SIZE) : nullptr;
    size_t remainSize = (size > MIN_INPUT_SIZE) ? (size - MIN_INPUT_SIZE) : 0;
    ExerciseIsolatedCopyAndConfig(mgr, env, remain, remainSize);
    ExerciseMigrationEntryAndHisysevent(mgr, cb, env, input[0], static_cast<int32_t>(input[1]));
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *input, size_t size)
{
    DataMigrationManagerFuzz(input, size);
    return 0;
}
} // namespace FontManager
} // namespace Global
} // namespace OHOS
