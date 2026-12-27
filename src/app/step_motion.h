// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include "urdf_robot.h"
#include <QJsonObject>

namespace Mayo {
class GuiDocument;
namespace StepMotion {
QString stepPath(GuiDocument* doc);
QString sibling(GuiDocument* doc, const QString& suffix);
// Explicit files report errors. The robot.urdf fallback requires a complete, unambiguous match.
std::shared_ptr<UrdfRobot> load(GuiDocument* doc, const QString& path = {});
QJsonObject structure(GuiDocument* doc);
void saveStructure(GuiDocument* doc, const QString& path);
} // namespace StepMotion
} // namespace Mayo
