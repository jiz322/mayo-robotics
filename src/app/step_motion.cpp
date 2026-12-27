// SPDX-License-Identifier: BSD-2-Clause
#include "step_motion.h"
#include "../gui/gui_document.h"
#include "../base/caf_utils.h"
#include "../qtcommon/filepath_conv.h"
#include "../qtcommon/qstring_conv.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <BRepBndLib.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Cylinder.hxx>
#include <cmath>
#include <stdexcept>

namespace Mayo::StepMotion {
namespace {
constexpr double deg = 3.141592653589793 / 180.;
[[noreturn]] void fail(const QString& message)
{
    throw std::runtime_error(message.toStdString());
}

struct Occurrence {
    TreeNodeId node;
    int parent;
    QString id, name, instance;
    int children = 0;
    Bnd_Box bounds;
};
using Assembly = std::vector<Occurrence>;

// Collapse XCAF's reference/product pair into one addressable STEP occurrence.
Assembly assembly(GuiDocument* doc)
{
    const auto& tree = doc->document()->modelTree();
    Assembly items;
    QHash<TreeNodeId, int> index;
    int roots = 0;
    traverseTree_preOrder(tree, [&](TreeNodeId n) {
        auto label = tree.nodeData(n);
        const auto p = tree.nodeParent(n);
        const int parent = index.value(p, -1);
        if (p && XCaf::isShapeReference(tree.nodeData(p))) {
            index.insert(n, parent);
            return;
        }
        const bool ref = XCaf::isShapeReference(label);
        const auto product = ref ? XCaf::shapeReferred(label) : label;
        const auto name = to_QString(CafUtils::labelAttrStdName(product)).trimmed();
        const auto instance = ref ? to_QString(CafUtils::labelAttrStdName(label)).trimmed() : QString();
        const auto id = parent < 0 ? "@" + QString::number(++roots)
                                   : items[parent].id + "/" + QString::number(++items[parent].children);
        index.insert(n, int(items.size()));
        items.push_back({ n, parent, id, name.isEmpty() ? instance : name, instance });
    });
    return items;
}

QString text(QJsonValue x, const QString& field)
{
    const auto key = x.toString().trimmed();
    if (key.isEmpty())
        fail("Expected a non-empty string for " + field);
    return key;
}
double number(QJsonValue x, const QString& field)
{
    if (!x.isDouble() || !std::isfinite(x.toDouble()) || std::abs(x.toDouble()) > 1.e12)
        fail("Expected a finite number in " + field);
    return x.toDouble();
}
gp_Vec vec(QJsonValue x, const QString& field)
{
    const auto a = x.toArray();
    if (a.size() != 3)
        fail("Expected three numbers for " + field);
    return { number(a.at(0), field), number(a.at(1), field), number(a.at(2), field) };
}
using Bindings = QHash<QString, QStringList>;

std::shared_ptr<UrdfRobot> fromJson(const QString& path, Bindings& selectors)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        fail(file.errorString());
    QJsonParseError error;
    const auto payload = QJsonDocument::fromJson(file.readAll(), &error);
    if (!payload.isObject())
        fail(error.error == QJsonParseError::NoError ? "Expected a JSON object" : error.errorString());
    const auto root = payload.object();
    if (root.contains("version") && root.value("version") != QJsonValue(1))
        fail("Unsupported motion version");
    if (root.contains("bindings") && !root.value("bindings").isObject())
        fail("Expected a bindings object");
    auto data = std::make_shared<UrdfRobot>();
    auto& r = *data;
    r.name = root.value("name").toString(QFileInfo(path).completeBaseName());
    QHash<QString, int> links;
    QSet<QString> names;
    std::vector<gp_Vec> pivots;
    auto link = [&](QString key) {
        if (!links.contains(key)) {
            links.insert(key, int(r.links.size()));
            r.links.push_back({ key });
            pivots.emplace_back(0, 0, 0);
        }
        return links.value(key);
    };
    const auto joints = root.value("joints").toArray();
    if (joints.isEmpty())
        fail("Expected a non-empty joints array");
    for (const auto& v : joints) {
        const auto obj = v.toObject();
        UrdfRobot::Joint j;
        j.name = text(obj.value("name"), "joint name");
        if (names.contains(j.name))
            fail("Duplicate joint: " + j.name);
        names.insert(j.name);
        j.type = text(obj.value("type"), j.name + ".type");
        j.parent = link(text(obj.value("parent"), j.name + ".parent"));
        j.child = link(text(obj.value("child"), j.name + ".child"));
        if (j.parent == j.child || r.links[j.child].parentJoint >= 0 || r.links[j.child].name == "$world")
            fail("Invalid or duplicate child: " + j.name);
        if (j.type != "fixed" && j.type != "revolute" && !j.linear() && !j.continuous())
            fail("Unsupported joint type: " + j.type);
        if (obj.contains("origin_mm") || j.type == "revolute" || j.continuous())
            pivots[j.child] = vec(obj.value("origin_mm"), j.name + ".origin_mm");
        if (j.type != "fixed") {
            auto axis = vec(obj.value("axis"), j.name + ".axis");
            if (axis.SquareMagnitude() < 1.e-20)
                fail("Zero axis: " + j.name);
            j.axis = gp_Dir(axis);
            if (j.continuous()) {
                j.low = -180 * deg;
                j.high = 180 * deg;
            }
            else {
                const QString field = j.linear() ? "limits_mm" : "limits_deg";
                const auto limits = obj.value(field).toArray();
                if (limits.size() != 2)
                    fail("Expected two values for " + j.name + "." + field);
                const double scale = j.linear() ? 1. : deg;
                j.low = number(limits.at(0), field) * scale;
                j.high = number(limits.at(1), field) * scale;
                if (j.low >= j.high || j.low > 0 || j.high < 0)
                    fail("Limits must increase and include the STEP zero pose: " + j.name);
            }
        }
        r.links[j.child].parentJoint = int(r.joints.size());
        r.joints.push_back(j);
    }
    // JSON axes and pivots all use the assembled STEP frame at zero motion.
    for (auto& j : r.joints)
        j.origin.SetTranslation(pivots[j.child] - pivots[j.parent]);
    r.finishTree();
    const auto bindings = root.value("bindings").toObject();
    for (auto it = bindings.begin(); it != bindings.end(); ++it) {
        if (!links.contains(it.key()) || it.key() == "$world")
            fail("Unknown binding: " + it.key());
        auto& list = selectors[it.key()];
        if (it.value().isString())
            list << text(it.value(), it.key());
        else if (it.value().isArray()) {
            for (auto value : it.value().toArray())
                list << text(value, it.key());
        }
        else
            fail("Expected name, occurrence ID or array for " + it.key());
    }
    return data;
}

int resolve(const Assembly& items, const QString& selector)
{
    int found = -1;
    for (int i = 0; i < int(items.size()); ++i) {
        const auto& it = items[i];
        if (selector.startsWith('@')) {
            if (selector == it.id)
                return i;
            continue;
        }
        if (selector != it.name && selector != it.instance)
            continue;
        // Some exports name a rigid group after one of its own parts.
        if (found >= 0 && it.id.startsWith(items[found].id + "/"))
            continue;
        if (found >= 0)
            fail("Ambiguous component '" + selector + "'. Use an exported @ occurrence ID.");
        found = i;
    }
    return found;
}

void bind(GuiDocument* doc, UrdfRobot& r, const Bindings& selectors, bool urdf, bool fallback)
{
    auto items = assembly(doc);
    QHash<TreeNodeId, int> mapped;
    int topCount = 0;
    for (int i = 0; i < int(r.links.size()); ++i) {
        const auto& link = r.links[i];
        if (!urdf && link.name == "$world")
            continue;
        for (const auto& id : selectors.value(link.name, QStringList { link.name })) {
            const int n = resolve(items, id);
            if (n < 0) {
                if (urdf && !link.expectsGeometry
                    && (link.parentJoint < 0 || r.joints[link.parentJoint].type == "fixed"))
                    continue;
                fail("No STEP component matches '" + id + "'");
            }
            const auto& item = items[n];
            if (mapped.contains(item.node))
                fail("Component assigned twice: " + id);
            mapped.insert(item.node, i);
            if (item.parent == 0)
                ++topCount;
        }
    }
    if (fallback && (items.empty() || items.front().children != topCount || topCount < 2 || r.name.isEmpty()))
        fail("The nearby robot.urdf does not describe this assembly");
    auto d = doc->document();
    QSet<int> driven;
    for (auto root : d->allEntityNodeIds()) {
        doc->foreachGraphicsObject(root, [&](GraphicsObjectPtr obj) {
            auto node = doc->nodeFromGraphicsObject(obj);
            for (auto id = node; id; id = d->modelTree().nodeParent(id)) {
                if (!mapped.contains(id))
                    continue;
                const int i = mapped.value(id);
                r.stepLinks.insert(node, i);
                for (int link = i; link >= 0;) {
                    if (driven.contains(link))
                        break;
                    driven.insert(link);
                    const auto joint = r.links[link].parentJoint;
                    link = joint < 0 ? -1 : r.joints[joint].parent;
                }
                break;
            }
        });
    }
    int movable = 0;
    for (const auto& j : r.joints)
        if (j.active()) {
            ++movable;
            if (!driven.contains(j.child))
                fail("No geometry moves with " + j.name);
        }
    if (!movable || r.stepLinks.isEmpty())
        fail("No movable STEP components");
}

QJsonArray vector(double x, double y, double z)
{
    return { x, y, z };
}
QJsonArray transform(const gp_Trsf& t)
{
    QJsonArray matrix;
    for (int i = 1; i <= 3; ++i)
        matrix.append(QJsonArray { t.Value(i, 1), t.Value(i, 2), t.Value(i, 3), t.Value(i, 4) });
    return matrix;
}
QJsonArray cylinders(const TopoDS_Shape& shape)
{
    QJsonArray result;
    QSet<QByteArray> seen;
    for (TopExp_Explorer it(shape, TopAbs_FACE); it.More() && result.size() < 16; it.Next()) {
        BRepAdaptor_Surface surface(TopoDS::Face(it.Current()));
        if (surface.GetType() != GeomAbs_Cylinder)
            continue;
        auto c = surface.Cylinder();
        auto dir = c.Axis().Direction();
        auto p = c.Location();
        // The axis is a line. Choose the point on that line closest to the assembly origin.
        if (dir.X() < -1.e-9
            || (std::abs(dir.X()) < 1.e-9
                && (dir.Y() < -1.e-9 || (std::abs(dir.Y()) < 1.e-9 && dir.Z() < 0))))
            dir.Reverse();
        p.Translate(-gp_Vec(dir) * gp_Vec(gp::Origin(), p).Dot(gp_Vec(dir)));
        QByteArray key;
        for (double x : { p.X(), p.Y(), p.Z(), dir.X(), dir.Y(), dir.Z(), c.Radius() })
            key += QByteArray::number(x, 'f', 5) + ",";
        if (seen.contains(key))
            continue;
        seen.insert(key);
        result.append(QJsonObject { { "axis", vector(dir.X(), dir.Y(), dir.Z()) },
            { "point_mm", vector(p.X(), p.Y(), p.Z()) }, { "radius_mm", c.Radius() } });
    }
    return result;
}
} // namespace

QString stepPath(GuiDocument* doc)
{
    const auto path = filepathTo<QString>(doc->document()->filePath());
    const auto ext = QFileInfo(path).suffix().toLower();
    return ext == "stp" || ext == "step" ? path : QString();
}
QString sibling(GuiDocument* doc, const QString& suffix)
{
    const QFileInfo f(stepPath(doc));
    return f.absoluteDir().filePath(f.completeBaseName() + suffix);
}
std::shared_ptr<UrdfRobot> load(GuiDocument* doc, const QString& request)
{
    QString path = request;
    bool fallback = false;
    if (path.isEmpty()) {
        path = sibling(doc, ".joints.json");
        if (!QFileInfo(path).isFile())
            path = sibling(doc, ".urdf");
        if (!QFileInfo(path).isFile()) {
            path = QFileInfo(stepPath(doc)).absoluteDir().filePath("robot.urdf");
            if (!QFileInfo(path).isFile())
                return {};
            fallback = true;
        }
    }
    try {
        if (QFileInfo(path).size() > 16 * 1024 * 1024)
            fail("Joint definition exceeds 16 MiB");
        Bindings selectors;
        bool urdf = path.endsWith(".urdf", Qt::CaseInsensitive);
        auto r = urdf ? UrdfRobot::readKinematics(path) : fromJson(path, selectors);
        bind(doc, *r, selectors, urdf, fallback);
        r->motionPath = path;
        return r;
    }
    catch (const std::exception&) {
        if (fallback)
            return {};
        throw;
    }
}

QJsonObject structure(GuiDocument* doc)
{
    auto items = assembly(doc);
    const auto d = doc->document();
    QJsonArray parts;
    // Work from XCAF, so exporting while posed always describes the original STEP.
    for (auto& item : items) {
        const auto label = d->modelTreeNodeLabel(item.node);
        auto location = XCaf::shapeAbsoluteLocation(d->modelTree(), item.node);
        QJsonObject entry { { "id", item.id }, { "name", item.name },
            { "kind", item.children ? "assembly" : "part" },
            { "transform_3x4", transform(location.Transformation()) } };
        if (!item.instance.isEmpty() && item.instance != item.name)
            entry["instance"] = item.instance;
        if (item.parent >= 0)
            entry["parent"] = items[item.parent].id;
        if (!item.children) {
            const auto product = XCaf::isShapeReference(label) ? XCaf::shapeReferred(label) : label;
            auto shape = XCaf::shape(product);
            if (!shape.IsNull()) {
                shape = shape.Moved(location);
                BRepBndLib::Add(shape, item.bounds, false);
                const auto axes = cylinders(shape);
                if (!axes.isEmpty())
                    entry["cylinders"] = axes;
            }
        }
        parts.append(entry);
    }
    for (int i = int(items.size()) - 1; i >= 0; --i) {
        auto& it = items[i];
        if (it.bounds.IsVoid() || it.bounds.IsOpen())
            continue;
        if (it.parent >= 0)
            items[it.parent].bounds.Add(it.bounds);
        double x, y, z, u, v, w;
        it.bounds.Get(x, y, z, u, v, w);
        auto obj = parts.at(i).toObject();
        obj["bounds_mm"] = QJsonArray { vector(x, y, z), vector(u, v, w) };
        parts[i] = obj;
    }
    return { { "version", 1 }, { "source", QFileInfo(stepPath(doc)).fileName() }, { "units", "mm" },
        { "frame", "STEP assembly at rest" }, { "components", parts } };
}
void saveStructure(GuiDocument* doc, const QString& path)
{
    if (!path.endsWith(".json", Qt::CaseInsensitive) || path.endsWith(".joints.json", Qt::CaseInsensitive))
        fail("Save assembly data as .assembly.json, separate from joint definitions");
    auto bytes = QJsonDocument(structure(doc)).toJson();
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        fail(file.errorString());
}
} // namespace Mayo::StepMotion
