#ifndef RADAR3DWINDOW_H
#define RADAR3DWINDOW_H

#include <Qt3DExtras/Qt3DWindow>
#include <TopoDS_Shape.hxx>
#include <Qt3DRender/QObjectPicker>
#include <Qt3DRender/QPickEvent>
#include <QHash>
#include <QColor>
#include <QPair>
#include <QPoint>
#include <QVector>
#include <QByteArray>
#include <QVector3D>
#include <QQuaternion>

class QWheelEvent;
class QMouseEvent;

namespace Qt3DCore
{
class QEntity;
}
namespace Qt3DRender
{
class QCamera;
}
namespace Qt3DExtras
{
class QPhongMaterial;
}

class Radar3DWindow : public Qt3DExtras::Qt3DWindow
{
    Q_OBJECT
public:
    explicit Radar3DWindow(QScreen *screen = nullptr);

    TopoDS_Shape m_loadedShape;

    struct PickSubMesh {
        QByteArray vertexData;
        QByteArray indexData;
        quint32 indexCount = 0;
    };

    void registerComponent(Qt3DCore::QEntity *entity,
                           const QString &name,
                           const QColor &color,
                           const QVector<PickSubMesh> &pickMeshes = QVector<PickSubMesh>());
    void selectComponent(Qt3DCore::QEntity *entity);
    void selectComponentByName(const QString &name);
    void clearSelection();
    void clearRegisteredComponents();
    Qt3DCore::QEntity *selectedEntity() const { return m_selectedEntity; }

signals:
    void componentSelected(const QString &name, const QVector3D &worldPoint);
    void selectionCleared();

public slots:
    void onComponentClicked(Qt3DRender::QPickEvent *event);

protected:
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    void rotateCamera(float dx, float dy);
    void panCamera(float dx, float dy);
    Qt3DCore::QEntity *pickComponentAt(const QPoint &pos, QVector3D &outWorldPoint) const;
    QList<Qt3DExtras::QPhongMaterial *> getEntityMaterials(Qt3DCore::QEntity *entity);

private:
    struct PickableComponent {
        Qt3DCore::QEntity *entity = nullptr;
        QVector3D bndMin;
        QVector3D bndMax;
        bool hasBounds = false;
        QVector<PickSubMesh> subMeshes;
    };
    QVector<PickableComponent> m_pickableComponents;

    QHash<Qt3DCore::QEntity *, QString> m_componentNames;
    QHash<QString, Qt3DCore::QEntity *> m_nameToEntity;
    QHash<Qt3DCore::QEntity *, QColor> m_originalColors;
    struct OriginalMaterialState {
        QColor diffuse;
        QColor ambient;
        QColor specular;
        float shininess = 30.0f;
    };
    QHash<Qt3DExtras::QPhongMaterial *, OriginalMaterialState> m_originalMaterialProps;

    Qt3DCore::QEntity *m_selectedEntity = nullptr;

    bool m_isRotating = false;
    bool m_isPanning = false;
    bool m_hasDragged = false;
    QPoint m_lastMousePos;
    QPoint m_pressPos;
};

#endif // RADAR3DWINDOW_H
