// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include "../base/document.h"
#include "../base/io_reader.h"
#include "../base/io_single_format_factory.h"
#include "../base/property.h"
#include <gp_Trsf.hxx>
#include <gp_Dir.hxx>
#include <TopoDS_Shape.hxx>
#include <QString>
#include <QStringList>
#include <QColor>
#include <QHash>
#include <vector>
#include <algorithm>

namespace Mayo {
struct UrdfRobot {
    struct Visual {
        QString name;
        gp_Trsf local;
        TopoDS_Shape shape;
        TDF_Label instance;
        QColor color;
    };
    struct Link {
        QString name;
        int parentJoint = -1;
        gp_Trsf world;
        std::vector<Visual> visuals;
        bool expectsGeometry = false;
    };
    struct Joint {
        QString name, type, mimic;
        int parent = -1, child = -1, source = -1;
        gp_Trsf origin, frame;
        gp_Dir axis { 1, 0, 0 };
        double low = 0, high = 0, q = 0, multiplier = 1, offset = 0;
        bool linear() const { return type == "prismatic"; }
        bool continuous() const { return type == "continuous"; }
        bool active() const { return type != "fixed" && source < 0 && high > low; }
        double displayFactor() const { return linear() ? 1.0 : 180.0 / 3.141592653589793; }
        double limited(double v) const { return continuous() ? v : std::clamp(v, low, high); }
    };
    QString name;
    QStringList warnings;
    std::vector<Link> links;
    std::vector<Joint> joints;
    std::vector<int> order, mimicOrder;
    TDF_Label root;
    // STEP occurrences are keyed by their instance node, not their shared product.
    QHash<TreeNodeId, int> stepLinks;
    QString motionPath;
    static std::shared_ptr<UrdfRobot> readKinematics(const QString& path);
    void finishTree();
    void update();
    void reset();
    int driver(int link) const;
};
namespace IO {
class UrdfReader : public Reader {
public:
    bool readFile(const FilePath&, TaskProgress*) override;
    TDF_LabelSequence transfer(DocumentPtr, TaskProgress*) override;
    void applyProperties(const PropertyGroup*) override { }
    static std::unique_ptr<PropertyGroup> createProperties(PropertyGroup*) { return {}; }
    std::shared_ptr<UrdfRobot> model;
};
class UrdfFactoryReader : public SingleFormatFactoryReader<Format_URDF, UrdfReader> { };
} // namespace IO
} // namespace Mayo
