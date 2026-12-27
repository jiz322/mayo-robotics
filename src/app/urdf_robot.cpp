// SPDX-License-Identifier: BSD-2-Clause
#include "urdf_robot.h"
#include "../base/messenger.h"
#include "../base/task_progress.h"
#include "../base/brep_utils.h"
#include "../qtcommon/filepath_conv.h"
#include <QHash>
#include <QXmlStreamReader>
#include <QFile>
#include <QDir>
#include <QUrl>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Builder.hxx>
#include <TDataStd_Name.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <TopoDS_Face.hxx>
#include <Poly_Triangulation.hxx>
#include <common/mayo_config.h>
#ifdef MAYO_HAVE_ASSIMP
#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <assimp/postprocess.h>
#include <assimp/config.h>
#endif
#include <cmath>
#include <stdexcept>

namespace Mayo {
namespace {
constexpr double pi = 3.141592653589793;
[[noreturn]] void fail(const QString& message)
{
    throw std::runtime_error(message.toStdString());
}
struct Element {
    QString tag;
    QXmlStreamAttributes a;
    std::vector<Element> children;
    QString attr(const char* key, QString fallback = {}) const
    {
        return a.hasAttribute(key) ? a.value(key).toString() : fallback;
    }
    const Element& child(const char* name) const
    {
        for (const auto& n : children)
            if (n.tag == name)
                return n;
        static const Element empty;
        return empty;
    }
    bool has(const char* name) const { return !child(name).tag.isEmpty(); }
};

Element parse(QXmlStreamReader& xml, int depth = 0)
{
    if (depth > 80)
        fail("URDF nesting too deep");
    Element n { xml.name().toString(), xml.attributes(), {} };
    while (xml.readNextStartElement())
        n.children.push_back(parse(xml, depth + 1));
    return n;
}
double number(QString s)
{
    bool ok = false;
    double x = s.toDouble(&ok);
    if (!ok || !std::isfinite(x) || std::abs(x) > 1e12)
        fail("Invalid URDF number: " + s);
    return x;
}
gp_Vec vector3(QString s, double scale = 1.)
{
    auto v = s.simplified().split(' ');
    if (v.size() != 3)
        fail("Expected three values: " + s);
    return gp_Vec(number(v[0]) * scale, number(v[1]) * scale, number(v[2]) * scale);
}
gp_Trsf origin(const Element& e)
{
    const auto& a = e.child("origin");
    gp_Vec pos = vector3(a.attr("xyz", "0 0 0"), 1000);
    gp_Vec rpy = vector3(a.attr("rpy", "0 0 0"));
    gp_Trsf x, y, z;
    x.SetRotation(gp::OX(), rpy.X());
    y.SetRotation(gp::OY(), rpy.Y());
    z.SetRotation(gp::OZ(), rpy.Z());
    gp_Trsf result = z * y * x;
    result.SetTranslationPart(pos);
    return result;
}
QColor color(const Element& mat)
{
    QStringList parts = mat.child("color").attr("rgba").simplified().split(' ');
    if (parts.size() < 3)
        return {};
    auto channel = [&](int k) { return std::clamp(number(parts[k]), 0., 1.); };
    return QColor::fromRgbF(channel(0), channel(1), channel(2), parts.size() > 3 ? channel(3) : 1.);
}
QString resolve(QString path, QDir dir)
{
    path = QDir::fromNativeSeparators(path.trimmed());
    if (path.startsWith("file://"))
        path = QUrl(path).toLocalFile();
    auto valid = [](const QString& s) { return !s.startsWith("//") && QFileInfo(s).isFile(); };
    if (!path.startsWith("package://")) {
        if (path.contains("://") || path.startsWith("//"))
            return {};
        QString p = QDir::cleanPath(dir.absoluteFilePath(path));
        return valid(p) ? p : QString {};
    }
    const QString rel = path.mid(10), pkg = rel.section('/', 0, 0), tail = rel.section('/', 1);
    if (pkg.isEmpty() || tail.isEmpty())
        return {};
    for (int k = 0; k < 12; ++k) {
        for (const QString& s : { rel, "src/" + rel, "share/" + rel, "install/" + pkg + "/share/" + rel }) {
            const auto p = dir.absoluteFilePath(s);
            if (valid(p))
                return p;
        }
        if (dir.dirName() == pkg || dir.exists("package.xml") || k < 2) {
            QString p = dir.absoluteFilePath(tail);
            if (valid(p))
                return p;
        }
        if (!dir.cdUp())
            break;
    }
    for (const char* env : { "ROS_PACKAGE_PATH", "AMENT_PREFIX_PATH", "CMAKE_PREFIX_PATH" }) {
        for (const QString& root :
            qEnvironmentVariable(env).split(QDir::listSeparator(), Qt::SkipEmptyParts)) {
            for (const QString& s : { rel, "share/" + rel }) {
                QString p = QDir(root).absoluteFilePath(s);
                if (valid(p))
                    return p;
            }
        }
    }
    return {};
}
TopoDS_Shape mesh(const QString& file, const gp_Vec& scale)
{
#ifdef MAYO_HAVE_ASSIMP
    const auto ext = QFileInfo(file).suffix().toLower().toLatin1();
    if (ext != "stl" && ext != "dae" && ext != "obj" && ext != "ply" && ext != "glb")
        fail("Unsupported mesh type: " + file);
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
        fail("Cannot read " + file);
    const auto bytes = f.readAll();
    Assimp::Importer reader;
    reader.SetPropertyBool(AI_CONFIG_IMPORT_COLLADA_IGNORE_UP_DIRECTION, true);
    const aiScene* s = reader.ReadFileFromMemory(bytes.constData(), bytes.size(),
        aiProcess_Triangulate | aiProcess_JoinIdenticalVertices | aiProcess_PreTransformVertices
            | aiProcess_ValidateDataStructure,
        ext.constData());
    if (!s || !s->HasMeshes())
        fail("Cannot load " + file + " (" + QString::fromUtf8(reader.GetErrorString()) + ")");
    int n = 0, t = 0;
    for (unsigned i = 0; i < s->mNumMeshes; ++i) {
        const aiMesh* m = s->mMeshes[i];
        n += m->mNumVertices;
        for (unsigned j = 0; j < m->mNumFaces; ++j)
            if (m->mFaces[j].mNumIndices == 3)
                ++t;
    }
    if (!t || !n)
        fail("No triangles in " + file);
    auto tri = makeOccHandle<Poly_Triangulation>(n, t, false);
    int off = 1, fi = 1;
    bool flip = scale.X() * scale.Y() * scale.Z() < 0;
    for (unsigned i = 0; i < s->mNumMeshes; ++i) {
        auto m = s->mMeshes[i];
        for (unsigned j = 0; j < m->mNumVertices; ++j) {
            auto v = m->mVertices[j];
            tri->SetNode(off + j, gp_Pnt(v.x * scale.X(), v.y * scale.Y(), v.z * scale.Z()));
        }
        for (unsigned j = 0; j < m->mNumFaces; ++j) {
            if (m->mFaces[j].mNumIndices != 3)
                continue;
            auto ix = m->mFaces[j].mIndices;
            tri->SetTriangle(
                fi++, Poly_Triangle(off + ix[0], off + ix[flip ? 2 : 1], off + ix[flip ? 1 : 2]));
        }
        off += m->mNumVertices;
    }
    tri->ComputeNormals();
    return BRepUtils::makeFace(tri);
#else
    fail("Assimp required for mesh: " + file);
#endif
}
TopoDS_Shape geometry(const Element& g, const QDir& dir, QHash<QString, TopoDS_Shape>& cache, QString& name)
{
    if (g.has("mesh")) {
        const auto& m = g.child("mesh");
        auto path = resolve(m.attr("filename"), dir);
        if (path.isEmpty())
            fail("Mesh not found: " + m.attr("filename"));
        name = QFileInfo(path).completeBaseName();
        const auto scale = m.attr("scale", "1 1 1");
        const auto key = path + "|" + scale;
        if (!cache.contains(key))
            cache.insert(key, mesh(path, vector3(scale, 1000)));
        return cache.value(key);
    }
    TopoDS_Shape shape;
    if (g.has("box")) {
        auto v = vector3(g.child("box").attr("size"), 1000);
        if (v.X() <= 0 || v.Y() <= 0 || v.Z() <= 0)
            fail("Invalid box size");
        shape = BRepPrimAPI_MakeBox(gp_Pnt(-v.X() / 2, -v.Y() / 2, -v.Z() / 2), v.X(), v.Y(), v.Z()).Shape();
    }
    else if (g.has("cylinder")) {
        auto& c = g.child("cylinder");
        double r = number(c.attr("radius")) * 1000, h = number(c.attr("length")) * 1000;
        if (r <= 0 || h <= 0)
            fail("Invalid cylinder size");
        shape = BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(0, 0, -h / 2), gp::DZ()), r, h).Shape();
    }
    else if (g.has("sphere")) {
        auto r = number(g.child("sphere").attr("radius")) * 1000;
        if (r <= 0)
            fail("Invalid sphere radius");
        shape = BRepPrimAPI_MakeSphere(r).Shape();
    }
    else
        fail("Unsupported geometry");
    BRepMesh_IncrementalMesh mesher(shape, 0.2, false, 0.24);
    return shape;
}
void labelName(const TDF_Label& label, const QString& text)
{
    TDataStd_Name::Set(label, TCollection_ExtendedString(text.toUtf8().constData(), true));
}
} // namespace

void UrdfRobot::update()
{
    for (int id : mimicOrder) {
        auto& j = joints[id];
        j.q = j.limited(joints[j.source].q * j.multiplier + j.offset);
    }
    for (int id : order) {
        auto& j = joints[id];
        j.frame = links[j.parent].world * j.origin;
        gp_Trsf m;
        if (j.linear())
            m.SetTranslation(gp_Vec(j.axis) * j.q);
        else if (j.type != "fixed")
            m.SetRotation(gp_Ax1(gp::Origin(), j.axis), j.q);
        links[j.child].world = j.frame * m;
    }
}
void UrdfRobot::reset()
{
    for (auto& j : joints)
        j.q = j.limited(0);
    update();
}
int UrdfRobot::driver(int link) const
{
    for (int i = links[link].parentJoint; i >= 0; i = links[joints[i].parent].parentJoint) {
        if (joints[i].active())
            return i;
        if (joints[i].source >= 0) {
            int s = i;
            while (joints[s].source >= 0)
                s = joints[s].source;
            if (joints[s].active())
                return s;
        }
    }
    return -1;
}

namespace {
Element readRobotXml(const QString& path)
{
    QFile input(path);
    if (!input.open(QIODevice::ReadOnly))
        fail(input.errorString());
    QXmlStreamReader xml(&input);
    while (!xml.atEnd() && !xml.isStartElement()) {
        if (xml.readNext() == QXmlStreamReader::DTD)
            fail("DTD is not supported");
    }
    if (xml.name().toString() != "robot")
        fail("Expected a URDF robot element");
    auto root = parse(xml);
    while (!xml.atEnd())
        xml.readNext();
    if (xml.hasError())
        fail(xml.errorString());
    return root;
}
std::shared_ptr<UrdfRobot> parseKinematics(const Element& root, const QString& path)
{
    auto model = std::make_shared<UrdfRobot>();
    auto& r = *model;
    r.name = root.attr("name", QFileInfo(path).completeBaseName());
    QHash<QString, int> linkIds, jointIds;
    for (const auto& e : root.children) {
        if (e.tag != "link")
            continue;
        auto name = e.attr("name");
        if (name.isEmpty() || linkIds.contains(name))
            fail("Invalid or duplicate link: " + name);
        linkIds[name] = int(r.links.size());
        r.links.push_back({ name });
        r.links.back().expectsGeometry = e.has("visual") || e.has("collision");
    }
    if (r.links.empty())
        fail("No links. Expand Xacro first.");
    for (const auto& e : root.children) {
        if (e.tag != "joint")
            continue;
        UrdfRobot::Joint j;
        j.name = e.attr("name");
        j.type = e.attr("type");
        if (j.name.isEmpty() || jointIds.contains(j.name))
            fail("Invalid or duplicate joint: " + j.name);
        j.parent = linkIds.value(e.child("parent").attr("link"), -1);
        j.child = linkIds.value(e.child("child").attr("link"), -1);
        if (j.parent < 0 || j.child < 0 || r.links[j.child].parentJoint >= 0)
            fail("Bad parent or child: " + j.name);
        j.origin = origin(e);
        if (j.type == "revolute" || j.continuous() || j.linear()) {
            gp_Vec axis = vector3(e.child("axis").attr("xyz", "1 0 0"));
            if (axis.SquareMagnitude() < 1e-20)
                fail("Zero axis: " + j.name);
            j.axis = gp_Dir(axis);
            if (j.continuous()) {
                j.low = -pi;
                j.high = pi;
            }
            else {
                const auto& lim = e.child("limit");
                double f = j.linear() ? 1000 : 1;
                j.low = f * number(lim.attr("lower", "0"));
                j.high = f * number(lim.attr("upper", "0"));
                if (j.low > j.high)
                    fail("Reversed limits: " + j.name);
                if (j.low == j.high)
                    r.warnings << "Locked joint (no range): " + j.name;
            }
            if (e.has("mimic")) {
                const auto& m = e.child("mimic");
                j.mimic = m.attr("joint");
                if (j.mimic.isEmpty())
                    fail("Missing mimic reference: " + j.name);
                j.multiplier = number(m.attr("multiplier", "1"));
                j.offset = number(m.attr("offset", "0")) * (j.linear() ? 1000 : 1);
            }
        }
        else if (j.type != "fixed") {
            r.warnings << "Held at origin: " + j.name + " (" + j.type + ")";
            j.type = "fixed";
        }
        int idx = int(r.joints.size());
        jointIds[j.name] = idx;
        r.links[j.child].parentJoint = idx;
        r.joints.push_back(j);
    }
    r.finishTree();
    return model;
}
} // namespace

std::shared_ptr<UrdfRobot> UrdfRobot::readKinematics(const QString& path)
{
    return parseKinematics(readRobotXml(path), path);
}

void UrdfRobot::finishTree()
{
    auto& r = *this;
    QHash<QString, int> jointIds;
    for (int i = 0; i < int(joints.size()); ++i)
        jointIds.insert(joints[i].name, i);
    std::vector<int> ready, done(r.joints.size(), 0);
    std::vector<std::vector<int>> children(r.links.size());
    for (int i = 0; i < int(r.links.size()); ++i)
        if (r.links[i].parentJoint < 0)
            ready.push_back(i);
    if (ready.size() != 1)
        fail("Joint definitions must have exactly one root link");
    for (int i = 0; i < int(r.joints.size()); ++i) {
        auto& j = r.joints[i];
        children[j.parent].push_back(i);
        if (j.mimic.isEmpty()) {
            done[i] = 1;
            continue;
        }
        j.source = jointIds.value(j.mimic, -1);
        if (j.source < 0 || j.linear() != r.joints[j.source].linear())
            fail("Invalid mimic target: " + j.name);
    }
    for (size_t k = 0; k < ready.size(); ++k)
        for (int id : children[ready[k]]) {
            r.order.push_back(id);
            ready.push_back(r.joints[id].child);
        }
    if (ready.size() != r.links.size())
        fail("Cyclic link graph");
    for (;;) {
        int n = 0, changed = 0;
        for (int i : r.order)
            if (!done[i]) {
                ++n;
                if (done[r.joints[i].source]) {
                    r.mimicOrder.push_back(i);
                    done[i] = 1;
                    ++changed;
                }
            }
        if (!n)
            break;
        if (!changed)
            fail("Cyclic mimic joints");
    }
    r.reset();
}
bool IO::UrdfReader::readFile(const FilePath& fp, TaskProgress* progress)
{
    try {
        const auto path = filepathTo<QString>(fp);
        auto root = readRobotXml(path);
        model = parseKinematics(root, path);
        auto& r = *model;
        QHash<QString, int> linkIds;
        for (int i = 0; i < int(r.links.size()); ++i)
            linkIds.insert(r.links[i].name, i);
        QHash<QString, QColor> materials;
        QHash<QString, TopoDS_Shape> cache;
        for (const auto& e : root.children)
            if (e.tag == "material")
                materials.insert(e.attr("name"), color(e));
        int count = 0, loaded = 0;
        for (const auto& e : root.children)
            if (e.tag == "link") {
                auto& link = r.links[linkIds.value(e.attr("name"))];
                for (const auto& v : e.children) {
                    if (v.tag != "visual" && !(v.tag == "collision" && !e.has("visual")))
                        continue;
                    if (TaskProgress::isAbortRequested(progress))
                        return false;
                    UrdfRobot::Visual vis;
                    vis.local = origin(v);
                    vis.color = color(v.child("material"));
                    if (!vis.color.isValid())
                        vis.color = materials.value(v.child("material").attr("name"));
                    try {
                        vis.shape
                            = geometry(v.child("geometry"), QFileInfo(path).absoluteDir(), cache, vis.name);
                    }
                    catch (const std::exception& ex) {
                        r.warnings << link.name + ": " + QString::fromUtf8(ex.what());
                        continue;
                    }
                    if (vis.name.isEmpty())
                        vis.name = link.name;
                    link.visuals.push_back(vis);
                    ++loaded;
                }
                ++count;
                if (progress)
                    progress->setValue(int(100 * count / r.links.size()));
            }
        if (!loaded)
            fail("No usable visual geometry. " + r.warnings.value(0));
        for (const auto& w : r.warnings)
            this->messenger()->emitWarning(w.toStdString());
        return true;
    }
    catch (const std::exception& x) {
        this->messenger()->emitError(x.what());
    }
    catch (const Standard_Failure& x) {
        this->messenger()->emitError(x.GetMessageString());
    }
    return false;
}
TDF_LabelSequence IO::UrdfReader::transfer(DocumentPtr d, TaskProgress*)
{
    TDF_LabelSequence result;
    if (!model || d->entityCount() > 0) {
        this->messenger()->emitError("Open a URDF in its own document.");
        return result;
    }
    auto st = d->xcaf().shapeTool();
    model->root = st->NewShape();
    labelName(model->root, model->name);
    for (auto& link : model->links) {
        if (link.visuals.empty())
            continue;
        auto group = st->NewShape();
        labelName(group, link.name);
        for (auto& v : link.visuals) {
            auto part = st->NewShape();
            st->SetShape(part, v.shape);
            labelName(part, v.name);
            if (v.color.isValid()) {
                Quantity_Color c(v.color.redF(), v.color.greenF(), v.color.blueF(), Quantity_TOC_sRGB);
                d->xcaf().colorTool()->SetColor(part, c, XCAFDoc_ColorGen);
            }
            v.instance = st->AddComponent(group, part, TopLoc_Location(link.world * v.local));
            labelName(v.instance, v.name);
            v.shape.Nullify();
        }
        labelName(st->AddComponent(model->root, group, TopLoc_Location()), link.name);
    }
    st->UpdateAssemblies();
    result.Append(model->root);
    d->robot = model;
    return result;
}
} // namespace Mayo
