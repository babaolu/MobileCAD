#pragma once

// Shared by the CADApp translation units (src/app, src/ui); not part of the CADApp interface.

#include <android/log.h>

#include <functional>
#include <string>

#include "scene/SceneTypes.h"
#include "utils/math/Vec3.h"

#define LOG_TAG "MobileCAD"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace app
{

// Material preset table (CADAppScene.cpp); used by geometry rebuilds and the material panel
SurfaceMaterial getPresetMaterial(int preset, const utils::math::Vec3f& currentColor);

// User "UI size" multipliers and their names (UiStyle.cpp); used by prefs and the display panel
extern const float kUiSizes[4];
extern const char* const kUiSizeNames[4];

// CADAppIO.cpp
bool writeFileSafely(const std::string& path, const std::function<bool(const std::string&)>& write);
bool fileExists(const std::string& path);
bool ownedByAnotherApp(const std::string& path);
std::string freeNameBeside(const std::string& folder, const std::string& name,
                           const std::string& extension);

}  // namespace app
