// SPDX-License-Identifier: BSD-2-Clause
#include "quick_measure.h"
#include "widget_gui_document.h"
#include "widget_occ_view.h"
#include "../gui/gui_document.h"
#include "../graphics/graphics_scene.h"
#include "../measure/measure_tool_brep.h"

#include <QApplication>
#include <QBoxLayout>
#include <QClipboard>
#include <QComboBox>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QTimer>
#include <QSignalBlocker>
#include <QToolButton>

#include <AIS_ConnectedInteractive.hxx>
#include <AIS_Shape.hxx>
#include <AIS_TextLabel.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <Graphic3d_Camera.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <StdSelect_ViewerSelector3d.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <V3d_View.hxx>
#include <algorithm>
#include <cmath>
#include <optional>

namespace Mayo {
namespace {
enum PickMode { Auto, Points, Faces, Edges, Vertices };
enum SpanMode { Minimum, Centers, Axes };

struct Feature {
    TopoDS_Shape shape;
    gp_Pnt hit;
    QString name;
    std::optional<gp_Dir> direction;
    std::optional<gp_Pnt> center;
    double radius = 0;
    double length = 0;
    double area = 0;
    bool plane = false;
    bool cylinder = false;
    bool sampled = false;
};

Feature pointFeature(const gp_Pnt& p, bool sampled = false)
{
    Feature f;
    f.shape = BRepBuilderAPI_MakeVertex(p).Vertex();
    f.hit = p;
    f.name = sampled ? "Mesh point" : "Point";
    f.sampled = sampled;
    return f;
}

Feature describe(const TopoDS_Shape& shape, const gp_Pnt& pt)
{
    Feature f;
    f.hit = pt;
    f.shape = shape;
    if (shape.ShapeType() == TopAbs_VERTEX) {
        f.name = "Vertex";
        f.hit = BRep_Tool::Pnt(TopoDS::Vertex(shape));
        return f;
    }
    if (shape.ShapeType() == TopAbs_EDGE) {
        GProp_GProps props;
        BRepGProp::LinearProperties(shape, props);
        f.length = props.Mass();
        BRepAdaptor_Curve curve(TopoDS::Edge(shape));
        f.name = "Edge";
        if (curve.GetType() == GeomAbs_Line) {
            f.name = "Straight edge";
            f.direction = curve.Line().Direction();
        }
        if (curve.GetType() == GeomAbs_Circle) {
            const auto circle = curve.Circle();
            f.name = BRep_Tool::IsClosed(shape) ? "Circle" : "Circular arc";
            f.radius = circle.Radius();
            f.center = circle.Location();
            f.direction = circle.Axis().Direction();
        }
    }
    else {
        BRepAdaptor_Surface surf(TopoDS::Face(shape));
        // A periodic surface's seam is not a physical boundary.
        for (TopExp_Explorer edges(shape, TopAbs_EDGE); edges.More(); edges.Next()) {
            const auto edge = TopoDS::Edge(edges.Current());
            if (!BRep_Tool::Degenerated(edge) && !BRep_Tool::IsClosed(edge, TopoDS::Face(shape))) {
                GProp_GProps boundary;
                BRepGProp::LinearProperties(edge, boundary);
                f.length += boundary.Mass();
            }
        }
        GProp_GProps surface;
        BRepGProp::SurfaceProperties(shape, surface);
        f.area = surface.Mass();
        f.name = "Face";
        if (surf.GetType() == GeomAbs_Plane) {
            f.name = "Planar face";
            f.direction = surf.Plane().Axis().Direction();
            f.plane = true;
        }
        if (surf.GetType() == GeomAbs_Cylinder) {
            auto c = surf.Cylinder();
            f.name = "Cylindrical face";
            f.radius = c.Radius();
            f.direction = c.Axis().Direction();
            f.center
                = c.Location().Translated(gp_Vec(*f.direction) * gp_Vec(c.Location(), pt).Dot(*f.direction));
            f.cylinder = true;
        }
    }
    return f;
}

// Use the picked instance, not the original STEP placement. Only the hit part
// needs an exact ray intersection, even in an assembly with thousands of parts.
Feature resolve(const TopoDS_Shape& shape, const gp_Lin& ray, int mode, double tolerance)
{
    const auto point = ray.Location();
    TopExp_Explorer faces;
    if (!shape.IsNull())
        faces.Init(shape, TopAbs_FACE);
    if (!faces.More() || BRep_Tool::Surface(TopoDS::Face(faces.Current())).IsNull()) {
        if (mode == Auto || mode == Points)
            return pointFeature(point, true);
        throw QString("Choose Point to point to measure a mesh.");
    }
    IntCurvesFace_ShapeIntersector hits;
    hits.Load(shape, Precision::Confusion());
    hits.Perform(ray, -Precision::Infinite(), Precision::Infinite());
    if (!hits.IsDone() || !hits.NbPnt()) {
        if (mode == Points)
            return pointFeature(point, true);
        throw QString("Click inside a face near the feature or choose Point to point.");
    }
    int best = 1;
    for (int i = 2; i <= hits.NbPnt(); ++i)
        if (std::abs(hits.WParameter(i)) < std::abs(hits.WParameter(best)))
            best = i;
    const gp_Pnt hit = hits.Pnt(best);
    const auto face = hits.Face(best);
    if (mode == Points)
        return pointFeature(hit);
    if (mode == Faces)
        return describe(face, hit);

    // Prefer endpoints to edges, then the interior of the face. The threshold
    // follows zoom and display DPI, rather than assuming a model-space distance.
    const auto vertex = BRepBuilderAPI_MakeVertex(hit).Vertex();
    for (auto type : { TopAbs_VERTEX, TopAbs_EDGE }) {
        if ((type == TopAbs_EDGE && mode == Vertices) || (type == TopAbs_VERTEX && mode == Edges))
            continue;
        double nearest = tolerance * (mode == Auto ? 1. : 2.5);
        TopoDS_Shape feature;
        gp_Pnt snapped;
        for (TopExp_Explorer ex(face, type); ex.More(); ex.Next()) {
            const auto& item = ex.Current();
            gp_Pnt p;
            if (type == TopAbs_VERTEX)
                p = BRep_Tool::Pnt(TopoDS::Vertex(item));
            else {
                if (BRep_Tool::Degenerated(TopoDS::Edge(item))
                    || BRep_Tool::IsClosed(TopoDS::Edge(item), face))
                    continue;
                try {
                    p = MeasureToolBRep::brepMinDistance(vertex, item).pnt2;
                }
                catch (const IMeasureError&) {
                    continue;
                }
            }
            if (p.Distance(hit) <= nearest) {
                nearest = p.Distance(hit);
                snapped = p;
                feature = item;
            }
        }
        if (!feature.IsNull())
            return describe(feature, snapped);
    }
    if (mode != Auto)
        throw QString("Click closer to the requested edge or vertex.");
    return describe(face, hit);
}

std::pair<gp_Pnt, gp_Pnt> endpoints(const Feature& a, const Feature& b, int mode)
{
    if (mode == Centers && a.center && b.center)
        return { *a.center, *b.center };
    if (mode == Axes && a.center && b.center && a.direction && b.direction) {
        const gp_Vec u(*a.direction), v(*b.direction), ab(*a.center, *b.center);
        const double c = u.Dot(v);
        const double s = 1. - c * c;
        const double t = s > 1.e-14 ? (ab.Dot(u) - c * ab.Dot(v)) / s : 0.;
        return { a.center->Translated(u * t), b.center->Translated(v * (c * t - ab.Dot(v))) };
    }
    const auto shortest = MeasureToolBRep::brepMinDistance(a.shape, b.shape);
    return { shortest.pnt1, shortest.pnt2 };
}
} // namespace

struct QuickMeasure::State {
    QuickMeasure* panel;
    WidgetGuiDocument* owner;
    QWidget* view;
    GuiDocument* doc;
    QComboBox *mode, *unit, *digits, *span;
    QLabel *hint, *first, *second, *title, *value, *details;
    QPushButton *copy, *reset;
    QToolButton* jointButton = nullptr;
    bool restoreJoints = false;
    bool active = false;
    bool pressed = false;
    QPoint press;
    std::vector<Feature> items;
    std::vector<GraphicsObjectPtr> marks;
    GraphicsObjectPtr hover;
    QTimer hoverTimer;
    QPoint hoverPos;
    QString clipboard;
    QString number(double x) const
    {
        const int decimals = digits->currentIndex();
        if (std::abs(x) < .5 * std::pow(10., -decimals))
            x = 0.;
        return QString::number(x, 'f', decimals);
    }
    double scale() const { return unit->currentData().toDouble(); }
    QString length(double mm) const { return number(mm / scale()) + " " + unit->currentText(); }

    void clearHover()
    {
        hoverTimer.stop();
        if (hover) {
            doc->graphicsScene()->eraseObject(hover);
            hover.Nullify();
            doc->graphicsScene()->redraw();
        }
    }
    void erase()
    {
        clearHover();
        for (const auto& obj : marks)
            doc->graphicsScene()->eraseObject(obj);
        marks.clear();
    }
    void showMark(const GraphicsObjectPtr& obj)
    {
        obj->SetZLayer(obj->IsKind(STANDARD_TYPE(AIS_TextLabel)) ? Graphic3d_ZLayerId_TopOSD
                                                                 : Graphic3d_ZLayerId_Topmost);
        doc->graphicsScene()->addObject(obj, GraphicsScene::AddObjectDisableSelectionMode);
        marks.push_back(obj);
    }
    void highlight(const TopoDS_Shape& shape, Quantity_NameOfColor color)
    {
        auto mark = makeOccHandle<AIS_Shape>(shape);
        mark->SetColor(color);
        mark->SetWidth(2.5 * view->devicePixelRatioF());
        mark->SetDisplayMode(AIS_WireFrame);
        showMark(mark);
    }
    void caption(const gp_Pnt& pos, const QString& text)
    {
        auto mark = makeOccHandle<AIS_TextLabel>();
        mark->SetPosition(pos);
        mark->SetHJustification(Graphic3d_HTA_CENTER);
        mark->SetFont("Arial");
        mark->SetText(TCollection_ExtendedString(text.toUtf8().constData(), true));
        mark->SetHeight(15. * view->devicePixelRatioF());
        mark->SetDisplayType(Aspect_TODT_SUBTITLE);
        mark->SetColorSubTitle(Quantity_NOC_BLACK);
        mark->SetColor(Quantity_NOC_WHITE);
        showMark(mark);
    }
    void pick(const QPoint& pos, bool preview = false)
    {
        if (!preview)
            doc->stopViewCameraAnimation();
        const auto v = doc->v3dView();
        const double ratio = view->devicePixelRatioF();
        const auto px = pos * ratio;
        auto selector = doc->graphicsScene()->mainSelector();
        selector->Pick(px.x(), px.y(), v);
        if (!selector->NbPicked()) {
            if (!preview)
                panel->clear();
            return;
        }
        auto hit = selector->Picked(1);
        if (!hit || !hit->HasSelectable())
            return;
        auto obj = GraphicsObjectPtr::DownCast(hit->Selectable());
        if (!obj || !doc->nodeFromGraphicsObject(obj))
            return;
        const auto picked = selector->PickedPoint(1);
        try {
            auto src = obj;
            if (auto inst = OccHandle<AIS_ConnectedInteractive>::DownCast(obj))
                src = inst->ConnectedTo();
            TopoDS_Shape shape;
            if (auto ais = OccHandle<AIS_Shape>::DownCast(src)) {
                if (!ais->Shape().IsNull())
                    shape = ais->Shape().Moved(TopLoc_Location(obj->Transformation()));
            }
            auto cam = v->Camera();
            const auto direction
                = cam->IsOrthographic() ? cam->Direction() : gp_Dir(gp_Vec(cam->Eye(), picked));
            auto f = resolve(
                shape, gp_Lin(picked, direction), mode->currentIndex(), v->Convert(qRound(6 * ratio)));
            if (preview) {
                auto outline = makeOccHandle<AIS_Shape>(f.shape);
                outline->SetColor(Quantity_NOC_CYAN1);
                outline->SetWidth(1.6 * ratio);
                outline->SetDisplayMode(AIS_WireFrame);
                outline->SetZLayer(Graphic3d_ZLayerId_Topmost);
                hover = outline;
                doc->graphicsScene()->addObject(hover, GraphicsScene::AddObjectDisableSelectionMode);
                doc->graphicsScene()->redraw();
                return;
            }
            if (items.size() == 2)
                items.clear();
            items.push_back(std::move(f));
            update();
        }
        catch (const QString& msg) {
            if (!preview)
                hint->setText(msg);
        }
        catch (const Standard_Failure&) {
            if (!preview)
                hint->setText("No usable CAD surface. Try Point to point.");
        }
        catch (const IMeasureError&) {
            if (!preview)
                hint->setText("Cannot measure that feature. Try Point to point.");
        }
    }
    void update();
    void render();
};

void QuickMeasure::State::update()
{
    erase();
    clipboard.clear();
    copy->setEnabled(false);
    reset->setEnabled(!items.empty());
    first->setText(items.empty() ? "A     Select a feature" : "A     " + items[0].name);
    second->setText(items.size() < 2 ? "B     Select another feature" : "B     " + items[1].name);
    second->setVisible(!items.empty());
    span->hide();
    title->clear();
    value->clear();
    details->clear();
    hint->setText(items.empty() ? (mode->currentIndex() == Points
                          ? "Click any two points on the model."
                          : "Click a face, edge or vertex. Zoom in to pick small features.")
            : items.size() == 1 ? "Click a second feature to compare."
                                : "Click to start a new measurement.");
    if (!items.empty()) {
        try {
            render();
            copy->setEnabled(!clipboard.isEmpty());
        }
        catch (const Standard_Failure&) {
            hint->setText("Unable to resolve this geometry. Try Points.");
        }
        catch (const IMeasureError&) {
            hint->setText("Unable to find a distance. Try Points.");
        }
    }
    if (!copy->isEnabled()) {
        value->clear();
        details->clear();
        title->clear();
    }
    doc->graphicsScene()->redraw();
}

void QuickMeasure::State::render()
{
    const auto& a = items[0];
    QString rows;
    auto mainValue = [&](QString label, QString reading) {
        title->setText(label);
        value->setText(reading);
        clipboard = label + "\t" + reading;
    };
    auto row = [&](QString label, QString reading) {
        rows += "<tr><td>" + label.toHtmlEscaped() + "</td><td align=\"right\"><b>" + reading.toHtmlEscaped()
            + "</b></td></tr>";
        clipboard += "\n" + label + "\t" + reading;
    };
    auto xyz = [&](gp_XYZ p, QString prefix) {
        row(prefix + "X", length(p.X()));
        row(prefix + "Y", length(p.Y()));
        row(prefix + "Z", length(p.Z()));
    };
    highlight(a.shape, Quantity_NOC_ORANGE);
    if (items.size() == 1) {
        if (a.radius > 0.) {
            mainValue("Diameter", length(2 * a.radius));
            row("Radius", length(a.radius));
            if (!a.cylinder)
                xyz(a.center->XYZ(), "Center ");
        }
        else if (a.area > 0.)
            mainValue("Area", number(a.area / (scale() * scale())) + " " + unit->currentText() + "²");
        else if (a.length > 0.)
            mainValue("Length", length(a.length));
        else {
            mainValue(a.sampled ? "Sampled position" : "Position", "A");
            xyz(a.hit.XYZ(), "");
        }
        if (a.radius > 0. && a.area > 0.)
            row("Area", number(a.area / (scale() * scale())) + " " + unit->currentText() + "²");
        if (a.length > 0. && (a.radius > 0. || a.area > 0.))
            row(a.area > 0. ? "Perimeter" : "Arc length", length(a.length));
        caption(a.hit, a.length > 0. ? "A   " + title->text() + "  " + value->text() : "A");
    }
    else {
        const auto& b = items[1];
        highlight(b.shape, Quantity_NOC_DEEPSKYBLUE1);
        int comparison = Minimum;
        if (a.center && b.center) {
            QSignalBlocker block(span);
            const int old = span->currentData().toInt();
            span->clear();
            span->addItem("Minimum distance", Minimum);
            if (!a.cylinder && !b.cylinder)
                span->addItem("Center to center", Centers);
            span->addItem("Axis to axis", Axes);
            span->setCurrentIndex(std::max(0, span->findData(old)));
            comparison = span->currentData().toInt();
            span->show();
        }
        const auto [p, q] = endpoints(a, b, comparison);
        const double distance = p.Distance(q);
        const bool points = a.shape.ShapeType() == TopAbs_VERTEX && b.shape.ShapeType() == TopAbs_VERTEX;
        const QString name = comparison == Centers ? "Center to center"
            : comparison == Axes                   ? "Axis to axis"
            : points                               ? "Distance"
                                                   : "Minimum distance";
        mainValue(name, length(distance));
        xyz(q.XYZ() - p.XYZ(), "Δ");
        if (a.direction && b.direction) {
            const double cosAngle = std::clamp(std::abs(a.direction->Dot(*b.direction)), 0., 1.);
            double angle = std::acos(cosAngle) * 180. / std::acos(-1.);
            if (a.plane != b.plane)
                angle = 90. - angle;
            row("Angle", number(angle) + "°");
        }
        if (a.center && b.center && comparison == Minimum) {
            const bool cylinders = a.cylinder || b.cylinder;
            const auto pair = endpoints(a, b, cylinders ? Axes : Centers);
            row(cylinders ? "Axis spacing" : "Center spacing", length(pair.first.Distance(pair.second)));
        }
        if (a.radius > 0.)
            row("Diameter A", length(2 * a.radius));
        if (b.radius > 0.)
            row("Diameter B", length(2 * b.radius));
        if (a.sampled || b.sampled)
            hint->setText("Includes a sampled mesh point.");
        if (distance > Precision::Confusion()) {
            highlight(BRepBuilderAPI_MakeEdge(p, q).Edge(), Quantity_NOC_YELLOW);
            const auto cam = doc->v3dView()->Camera();
            const auto aScreen = cam->Project(p), bScreen = cam->Project(q);
            if (std::hypot(
                    (aScreen.X() - bScreen.X()) * view->width(), (aScreen.Y() - bScreen.Y()) * view->height())
                > 240.) {
                caption(p, "A");
                caption(q, "B");
            }
        }
        caption(gp_Pnt((p.XYZ() + q.XYZ()) * .5), length(distance));
    }
    details->setText("<table width=\"100%\" cellspacing=\"4\" cellpadding=\"2\">" + rows + "</table>");
}

QuickMeasure::QuickMeasure(WidgetGuiDocument* owner)
    : QWidget(owner)
    , d(std::make_unique<State>())
{
    d->panel = this;
    d->owner = owner;
    d->view = owner->view()->widget();
    d->doc = owner->guiDocument();
    d->hoverTimer.setSingleShot(true);
    connect(&d->hoverTimer, &QTimer::timeout, this, [this] {
        if (d->active && isVisible() && !d->pressed)
            d->pick(d->hoverPos, true);
    });
    setObjectName("quickMeasure");
    setFixedWidth(304);
    setStyleSheet(
        "#quickMeasure{border-left:1px solid rgba(135,146,158,95);}"
        "#quickMeasure QLabel,#quickMeasure QPushButton,#quickMeasure QComboBox{font:14px 'Segoe UI';}"
        "#quickMeasure QLabel#measureHeader{font:600 19px 'Segoe UI';}"
        "#quickMeasure QLabel#measureValue{font:600 23px 'Segoe UI';color:#35a6ed;}"
        "#quickMeasure QLabel#measureA,#quickMeasure QLabel#measureB{padding:7px 8px;border-radius:3px;}"
        "#quickMeasure QLabel#measureA{border-left:3px solid #ed9739;background:rgba(233,151,57,22);}"
        "#quickMeasure QLabel#measureB{border-left:3px solid #369fe5;background:rgba(54,159,229,22);}"
        "#quickMeasure QPushButton{padding:5px 9px;}"
        "#quickMeasure QComboBox{padding:5px 6px;}");
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(13, 12, 13, 12);
    layout->setSpacing(10);
    auto head = new QHBoxLayout;
    auto header = new QLabel("Measure");
    header->setObjectName("measureHeader");
    head->addWidget(header, 1);
    auto close = new QPushButton("Done");
    close->setObjectName("measureDone");
    head->addWidget(close);
    connect(close, &QPushButton::clicked, this, &QuickMeasure::closeRequested);
    layout->addLayout(head);
    auto combo = [](QString id, QString name) {
        auto c = new QComboBox;
        c->setObjectName(id);
        c->setAccessibleName(name);
        c->setToolTip(name);
        return c;
    };
    d->mode = combo("measureMode", "Feature selection");
    d->mode->addItems({ "Automatic", "Point to point", "Faces only", "Edges only", "Vertices only" });
    layout->addWidget(d->mode);
    auto units = new QHBoxLayout;
    d->unit = combo("measureUnit", "Length unit");
    d->unit->addItem("mm", 1.);
    d->unit->addItem("cm", 10.);
    d->unit->addItem("m", 1000.);
    d->unit->addItem("in", 25.4);
    d->digits = combo("measureDecimals", "Decimal places");
    for (int i = 0; i <= 6; ++i)
        d->digits->addItem(QString::number(i) + (i == 1 ? " decimal" : " decimals"));
    d->unit->setCurrentIndex(std::clamp(QSettings().value("robot/measureUnit", 0).toInt(), 0, 3));
    d->digits->setCurrentIndex(std::clamp(QSettings().value("robot/measureDigits", 3).toInt(), 0, 6));
    units->addWidget(d->unit, 1);
    units->addWidget(d->digits, 2);
    layout->addLayout(units);
    auto scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto body = new QWidget;
    auto results = new QVBoxLayout(body);
    results->setContentsMargins(0, 0, 3, 0);
    results->setSpacing(8);
    auto label = [&](QString id) {
        auto item = new QLabel;
        item->setObjectName(id);
        item->setTextFormat(Qt::PlainText);
        item->setWordWrap(true);
        item->setMinimumWidth(1);
        results->addWidget(item);
        return item;
    };
    d->first = label("measureA");
    d->second = label("measureB");
    d->span = combo("measureSpan", "Compare faces or curves");
    results->addWidget(d->span);
    results->addSpacing(6);
    d->title = label("measureTitle");
    d->value = label("measureValue");
    d->details = label("measureDetails");
    d->details->setTextFormat(Qt::RichText);
    for (auto output : { d->value, d->details })
        output->setTextInteractionFlags(Qt::TextSelectableByMouse);
    d->hint = label("measureHint");
    results->addStretch();
    scroll->setWidget(body);
    layout->addWidget(scroll, 1);
    auto actions = new QHBoxLayout;
    d->reset = new QPushButton("Clear");
    d->reset->setObjectName("measureClear");
    d->copy = new QPushButton("Copy results");
    d->copy->setObjectName("measureCopy");
    actions->addWidget(d->reset);
    actions->addWidget(d->copy, 1);
    layout->addLayout(actions);
    auto more = new QPushButton("Classic measurement tools…");
    more->setObjectName("measureClassic");
    layout->addWidget(more);
    connect(more, &QPushButton::clicked, this, &QuickMeasure::classicRequested);
    connect(d->reset, &QPushButton::clicked, this, &QuickMeasure::clear);
    connect(
        d->copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(d->clipboard); });
    connect(d->mode, qOverload<int>(&QComboBox::currentIndexChanged), this, &QuickMeasure::clear);
    connect(d->unit, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int i) {
        QSettings().setValue("robot/measureUnit", i);
        d->update();
    });
    connect(d->digits, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int i) {
        QSettings().setValue("robot/measureDigits", i);
        d->update();
    });
    connect(d->span, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { d->update(); });
    auto esc = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(esc, &QShortcut::activated, this, [this] {
        if (d->items.empty())
            emit closeRequested();
        else
            clear();
    });
    hide();
}

QuickMeasure::~QuickMeasure() = default;

void QuickMeasure::clear()
{
    d->items.clear();
    d->update();
}

void QuickMeasure::setActive(bool on)
{
    if (on == d->active)
        return;
    d->active = on;
    if (on) {
        d->jointButton = d->owner->findChild<QToolButton*>("toggleJoints");
        d->restoreJoints = d->jointButton && d->jointButton->isChecked();
        if (d->jointButton) {
            d->jointButton->setChecked(false);
            d->jointButton->setEnabled(false);
        }
        d->view->installEventFilter(this);
        show();
        d->view->setFocus();
    }
    else {
        d->pressed = false;
        d->view->removeEventFilter(this);
        hide();
        if (d->jointButton) {
            d->jointButton->setEnabled(true);
            d->jointButton->setChecked(d->restoreJoints);
        }
        d->view->setFocus();
    }
    if (auto motion = d->owner->findChild<QToolButton*>("stepMotion"))
        motion->setEnabled(!on);
    clear();
}

bool QuickMeasure::eventFilter(QObject* target, QEvent* event)
{
    if (target != d->view || !d->active)
        return false;
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseButtonRelease: {
        auto e = static_cast<QMouseEvent*>(event);
        d->clearHover();
        if (e->button() != Qt::LeftButton)
            return false;
        d->view->setFocus(Qt::MouseFocusReason);
        if (event->type() == QEvent::MouseButtonRelease) {
            if (d->pressed && (e->pos() - d->press).manhattanLength() <= QApplication::startDragDistance())
                d->pick(e->pos());
            d->pressed = false;
        }
        else {
            d->pressed = event->type() == QEvent::MouseButtonPress;
            d->press = e->pos();
        }
        return true;
    }
    case QEvent::MouseMove:
        if (d->pressed)
            return true;
        if (static_cast<QMouseEvent*>(event)->buttons() == Qt::NoButton) {
            d->clearHover();
            d->hoverPos = static_cast<QMouseEvent*>(event)->pos();
            d->hoverTimer.start(85);
            return true;
        }
        break;
    case QEvent::KeyPress:
        d->clearHover();
        if (static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
            if (d->items.empty())
                emit closeRequested();
            else
                clear();
            return true;
        }
        break;
    case QEvent::WindowDeactivate:
    case QEvent::Hide:
        d->pressed = false;
        d->clearHover();
        break;
    case QEvent::Wheel:
    case QEvent::Leave:
        d->clearHover();
        break;
    case QEvent::ScreenChangeInternal:
        d->update();
        break;
    default:
        break;
    }
    return false;
}
} // namespace Mayo
