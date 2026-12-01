#ifndef RADAR3DVIEW_H
#define RADAR3DVIEW_H

#include <QWidget>
#include <TopoDS_Shape.hxx>
#include <TopLoc_Location.hxx>
#include <TDocStd_Document.hxx>
#include <TDF_Label.hxx>
#include <QElapsedTimer>
#include <QStringList>
#include <QSet>
#include <QVector3D>
#include <QColor>
#include <QVector>
#include <functional>
#include "modeltypes.h"

class XCAFDoc_ShapeTool;
class XCAFDoc_ColorTool;
class Radar3DWindow;

struct CachedSubMesh {
    quint32 color = 0;
    bool hasCustomColor = false;
    QByteArray vertexData;
    QByteArray normalData;
    QByteArray indexData;
    quint32 indexCount = 0;
};

struct CachedComponentRecord {
    QString name;
    QString registeredName;
    QColor primaryColor;
    bool hasCustomColor = false;
    QVector<CachedSubMesh> subMeshes;
};

namespace Qt3DCore
{
class QEntity;
}
namespace Qt3DRender
{
class QCamera;
class QDirectionalLight;
}
class QVariantAnimation;

class Radar3DView : public QWidget
{
    Q_OBJECT

public:
    explicit Radar3DView(QWidget *parent = nullptr);
    ~Radar3DView();

    void clearScene();

    bool applyLoadedModel(const ModelLoadResult &model,
                          bool clearSceneFirst = true,
                          bool isMultiFile = false,
                          const std::function<void(int current, int total)> &progressCallback = nullptr);

    bool loadModel(const TopoDS_Shape &shape,
                   const Handle(TDocStd_Document) &document = Handle(TDocStd_Document)(),
                   const QString &modelName = QString(),
                   bool clearSceneFirst = true,
                   bool isMultiFile = false);

    bool loadFromCache(const QString &sourceFilePath,
                       bool clearSceneFirst = true,
                       bool isMultiFile = false,
                       const std::function<void(int current, int total)> &progressCallback = nullptr);
    bool saveToCache(const QString &sourceFilePath);
    static QString getCacheFilePath(const QString &sourceFilePath);

    void loadShape(const TopoDS_Shape &shape);
    void loadXcafDocument(const Handle(TDocStd_Document) &document);
    void fitToShape(const TopoDS_Shape &shape);
    void fitToAllLoaded();
    void updateCombinedBounds(double xmin, double ymin, double zmin,
                              double xmax, double ymax, double zmax);
    void setCameraFromBounds(double xmin, double ymin, double zmin, double xmax, double ymax, double zmax);

    void viewIsometric();
    void viewTop();
    void viewFront();
    void viewRight();
    void viewReset();

    void animateCameraTo(const QVector3D &targetPos, const QVector3D &targetCenter, const QVector3D &targetUp = QVector3D(0.0f, 1.0f, 0.0f), int durationMs = 350);
    void focusOnComponent(const QString &name);
    ComponentDetails getComponentDetails(const QString &name, const QVector3D &clickPoint = QVector3D()) const;
    QVector<ExtractedSubMesh> getComponentPreviewMeshes(const QString &name) const;

    Radar3DWindow *window() const { return m_view; }
    QStringList componentNames() const { return m_componentNames; }
    int componentCount() const { return m_componentCount; }
    int triangleCount() const { return m_triangleCount; }

    void selectComponentByName(const QString &name);
    void clearSelection();

signals:
    void componentSelected(const QString &name, const QVector3D &intersection);
    void selectionCleared();
    void modelLoaded(int componentCount, int triangleCount);

private:
    void processXcafLabel(const TDF_Label &label,
                          const Handle(XCAFDoc_ShapeTool) &shapeTool,
                          const Handle(XCAFDoc_ColorTool) &colorTool,
                          int level = 0,
                          const TopLoc_Location &parentLoc = TopLoc_Location());

    void createShapeGeometry(const TopoDS_Shape &shape,
                             const QString &componentName = QString(),
                             const QColor &defaultColor = QColor(200, 205, 212),
                             const Handle(XCAFDoc_ShapeTool) &shapeTool = Handle(XCAFDoc_ShapeTool)(),
                             const Handle(XCAFDoc_ColorTool) &colorTool = Handle(XCAFDoc_ColorTool)(),
                             const TDF_Label &label = TDF_Label(),
                             const TDF_Label &referredLabel = TDF_Label());

    bool getEffectiveColor(const TDF_Label &label,
                           const TDF_Label &referredLabel,
                           const TopoDS_Shape &shape,
                           const Handle(XCAFDoc_ColorTool) &colorTool,
                           QColor &color);

    bool getShapeColor(const TopoDS_Shape &shape,
                       const Handle(XCAFDoc_ColorTool) &colorTool,
                       QColor &color);

    QString makeUniqueRegisteredName(const QString &baseName) const;
    void updateHeadLightDirection();

private:
    Radar3DWindow *m_view = nullptr;
    Qt3DCore::QEntity *m_rootEntity = nullptr;
    Qt3DCore::QEntity *m_modelEntity = nullptr;
    Qt3DRender::QCamera *m_camera = nullptr;
    Qt3DRender::QDirectionalLight *m_headLight = nullptr;
    QVector3D m_lastHeadLightDir;

    TopoDS_Shape m_currentShape;
    QVector3D m_modelCenter;
    float m_modelDistance = 100.0f;
    double m_adaptiveDeflection = 1.0;

    QVector3D m_bndMin;
    QVector3D m_bndMax;
    QVector<CachedComponentRecord> m_cachedComponents;
    bool m_documentHasColors = false;

    QVector3D m_combinedBndMin;
    QVector3D m_combinedBndMax;
    bool m_hasCombinedBounds = false;
    bool m_isMultiFileLoading = false;
    QString m_currentFilePrefix;

    QStringList m_componentNames;
    QSet<QString> m_componentNameSet;
    int m_componentCount = 0;
    int m_triangleCount = 0;

    QElapsedTimer m_timer;
    QVariantAnimation *m_cameraAnimation = nullptr;
};

#endif // RADAR3DVIEW_H
