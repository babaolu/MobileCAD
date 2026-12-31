#pragma once

// Shared by the CADApp translation units (src/app, src/ui); not part of the CADApp interface.

#include <android/log.h>

#include <functional>
#include <string>

#include "app/BackgroundJob.h"
#include "scene/PartBuilder.h"
#include "scene/SceneTypes.h"
#include "utils/math/Vec3.h"

#define LOG_TAG "MobileCAD"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace app
{

// User "UI size" multipliers and their names (UiStyle.cpp); used by prefs and the display panel
extern const float kUiSizes[4];
extern const char* const kUiSizeNames[4];

// Solids of all parts in the scene. False, with the reason in `result`, if one isn't closed.
bool worldSolids(const std::vector<SceneObject>& parts, std::vector<SolidWithMaterials>& out,
                 JobResult& result);

// Lengths in metres. kSizeFormat shows 3 decimals below 1 m and steps are finer there (UiControls)
inline constexpr float kSizeStep = 0.05f;
inline constexpr float kMinSize = 0.01f;
inline constexpr float kMaxSize = 50.0f;
inline constexpr const char* kSizeFormat = "metres";

// CADAppIO.cpp
bool writeFileSafely(const std::string& path, const std::function<bool(const std::string&)>& write);
bool fileExists(const std::string& path);
bool ownedByAnotherApp(const std::string& path);
std::string freeNameBeside(const std::string& folder, const std::string& name,
                           const std::string& extension);

}  // namespace app
