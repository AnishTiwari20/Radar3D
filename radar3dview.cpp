#include "radar3dview.h"
#include "radar3dwindow.h"

#include <QVBoxLayout>
#include <QVector3D>
#include <QByteArray>
#include <QDebug>
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QDataStream>
#include <QDateTime>
#include <QStandardPaths>
#include <QCryptographicHash>
#include <QMap>
#include <QVariantAnimation>
#include <QEasingCurve>
#include <cmath>

#include <Qt3DCore/QEntity>
#include <Qt3DRender/QCamera>
#include <Qt3DRender/QGeometry>
#include <Qt3DRender/QBuffer>
#include <Qt3DRender/QAttribute>
#include <Qt3DRender/QGeometryRenderer>
#include <Qt3DRender/QRenderSettings>
#include <Qt3DRender/QPickingSettings>
#include <Qt3DRender/QObjectPicker>
#include <Qt3DRender/QDirectionalLight>
#include <Qt3DRender/QPointLight>
#include <Qt3DExtras/QForwardRenderer>
#include <Qt3DExtras/QPhongMaterial>

#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_TShape.hxx>
#include <TopExp_Explorer.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <Poly_Triangulation.hxx>
#include <Poly_Triangle.hxx>
#include <Bnd_Box.hxx>
#include <BRepBndLib.hxx>
#include <gp_Pnt.hxx>
#include <gp_Mat.hxx>

#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <TDF_Label.hxx>
#include <TDF_LabelSequence.hxx>
#include <Quantity_Color.hxx>
#include <Quantity_TypeOfColor.hxx>
#include <TDataStd_Name.hxx>

static inline QColor occtColorToQColor(const Quantity_Color &c)
{
    double r = 0.0, g = 0.0, b = 0.0;
    c.Values(r, g, b, Quantity_TOC_RGB);
    return QColor(qBound(0, static_cast<int>(std::round(r * 255.0)), 255),
                  qBound(0, static_cast<int>(std::round(g * 255.0)), 255),
                  qBound(0, static_cast<int>(std::round(b * 255.0)), 255));
}

Radar3DView::Radar3DView(QWidget *parent)
    : QWidget(parent),
      m_view(nullptr),
      m_rootEntity(nullptr),
      m_modelEntity(nullptr),
      m_camera(nullptr)
{
    m_view = new Radar3DWindow();

    Qt3DRender::QRenderSettings *renderSettings = m_view->renderSettings();
    renderSettings->pickingSettings()->setPickMethod(Qt3DRender::QPickingSettings::BoundingVolumePicking);
    renderSettings->pickingSettings()->setPickResultMode(Qt3DRender::QPickingSettings::NearestPick);
    renderSettings->setRenderPolicy(Qt3DRender::QRenderSettings::OnDemand);

    QWidget *container = QWidget::createWindowContainer(m_view, this);
    container->setMinimumSize(400, 300);
    container->setFocusPolicy(Qt::StrongFocus);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(container);

    // Root scene entity
    m_rootEntity = new Qt3DCore::QEntity();
    m_modelEntity = new Qt3DCore::QEntity(m_rootEntity);

    // Camera
    m_camera = m_view->camera();
    m_camera->lens()->setPerspectiveProjection(45.0f, 16.0f / 9.0f, 0.1f, 100000.0f);
    m_camera->setPosition(QVector3D(100.0f, 100.0f, 100.0f));
    m_camera->setViewCenter(QVector3D(0.0f, 0.0f, 0.0f));

    // High-contrast studio slate background for crisp machined-metal contrast
    m_view->defaultFrameGraph()->setClearColor(QColor(86, 94, 108));

    // 1. Primary Studio Key Softbox (Strong top-right highlight creating bright silver bands)
    Qt3DCore::QEntity *keyLightEntity = new Qt3DCore::QEntity(m_rootEntity);
    Qt3DRender::QDirectionalLight *keyLight = new Qt3DRender::QDirectionalLight(keyLightEntity);
    keyLight->setWorldDirection(QVector3D(-0.50f, -0.60f, -0.62f).normalized());
    keyLight->setColor(QColor(255, 255, 255));
    keyLight->setIntensity(1.25f);
    keyLightEntity->addComponent(keyLight);

    // 2. Cool Metallic Fill Light (Balanced side/lower fill for crisp contrast with low shader cost)
    Qt3DCore::QEntity *fillLightEntity = new Qt3DCore::QEntity(m_rootEntity);
    Qt3DRender::QDirectionalLight *fillLight = new Qt3DRender::QDirectionalLight(fillLightEntity);
    fillLight->setWorldDirection(QVector3D(0.55f, -0.10f, -0.50f).normalized());
    fillLight->setColor(QColor(235, 244, 255));
    fillLight->setIntensity(0.52f);
    fillLightEntity->addComponent(fillLight);

    // 3. Studio Contour Rim Light (Crisp metallic glint on chamfers, holes, and bevels)
    Qt3DCore::QEntity *rimLightEntity = new Qt3DCore::QEntity(m_rootEntity);
    Qt3DRender::QDirectionalLight *rimLight = new Qt3DRender::QDirectionalLight(rimLightEntity);
    rimLight->setWorldDirection(QVector3D(0.35f, 0.72f, -0.58f).normalized());
    rimLight->setColor(QColor(245, 250, 255));
    rimLight->setIntensity(0.65f);
    rimLightEntity->addComponent(rimLight);

    m_view->setRootEntity(m_rootEntity);

    // Connect selection events
    connect(m_view, &Radar3DWindow::componentSelected, this, &Radar3DView::componentSelected);
    connect(m_view, &Radar3DWindow::selectionCleared, this, &Radar3DView::selectionCleared);
}

Radar3DView::~Radar3DView()
{
}

void Radar3DView::clearScene()
{
    if (m_modelEntity)
    {
        m_modelEntity->setEnabled(false);
        m_modelEntity->setParent(static_cast<Qt3DCore::QNode *>(nullptr));
        m_modelEntity->deleteLater();
        m_modelEntity = new Qt3DCore::QEntity(m_rootEntity);
    }
    if (m_view)
    {
        m_view->clearRegisteredComponents();
        m_view->requestUpdate();
    }
    m_componentNames.clear();
    m_componentNameSet.clear();
    m_cachedComponents.clear();
    m_componentCount = 0;
    m_triangleCount = 0;
    m_hasCombinedBounds = false;
    m_combinedBndMin = QVector3D(1e9f, 1e9f, 1e9f);
    m_combinedBndMax = QVector3D(-1e9f, -1e9f, -1e9f);
    m_isMultiFileLoading = false;
    m_currentFilePrefix.clear();
}

bool Radar3DView::applyLoadedModel(const ModelLoadResult &model,
                                  bool clearSceneFirst,
                                  bool isMultiFile,
                                  const std::function<void(int current, int total)> &progressCallback)
{
    if (clearSceneFirst)
    {
        clearScene();
    }

    m_isMultiFileLoading = isMultiFile;
    if (isMultiFile && !model.modelName.isEmpty())
    {
        m_currentFilePrefix = QFileInfo(model.modelName).baseName();
    }
    else
    {
        m_currentFilePrefix.clear();
    }

    updateCombinedBounds(model.xmin, model.ymin, model.zmin, model.xmax, model.ymax, model.zmax);

    const int totalComps = model.components.size();
    m_cachedComponents.reserve(m_cachedComponents.size() + totalComps);
    m_componentNames.reserve(m_componentNames.size() + totalComps);
    m_componentNameSet.reserve(m_componentNameSet.size() + totalComps);

    static QElapsedTimer s_eventTimer;
    s_eventTimer.restart();

    for (int i = 0; i < totalComps; ++i)
    {
        const auto &comp = model.components[i];
        Qt3DCore::QEntity *componentEntity = new Qt3DCore::QEntity(m_modelEntity ? m_modelEntity : m_rootEntity);
        componentEntity->setObjectName(comp.name);

        CachedComponentRecord cachedComp;
        cachedComp.name = comp.name;
        MaterialAppearance compMat = getComponentMaterial(m_componentCount, comp.primaryColor, comp.hasCustomColor);
        cachedComp.primaryColor = comp.hasCustomColor ? comp.primaryColor : compMat.diffuse;
        cachedComp.hasCustomColor = comp.hasCustomColor;

        QVector<Radar3DWindow::PickSubMesh> pickMeshes;
        pickMeshes.reserve(comp.subMeshes.size());

        for (int m = 0; m < comp.subMeshes.size(); ++m)
        {
            const auto &sub = comp.subMeshes[m];
            if (sub.indexCount == 0 || sub.vertexData.isEmpty())
                continue;

            Qt3DRender::QGeometry *geometry = new Qt3DRender::QGeometry();

            // Interleaved vertex + normal buffer (reduces Qt3D backend QBuffer nodes & uploads)
            const int vertCount = sub.vertexData.size() / static_cast<int>(3 * sizeof(float));
            const int normCount = sub.normalData.size() / static_cast<int>(3 * sizeof(float));
            const float *posPtr = reinterpret_cast<const float *>(sub.vertexData.constData());
            const float *nrmPtr = reinterpret_cast<const float *>(sub.normalData.constData());

            QByteArray interleaved;
            interleaved.resize(vertCount * static_cast<int>(6 * sizeof(float)));
            float *dst = reinterpret_cast<float *>(interleaved.data());
            for (int v = 0; v < vertCount; ++v)
            {
                dst[v * 6 + 0] = posPtr[v * 3 + 0];
                dst[v * 6 + 1] = posPtr[v * 3 + 1];
                dst[v * 6 + 2] = posPtr[v * 3 + 2];
                if (v < normCount)
                {
                    dst[v * 6 + 3] = nrmPtr[v * 3 + 0];
                    dst[v * 6 + 4] = nrmPtr[v * 3 + 1];
                    dst[v * 6 + 5] = nrmPtr[v * 3 + 2];
                }
                else
                {
                    dst[v * 6 + 3] = 0.0f;
                    dst[v * 6 + 4] = 0.0f;
                    dst[v * 6 + 5] = 1.0f;
                }
            }

            Qt3DRender::QBuffer *interleavedBuffer = new Qt3DRender::QBuffer(geometry);
            interleavedBuffer->setData(interleaved);

            Qt3DRender::QAttribute *positionAttribute = new Qt3DRender::QAttribute(geometry);
            positionAttribute->setName(Qt3DRender::QAttribute::defaultPositionAttributeName());
            positionAttribute->setVertexBaseType(Qt3DRender::QAttribute::Float);
            positionAttribute->setVertexSize(3);
            positionAttribute->setAttributeType(Qt3DRender::QAttribute::VertexAttribute);
            positionAttribute->setBuffer(interleavedBuffer);
            positionAttribute->setByteOffset(0);
            positionAttribute->setByteStride(6 * sizeof(float));
            positionAttribute->setCount(vertCount);
            geometry->addAttribute(positionAttribute);

            Qt3DRender::QAttribute *normalAttribute = new Qt3DRender::QAttribute(geometry);
            normalAttribute->setName(Qt3DRender::QAttribute::defaultNormalAttributeName());
            normalAttribute->setVertexBaseType(Qt3DRender::QAttribute::Float);
            normalAttribute->setVertexSize(3);
            normalAttribute->setAttributeType(Qt3DRender::QAttribute::VertexAttribute);
            normalAttribute->setBuffer(interleavedBuffer);
            normalAttribute->setByteOffset(3 * sizeof(float));
            normalAttribute->setByteStride(6 * sizeof(float));
            normalAttribute->setCount(vertCount);
            geometry->addAttribute(normalAttribute);

            // Index buffer
            Qt3DRender::QBuffer *indexBuffer = new Qt3DRender::QBuffer(geometry);
            indexBuffer->setData(sub.indexData);
            Qt3DRender::QAttribute *indexAttribute = new Qt3DRender::QAttribute(geometry);
            indexAttribute->setAttributeType(Qt3DRender::QAttribute::IndexAttribute);
            indexAttribute->setVertexBaseType(Qt3DRender::QAttribute::UnsignedInt);
            indexAttribute->setBuffer(indexBuffer);
            indexAttribute->setByteOffset(0);
            indexAttribute->setByteStride(sizeof(unsigned int));
            indexAttribute->setCount(sub.indexCount);
            geometry->addAttribute(indexAttribute);
            geometry->setBoundingVolumePositionAttribute(positionAttribute);

            Qt3DCore::QEntity *meshEntity = componentEntity;
            if (comp.subMeshes.size() > 1)
            {
                meshEntity = new Qt3DCore::QEntity(componentEntity);
                meshEntity->setObjectName(QString("%1_mesh_%2").arg(comp.name).arg(m));
            }

            // Renderer
            Qt3DRender::QGeometryRenderer *renderer = new Qt3DRender::QGeometryRenderer(meshEntity);
            geometry->setParent(renderer);
            renderer->setGeometry(geometry);
            renderer->setPrimitiveType(Qt3DRender::QGeometryRenderer::Triangles);
            renderer->setVertexCount(sub.indexCount);

            // Material: Shiny Real Iron Metal OR Real CAD Color Code
            MaterialAppearance matProps = getComponentMaterial(m_componentCount, QColor(sub.colorRgb), sub.hasCustomColor);
            Qt3DExtras::QPhongMaterial *material = new Qt3DExtras::QPhongMaterial(meshEntity);
            material->setDiffuse(matProps.diffuse);
            material->setAmbient(matProps.ambient);
            material->setSpecular(matProps.specular);
            material->setShininess(matProps.shininess);

            meshEntity->addComponent(renderer);
            meshEntity->addComponent(material);

            // Record into memory cache and exact ray-picker
            CachedSubMesh cachedSub;
            cachedSub.color = sub.colorRgb;
            cachedSub.hasCustomColor = sub.hasCustomColor;
            cachedSub.vertexData = sub.vertexData;
            cachedSub.normalData = sub.normalData;
            cachedSub.indexData = sub.indexData;
            cachedSub.indexCount = sub.indexCount;
            cachedComp.subMeshes.append(cachedSub);

            Radar3DWindow::PickSubMesh pickSub;
            pickSub.vertexData = sub.vertexData;
            pickSub.indexData = sub.indexData;
            pickSub.indexCount = sub.indexCount;
            pickMeshes.append(pickSub);
        }

        QString registeredName = comp.name;
        if (isMultiFile && !m_currentFilePrefix.isEmpty())
        {
            registeredName = QString("[%1] %2").arg(m_currentFilePrefix, comp.name);
        }
        registeredName = makeUniqueRegisteredName(registeredName);
        cachedComp.registeredName = registeredName;
        m_cachedComponents.append(cachedComp);

        m_view->registerComponent(componentEntity, registeredName, cachedComp.primaryColor, pickMeshes);
        m_componentNames.append(registeredName);
        m_componentNameSet.insert(registeredName);
        m_componentCount++;

        // Keep UI responsive without thrashing modal progress dialog layout on every few parts
        if (progressCallback && (s_eventTimer.elapsed() >= 90 || i == totalComps - 1))
        {
            progressCallback(i + 1, totalComps);
            s_eventTimer.restart();
        }
        else if (!progressCallback && s_eventTimer.elapsed() >= 90)
        {
            qApp->processEvents(QEventLoop::ExcludeUserInputEvents);
            s_eventTimer.restart();
        }
    }

    m_triangleCount += model.totalTriangles;

    if (!isMultiFile)
    {
        setCameraFromBounds(model.xmin, model.ymin, model.zmin, model.xmax, model.ymax, model.zmax);
    }

    emit modelLoaded(m_componentCount, m_triangleCount);
    if (m_view)
    {
        m_view->requestUpdate();
    }
    return true;
}

bool Radar3DView::loadModel(const TopoDS_Shape &shape,
                           const Handle(TDocStd_Document) &document,
                           const QString &modelName,
                           bool clearSceneFirst,
                           bool isMultiFile)
{
    if (shape.IsNull() && document.IsNull())
    {
        qDebug() << "Radar3DView::loadModel: Invalid shape and document";
        return false;
    }

    if (clearSceneFirst)
    {
        clearScene();
    }

    m_isMultiFileLoading = isMultiFile;
    if (isMultiFile && !modelName.isEmpty())
    {
        m_currentFilePrefix = QFileInfo(modelName).baseName();
    }
    else
    {
        m_currentFilePrefix.clear();
    }

    m_currentShape = shape;
    m_view->m_loadedShape = shape;

    m_timer.start();

    // 1. Calculate adaptive deflection based on the model's total bounding dimensions
    if (!shape.IsNull())
    {
        Bnd_Box bnd;
        BRepBndLib::Add(shape, bnd);
        if (!bnd.IsVoid())
        {
            double xmin = 0.0, ymin = 0.0, zmin = 0.0, xmax = 0.0, ymax = 0.0, zmax = 0.0;
            bnd.Get(xmin, ymin, zmin, xmax, ymax, zmax);
            double sx = xmax - xmin;
            double sy = ymax - ymin;
            double sz = zmax - zmin;
            double maxDim = qMax(sx, qMax(sy, sz));
            m_adaptiveDeflection = qBound(0.25, maxDim * 0.0015, 20.0);
            updateCombinedBounds(xmin, ymin, zmin, xmax, ymax, zmax);
        }
        else
        {
            m_adaptiveDeflection = 1.0;
        }

        // 2. High-speed parallel pre-meshing across all CPU cores
        qDebug() << "Pre-meshing shape in parallel with deflection:" << m_adaptiveDeflection;
        BRepMesh_IncrementalMesh preMesher(shape,
                                           m_adaptiveDeflection,
                                           false,
                                           0.5,
                                           true /* isInParallel = true */);
        qDebug() << "Parallel pre-meshing done in" << m_timer.elapsed() << "ms";
    }

    // 3. Prefer loading through XCAF assembly structure if available
    bool loadedViaXcaf = false;
    if (!document.IsNull())
    {
        Handle(XCAFDoc_ShapeTool) shapeTool = XCAFDoc_DocumentTool::ShapeTool(document->Main());
        if (!shapeTool.IsNull())
        {
            TDF_LabelSequence freeShapes;
            shapeTool->GetFreeShapes(freeShapes);
            if (freeShapes.Length() > 0)
            {
                loadXcafDocument(document);
                loadedViaXcaf = (m_componentCount > 0);
            }
        }
    }

    // 4. Fallback: load directly from TopoDS_Shape (all solids, free shells, and free surfaces)
    if (!loadedViaXcaf && !shape.IsNull())
    {
        loadShape(shape);
    }

    // 5. Center and fit camera if single model mode
    if (!isMultiFile && !shape.IsNull())
    {
        fitToShape(shape);
    }

    qDebug() << "Model loaded in" << m_timer.elapsed() << "ms."
             << "Components:" << m_componentCount
             << "Triangles:" << m_triangleCount;

    emit modelLoaded(m_componentCount, m_triangleCount);
    if (m_view)
    {
        m_view->requestUpdate();
    }
    return true;
}

void Radar3DView::loadShape(const TopoDS_Shape &shape)
{
    if (shape.IsNull())
        return;

    int totalAdded = 0;

    // 1. Explore distinct solids
    TopExp_Explorer solidExp(shape, TopAbs_SOLID);
    int solidCount = 0;
    while (solidExp.More())
    {
        solidCount++;
        totalAdded++;
        TopoDS_Shape solid = solidExp.Current();
        QString compName = QString("Solid_%1").arg(solidCount);
        createShapeGeometry(solid, compName, QColor(175, 185, 200));

        if (totalAdded % 25 == 0)
            qApp->processEvents();

        solidExp.Next();
    }

    // 2. Explore free shells (e.g. antenna dishes, reflectors, sheet panels)
    TopExp_Explorer shellExp(shape, TopAbs_SHELL, TopAbs_SOLID);
    int shellCount = 0;
    while (shellExp.More())
    {
        shellCount++;
        totalAdded++;
        TopoDS_Shape shell = shellExp.Current();
        QString compName = QString("Surface_%1").arg(shellCount);
        createShapeGeometry(shell, compName, QColor(175, 185, 200));

        if (totalAdded % 25 == 0)
            qApp->processEvents();

        shellExp.Next();
    }

    // 3. Explore free face patches not inside solids or shells
    TopExp_Explorer faceExp(shape, TopAbs_FACE, TopAbs_SHELL);
    int faceCount = 0;
    while (faceExp.More())
    {
        faceCount++;
        totalAdded++;
        TopoDS_Shape face = faceExp.Current();
        QString compName = QString("Face_%1").arg(faceCount);
        createShapeGeometry(face, compName, QColor(175, 185, 200));

        if (totalAdded % 25 == 0)
            qApp->processEvents();

        faceExp.Next();
    }

    if (totalAdded == 0)
    {
        // Single geometry fallback
        createShapeGeometry(shape, "Model_Geometry", QColor(175, 185, 200));
    }
}

void Radar3DView::loadXcafDocument(const Handle(TDocStd_Document) &document)
{
    if (document.IsNull())
        return;

    Handle(XCAFDoc_ShapeTool) shapeTool = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    Handle(XCAFDoc_ColorTool) colorTool = XCAFDoc_DocumentTool::ColorTool(document->Main());

    if (shapeTool.IsNull())
        return;

    // Fast check: does the document contain ANY colors?
    m_documentHasColors = false;
    if (!colorTool.IsNull())
    {
        TDF_LabelSequence colorLabels;
        colorTool->GetColors(colorLabels);
        m_documentHasColors = (colorLabels.Length() > 0);
        qDebug() << "XCAF document has colors:" << m_documentHasColors
                 << "(total color definitions:" << colorLabels.Length() << ")";
    }

    TDF_LabelSequence freeShapes;
    shapeTool->GetFreeShapes(freeShapes);

    for (const TDF_Label &lbl : freeShapes)
    {
        processXcafLabel(lbl, shapeTool, colorTool, 0, TopLoc_Location());
    }
}

void Radar3DView::processXcafLabel(const TDF_Label &label,
                                  const Handle(XCAFDoc_ShapeTool) &shapeTool,
                                  const Handle(XCAFDoc_ColorTool) &colorTool,
                                  int level,
                                  const TopLoc_Location &parentLoc)
{
    static QElapsedTimer s_uiTimer;
    if (!s_uiTimer.isValid())
        s_uiTimer.start();

    if (s_uiTimer.elapsed() > 400)
    {
        qApp->processEvents(QEventLoop::ExcludeUserInputEvents);
        s_uiTimer.restart();
    }

    QString name = "<Unnamed Component>";
    Handle(TDataStd_Name) nameAttr;
    if (label.FindAttribute(TDataStd_Name::GetID(), nameAttr))
    {
        name = QString::fromUtf16(reinterpret_cast<const ushort *>(nameAttr->Get().ToExtString())).trimmed();
    }

    // 1. Assembly Label
    if (shapeTool->IsAssembly(label))
    {
        TDF_LabelSequence components;
        shapeTool->GetComponents(label, components);

        TopLoc_Location currentLoc = parentLoc * shapeTool->GetLocation(label);

        for (const TDF_Label &compLbl : components)
        {
            processXcafLabel(compLbl, shapeTool, colorTool, level + 1, currentLoc);
        }
        return;
    }

    // 2. Reference / Instance Label
    if (shapeTool->IsReference(label))
    {
        TDF_Label referred;
        if (!shapeTool->GetReferredShape(label, referred))
            return;

        // Try prototype name if instance label has no name
        if (name.isEmpty() || name == "<Unnamed Component>")
        {
            if (referred.FindAttribute(TDataStd_Name::GetID(), nameAttr))
            {
                name = QString::fromUtf16(reinterpret_cast<const ushort *>(nameAttr->Get().ToExtString())).trimmed();
            }
        }

        TopLoc_Location localLoc = shapeTool->GetLocation(label);
        TopLoc_Location combinedLoc = parentLoc * localLoc;

        // If referred shape is a sub-assembly, recurse down its components
        if (shapeTool->IsAssembly(referred))
        {
            TDF_LabelSequence subComponents;
            shapeTool->GetComponents(referred, subComponents);
            for (const TDF_Label &subCompLbl : subComponents)
            {
                processXcafLabel(subCompLbl, shapeTool, colorTool, level + 1, combinedLoc);
            }
            return;
        }

        if (name.isEmpty() || name == "<Unnamed Component>")
        {
            name = QString("Part_%1").arg(m_componentCount + 1);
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

        QColor compColor(200, 205, 212); // Clean neutral CAD default
        getEffectiveColor(label, referred, componentShape, colorTool, compColor);

        createShapeGeometry(componentShape, name, compColor, shapeTool, colorTool, label, referred);
        return;
    }

    // 3. Simple Part Label
    if (name.isEmpty() || name == "<Unnamed Component>")
    {
        name = QString("Part_%1").arg(m_componentCount + 1);
    }

    TopoDS_Shape shape = shapeTool->GetShape(label);
    if (shape.IsNull())
        return;

    if (!parentLoc.IsIdentity())
    {
        shape.Move(parentLoc);
    }

    QColor compColor(200, 205, 212);
    getEffectiveColor(label, TDF_Label(), shape, colorTool, compColor);

    createShapeGeometry(shape, name, compColor, shapeTool, colorTool, label, TDF_Label());
}

bool Radar3DView::getEffectiveColor(const TDF_Label &label,
                                    const TDF_Label &referredLabel,
                                    const TopoDS_Shape &shape,
                                    const Handle(XCAFDoc_ColorTool) &colorTool,
                                    QColor &color)
{
    if (!m_documentHasColors || colorTool.IsNull())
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

bool Radar3DView::getShapeColor(const TopoDS_Shape &shape,
                               const Handle(XCAFDoc_ColorTool) &colorTool,
                               QColor &color)
{
    return getEffectiveColor(TDF_Label(), TDF_Label(), shape, colorTool, color);
}

void Radar3DView::createShapeGeometry(const TopoDS_Shape &shape,
                                     const QString &componentName,
                                     const QColor &defaultColor,
                                     const Handle(XCAFDoc_ShapeTool) &shapeTool,
                                     const Handle(XCAFDoc_ColorTool) &colorTool,
                                     const TDF_Label &label,
                                     const TDF_Label &referredLabel)
{
    Q_UNUSED(label);
    if (shape.IsNull())
        return;

    // Fast check: if triangulation already computed during parallel pre-mesh, reuse it!
    TopLoc_Location testLoc;
    TopExp_Explorer testExp(shape, TopAbs_FACE);
    bool needsMesh = false;
    while (testExp.More())
    {
        TopoDS_Face f = TopoDS::Face(testExp.Current());
        if (BRep_Tool::Triangulation(f, testLoc).IsNull())
        {
            needsMesh = true;
            break;
        }
        testExp.Next();
    }

    if (needsMesh)
    {
        BRepMesh_IncrementalMesh mesher(shape,
                                        m_adaptiveDeflection,
                                        false,
                                        0.5,
                                        true /* parallel */);
    }

    // Fast face-color pre-lookup: ONLY if document actually has colors
    QHash<const TopoDS_TShape *, QColor> faceColorMap;
    const TDF_Label &colorLabel = referredLabel.IsNull() ? label : referredLabel;
    if (m_documentHasColors && !colorTool.IsNull() && !shapeTool.IsNull() && !colorLabel.IsNull() && colorLabel.HasChild())
    {
        TDF_LabelSequence subShapes;
        shapeTool->GetSubShapes(colorLabel, subShapes);
        for (const TDF_Label &subL : subShapes)
        {
            Quantity_Color sc;
            if (colorTool->GetColor(subL, XCAFDoc_ColorSurf, sc) ||
                colorTool->GetColor(subL, XCAFDoc_ColorGen, sc)  ||
                colorTool->GetColor(subL, XCAFDoc_ColorCurv, sc))
            {
                TopoDS_Shape ss = shapeTool->GetShape(subL);
                if (!ss.IsNull() && !ss.TShape().IsNull())
                {
                    faceColorMap.insert(ss.TShape().get(), occtColorToQColor(sc));
                }
            }
        }
    }

    // Group triangles by face color
    struct ColorBucket {
        bool hasCustomColor = false;
        QVector<float> vertices;
        QVector<float> normals;
        QVector<unsigned int> indices;
    };
    QMap<QRgb, ColorBucket> colorBuckets;

    TopExp_Explorer faceExplorer(shape, TopAbs_FACE);
    while (faceExplorer.More())
    {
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

        // Determine color for this specific face: instant O(1) hash check
        QColor faceColor = defaultColor;
        bool faceHasCustomColor = (defaultColor.isValid());
        if (!faceColorMap.isEmpty() && !face.TShape().IsNull())
        {
            auto it = faceColorMap.find(face.TShape().get());
            if (it != faceColorMap.end())
            {
                faceColor = it.value();
                faceHasCustomColor = true;
            }
        }
        else if (m_documentHasColors && !colorTool.IsNull())
        {
            Quantity_Color occtColor;
            if (colorTool->GetColor(face, XCAFDoc_ColorSurf, occtColor) ||
                colorTool->GetColor(face, XCAFDoc_ColorGen, occtColor))
            {
                faceColor = occtColorToQColor(occtColor);
                faceHasCustomColor = true;
            }
        }

        if (!faceHasCustomColor)
        {
            faceColor = QColor(140, 148, 160); // Real metallic default
        }

        ColorBucket &bucket = colorBuckets[faceColor.rgba()];
        bucket.hasCustomColor = faceHasCustomColor;
        const unsigned int baseIndex = static_cast<unsigned int>(bucket.vertices.size() / 3);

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

        for (int i = 1; i <= nbTriangles; ++i)
        {
            const Poly_Triangle &triangle = triangulation->Triangle(i);
            int n1 = 0, n2 = 0, n3 = 0;
            triangle.Get(n1, n2, n3);

            if (n1 < 1 || n1 > nodeCount ||
                n2 < 1 || n2 > nodeCount ||
                n3 < 1 || n3 > nodeCount)
            {
                continue;
            }

            const QVector3D &p1 = facePositions[n1 - 1];
            const QVector3D &p2 = facePositions[n2 - 1];
            const QVector3D &p3 = facePositions[n3 - 1];

            QVector3D triNormal = QVector3D::crossProduct(p2 - p1, p3 - p1);
            if (flipWinding)
            {
                triNormal = -triNormal;
            }

            nodeNormals[n1 - 1] += triNormal;
            nodeNormals[n2 - 1] += triNormal;
            nodeNormals[n3 - 1] += triNormal;
        }

        for (int n = 0; n < nodeCount; ++n)
        {
            const QVector3D &pos = facePositions[n];
            bucket.vertices.append(pos.x());
            bucket.vertices.append(pos.y());
            bucket.vertices.append(pos.z());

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
            const Poly_Triangle &triangle = triangulation->Triangle(i);
            int n1 = 0, n2 = 0, n3 = 0;
            triangle.Get(n1, n2, n3);

            if (n1 < 1 || n1 > nodeCount ||
                n2 < 1 || n2 > nodeCount ||
                n3 < 1 || n3 > nodeCount)
            {
                continue;
            }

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

    // Build Qt3D Entity
    Qt3DCore::QEntity *componentEntity = new Qt3DCore::QEntity(m_modelEntity ? m_modelEntity : m_rootEntity);
    componentEntity->setObjectName(componentName);

    CachedComponentRecord cachedComp;
    cachedComp.name = componentName;

    QColor primaryColor = defaultColor;
    bool hasPrimaryColor = false;
    bool primaryHasCustomColor = false;
    int bucketIdx = 0;

    QVector<Radar3DWindow::PickSubMesh> pickMeshes;
    pickMeshes.reserve(colorBuckets.size());

    for (auto it = colorBuckets.constBegin(); it != colorBuckets.constEnd(); ++it, ++bucketIdx)
    {
        QColor meshColor(it.key());
        const ColorBucket &bucket = it.value();
        if (!hasPrimaryColor)
        {
            primaryColor = meshColor;
            primaryHasCustomColor = bucket.hasCustomColor;
            hasPrimaryColor = true;
        }
        if (bucket.vertices.isEmpty() || bucket.indices.isEmpty())
            continue;

        Qt3DRender::QGeometry *geometry = new Qt3DRender::QGeometry();

        Qt3DRender::QBuffer *vertexBuffer = new Qt3DRender::QBuffer(geometry);
        QByteArray vertexData(reinterpret_cast<const char *>(bucket.vertices.constData()),
                              bucket.vertices.size() * static_cast<int>(sizeof(float)));
        vertexBuffer->setData(vertexData);

        Qt3DRender::QAttribute *positionAttribute = new Qt3DRender::QAttribute(geometry);
        positionAttribute->setName(Qt3DRender::QAttribute::defaultPositionAttributeName());
        positionAttribute->setVertexBaseType(Qt3DRender::QAttribute::Float);
        positionAttribute->setVertexSize(3);
        positionAttribute->setAttributeType(Qt3DRender::QAttribute::VertexAttribute);
        positionAttribute->setBuffer(vertexBuffer);
        positionAttribute->setByteOffset(0);
        positionAttribute->setByteStride(3 * sizeof(float));
        positionAttribute->setCount(bucket.vertices.size() / 3);
        geometry->addAttribute(positionAttribute);

        Qt3DRender::QBuffer *normalBuffer = new Qt3DRender::QBuffer(geometry);
        QByteArray normalData(reinterpret_cast<const char *>(bucket.normals.constData()),
                              bucket.normals.size() * static_cast<int>(sizeof(float)));
        normalBuffer->setData(normalData);

        Qt3DRender::QAttribute *normalAttribute = new Qt3DRender::QAttribute(geometry);
        normalAttribute->setName(Qt3DRender::QAttribute::defaultNormalAttributeName());
        normalAttribute->setVertexBaseType(Qt3DRender::QAttribute::Float);
        normalAttribute->setVertexSize(3);
        normalAttribute->setAttributeType(Qt3DRender::QAttribute::VertexAttribute);
        normalAttribute->setBuffer(normalBuffer);
        normalAttribute->setByteOffset(0);
        normalAttribute->setByteStride(3 * sizeof(float));
        normalAttribute->setCount(bucket.normals.size() / 3);
        geometry->addAttribute(normalAttribute);

        Qt3DRender::QBuffer *indexBuffer = new Qt3DRender::QBuffer(geometry);
        QByteArray indexData(reinterpret_cast<const char *>(bucket.indices.constData()),
                             bucket.indices.size() * static_cast<int>(sizeof(unsigned int)));
        indexBuffer->setData(indexData);

        Qt3DRender::QAttribute *indexAttribute = new Qt3DRender::QAttribute(geometry);
        indexAttribute->setAttributeType(Qt3DRender::QAttribute::IndexAttribute);
        indexAttribute->setVertexBaseType(Qt3DRender::QAttribute::UnsignedInt);
        indexAttribute->setBuffer(indexBuffer);
        indexAttribute->setCount(bucket.indices.size());
        indexAttribute->setByteOffset(0);
        indexAttribute->setByteStride(sizeof(unsigned int));
        geometry->addAttribute(indexAttribute);
        geometry->setBoundingVolumePositionAttribute(positionAttribute);

        Qt3DCore::QEntity *meshEntity = componentEntity;
        if (colorBuckets.size() > 1)
        {
            meshEntity = new Qt3DCore::QEntity(componentEntity);
            meshEntity->setObjectName(QString("%1_mesh_%2").arg(componentName).arg(bucketIdx));
        }

        Qt3DRender::QGeometryRenderer *renderer = new Qt3DRender::QGeometryRenderer(meshEntity);
        geometry->setParent(renderer);
        renderer->setGeometry(geometry);
        renderer->setPrimitiveType(Qt3DRender::QGeometryRenderer::Triangles);
        renderer->setVertexCount(bucket.indices.size());

        MaterialAppearance matProps = getComponentMaterial(m_componentCount, meshColor, bucket.hasCustomColor);
        Qt3DExtras::QPhongMaterial *material = new Qt3DExtras::QPhongMaterial(meshEntity);
        material->setDiffuse(matProps.diffuse);
        material->setAmbient(matProps.ambient);
        material->setSpecular(matProps.specular);
        material->setShininess(matProps.shininess);

        meshEntity->addComponent(renderer);
        meshEntity->addComponent(material);

        // Record for cache and exact ray-picker
        CachedSubMesh subMesh;
        subMesh.color = it.key();
        subMesh.hasCustomColor = bucket.hasCustomColor;
        subMesh.vertexData = vertexData;
        subMesh.normalData = normalData;
        subMesh.indexData = indexData;
        subMesh.indexCount = static_cast<quint32>(bucket.indices.size());
        cachedComp.subMeshes.append(subMesh);

        Radar3DWindow::PickSubMesh pickSub;
        pickSub.vertexData = vertexData;
        pickSub.indexData = indexData;
        pickSub.indexCount = subMesh.indexCount;
        pickMeshes.append(pickSub);

        m_triangleCount += (bucket.indices.size() / 3);
    }

    QString registeredName = componentName;
    if (m_isMultiFileLoading && !m_currentFilePrefix.isEmpty())
    {
        registeredName = QString("[%1] %2").arg(m_currentFilePrefix, componentName);
    }
    registeredName = makeUniqueRegisteredName(registeredName);
    MaterialAppearance compMat = getComponentMaterial(m_componentCount, primaryColor, primaryHasCustomColor);
    cachedComp.primaryColor = primaryHasCustomColor ? primaryColor : compMat.diffuse;
    cachedComp.hasCustomColor = primaryHasCustomColor;
    cachedComp.registeredName = registeredName;
    m_cachedComponents.append(cachedComp);

    m_view->registerComponent(componentEntity, registeredName, cachedComp.primaryColor, pickMeshes);
    m_componentNames.append(registeredName);
    m_componentNameSet.insert(registeredName);
    m_componentCount++;
}

QString Radar3DView::getCacheFilePath(const QString &sourceFilePath)
{
    QFileInfo fi(sourceFilePath);
    QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (cacheDir.isEmpty())
    {
        cacheDir = QDir::tempPath();
    }
    cacheDir += "/Radar3DViewer";
    QDir dir(cacheDir);
    if (!dir.exists())
    {
        dir.mkpath(".");
    }

    const QString canonical = fi.canonicalFilePath().isEmpty() ? fi.absoluteFilePath() : fi.canonicalFilePath();
    const QByteArray pathHash = QCryptographicHash::hash(canonical.toUtf8(), QCryptographicHash::Sha1).toHex().left(12);
    return cacheDir + "/" + fi.fileName() + "_" + QString::fromLatin1(pathHash) + ".r3d_cache";
}

bool Radar3DView::loadFromCache(const QString &sourceFilePath,
                               bool clearSceneFirst,
                               bool isMultiFile,
                               const std::function<void(int current, int total)> &progressCallback)
{
    QElapsedTimer cacheTimer;
    cacheTimer.start();

    QString cachePath = getCacheFilePath(sourceFilePath);
    if (!QFile::exists(cachePath))
        return false;

    QFileInfo sourceInfo(sourceFilePath);
    QFile file(cachePath);
    if (!file.open(QIODevice::ReadOnly))
        return false;

    QDataStream stream(&file);
    stream.setVersion(QDataStream::Qt_5_14);

    quint32 magic = 0;
    quint32 version = 0;
    qint64 sourceSize = 0;
    qint64 sourceMtime = 0;

    stream >> magic >> version >> sourceSize >> sourceMtime;

    const quint32 EXPECTED_MAGIC = 0x52334443; // 'R3DC'
    const quint32 CURRENT_VERSION = 8;

    if (magic != EXPECTED_MAGIC || version != CURRENT_VERSION)
    {
        file.close();
        return false;
    }

    if (sourceSize != sourceInfo.size() || sourceMtime != sourceInfo.lastModified().toMSecsSinceEpoch())
    {
        qDebug() << "Cache invalidated (source file changed):" << cachePath;
        file.close();
        QFile::remove(cachePath);
        return false;
    }

    ModelLoadResult result;
    result.filePath = sourceFilePath;
    result.modelName = sourceInfo.fileName();
    result.loadedFromCache = true;
    result.success = true;

    stream >> result.xmin >> result.ymin >> result.zmin
           >> result.xmax >> result.ymax >> result.zmax;

    qint32 compCount = 0;
    stream >> compCount;
    if (stream.status() != QDataStream::Ok || compCount < 0)
    {
        file.close();
        QFile::remove(cachePath);
        return false;
    }

    result.components.reserve(compCount);
    QElapsedTimer uiPumpTimer;
    uiPumpTimer.start();
    for (int i = 0; i < compCount; ++i)
    {
        ExtractedComponent comp;
        quint32 primaryRgb = 0;
        qint32 meshCount = 0;

        stream >> comp.name >> primaryRgb >> comp.hasCustomColor >> meshCount;
        if (stream.status() != QDataStream::Ok || meshCount < 0)
        {
            file.close();
            QFile::remove(cachePath);
            return false;
        }
        comp.primaryColor = QColor(primaryRgb);
        comp.subMeshes.reserve(meshCount);

        for (int m = 0; m < meshCount; ++m)
        {
            ExtractedSubMesh sub;
            stream >> sub.colorRgb >> sub.hasCustomColor >> sub.vertexData
                   >> sub.normalData >> sub.indexData >> sub.indexCount;
            if (stream.status() != QDataStream::Ok)
            {
                file.close();
                QFile::remove(cachePath);
                return false;
            }
            result.totalTriangles += (sub.indexCount / 3);
            comp.subMeshes.append(sub);
        }

        result.components.append(comp);
        if (uiPumpTimer.elapsed() > 80)
        {
            qApp->processEvents(QEventLoop::ExcludeUserInputEvents);
            uiPumpTimer.restart();
        }
    }

    file.close();

    bool applied = applyLoadedModel(result, clearSceneFirst, isMultiFile, progressCallback);
    qDebug() << "Loaded from fast cache (v8) in" << cacheTimer.elapsed() << "ms:" << sourceFilePath;
    return applied;
}

bool Radar3DView::saveToCache(const QString &sourceFilePath)
{
    if (m_cachedComponents.isEmpty())
        return false;

    QString cachePath = getCacheFilePath(sourceFilePath);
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
    stream << static_cast<double>(m_bndMin.x())
           << static_cast<double>(m_bndMin.y())
           << static_cast<double>(m_bndMin.z())
           << static_cast<double>(m_bndMax.x())
           << static_cast<double>(m_bndMax.y())
           << static_cast<double>(m_bndMax.z());

    stream << static_cast<qint32>(m_cachedComponents.size());
    for (const auto &comp : m_cachedComponents)
    {
        stream << comp.name;
        stream << static_cast<quint32>(comp.primaryColor.rgba());
        stream << comp.hasCustomColor;
        stream << static_cast<qint32>(comp.subMeshes.size());

        for (const auto &mesh : comp.subMeshes)
        {
            stream << mesh.color;
            stream << mesh.hasCustomColor;
            stream << mesh.vertexData;
            stream << mesh.normalData;
            stream << mesh.indexData;
            stream << mesh.indexCount;
        }
    }

    file.flush();
    file.close();
    qDebug() << "Saved fast scene cache (v8) to:" << cachePath;
    return true;
}

void Radar3DView::fitToShape(const TopoDS_Shape &shape)
{
    if (shape.IsNull())
        return;

    Bnd_Box box;
    BRepBndLib::Add(shape, box);

    if (box.IsVoid())
        return;

    double xmin = 0.0, ymin = 0.0, zmin = 0.0, xmax = 0.0, ymax = 0.0, zmax = 0.0;
    box.Get(xmin, ymin, zmin, xmax, ymax, zmax);

    setCameraFromBounds(xmin, ymin, zmin, xmax, ymax, zmax);
}

void Radar3DView::setCameraFromBounds(double xmin, double ymin, double zmin,
                                      double xmax, double ymax, double zmax)
{
    m_bndMin = QVector3D(static_cast<float>(xmin), static_cast<float>(ymin), static_cast<float>(zmin));
    m_bndMax = QVector3D(static_cast<float>(xmax), static_cast<float>(ymax), static_cast<float>(zmax));

    m_modelCenter = QVector3D(static_cast<float>((xmin + xmax) * 0.5),
                              static_cast<float>((ymin + ymax) * 0.5),
                              static_cast<float>((zmin + zmax) * 0.5));

    double sx = xmax - xmin;
    double sy = ymax - ymin;
    double sz = zmax - zmin;
    double size = qMax(sx, qMax(sy, sz));

    m_modelDistance = static_cast<float>(size * 1.5);
    if (m_modelDistance < 0.01f)
        m_modelDistance = 10.0f;

    if (m_camera)
    {
        float nearPlane = qBound(0.001f, m_modelDistance * 0.001f, 5.0f);
        float farPlane = qMax(100000.0f, m_modelDistance * 20.0f);
        m_camera->lens()->setNearPlane(nearPlane);
        m_camera->lens()->setFarPlane(farPlane);
    }

    viewIsometric();
}

void Radar3DView::updateCombinedBounds(double xmin, double ymin, double zmin,
                                       double xmax, double ymax, double zmax)
{
    if (!m_hasCombinedBounds)
    {
        m_combinedBndMin = QVector3D(static_cast<float>(xmin), static_cast<float>(ymin), static_cast<float>(zmin));
        m_combinedBndMax = QVector3D(static_cast<float>(xmax), static_cast<float>(ymax), static_cast<float>(zmax));
        m_hasCombinedBounds = true;
    }
    else
    {
        m_combinedBndMin.setX(qMin(m_combinedBndMin.x(), static_cast<float>(xmin)));
        m_combinedBndMin.setY(qMin(m_combinedBndMin.y(), static_cast<float>(ymin)));
        m_combinedBndMin.setZ(qMin(m_combinedBndMin.z(), static_cast<float>(zmin)));
        m_combinedBndMax.setX(qMax(m_combinedBndMax.x(), static_cast<float>(xmax)));
        m_combinedBndMax.setY(qMax(m_combinedBndMax.y(), static_cast<float>(ymax)));
        m_combinedBndMax.setZ(qMax(m_combinedBndMax.z(), static_cast<float>(zmax)));
    }
}

void Radar3DView::fitToAllLoaded()
{
    if (!m_hasCombinedBounds)
        return;

    setCameraFromBounds(m_combinedBndMin.x(), m_combinedBndMin.y(), m_combinedBndMin.z(),
                        m_combinedBndMax.x(), m_combinedBndMax.y(), m_combinedBndMax.z());
    if (m_view)
    {
        m_view->requestUpdate();
    }
}

void Radar3DView::animateCameraTo(const QVector3D &targetPos, const QVector3D &targetCenter, const QVector3D &targetUp, int durationMs)
{
    if (!m_camera)
        return;

    if (m_cameraAnimation)
    {
        m_cameraAnimation->stop();
        delete m_cameraAnimation;
        m_cameraAnimation = nullptr;
    }

    QVector3D startPos = m_camera->position();
    QVector3D startCenter = m_camera->viewCenter();
    QVector3D startUp = m_camera->upVector();

    // If starting and target are virtually identical, set directly
    if ((startPos - targetPos).lengthSquared() < 1e-4f && (startCenter - targetCenter).lengthSquared() < 1e-4f)
    {
        m_camera->setPosition(targetPos);
        m_camera->setViewCenter(targetCenter);
        m_camera->setUpVector(targetUp);
        return;
    }

    QVariantAnimation *anim = new QVariantAnimation(this);
    anim->setDuration(durationMs);
    anim->setStartValue(0.0f);
    anim->setEndValue(1.0f);
    anim->setEasingCurve(QEasingCurve::InOutCubic);

    connect(anim, &QVariantAnimation::valueChanged, this, [this, startPos, targetPos, startCenter, targetCenter, startUp, targetUp](const QVariant &value) {
        if (!m_camera)
            return;
        float t = value.toFloat();
        m_camera->setPosition(startPos * (1.0f - t) + targetPos * t);
        m_camera->setViewCenter(startCenter * (1.0f - t) + targetCenter * t);
        m_camera->setUpVector((startUp * (1.0f - t) + targetUp * t).normalized());
    });

    connect(anim, &QVariantAnimation::destroyed, this, [this]() {
        m_cameraAnimation = nullptr;
    });

    m_cameraAnimation = anim;
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

void Radar3DView::focusOnComponent(const QString &name)
{
    ComponentDetails details = getComponentDetails(name);
    if (!details.isValid || !m_camera)
        return;

    QVector3D targetCenter(static_cast<float>(details.centerX),
                           static_cast<float>(details.centerY),
                           static_cast<float>(details.centerZ));

    float maxDim = static_cast<float>(qMax(details.dimX, qMax(details.dimY, details.dimZ)));
    float targetDist = qMax(maxDim * 2.0f, qMax(0.05f, m_modelDistance * 0.02f));

    QVector3D camDir = m_camera->position() - m_camera->viewCenter();
    if (camDir.lengthSquared() < 1e-4f)
    {
        camDir = QVector3D(1.0f, 1.0f, 1.0f);
    }
    camDir.normalize();

    QVector3D targetPos = targetCenter + camDir * targetDist;
    animateCameraTo(targetPos, targetCenter, m_camera->upVector(), 350);
}

QString Radar3DView::makeUniqueRegisteredName(const QString &baseName) const
{
    QString candidate = baseName.trimmed();
    if (candidate.isEmpty())
    {
        candidate = QString("Part_%1").arg(m_componentCount + 1);
    }
    if (!m_componentNameSet.contains(candidate))
    {
        return candidate;
    }
    int suffix = 2;
    while (m_componentNameSet.contains(QString("%1 (%2)").arg(candidate).arg(suffix)))
    {
        suffix++;
    }
    return QString("%1 (%2)").arg(candidate).arg(suffix);
}

void Radar3DView::updateHeadLightDirection()
{
    if (!m_camera || !m_headLight)
        return;

    QVector3D viewDir = (m_camera->viewCenter() - m_camera->position()).normalized();
    if (viewDir.lengthSquared() < 1e-6f)
    {
        viewDir = QVector3D(-1.0f, -1.0f, -1.0f).normalized();
    }
    QVector3D up = m_camera->upVector().normalized();
    QVector3D right = QVector3D::crossProduct(viewDir, up).normalized();
    QVector3D lightDir = (viewDir - up * 0.25f - right * 0.20f).normalized();
    if (!m_lastHeadLightDir.isNull() && QVector3D::dotProduct(m_lastHeadLightDir, lightDir) > 0.998f)
    {
        return;
    }
    m_lastHeadLightDir = lightDir;
    m_headLight->setWorldDirection(lightDir);
}

QVector<ExtractedSubMesh> Radar3DView::getComponentPreviewMeshes(const QString &name) const
{
    QVector<ExtractedSubMesh> out;
    for (const auto &comp : m_cachedComponents)
    {
        bool matches = (!comp.registeredName.isEmpty())
                           ? (comp.registeredName == name)
                           : (comp.name == name);
        if (matches)
        {
            out.reserve(comp.subMeshes.size());
            for (const auto &sub : comp.subMeshes)
            {
                ExtractedSubMesh es;
                es.colorRgb = sub.color;
                es.hasCustomColor = sub.hasCustomColor;
                es.vertexData = sub.vertexData;
                es.normalData = sub.normalData;
                es.indexData = sub.indexData;
                es.indexCount = sub.indexCount;
                out.append(es);
            }
            break;
        }
    }
    return out;
}

ComponentDetails Radar3DView::getComponentDetails(const QString &name, const QVector3D &clickPoint) const
{
    ComponentDetails details;
    for (const auto &comp : m_cachedComponents)
    {
        bool matches = (!comp.registeredName.isEmpty())
                           ? (comp.registeredName == name)
                           : (comp.name == name);

        if (matches)
        {
            details.name = name;
            details.color = comp.primaryColor;
            details.hasCustomColor = comp.hasCustomColor;
            details.subMeshCount = comp.subMeshes.size();
            details.clickPoint = clickPoint;

            bool firstPoint = true;
            for (const auto &sub : comp.subMeshes)
            {
                details.triangleCount += static_cast<int>(sub.indexCount / 3);
                int numVerts = static_cast<int>(sub.vertexData.size() / (3 * sizeof(float)));
                details.vertexCount += numVerts;

                const float *pts = reinterpret_cast<const float *>(sub.vertexData.constData());
                for (int v = 0; v < numVerts; ++v)
                {
                    float x = pts[v * 3 + 0];
                    float y = pts[v * 3 + 1];
                    float z = pts[v * 3 + 2];
                    if (firstPoint)
                    {
                        details.minX = details.maxX = x;
                        details.minY = details.maxY = y;
                        details.minZ = details.maxZ = z;
                        firstPoint = false;
                    }
                    else
                    {
                        if (x < details.minX) details.minX = x;
                        if (x > details.maxX) details.maxX = x;
                        if (y < details.minY) details.minY = y;
                        if (y > details.maxY) details.maxY = y;
                        if (z < details.minZ) details.minZ = z;
                        if (z > details.maxZ) details.maxZ = z;
                    }
                }
            }
            if (!firstPoint)
            {
                details.dimX = details.maxX - details.minX;
                details.dimY = details.maxY - details.minY;
                details.dimZ = details.maxZ - details.minZ;
                details.centerX = (details.minX + details.maxX) * 0.5;
                details.centerY = (details.minY + details.maxY) * 0.5;
                details.centerZ = (details.minZ + details.maxZ) * 0.5;
            }
            details.isValid = true;
            break;
        }
    }
    return details;
}

void Radar3DView::viewIsometric()
{
    if (!m_camera)
        return;

    QVector3D targetPos = m_modelCenter + QVector3D(m_modelDistance, m_modelDistance, m_modelDistance);
    animateCameraTo(targetPos, m_modelCenter, QVector3D(0.0f, 0.0f, 1.0f), 300);
}

void Radar3DView::viewTop()
{
    if (!m_camera)
        return;

    QVector3D targetPos = m_modelCenter + QVector3D(0.0f, 0.0f, m_modelDistance * 1.8f);
    animateCameraTo(targetPos, m_modelCenter, QVector3D(0.0f, 1.0f, 0.0f), 300);
}

void Radar3DView::viewFront()
{
    if (!m_camera)
        return;

    QVector3D targetPos = m_modelCenter + QVector3D(0.0f, -m_modelDistance * 1.8f, 0.0f);
    animateCameraTo(targetPos, m_modelCenter, QVector3D(0.0f, 0.0f, 1.0f), 300);
}

void Radar3DView::viewRight()
{
    if (!m_camera)
        return;

    QVector3D targetPos = m_modelCenter + QVector3D(m_modelDistance * 1.8f, 0.0f, 0.0f);
    animateCameraTo(targetPos, m_modelCenter, QVector3D(0.0f, 0.0f, 1.0f), 300);
}

void Radar3DView::viewReset()
{
    viewIsometric();
}

void Radar3DView::selectComponentByName(const QString &name)
{
    if (m_view)
    {
        m_view->selectComponentByName(name);
    }
}

void Radar3DView::clearSelection()
{
    if (m_view)
    {
        m_view->clearSelection();
    }
}
