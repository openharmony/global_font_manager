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

#include "param_parser.h"

#include <cstring>

namespace OhosFontManager {

std::string ParseStringOption(int argc, char** argv, const char* name)
{
    if (argc <= 0 || argv == nullptr || name == nullptr) {
        return "";
    }
    std::string flagForm = std::string("--") + name;
    std::string equalPrefix = std::string("--") + name + "=";
    int i = 0;
    while (i < argc) {
        if (argv[i] == nullptr) {
            i++;
            continue;
        }
        if (strcmp(argv[i], flagForm.c_str()) == 0 && i + 1 < argc) {
            return (argv[i + 1] != nullptr) ? argv[i + 1] : "";
        }
        if (strlen(argv[i]) >= equalPrefix.length() &&
            strncmp(argv[i], equalPrefix.c_str(), equalPrefix.length()) == 0) {
            return argv[i] + equalPrefix.length();
        }
        i++;
    }
    return "";
}

}  // namespace OhosFontManager
