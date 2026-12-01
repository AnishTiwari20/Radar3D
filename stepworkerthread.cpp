#include "stepworkerthread.h"
#include "steploader.h"
#include "fbxloader.h"
#include "radar3dview.h"

#include <QFileInfo>
#include <QDir>
#include <QFile>
#include <QDataStream>
#include <QDateTime>
#include <QDebug>
#include <QVector3D>
#include <QMap>
#include <QHash>
#include <cmath>

#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_TShape.hxx>
#include <TopExp_Explorer.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopTools_MapOfShape.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <Poly_Triangulation.hxx>
#include <Poly_Triangle.hxx>
#include <Bnd_Box.hxx>
#include <BRepBndLib.hxx>
#include <gp_Pnt.hxx>
#include <gp_Dir.hxx>
#include <gp_Mat.hxx>

#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <TDataStd_Name.hxx>
#include <TDF_LabelSequence.hxx>
#include <Quantity_Color.hxx>
#include <Quantity_TypeOfColor.hxx>
#include <Standard_Failure.hxx>

static inline QColor occtColorToQColor(const Quantity_Color &c)
{
    double r = 0.0, g = 0.0, b = 0.0;
    c.Values(r, g, b, Quantity_TOC_RGB);
    return QColor(qBound(0, static_cast<int>(std::round(r * 255.0)), 255),
                  qBound(0, static_cast<int>(std::round(g * 255.0)), 255),
                  qBound(0, static_cast<int>(std::round(b * 255.0)), 255));
}

StepWorkerThread::StepWorkerThread(const QString &filePath,
                                   const QString &modelName,
                                   bool isMultiFile,
                                   QObject *parent)
    : QThread(parent),
      m_filePath(filePath),
      m_modelName(modelName),
      m_isMultiFile(isMultiFile),
      m_cancelled(false),
      m_extractedComponentCount(0)
{
}

StepWorkerThread::~StepWorkerThread()
{
    cancel();
    wait();
}


void StepWorkerThread::cancel()
{
    m_cancelled.store(true);
}

void StepWorkerThread::run()
{
    m_timer.start();
    m_result.filePath = m_filePath;
    m_result.modelName = m_modelName;
    m_result.success = false;
    m_result.components.clear();
    m_result.totalTriangles = 0;
    m_extractedComponentCount = 0;
    m_nameCounts.clear();
    m_protoFaceColorCache.clear();
    m_hasMeshBounds = false;

    QFileInfo fi(m_filePath);
    double sizeMb = fi.size() / (1024.0 * 1024.0);

    // Fast path: FBX 3D Asset Loading via ufbx
    QString ext = fi.suffix().toLower();
    if (ext == "fbx")
    {
        try
        {
            emit progressUpdated(10, QString("Reading FBX model data (%1 MB)...").arg(sizeMb, 0, 'f', 1));

            FbxLoader fbxLoader;
            auto progressCb = [this](int percent, const QString &text) {
                emit progressUpdated(percent, text);
            };

            bool ok = fbxLoader.load(m_filePath, m_result, progressCb, &m_cancelled);
            if (m_cancelled.load())
                return;

            if (ok)
            {
                saveCache(m_filePath, m_result);
                emit progressUpdated(100, QString("Completed in %1s (%2 parts, %3 triangles)")
                                            .arg(m_result.loadTimeMs / 1000.0, 0, 'f', 1)
                                            .arg(m_result.components.size())
                                            .arg(m_result.totalTriangles));
                emit loadFinished(true, QString());
            }
            else
            {
                emit loadFinished(false, m_result.errorMessage.isEmpty() ? "Failed to load FBX file" : m_result.errorMessage);
            }
        }
        catch (const std::exception &e)
        {
            emit loadFinished(false, QString("FBX Exception: %1").arg(e.what()));
        }
        catch (...)
        {
            emit loadFinished(false, "Unknown error while loading FBX file");
        }
        return;
    }

    try
    {
        emit progressUpdated(8, QString("Reading CAD data (%1 MB)...").arg(sizeMb, 0, 'f', 1));

        if (m_cancelled.load())
            return;

        // 1. Load STEP file topology via OpenCASCADE
        StepLoader loader;
        emit progressUpdated(18, "Parsing STEP topology & assembly tree...");

        bool loaded = loader.load(m_filePath);
        if (!loaded || loader.shape().IsNull())
        {
            m_result.errorMessage = "Failed to parse CAD geometry from file: " + fi.fileName();
            emit loadFinished(false, m_result.errorMessage);
            return;
        }

        if (m_cancelled.load())
            return;

        emit progressUpdated(42, "Computing bounding box & optimal mesh resolution...");

        // 2. Bounding Box & Adaptive Deflection
        TopoDS_Shape rootShape = loader.shape();
        Bnd_Box bnd;
        BRepBndLib::Add(rootShape, bnd);
        if (!bnd.IsVoid())
        {
            double xmin = 0.0, ymin = 0.0, zmin = 0.0, xmax = 0.0, ymax = 0.0, zmax = 0.0;
            bnd.Get(xmin, ymin, zmin, xmax, ymax, zmax);
            m_result.xmin = xmin; m_result.ymin = ymin; m_result.zmin = zmin;
            m_result.xmax = xmax; m_result.ymax = ymax; m_result.zmax = zmax;
        }

        double sx = m_result.xmax - m_result.xmin;
        double sy = m_result.ymax - m_result.ymin;
        double sz = m_result.zmax - m_result.zmin;
        double maxDim = qMax(sx, qMax(sy, sz));

        double minDefl = qMax(1e-4, qMin(0.25, maxDim * 0.001));
        double deflFactor = 0.0018;
        double angularDeflection = 0.55;
        if (sizeMb > 40.0)
        {
            minDefl = qMax(1e-4, qMin(1.20, maxDim * 0.004));
            deflFactor = 0.0055;
            angularDeflection = 0.85;
        }
        else if (sizeMb > 15.0)
        {
            minDefl = qMax(1e-4, qMin(0.85, maxDim * 0.003));
            deflFactor = 0.0040;
            angularDeflection = 0.75;
        }
        else if (sizeMb > 5.0)
        {
            minDefl = qMax(1e-4, qMin(0.50, maxDim * 0.0025));
            deflFactor = 0.0028;
            angularDeflection = 0.65;
        }
        double deflection = qBound(minDefl, maxDim * deflFactor, 35.0);

        if (m_cancelled.load())
            return;

        emit progressUpdated(52, QString("Multi-core 3D tessellation in parallel (deflection %1 mm)...")
                                    .arg(deflection, 0, 'f', 2));

        // 3. Parallel multi-core tessellation across all CPU cores
        BRepMesh_IncrementalMesh preMesher(rootShape,
                                           deflection,
                                           false,
                                           angularDeflection,
                                           true /* isInParallel = true */);

        if (m_cancelled.load())
            return;

        emit progressUpdated(72, "Extracting component meshes, colors, and vertex buffers...");

        // 4. Extract geometry and colors
        Handle(TDocStd_Document) doc = loader.document();
        bool loadedViaDoc = false;
        if (!doc.IsNull())
        {
            Handle(XCAFDoc_ShapeTool) shapeTool = XCAFDoc_DocumentTool::ShapeTool(doc->Main());
            if (!shapeTool.IsNull())
            {
                TDF_LabelSequence freeShapes;
                shapeTool->GetFreeShapes(freeShapes);
                if (freeShapes.Length() > 0)
                {
                    extractFromDocument(doc, rootShape, deflection);
                    loadedViaDoc = (m_result.components.size() > 0);
                }
            }
        }

        if (loadedViaDoc)
        {
            m_protoFaceColorCache.clear();
        }
        if (!loadedViaDoc && !rootShape.IsNull())
        {
            m_protoFaceColorCache.clear();
            extractFromShapeDirect(rootShape, deflection);
        }

        if (m_cancelled.load())
            return;

        emit progressUpdated(92, "Saving fast scene cache for instant future loads...");

        // 5. Save fast cache
        saveCache(m_filePath, m_result);

        m_result.loadTimeMs = m_timer.elapsed();
        m_result.success = true;

        emit progressUpdated(100, QString("Completed in %1s (%2 parts, %3 triangles)")
                                    .arg(m_result.loadTimeMs / 1000.0, 0, 'f', 1)
                                    .arg(m_result.components.size())
                                    .arg(m_result.totalTriangles));

        emit loadFinished(true, QString());
    }
    catch (const Standard_Failure &e)
    {
        qWarning() << "OCCT Exception in StepWorkerThread:" << e.GetMessageString();
        m_result.errorMessage = QString("OCCT error: %1").arg(e.GetMessageString());
        emit loadFinished(false, m_result.errorMessage);
    }
    catch (const std::exception &e)
    {
        qWarning() << "Exception in StepWorkerThread:" << e.what();
        m_result.errorMessage = QString("Error: %1").arg(e.what());
        emit loadFinished(false, m_result.errorMessage);
    }
    catch (...)
    {
        qWarning() << "Unknown exception in StepWorkerThread";
        m_result.errorMessage = "An unknown error occurred during STEP processing";
        emit loadFinished(false, m_result.errorMessage);
    }
}

void StepWorkerThread::extractFromDocument(const Handle(TDocStd_Document) &document,
                                          const TopoDS_Shape &rootShape,
                                          double deflection)
{
    Q_UNUSED(rootShape);
    if (document.IsNull())
        return;

    Handle(XCAFDoc_ShapeTool) shapeTool = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    Handle(XCAFDoc_ColorTool) colorTool = XCAFDoc_DocumentTool::ColorTool(document->Main());
    if (shapeTool.IsNull())
        return;

    bool docHasColors = false;
    if (!colorTool.IsNull())
    {
        TDF_LabelSequence colorLabels;
        colorTool->GetColors(colorLabels);
        docHasColors = (colorLabels.Length() > 0);
    }

    TDF_LabelSequence freeShapes;
    shapeTool->GetFreeShapes(freeShapes);

    for (const TDF_Label &lbl : freeShapes)
    {
        if (m_cancelled.load())
            return;
        processLabel(lbl, shapeTool, colorTool, docHasColors, deflection, 0, TopLoc_Location());
    }
}

void StepWorkerThread::processLabel(const TDF_Label &label,
                                    const Handle(XCAFDoc_ShapeTool) &shapeTool,
                                    const Handle(XCAFDoc_ColorTool) &colorTool,
                                    bool docHasColors,
                                    double deflection,
                                    int level,
                                    const TopLoc_Location &parentLoc)
{
    if (m_cancelled.load())
        return;

    QString name = "<Unnamed Component>";
    Handle(TDataStd_Name) nameAttr;
    if (label.FindAttribute(TDataStd_Name::GetID(), nameAttr))
    {
        name = QString::fromUtf16(reinterpret_cast<const ushort *>(nameAttr->Get().ToExtString())).trimmed();
    }

    // 1. Assembly
    if (shapeTool->IsAssembly(label))
    {
        TDF_LabelSequence components;
        shapeTool->GetComponents(label, components);
        if (components.Length() > 0)
        {
            TopLoc_Location currentLoc = parentLoc * shapeTool->GetLocation(label);

            for (const TDF_Label &compLbl : components)
            {
                if (m_cancelled.load())
                    return;
                processLabel(compLbl, shapeTool, colorTool, docHasColors, deflection, level + 1, currentLoc);
            }
            return;
        }
    }

    // 2. Reference / Instance
    if (shapeTool->IsReference(label))
    {
        TDF_Label referred;
        if (!shapeTool->GetReferredShape(label, referred))
            return;

        TopLoc_Location combinedLoc = parentLoc * shapeTool->GetLocation(label);

        int refHops = 0;
        while (shapeTool->IsReference(referred) && refHops < 16)
        {
            combinedLoc = combinedLoc * shapeTool->GetLocation(referred);
            TDF_Label nextReferred;
            if (!shapeTool->GetReferredShape(referred, nextReferred))
                break;
            referred = nextReferred;
            refHops++;
        }

        if (name.isEmpty() || name == "<Unnamed Component>")
        {
            if (referred.FindAttribute(TDataStd_Name::GetID(), nameAttr))
            {
                name = QString::fromUtf16(reinterpret_cast<const ushort *>(nameAttr->Get().ToExtString())).trimmed();
            }
        }

        if (shapeTool->IsAssembly(referred))
        {
            TDF_LabelSequence subComponents;
            shapeTool->GetComponents(referred, subComponents);
            if (subComponents.Length() > 0)
            {
                for (const TDF_Label &subCompLbl : subComponents)
                {
                    if (m_cancelled.load())
                        return;
                    processLabel(subCompLbl, shapeTool, colorTool, docHasColors, deflection, level + 1, combinedLoc);
                }
                return;
            }
        }

        if (name.isEmpty() || name == "<Unnamed Component>")
        {
            name = QString("Part_%1").arg(m_extractedComponentCount + 1);
        }

        TopoDS_Shape componentShape = shapeTool->GetShape(referred);
        if (componentShape.IsNull())
            componentShape = shapeTool->GetShape(label);

        if (componentShape.IsNull())
            return;

        if (!combinedLoc.IsIdentity())
        {
            componentShape.Move(combinedLoc);
        }

        QColor compColor;
        bool hasColor = getEffectiveColor(label, referred, componentShape, colorTool, docHasColors, compColor);

        extractShapeOrBodies(componentShape, name, compColor, hasColor, docHasColors, (level == 0), deflection,
                             shapeTool, colorTool, label, referred);
        return;
    }

    // 3. Simple Part
    if (name.isEmpty() || name == "<Unnamed Component>")
    {
        name = QString("Part_%1").arg(m_extractedComponentCount + 1);
    }

    TopoDS_Shape shape = shapeTool->GetShape(label);
    if (shape.IsNull())
        return;

    if (!parentLoc.IsIdentity())
    {
        shape.Move(parentLoc);
    }

    QColor compColor;
    bool hasColor = getEffectiveColor(label, TDF_Label(), shape, colorTool, docHasColors, compColor);

    extractShapeOrBodies(shape, name, compColor, hasColor, docHasColors, (level == 0), deflection,
                         shapeTool, colorTool, label, TDF_Label());
}

QString StepWorkerThread::makeUniqueName(const QString &baseName)
{
    QString clean = baseName.trimmed();
    if (clean.isEmpty())
    {
        clean = QString("Part_%1").arg(m_extractedComponentCount + 1);
    }
    int count = m_nameCounts.value(clean, 0) + 1;
    m_nameCounts.insert(clean, count);
    if (count > 1)
    {
        return QString("%1 (%2)").arg(clean).arg(count);
    }
    return clean;
}

void StepWorkerThread::extractShapeOrBodies(const TopoDS_Shape &shape,
                                            const QString &componentName,
                                            const QColor &defaultColor,
                                            bool hasColor,
                                            bool docHasColors,
                                            bool allowCompoundSplit,
                                            double deflection,
                                            const Handle(XCAFDoc_ShapeTool) &shapeTool,
                                            const Handle(XCAFDoc_ColorTool) &colorTool,
                                            const TDF_Label &label,
                                            const TDF_Label &referredLabel)
{
    if (shape.IsNull() || m_cancelled.load())
        return;

    // Split top-level flat multi-body compounds so solids/shells are individually selectable,
    // without exploding XCAF assembly parts into thousands of separate GPU draw calls.
    if (allowCompoundSplit &&
        (shape.ShapeType() == TopAbs_COMPOUND || shape.ShapeType() == TopAbs_COMPSOLID) &&
        m_extractedComponentCount < 1000)
    {
        QVector<TopoDS_Shape> bodies;
        QVector<QString> bodySuffixes;
        TopTools_MapOfShape seen;
        const int maxSplitBodies = 250;

        int solidIdx = 0;
        for (TopExp_Explorer exp(shape, TopAbs_SOLID); exp.More(); exp.Next())
        {
            const TopoDS_Shape &s = exp.Current();
            if (seen.Add(s))
            {
                bodies.append(s);
                bodySuffixes.append(QString("Solid_%1").arg(++solidIdx));
                if (bodies.size() > maxSplitBodies)
                    break;
            }
        }

        if (bodies.size() <= maxSplitBodies)
        {
            int shellIdx = 0;
            for (TopExp_Explorer exp(shape, TopAbs_SHELL, TopAbs_SOLID); exp.More(); exp.Next())
            {
                const TopoDS_Shape &s = exp.Current();
                if (seen.Add(s))
                {
                    bodies.append(s);
                    bodySuffixes.append(QString("Surface_%1").arg(++shellIdx));
                    if (bodies.size() > maxSplitBodies)
                        break;
                }
            }
        }

        if (bodies.size() <= maxSplitBodies)
        {
            TopExp_Explorer faceExp(shape, TopAbs_FACE, TopAbs_SHELL);
            if (faceExp.More())
            {
                BRep_Builder builder;
                TopoDS_Compound freeFacesComp;
                builder.MakeCompound(freeFacesComp);
                int freeFaceCount = 0;
                for (; faceExp.More(); faceExp.Next())
                {
                    const TopoDS_Shape &f = faceExp.Current();
                    if (seen.Add(f))
                    {
                        builder.Add(freeFacesComp, f);
                        freeFaceCount++;
                    }
                }
                if (freeFaceCount > 0)
                {
                    bodies.append(freeFacesComp);
                    bodySuffixes.append(QString("Faces"));
                }
            }
        }

        if (bodies.size() > 1 && bodies.size() <= maxSplitBodies)
        {
            for (int b = 0; b < bodies.size(); ++b)
            {
                if (m_cancelled.load())
                    return;
                QColor bodyColor = defaultColor;
                bool bodyHasColor = hasColor;
                if (docHasColors && !colorTool.IsNull())
                {
                    Quantity_Color oc;
                    if (colorTool->GetColor(bodies[b], XCAFDoc_ColorSurf, oc) ||
                        colorTool->GetColor(bodies[b], XCAFDoc_ColorGen, oc) ||
                        colorTool->GetColor(bodies[b], XCAFDoc_ColorCurv, oc))
                    {
                        bodyColor = occtColorToQColor(oc);
                        bodyHasColor = true;
                    }
                }
                extractShapeMesh(bodies[b],
                                 QString("%1_%2").arg(componentName, bodySuffixes[b]),
                                 bodyColor, bodyHasColor, docHasColors, deflection,
                                 shapeTool, colorTool, label, referredLabel);
            }
            return;
        }
    }

    extractShapeMesh(shape, componentName, defaultColor, hasColor, docHasColors, deflection,
                     shapeTool, colorTool, label, referredLabel);
}

void StepWorkerThread::extractFromShapeDirect(const TopoDS_Shape &shape, double deflection)
{
    if (shape.IsNull())
        return;

    const int maxDirectParts = 250;
    int totalAdded = 0;

    auto extractWithOverflowBatch = [&](TopAbs_ShapeEnum targetType,
                                        TopAbs_ShapeEnum avoidType,
                                        const QString &prefix,
                                        const QString &overflowName) {
        TopExp_Explorer exp = (avoidType == TopAbs_SHAPE)
                                  ? TopExp_Explorer(shape, targetType)
                                  : TopExp_Explorer(shape, targetType, avoidType);
        int count = 0;
        BRep_Builder overflowBuilder;
        TopoDS_Compound overflowComp;
        bool hasOverflow = false;

        while (exp.More() && !m_cancelled.load())
        {
            const TopoDS_Shape &subShape = exp.Current();
            if (totalAdded < maxDirectParts)
            {
                count++;
                totalAdded++;
                extractShapeMesh(subShape, QString("%1_%2").arg(prefix).arg(count), QColor(), false, false, deflection);
            }
            else
            {
                if (!hasOverflow)
                {
                    overflowBuilder.MakeCompound(overflowComp);
                    hasOverflow = true;
                }
                overflowBuilder.Add(overflowComp, subShape);
                totalAdded++;
            }
            exp.Next();
        }

        if (hasOverflow && !m_cancelled.load())
        {
            extractShapeMesh(overflowComp, overflowName, QColor(), false, false, deflection);
        }
    };

    // 1. Solids
    extractWithOverflowBatch(TopAbs_SOLID, TopAbs_SHAPE, "Solid", "Solids_Batch");
    // 2. Free Shells
    extractWithOverflowBatch(TopAbs_SHELL, TopAbs_SOLID, "Surface", "Surfaces_Batch");
    // 3. Free Faces
    extractWithOverflowBatch(TopAbs_FACE, TopAbs_SHELL, "Face", "Faces_Batch");

    if (totalAdded == 0 && !m_cancelled.load())
    {
        extractShapeMesh(shape, "Model_Geometry", QColor(), false, false, deflection);
    }
}

void StepWorkerThread::extractShapeMesh(const TopoDS_Shape &shape,
                                       const QString &componentName,
                                       const QColor &defaultColor,
                                       bool hasColor,
                                       bool docHasColors,
                                       double deflection,
                                       const Handle(XCAFDoc_ShapeTool) &shapeTool,
                                       const Handle(XCAFDoc_ColorTool) &colorTool,
                                       const TDF_Label &label,
                                       const TDF_Label &referredLabel)
{
    Q_UNUSED(label);
    Q_UNUSED(deflection);
    if (shape.IsNull() || m_cancelled.load())
        return;

    // Subshape color pre-lookup cached per prototype TShape: ONLY if document has colors
    QHash<const TopoDS_TShape *, QColor> faceColorMap;
    const TDF_Label &colorLabel = referredLabel.IsNull() ? label : referredLabel;
    if (docHasColors && !colorTool.IsNull() && !shapeTool.IsNull() && !colorLabel.IsNull() && colorLabel.HasChild())
    {
        TopoDS_Shape protoShape = shapeTool->GetShape(colorLabel);
        const TopoDS_TShape *protoKey = (!protoShape.IsNull() && !protoShape.TShape().IsNull())
                                            ? protoShape.TShape().get()
                                            : nullptr;
        if (protoKey && m_protoFaceColorCache.contains(protoKey))
        {
            faceColorMap = m_protoFaceColorCache.value(protoKey);
        }
        else
        {
            TDF_LabelSequence subShapes;
            shapeTool->GetSubShapes(colorLabel, subShapes);
            for (const TDF_Label &subL : subShapes)
            {
                Quantity_Color sc;
                if (colorTool->GetColor(subL, XCAFDoc_ColorSurf, sc) ||
                    colorTool->GetColor(subL, XCAFDoc_ColorGen, sc))
                {
                    TopoDS_Shape ss = shapeTool->GetShape(subL);
                    if (!ss.IsNull() && !ss.TShape().IsNull())
                    {
                        faceColorMap.insert(ss.TShape().get(), occtColorToQColor(sc));
                    }
                }
            }
            if (protoKey)
            {
                m_protoFaceColorCache.insert(protoKey, faceColorMap);
            }
        }
    }

    struct ColorBucket {
        bool hasCustomColor = false;
        QVector<float> vertices;
        QVector<float> normals;
        QVector<unsigned int> indices;
    };

    QMap<QRgb, ColorBucket> colorBuckets;

    TopExp_Explorer faceExplorer(shape, TopAbs_FACE);
    int exploredFaces = 0;
    while (faceExplorer.More())
    {
        if ((++exploredFaces & 255) == 0 && m_cancelled.load())
            return;

        TopoDS_Face face = TopoDS::Face(faceExplorer.Current());
        TopLoc_Location location;
        Handle(Poly_Triangulation) triangulation = BRep_Tool::Triangulation(face, location);

        if (triangulation.IsNull())
        {
            faceExplorer.Next();
            continue;
        }

        const int nodeCount = triangulation->NbNodes();
        const int nbTriangles = triangulation->NbTriangles();
        if (nodeCount == 0 || nbTriangles == 0)
        {
            faceExplorer.Next();
            continue;
        }

        // Color resolution for this face
        QColor faceColor = defaultColor;
        bool faceHasCustom = hasColor;
        bool foundFaceColor = false;

        if (docHasColors && !faceColorMap.isEmpty() && !face.TShape().IsNull())
        {
            auto it = faceColorMap.find(face.TShape().get());
            if (it != faceColorMap.end())
            {
                faceColor = it.value();
                faceHasCustom = true;
                foundFaceColor = true;
            }
        }
        if (docHasColors && !foundFaceColor && !colorTool.IsNull())
        {
            Quantity_Color occtColor;
            if (colorTool->GetColor(face, XCAFDoc_ColorSurf, occtColor) ||
                colorTool->GetColor(face, XCAFDoc_ColorGen, occtColor))
            {
                faceColor = occtColorToQColor(occtColor);
                faceHasCustom = true;
            }
        }

        // Default metallic base tone if no custom CAD color
        if (!faceHasCustom)
        {
            faceColor = QColor(140, 148, 160);
        }

        ColorBucket &bucket = colorBuckets[faceColor.rgba()];
        bucket.hasCustomColor = faceHasCustom;
        const unsigned int baseIndex = static_cast<unsigned int>(bucket.vertices.size() / 3);
        bucket.vertices.reserve(bucket.vertices.size() + nodeCount * 3);
        bucket.normals.reserve(bucket.normals.size() + nodeCount * 3);
        bucket.indices.reserve(bucket.indices.size() + nbTriangles * 3);

        QVector<QVector3D> facePositions;
        facePositions.reserve(nodeCount);
        for (int n = 1; n <= nodeCount; ++n)
        {
            gp_Pnt p = triangulation->Node(n);
            p.Transform(location.Transformation());
            facePositions.append(QVector3D(static_cast<float>(p.X()),
                                           static_cast<float>(p.Y()),
                                           static_cast<float>(p.Z())));
        }

        QVector<QVector3D> nodeNormals(nodeCount, QVector3D(0.0f, 0.0f, 0.0f));
        const bool isReversed = (face.Orientation() == TopAbs_REVERSED);
        const bool isMirrored = (location.Transformation().VectorialPart().Determinant() < 0.0);
        const bool flipWinding = (isReversed != isMirrored);

        // Use CAD analytical normals if present for high quality & speed
        if (triangulation->HasNormals())
        {
            for (int n = 1; n <= nodeCount; ++n)
            {
                gp_Dir norm = triangulation->Normal(n);
                norm.Transform(location.Transformation());
                if (isReversed)
                    norm.Reverse();
                nodeNormals[n - 1] = QVector3D(static_cast<float>(norm.X()),
                                               static_cast<float>(norm.Y()),
                                               static_cast<float>(norm.Z()));
            }
        }
        else
        {
            for (int i = 1; i <= nbTriangles; ++i)
            {
                const Poly_Triangle &tri = triangulation->Triangle(i);
                int n1 = 0, n2 = 0, n3 = 0;
                tri.Get(n1, n2, n3);
                if (n1 < 1 || n1 > nodeCount || n2 < 1 || n2 > nodeCount || n3 < 1 || n3 > nodeCount)
                    continue;

                const QVector3D &p1 = facePositions[n1 - 1];
                const QVector3D &p2 = facePositions[n2 - 1];
                const QVector3D &p3 = facePositions[n3 - 1];

                QVector3D triNormal = QVector3D::crossProduct(p2 - p1, p3 - p1);
                if (flipWinding)
                    triNormal = -triNormal;

                nodeNormals[n1 - 1] += triNormal;
                nodeNormals[n2 - 1] += triNormal;
                nodeNormals[n3 - 1] += triNormal;
            }
        }

        for (int n = 0; n < nodeCount; ++n)
        {
            const QVector3D &pos = facePositions[n];
            bucket.vertices.append(pos.x());
            bucket.vertices.append(pos.y());
            bucket.vertices.append(pos.z());

            const double px = static_cast<double>(pos.x());
            const double py = static_cast<double>(pos.y());
            const double pz = static_cast<double>(pos.z());
            if (!m_hasMeshBounds)
            {
                m_result.xmin = m_result.xmax = px;
                m_result.ymin = m_result.ymax = py;
                m_result.zmin = m_result.zmax = pz;
                m_hasMeshBounds = true;
            }
            else
            {
                if (px < m_result.xmin) m_result.xmin = px;
                if (px > m_result.xmax) m_result.xmax = px;
                if (py < m_result.ymin) m_result.ymin = py;
                if (py > m_result.ymax) m_result.ymax = py;
                if (pz < m_result.zmin) m_result.zmin = pz;
                if (pz > m_result.zmax) m_result.zmax = pz;
            }

            QVector3D nml = nodeNormals[n];
            if (nml.lengthSquared() > 1e-6f)
                nml.normalize();
            else
                nml = QVector3D(0.0f, 0.0f, 1.0f);

            bucket.normals.append(nml.x());
            bucket.normals.append(nml.y());
            bucket.normals.append(nml.z());
        }

        for (int i = 1; i <= nbTriangles; ++i)
        {
            const Poly_Triangle &tri = triangulation->Triangle(i);
            int n1 = 0, n2 = 0, n3 = 0;
            tri.Get(n1, n2, n3);
            if (n1 < 1 || n1 > nodeCount || n2 < 1 || n2 > nodeCount || n3 < 1 || n3 > nodeCount)
                continue;

            if (flipWinding)
            {
                bucket.indices.append(baseIndex + static_cast<unsigned int>(n1 - 1));
                bucket.indices.append(baseIndex + static_cast<unsigned int>(n3 - 1));
                bucket.indices.append(baseIndex + static_cast<unsigned int>(n2 - 1));
            }
            else
            {
                bucket.indices.append(baseIndex + static_cast<unsigned int>(n1 - 1));
                bucket.indices.append(baseIndex + static_cast<unsigned int>(n2 - 1));
                bucket.indices.append(baseIndex + static_cast<unsigned int>(n3 - 1));
            }
        }

        faceExplorer.Next();
    }

    if (colorBuckets.isEmpty())
        return;

    ExtractedComponent comp;
    comp.name = makeUniqueName(componentName);
    comp.primaryColor = defaultColor;
    comp.hasCustomColor = hasColor;

    bool hasPrimary = false;
    for (auto it = colorBuckets.constBegin(); it != colorBuckets.constEnd(); ++it)
    {
        const ColorBucket &bucket = it.value();
        if (bucket.vertices.isEmpty() || bucket.indices.isEmpty())
            continue;

        QColor meshColor(it.key());
        if (!hasPrimary)
        {
            comp.primaryColor = meshColor;
            comp.hasCustomColor = bucket.hasCustomColor;
            hasPrimary = true;
        }

        ExtractedSubMesh sub;
        sub.colorRgb = it.key();
        sub.hasCustomColor = bucket.hasCustomColor;
        sub.vertexData = QByteArray(reinterpret_cast<const char *>(bucket.vertices.constData()),
                                    bucket.vertices.size() * static_cast<int>(sizeof(float)));
        sub.normalData = QByteArray(reinterpret_cast<const char *>(bucket.normals.constData()),
                                    bucket.normals.size() * static_cast<int>(sizeof(float)));
        sub.indexData = QByteArray(reinterpret_cast<const char *>(bucket.indices.constData()),
                                   bucket.indices.size() * static_cast<int>(sizeof(unsigned int)));
        sub.indexCount = static_cast<quint32>(bucket.indices.size());

        comp.subMeshes.append(sub);
        m_result.totalTriangles += (bucket.indices.size() / 3);
    }

    if (!comp.subMeshes.isEmpty())
    {
        m_result.components.append(comp);
        m_extractedComponentCount++;
    }
}

bool StepWorkerThread::getEffectiveColor(const TDF_Label &label,
                                         const TDF_Label &referredLabel,
                                         const TopoDS_Shape &shape,
                                         const Handle(XCAFDoc_ColorTool) &colorTool,
                                         bool docHasColors,
                                         QColor &color)
{
    if (!docHasColors || colorTool.IsNull())
        return false;

    Quantity_Color occtColor;

    // 1. Instance label color
    if (!label.IsNull())
    {
        if (colorTool->GetColor(label, XCAFDoc_ColorSurf, occtColor) ||
            colorTool->GetColor(label, XCAFDoc_ColorGen, occtColor)  ||
            colorTool->GetColor(label, XCAFDoc_ColorCurv, occtColor))
        {
            color = occtColorToQColor(occtColor);
            return true;
        }
    }

    // 2. Prototype / Referred label color
    if (!referredLabel.IsNull())
    {
        if (colorTool->GetColor(referredLabel, XCAFDoc_ColorSurf, occtColor) ||
            colorTool->GetColor(referredLabel, XCAFDoc_ColorGen, occtColor)  ||
            colorTool->GetColor(referredLabel, XCAFDoc_ColorCurv, occtColor))
        {
            color = occtColorToQColor(occtColor);
            return true;
        }
    }

    // 3. Direct shape entity color
    if (!shape.IsNull())
    {
        if (colorTool->GetColor(shape, XCAFDoc_ColorSurf, occtColor) ||
            colorTool->GetColor(shape, XCAFDoc_ColorGen, occtColor)  ||
            colorTool->GetColor(shape, XCAFDoc_ColorCurv, occtColor))
        {
            color = occtColorToQColor(occtColor);
            return true;
        }
    }

    return false;
}

bool StepWorkerThread::saveCache(const QString &sourceFilePath, const ModelLoadResult &result)
{
    if (result.components.isEmpty())
        return false;

    QString cachePath = Radar3DView::getCacheFilePath(sourceFilePath);
    QFileInfo sourceInfo(sourceFilePath);

    QFileInfo cacheInfo(cachePath);
    QDir dir = cacheInfo.dir();
    if (!dir.exists())
    {
        dir.mkpath(".");
    }

    QFile file(cachePath);
    if (!file.open(QIODevice::WriteOnly))
    {
        qWarning() << "Failed to open cache file for writing:" << cachePath;
        return false;
    }

    QDataStream stream(&file);
    stream.setVersion(QDataStream::Qt_5_14);

    const quint32 CACHE_MAGIC = 0x52334443; // 'R3DC'
    const quint32 CURRENT_VERSION = 8;

    stream << CACHE_MAGIC;
    stream << CURRENT_VERSION;
    stream << static_cast<qint64>(sourceInfo.size());
    stream << static_cast<qint64>(sourceInfo.lastModified().toMSecsSinceEpoch());

    // Bounding box
    stream << result.xmin << result.ymin << result.zmin
           << result.xmax << result.ymax << result.zmax;

    stream << static_cast<qint32>(result.components.size());
    for (const auto &comp : result.components)
    {
        stream << comp.name;
        stream << static_cast<quint32>(comp.primaryColor.rgba());
        stream << comp.hasCustomColor;
        stream << static_cast<qint32>(comp.subMeshes.size());

        for (const auto &mesh : comp.subMeshes)
        {
            stream << mesh.colorRgb;
            stream << mesh.hasCustomColor;
            stream << mesh.vertexData;
            stream << mesh.normalData;
            stream << mesh.indexData;
            stream << mesh.indexCount;
        }
    }

    file.flush();
    bool ok = (stream.status() == QDataStream::Ok && file.error() == QFile::NoError);
    file.close();
    if (!ok)
    {
        QFile::remove(cachePath);
        qWarning() << "Cache write failed, removed incomplete file:" << cachePath;
        return false;
    }
    qDebug() << "Saved fast scene cache (v8) to:" << cachePath;
    return true;
}
